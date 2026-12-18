#include "Protocol.h"

#include <QColor>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QUrl>
#include <QDir>

#include <algorithm>

namespace lsp
{

Position positionFrom(const QJsonValue& value)
{
	return { value[u"line"].toInt(), value[u"character"].toInt() };
}

Range rangeFrom(const QJsonValue& value)
{
	return { positionFrom(value[u"start"]), positionFrom(value[u"end"]) };
}

QJsonObject toJson(const Position& position)
{
	return { { QStringLiteral("line"), position.line }, { QStringLiteral("character"), position.character } };
}

QJsonObject toJson(const Range& range)
{
	return { { QStringLiteral("start"), toJson(range.start) }, { QStringLiteral("end"), toJson(range.end) } };
}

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

bool isFilePath(const QString& path)
{
	return QDir::isAbsolutePath(path) && !path.startsWith(u':');
}

QString uriFromPath(const QString& path)
{
	return QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
}

QString pathFromUri(const QString& uri)
{
	const QUrl url(uri);
	return url.isLocalFile() ? pathFromSystem(url.toLocalFile()) : QString();
}

QList<TextEdit> textEditsFrom(const QJsonValue& value)
{
	QList<TextEdit> edits;
	const QJsonArray array = value.toArray();
	edits.reserve(array.size());
	for (const QJsonValue& edit : array)
		edits.append({ rangeFrom(edit[u"range"]), edit[u"newText"].toString() });
	return edits;
}

QList<Location> locationsFrom(const QJsonValue& value)
{
	QList<Location> locations;
	const QJsonArray array = value.isArray() ? value.toArray() : QJsonArray{ value };
	for (const QJsonValue& location : array)
	{
		const bool isLink = location.toObject().contains(u"targetUri");
		const QString path = pathFromUri(location[isLink ? u"targetUri" : u"uri"].toString());
		if (!path.isEmpty())
			locations.append({ path, rangeFrom(location[isLink ? u"targetSelectionRange" : u"range"]) });
	}
	return locations;
}

QString escapeMarkdown(const QString& text)
{
	QString escaped;
	escaped.reserve(text.size());
	for (const QChar c : text)
	{
		if (QStringView(u"\\`*_{}[]<>()#+-.!|~&").contains(c))
			escaped += u'\\';
		if (c == u'\n')
			escaped += QStringLiteral("  "); // keeps the line break
		escaped += c;
	}
	return escaped;
}

QString markdownFrom(const QJsonValue& contents)
{
	if (contents.isString()) // a MarkedString, which is Markdown
		return contents.toString();

	if (contents.isArray())
	{
		QStringList parts;
		const QJsonArray array = contents.toArray();
		for (const QJsonValue& part : array)
		{
			const QString markdown = markdownFrom(part);
			if (!markdown.trimmed().isEmpty())
				parts.append(markdown);
		}
		return parts.join(QStringLiteral("\n\n---\n\n"));
	}

	const QString text = contents[u"value"].toString();
	if (contents.toObject().contains(u"language"))
		return QStringLiteral("```%1\n%2\n```").arg(contents[u"language"].toString(), text);
	return (contents[u"kind"].toString() == u"markdown") ? text : escapeMarkdown(text);
}

namespace
{
	struct KindLook
	{
		const char* name;
		char letter;
		QRgb color;
	};

	// By SymbolKind, from 1
	const KindLook kindLooks[] = {
		{ "File", 'F', 0x7f8c8d }, { "Module", 'M', 0x7f8c8d }, { "Namespace", 'N', 0x7f8c8d }, { "Package", 'P', 0x7f8c8d },
		{ "Class", 'C', 0xb9770e }, { "Method", 'f', 0x2471a3 }, { "Property", 'p', 0x1e8449 }, { "Field", 'v', 0x1e8449 },
		{ "Constructor", 'f', 0x2471a3 }, { "Enum", 'E', 0x7d3c98 }, { "Interface", 'I', 0xb9770e }, { "Function", 'f', 0x2471a3 },
		{ "Variable", 'v', 0x1e8449 }, { "Constant", 'c', 0x1e8449 }, { "String", 's', 0x7f8c8d }, { "Number", 'n', 0x7f8c8d },
		{ "Boolean", 'b', 0x7f8c8d }, { "Array", 'a', 0x7f8c8d }, { "Object", 'o', 0x7f8c8d }, { "Key", 'k', 0x7f8c8d },
		{ "Null", '0', 0x7f8c8d }, { "Enum Member", 'e', 0x7d3c98 }, { "Struct", 'S', 0xb9770e }, { "Event", 'v', 0x1e8449 },
		{ "Operator", 'o', 0x2471a3 }, { "Type Parameter", 'T', 0xb9770e } };

	const KindLook& lookOf(int kind)
	{
		static const KindLook unknown = { "Symbol", ' ', 0x7f8c8d };
		return (kind >= 1 && kind <= static_cast<int>(std::size(kindLooks))) ? kindLooks[kind - 1] : unknown;
	}
}

QString symbolKindName(int kind)
{
	return QString::fromLatin1(lookOf(kind).name);
}

QIcon symbolKindIcon(int kind)
{
	static QHash<int, QIcon> icons;
	const auto found = icons.constFind(kind);
	if (found != icons.cend())
		return *found;

	// A letter on a coloured tile, which reads on light and dark themes alike
	const KindLook& look = lookOf(kind);
	QIcon icon;
	for (const int size : { 16, 32, 48 })
	{
		QPixmap pixmap(size, size);
		pixmap.fill(Qt::transparent);
		QPainter painter(&pixmap);
		painter.setRenderHint(QPainter::Antialiasing);
		painter.setPen(Qt::NoPen);
		painter.setBrush(QColor(look.color));
		const qreal margin = size / 16.0;
		painter.drawRoundedRect(QRectF(margin, margin, size - 2 * margin, size - 2 * margin), 3 * margin, 3 * margin);
		QFont font;
		font.setBold(true);
		font.setPixelSize(size * 11 / 16);
		painter.setFont(font);
		painter.setPen(Qt::white);
		painter.drawText(QRect(0, 0, size, size), Qt::AlignCenter, QString(QLatin1Char(look.letter)));
		painter.end();
		icon.addPixmap(pixmap);
	}
	icons.insert(kind, icon);
	return icon;
}

int symbolKindOfCompletion(int completionKind)
{
	// Text, Method, Function, Constructor, Field, Variable, Class, Interface, Module, Property, Unit, Value, Enum, Keyword,
	// Snippet, Color, File, Reference, Folder, EnumMember, Constant, Struct, Event, Operator, TypeParameter
	static constexpr int kinds[] = { 15, 6, 12, 9, 8, 13, 5, 11, 2, 7, 16, 16, 10, 20, 20, 16, 1, 1, 1, 22, 14, 23, 24, 25, 26 };
	return (completionKind >= 1 && completionKind <= static_cast<int>(std::size(kinds))) ? kinds[completionKind - 1] : 0;
}

bool isTypeKind(int kind)
{
	return kind == 5 || kind == 10 || kind == 11 || kind == 23 || kind == 26;
}

bool isFunctionKind(int kind)
{
	return kind == 6 || kind == 9 || kind == 12 || kind == 25;
}

QByteArray framed(const QJsonObject& message)
{
	const QByteArray content = QJsonDocument(message).toJson(QJsonDocument::Compact);
	return "Content-Length: " + QByteArray::number(content.size()) + "\r\n\r\n" + content;
}

std::optional<QJsonObject> MessageReader::next()
{
	for (;;)
	{
		const qsizetype headerEnd = _buffer.indexOf("\r\n\r\n");
		if (headerEnd < 0)
			return std::nullopt;

		qsizetype length = -1;
		const QList<QByteArray> headers = _buffer.left(headerEnd).split('\n');
		for (const QByteArray& header : headers)
		{
			// A program may print something of its own before the first header, on the same line or on lines before
			const qsizetype name = header.toLower().indexOf("content-length:");
			if (name >= 0)
				length = header.mid(name + 15).trimmed().toLongLong();
		}

		const qsizetype contentStart = headerEnd + 4;
		if (length < 0)
		{
			_buffer.remove(0, contentStart);
			continue;
		}
		if (_buffer.size() - contentStart < length)
			return std::nullopt;

		const QJsonDocument document = QJsonDocument::fromJson(_buffer.mid(contentStart, length));
		_buffer.remove(0, contentStart + length);
		if (document.isObject())
			return document.object();
	}
}

QString globToRegularExpression(const QString& glob)
{
	QString pattern;
	int groups = 0;
	for (qsizetype i = 0; i < glob.size(); ++i)
	{
		const QChar c = glob[i];
		if (c == u'*')
		{
			if (i + 1 < glob.size() && glob[i + 1] == u'*')
			{
				++i;
				if (i + 1 < glob.size() && glob[i + 1] == u'/')
				{
					++i;
					pattern += QStringLiteral("(?:.*/)?"); // also no folder at all
				}
				else
					pattern += QStringLiteral(".*");
			}
			else
				pattern += QStringLiteral("[^/]*");
		}
		else if (c == u'?')
			pattern += QStringLiteral("[^/]");
		else if (c == u'{')
		{
			pattern += QStringLiteral("(?:");
			++groups;
		}
		else if (c == u'}' && groups > 0)
		{
			pattern += u')';
			--groups;
		}
		else if (c == u',' && groups > 0)
			pattern += u'|';
		else if (c == u'[' && glob.indexOf(u']', i) > i)
		{
			const qsizetype end = glob.indexOf(u']', i);
			QString set = glob.mid(i + 1, end - i - 1);
			const bool isNegated = set.startsWith(u'!');
			if (isNegated)
				set.remove(0, 1);
			set.replace(u'\\', QStringLiteral("\\\\")).replace(u'^', QStringLiteral("\\^"));
			pattern += (isNegated ? QStringLiteral("[^") : QStringLiteral("[")) + set + u']';
			i = end;
		}
		else
		{
			if (QStringView(u"\\^$.|+()[]{}").contains(c))
				pattern += u'\\';
			pattern += c;
		}
	}
	while (groups-- > 0)
		pattern += u')';
	return QStringLiteral("(?:^|/)") + pattern + u'$';
}

int fuzzyScore(QStringView pattern, QStringView name)
{
	if (pattern.isEmpty())
		return 0;
	if (pattern.size() > name.size())
		return -1;

	if (name.startsWith(pattern, Qt::CaseInsensitive))
	{
		int score = 1000 - static_cast<int>(std::min<qsizetype>(name.size() - pattern.size(), 200));
		if (name.startsWith(pattern))
			score += 100;
		return score;
	}

	// The letters in their order. Those that follow the one before, or begin a word, count for more.
	const auto isWordStart = [name](qsizetype at)
	{
		if (at == 0)
			return true;
		const QChar before = name[at - 1];
		return !before.isLetterOrNumber() || (name[at].isUpper() && !before.isUpper());
	};
	int score = 0;
	qsizetype at = 0;
	qsizetype last = -2;
	for (const QChar wanted : pattern)
	{
		const QChar lower = wanted.toLower();
		qsizetype found = -1;
		// The next letter if it fits, then one that begins a word, then any
		if (last >= 0 && last + 1 < name.size() && name[last + 1].toLower() == lower)
			found = last + 1;
		for (qsizetype i = at; found < 0 && i < name.size(); ++i)
		{
			if (name[i].toLower() == lower && isWordStart(i))
				found = i;
		}
		for (qsizetype i = at; found < 0 && i < name.size(); ++i)
		{
			if (name[i].toLower() == lower)
				found = i;
		}
		if (found < 0)
		{
			// Taking a later word's start can skip what the rest needs, so fall back on the plain order
			qsizetype position = 0;
			for (const QChar letter : pattern)
			{
				while (position < name.size() && name[position].toLower() != letter.toLower())
					++position;
				if (position++ >= name.size())
					return -1;
			}
			return 1;
		}
		score += 10;
		if (found == last + 1)
			score += 10;
		if (isWordStart(found))
			score += 10;
		if (name[found] == wanted)
			score += 1;
		last = found;
		at = found + 1;
	}
	return std::max(1, score - static_cast<int>(std::min<qsizetype>(name.size() - pattern.size(), 30) / 3));
}

}
