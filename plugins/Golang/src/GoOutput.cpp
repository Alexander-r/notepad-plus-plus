#include "GoOutput.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <array>

namespace golang
{

// ---- Places and problems ----

QString pathFromSystem(const QString& path)
{
#ifdef Q_OS_WIN
	QString unified = QDir::fromNativeSeparators(path);
	if (unified.size() > 1 && unified[1] == u':')
		unified[0] = unified[0].toUpper();
	return unified;
#else
	return path;
#endif
}

QList<PlaceInText> placesIn(const QString& line)
{
#ifdef Q_OS_WIN
	static const QRegularExpression pattern(QStringLiteral(R"((?<![\w/\\.~-])((?:[A-Za-z]:)?[\w/\\.~@+\-]*[\w\-]\.(?:go|s|c|h|mod|work|tmpl)):(\d+)(?::(\d+))?)"));
#else
	static const QRegularExpression pattern(QStringLiteral(R"((?<![\w/.~-])((?:[A-Za-z]:)?[\w/.~@+\-]*[\w\-]\.(?:go|s|c|h|mod|work|tmpl)):(\d+)(?::(\d+))?)"));
#endif
	QList<PlaceInText> places;
	for (QRegularExpressionMatchIterator matches = pattern.globalMatch(line); matches.hasNext();)
	{
		const QRegularExpressionMatch match = matches.next();
		PlaceInText place;
		place.path = match.captured(1);
		place.line = match.captured(2).toInt();
		place.column = match.captured(3).toInt();
		place.start = match.capturedStart();
		place.length = match.capturedLength();
		places.append(place);
	}
	return places;
}

QString resolvePath(const QString& path, const QStringList& folders)
{
	if (QDir::isAbsolutePath(path))
		return QFileInfo(path).isFile() ? pathFromSystem(QDir::cleanPath(path)) : QString();
	for (const QString& folder : folders)
	{
		const QString candidate = QDir::cleanPath(folder + u'/' + path);
		if (!folder.isEmpty() && QFileInfo(candidate).isFile())
			return candidate;
	}
	return QString();
}

QList<Problem> problemsIn(const QString& output, const QString& tool, bool hasContinuations)
{
	static const QRegularExpression pattern(QStringLiteral(R"(^(?:vet: |#\d+: |\s+#\d+: )?((?:[A-Za-z]:[\\/])?[^\s:]+\.(?:go|s|mod|work)):(\d+)(?::(\d+))?: (.+)$)"));
	QList<Problem> problems;
	bool isInProblem = false;
	const QStringList lines = output.split(u'\n');
	for (const QString& line : lines)
	{
		const QRegularExpressionMatch match = pattern.match(line);
		if (match.hasMatch())
		{
			Problem problem;
			problem.path = match.captured(1);
			problem.line = match.captured(2).toInt();
			problem.column = match.captured(3).toInt();
			problem.message = match.captured(4).trimmed();
			problem.tool = tool;
			const bool isKnown = std::any_of(problems.cbegin(), problems.cend(), [&problem](const Problem& other)
			{
				return static_cast<const Place&>(other) == problem && other.message.section(u'\n', 0, 0) == problem.message;
			});
			isInProblem = hasContinuations && !isKnown;
			if (!isKnown)
				problems.append(problem);
		}
		else if (isInProblem && line.startsWith(u'\t'))
			problems.last().message += u'\n' + line.trimmed();
		else
			isInProblem = false;
	}
	return problems;
}

// ---- Colours of a terminal ----

void AnsiText::apply(const QString& parameters)
{
	const QStringList codes = parameters.split(u';');
	for (qsizetype i = 0; i < codes.size(); ++i)
	{
		const int code = codes[i].toInt(); // none is 0
		if (code == 0)
			_style = StyledText();
		else if (code == 1)
			_style.isBold = true;
		else if (code == 22)
			_style.isBold = false;
		else if ((code >= 30 && code <= 37) || (code >= 90 && code <= 97))
		{
			_style.color = (code >= 90) ? code - 90 + 8 : code - 30;
			_style.rgb.reset();
		}
		else if (code == 39)
		{
			_style.color = -1;
			_style.rgb.reset();
		}
		else if ((code == 38 || code == 48) && i + 2 < codes.size() && codes[i + 1].toInt() == 5)
		{
			if (code == 38)
			{
				_style.color = qBound(0, codes[i + 2].toInt(), 255);
				_style.rgb.reset();
			}
			i += 2;
		}
		else if ((code == 38 || code == 48) && i + 4 < codes.size() && codes[i + 1].toInt() == 2)
		{
			if (code == 38)
				_style.rgb = qRgb(codes[i + 2].toInt() & 0xFF, codes[i + 3].toInt() & 0xFF, codes[i + 4].toInt() & 0xFF);
			i += 4;
		}
	}
}

QList<StyledText> AnsiText::parse(const QString& added)
{
	const QString text = _rest + added;
	_rest.clear();
	QList<StyledText> parts;
	QString plain;
	const auto flush = [&]()
	{
		if (plain.isEmpty())
			return;
		StyledText part = _style;
		part.text = plain;
		parts.append(part);
		plain.clear();
	};
	for (qsizetype i = 0; i < text.size(); ++i)
	{
		const QChar character = text[i];
		if (character == u'\x1b')
		{
			qsizetype end = i + 1;
			if (end < text.size() && text[end] == u'[')
			{
				++end;
				while (end < text.size() && (text[end].unicode() < 0x40 || text[end].unicode() > 0x7E))
					++end;
			}
			else if (end < text.size() && text[end] == u']') // a title, up to a bell or ESC backslash
			{
				while (end < text.size() && text[end] != u'\a' && !(text[end] == u'\\' && text[end - 1] == u'\x1b'))
					++end;
			}
			if (end >= text.size())
			{
				if (text.size() - i < 4096)
					_rest = text.mid(i);
				break;
			}
			if (text[end] == u'm' && text[i + 1] == u'[')
			{
				flush();
				apply(text.mid(i + 2, end - i - 2));
			}
			i = end;
		}
		else if (character != u'\r' && character != u'\a' && !character.isNull())
			plain += character;
	}
	flush();
	return parts;
}

// ---- Tests ----

std::optional<TestEvent> testEventOf(const QByteArray& line)
{
	if (!line.startsWith('{'))
		return std::nullopt;
	const QJsonObject json = QJsonDocument::fromJson(line).object();
	const QString action = json[u"Action"].toString();
	if (action.isEmpty())
		return std::nullopt;
	static const QHash<QString, TestEvent::Action> actions{
		{ QStringLiteral("run"), TestEvent::Action::run }, { QStringLiteral("output"), TestEvent::Action::output },
		{ QStringLiteral("pass"), TestEvent::Action::pass }, { QStringLiteral("bench"), TestEvent::Action::pass },
		{ QStringLiteral("fail"), TestEvent::Action::fail }, { QStringLiteral("skip"), TestEvent::Action::skip },
		{ QStringLiteral("build-output"), TestEvent::Action::buildOutput }, { QStringLiteral("build-fail"), TestEvent::Action::buildFail } };
	TestEvent event;
	event.action = actions.value(action, TestEvent::Action::other);
	event.package = json[u"Package"].toString();
	if (event.package.isEmpty())
		event.package = json[u"ImportPath"].toString();
	event.test = json[u"Test"].toString();
	event.output = json[u"Output"].toString();
	event.seconds = json[u"Elapsed"].toDouble();
	event.isFrame = json[u"OutputType"].toString() == u"frame" || event.output.startsWith(u"=== ");
	return event;
}

std::optional<BenchmarkResult> benchmarkIn(const QString& line)
{
	static const QRegularExpression pattern(QStringLiteral(R"(^(Benchmark\S*?)(?:-\d+)?\s+(\d+)\s+(\S+ ns/op.*)$)"));
	const QRegularExpressionMatch match = pattern.match(line.trimmed());
	if (!match.hasMatch())
		return std::nullopt;
	static const QRegularExpression space(QStringLiteral(R"(\s*\t\s*)"));
	return BenchmarkResult{ match.captured(1), match.captured(3).replace(space, QStringLiteral(", ")) };
}

QList<Runnable> runnablesIn(const QString& text, bool isTestFile)
{
	static const QRegularExpression testFunction(QStringLiteral(R"(^func\s+((?:Test|Benchmark|Fuzz|Example)(?:[^\p{Ll}(\s]\w*)?)\s*\()"), QRegularExpression::UseUnicodePropertiesOption);
	static const QRegularExpression mainFunction(QStringLiteral(R"(^func\s+(main)\s*\(\s*\))"));
	if (!isTestFile && packageNameIn(text) != u"main")
		return {};
	QList<Runnable> runnables;
	int number = 0;
	bool isInFunction = false;
	for (const QStringView line : QStringView(text).split(u'\n'))
	{
		if (line.startsWith(u"func"))
		{
			const QRegularExpressionMatch match = (isTestFile ? testFunction : mainFunction).matchView(line);
			isInFunction = match.hasMatch() && match.captured(1) != u"TestMain";
			if (isInFunction)
			{
				runnables.append({ match.captured(1), number, number });
				if (line.trimmed().endsWith(u'}'))
					isInFunction = false;
			}
		}
		else if (isInFunction)
		{
			runnables.last().endLine = number;
			if (line.startsWith(u'}'))
				isInFunction = false;
		}
		++number;
	}
	return runnables;
}

QString packageNameIn(const QString& text)
{
	static const QRegularExpression pattern(QStringLiteral(R"(^package\s+(\w+))"), QRegularExpression::MultilineOption | QRegularExpression::UseUnicodePropertiesOption);
	return pattern.match(text).captured(1);
}

QString testPattern(const QString& test)
{
	QStringList parts = test.split(u'/');
	for (QString& part : parts)
		part = u'^' + QRegularExpression::escape(part) + u'$';
	return parts.join(u'/');
}

// ---- Coverage ----

int FileCoverage::statements() const
{
	int sum = 0;
	for (const CoverageBlock& block : blocks)
		sum += block.statements;
	return sum;
}

int FileCoverage::covered() const
{
	int sum = 0;
	for (const CoverageBlock& block : blocks)
		sum += block.count ? block.statements : 0;
	return sum;
}

QMap<int, FileCoverage::Line> FileCoverage::lines() const
{
	QMap<int, Line> lines;
	for (const CoverageBlock& block : blocks)
	{
		const Line state = block.count ? Line::covered : Line::uncovered;
		// A block ends behind the line of its last statement, at the start of the closing brace
		const int last = (block.endColumn <= 2 && block.endLine > block.startLine) ? block.endLine - 1 : block.endLine;
		for (int line = block.startLine; line <= last; ++line)
		{
			const auto known = lines.constFind(line);
			lines[line] = (known == lines.cend() || *known == state) ? state : Line::partial;
		}
	}
	return lines;
}

Coverage coverageIn(const QByteArray& profile)
{
	static const QRegularExpression pattern(QStringLiteral(R"(^(.+):(\d+)\.(\d+),(\d+)\.(\d+) (\d+) (\d+)$)"));
	Coverage coverage;
	QHash<QString, qsizetype> known; // blocks are told again by each package's tests that cover them
	for (const QByteArray& bytes : profile.split('\n'))
	{
		const QString line = QString::fromUtf8(bytes).trimmed();
		const QRegularExpressionMatch match = pattern.match(line);
		if (!match.hasMatch())
			continue;
		CoverageBlock block{ match.captured(2).toInt(), match.captured(3).toInt(), match.captured(4).toInt(), match.captured(5).toInt(),
			match.captured(6).toInt(), match.captured(7).toULongLong() };
		QList<CoverageBlock>& blocks = coverage[match.captured(1)].blocks;
		const QString key = line.section(u' ', 0, 0);
		if (const auto at = known.constFind(key); at != known.cend())
			blocks[*at].count += block.count;
		else
		{
			known.insert(key, blocks.size());
			blocks.append(block);
		}
	}
	return coverage;
}

// ---- Profiles ----

Profile profileIn(const QString& raw)
{
	Profile profile;
	enum class Section { none, types, samples, locations } section = Section::none;
	struct RawSample { QList<qint64> values; QList<int> locations; };
	QList<RawSample> samples;
	QHash<int, QList<int>> framesOf; // of a location, the innermost first where functions were inlined
	int location = 0;

	static const QRegularExpression space(QStringLiteral("\\s+"));
	static const QRegularExpression sampleLine(QStringLiteral(R"(^\s*((?:-?\d+\s+)*-?\d+): ([\d ]*)$)"));
	static const QRegularExpression locationLine(QStringLiteral(R"(^\s*(\d+): 0x[0-9a-f]+ (?:M=\d+ )?(.*)$)"));
	static const QRegularExpression frameLine(QStringLiteral(R"(^(.+?) (\S.*):(\d+):\d+(?: s=-?\d+)?(?:\(inlined\))?$)"));
	const auto addFrame = [&](const QString& text)
	{
		const QRegularExpressionMatch match = frameLine.match(text.trimmed());
		ProfileFrame frame;
		if (match.hasMatch())
			frame = { match.captured(1), match.captured(2), match.captured(3).toInt() };
		else
			frame.function = text.trimmed().section(u' ', 0, 0);
		if (frame.function.isEmpty())
			return;
		framesOf[location].append(static_cast<int>(profile.frames.size()));
		profile.frames.append(frame);
	};

	for (const QString& line : raw.split(u'\n'))
	{
		if (line.startsWith(u"Samples:"))
			section = Section::types;
		else if (line.startsWith(u"Locations"))
			section = Section::locations;
		else if (line.startsWith(u"Mappings"))
			section = Section::none;
		else if (section == Section::types)
		{
			for (QString type : line.split(space, Qt::SkipEmptyParts))
				profile.types.append(type.remove(QStringLiteral("[dflt]")));
			section = Section::samples;
		}
		else if (section == Section::samples)
		{
			const QRegularExpressionMatch match = sampleLine.match(line);
			if (!match.hasMatch()) // a label of the sample before
				continue;
			RawSample sample;
			for (const QString& value : match.captured(1).split(space, Qt::SkipEmptyParts))
				sample.values.append(value.toLongLong());
			for (const QString& id : match.captured(2).split(u' ', Qt::SkipEmptyParts))
				sample.locations.append(id.toInt());
			samples.append(sample);
		}
		else if (section == Section::locations)
		{
			const QRegularExpressionMatch match = locationLine.match(line);
			if (match.hasMatch())
			{
				location = match.captured(1).toInt();
				addFrame(match.captured(2));
			}
			else if (location && !line.trimmed().isEmpty()) // the function that the one above was inlined in
				addFrame(line);
		}
	}

	for (const RawSample& rawSample : std::as_const(samples))
	{
		ProfileSample sample;
		sample.values = rawSample.values;
		sample.values.resize(profile.types.size());
		for (const int id : rawSample.locations)
			sample.frames += framesOf.value(id);
		profile.samples.append(sample);
	}
	return profile;
}

QString formatValue(double value, const QString& type)
{
	const QString unit = type.section(u'/', 1);
	const auto scaled = [value](std::initializer_list<std::pair<double, const char16_t*>> steps)
	{
		for (const auto& [size, name] : steps)
		{
			if (qAbs(value) >= size)
				return QStringLiteral("%1 %2").arg(value / size, 0, 'f', (value / size < 10) ? 2 : (value / size < 100) ? 1 : 0).arg(QString::fromUtf16(name));
		}
		return QStringLiteral("0 ") + QString::fromUtf16(std::rbegin(steps)->second);
	};
	if (unit == u"nanoseconds")
		return scaled({ { 6e10, u"min" }, { 1e9, u"s" }, { 1e6, u"ms" }, { 1e3, u"\u00b5s" }, { 1, u"ns" } });
	if (unit == u"bytes")
		return scaled({ { 1073741824.0, u"GB" }, { 1048576.0, u"MB" }, { 1024.0, u"KB" }, { 1, u"B" } });
	return QLocale().toString(value, 'f', 0);
}

qint64 totalOf(const Profile& profile, int type)
{
	qint64 total = 0;
	for (const ProfileSample& sample : profile.samples)
		total += sample.values.value(type);
	return total;
}

QList<FunctionCost> costsOf(const Profile& profile, int type)
{
	struct Sum
	{
		FunctionCost cost;
		QHash<int, qint64> lines;
	};
	QHash<QString, Sum> sums;
	for (const ProfileSample& sample : profile.samples)
	{
		const qint64 value = sample.values.value(type);
		if (value == 0)
			continue;
		QSet<QString> seen; // a recursive function counts once
		for (qsizetype i = 0; i < sample.frames.size(); ++i)
		{
			const ProfileFrame& frame = profile.frames[sample.frames[i]];
			Sum& sum = sums[frame.function];
			sum.cost.function = frame.function;
			sum.cost.file = frame.file;
			if (i == 0)
				sum.cost.flat += value;
			if (!seen.contains(frame.function))
			{
				seen.insert(frame.function);
				sum.cost.cumulative += value;
				sum.lines[frame.line] += value;
			}
		}
	}
	QList<FunctionCost> costs;
	for (Sum& sum : sums)
	{
		qint64 most = -1;
		for (auto line = sum.lines.cbegin(); line != sum.lines.cend(); ++line)
		{
			if (*line > most || (*line == most && line.key() < sum.cost.line))
			{
				most = *line;
				sum.cost.line = line.key();
			}
		}
		costs.append(sum.cost);
	}
	std::sort(costs.begin(), costs.end(), [](const FunctionCost& a, const FunctionCost& b)
	{
		return std::tie(b.flat, b.cumulative, a.function) < std::tie(a.flat, a.cumulative, b.function);
	});
	return costs;
}

// ---- Another machine ----

FolderPairs matchFolders(const QStringList& sourcesThere, const QStringList& projectFiles, const QString& projectFolder, const QString& goRoot, const QString& moduleCache)
{
	FolderPairs pairs;
	QHash<QString, int> votes; // for the project's folder there, by each file that would be in it
	QHash<QString, QStringList> byName;
	for (const QString& file : projectFiles)
		byName[file.section(u'/', -1)].append(file);
	for (const QString& there : sourcesThere)
	{
		for (const QString& file : byName.value(there.section(u'/', -1)))
		{
			if (there.endsWith(u'/' + file))
				votes[there.chopped(file.size() + 1)] += static_cast<int>(file.count(u'/')) + 1; // a longer path says more
		}
		if (const qsizetype at = there.indexOf(u"/pkg/mod/"); at >= 0 && !moduleCache.isEmpty())
		{
			const std::pair pair(there.left(at + 8), moduleCache);
			if (!pairs.contains(pair))
				pairs.append(pair);
		}
		if (there.endsWith(u"/src/runtime/proc.go") && !goRoot.isEmpty())
			pairs.append({ there.chopped(20), goRoot });
	}
	QString best;
	for (auto vote = votes.cbegin(); vote != votes.cend(); ++vote)
	{
		if (best.isEmpty() || *vote > votes[best] || (*vote == votes[best] && vote.key() < best))
			best = vote.key();
	}
	if (!best.isEmpty())
		pairs.prepend({ best, projectFolder });
	return pairs;
}

namespace
{
	QString mapped(const QString& path, const QString& from, const QString& to)
	{
		return (path.startsWith(from) && path.size() > from.size() && path[from.size()] == u'/') ? to + path.mid(from.size()) : QString();
	}
}

QString pathHere(const QString& there, const FolderPairs& pairs)
{
	if (pairs.isEmpty()) // not of another machine
		return pathFromSystem(there);
	for (const auto& [folderThere, folderHere] : pairs)
	{
		if (const QString path = mapped(there, folderThere, folderHere); !path.isEmpty())
			return path;
	}
	return there;
}

QString pathThere(const QString& here, const FolderPairs& pairs)
{
	for (const auto& [folderThere, folderHere] : pairs)
	{
		if (const QString path = mapped(here, folderHere, folderThere); !path.isEmpty())
			return path;
	}
	return here;
}

// ---- Environments ----

Variables variablesIn(const QString& envFile)
{
	static const QRegularExpression pattern(QStringLiteral(R"(^\s*(?:export\s+)?([A-Za-z_]\w*)\s*=\s*(.*?)\s*$)"));
	Variables variables;
	for (const QString& line : envFile.split(u'\n'))
	{
		const QRegularExpressionMatch match = pattern.match(line);
		if (!match.hasMatch())
			continue;
		QString value = match.captured(2);
		if (value.size() >= 2 && (value.startsWith(u'"') || value.startsWith(u'\'')))
		{
			const QChar quote = value[0];
			const qsizetype end = value.indexOf(quote, 1);
			if (end > 0)
				value = value.mid(1, end - 1);
			if (quote == u'"')
				value.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
		}
		else if (const qsizetype comment = value.indexOf(QStringLiteral(" #")); comment >= 0)
			value = value.left(comment).trimmed();
		variables.append({ match.captured(1), value });
	}
	return variables;
}

QStringList splitArguments(const QString& text)
{
	QStringList arguments;
	QString argument;
	bool hasArgument = false;
	QChar quote;
	for (qsizetype i = 0; i < text.size(); ++i)
	{
		const QChar character = text[i];
		if (character == u'\\' && quote != u'\'' && i + 1 < text.size())
		{
			const QChar next = text[i + 1];
			if (quote.isNull() || next == u'"' || next == u'\\')
			{
				argument += next;
				++i;
			}
			else
				argument += character;
			hasArgument = true;
		}
		else if (!quote.isNull())
		{
			if (character == quote)
				quote = QChar();
			else
				argument += character;
		}
		else if (character == u'"' || character == u'\'')
		{
			quote = character;
			hasArgument = true;
		}
		else if (character.isSpace())
		{
			if (hasArgument)
				arguments.append(argument);
			argument.clear();
			hasArgument = false;
		}
		else
		{
			argument += character;
			hasArgument = true;
		}
	}
	if (hasArgument)
		arguments.append(argument);
	return arguments;
}

QString moduleNameIn(const QString& goMod)
{
	static const QRegularExpression pattern(QStringLiteral(R"re(^\s*module\s+"?([^\s"]+))re"), QRegularExpression::MultilineOption);
	return pattern.match(goMod).captured(1);
}

}
