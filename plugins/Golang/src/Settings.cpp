#include "Settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace golang
{

namespace
{
	QJsonArray toJson(const Variables& variables)
	{
		QJsonArray array; // in the user's order, as one may use those before it
		for (const auto& [name, value] : variables)
			array.append(QString(name + u'=' + value));
		return array;
	}

	Variables variablesFrom(const QJsonValue& json)
	{
		Variables variables;
		for (const QJsonValue& value : json.toArray())
		{
			const QString text = value.toString();
			if (const qsizetype equals = text.indexOf(u'='); equals > 0)
				variables.append({ text.left(equals), text.mid(equals + 1) });
		}
		return variables;
	}
}

QList<Breakpoint> movedBreakpoints(const QList<Breakpoint>& breakpoints, const QString& path, int line, int added, bool isAtLineStart)
{
	QList<Breakpoint> moved;
	for (Breakpoint breakpoint : breakpoints)
	{
		if (breakpoint.path == path)
		{
			// Text put in at a line's start pushes that line down, and lines removed from a start on are gone
			const int first = isAtLineStart ? line : line + 1;
			if (added > 0 && breakpoint.line >= first)
				breakpoint.line += added;
			else if (added < 0 && breakpoint.line >= first)
			{
				if (breakpoint.line >= first - added)
					breakpoint.line += added;
				else if (isAtLineStart)
					continue;
				else
					breakpoint.line = line;
			}
			const bool isTaken = std::any_of(moved.cbegin(), moved.cend(), [&breakpoint](const Breakpoint& other) { return other.path == breakpoint.path && other.line == breakpoint.line; });
			if (isTaken)
				continue;
		}
		moved.append(breakpoint);
	}
	return moved;
}

const Configuration* Project::configuration(const QString& name) const
{
	const auto found = std::find_if(configurations.cbegin(), configurations.cend(), [&name](const Configuration& one) { return one.name == name; });
	return (found == configurations.cend()) ? nullptr : &*found;
}

void Settings::load(const QString& path)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return;
	const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
	go = json[u"go"].toString();
	delve = json[u"delve"].toString();
	savesBeforeRun = json[u"saveBeforeRun"].toBool(savesBeforeRun);
	showsInlineValues = json[u"inlineValues"].toBool(showsInlineValues);
	hidesSystemGoroutines = json[u"hideSystemGoroutines"].toBool(hidesSystemGoroutines);
	linter = json[u"linter"].toString(linter);
	hasRuntimeDetails = json[u"runtimeDetails"].toBool(hasRuntimeDetails);

	const QJsonObject all = json[u"projects"].toObject();
	for (auto one = all.begin(); one != all.end(); ++one)
	{
		const QJsonObject values = one.value().toObject();
		Project project;
		project.folder = one.key();
		project.environment = variablesFrom(values[u"environment"]);
		project.buildFlags = values[u"buildFlags"].toString();
		project.testFlags = values[u"testFlags"].toString();
		project.current = values[u"current"].toString();
		for (const QJsonValue& value : values[u"configurations"].toArray())
		{
			const QJsonObject item = value.toObject();
			Configuration configuration;
			configuration.name = item[u"name"].toString();
			configuration.target = item[u"target"].toString();
			configuration.arguments = item[u"arguments"].toString();
			configuration.folder = item[u"folder"].toString();
			configuration.buildFlags = item[u"buildFlags"].toString();
			configuration.isRace = item[u"race"].toBool();
			configuration.environment = variablesFrom(item[u"environment"]);
			configuration.environmentFile = item[u"environmentFile"].toString();
			configuration.remote = item[u"remote"].toString();
			configuration.ssh = item[u"ssh"].toString();
			configuration.isEndingRemote = item[u"endRemote"].toBool();
			if (!configuration.name.isEmpty())
				project.configurations.append(configuration);
		}
		for (const QJsonValue& value : values[u"breakpoints"].toArray())
		{
			const QJsonObject item = value.toObject();
			const Breakpoint breakpoint{ item[u"path"].toString(), item[u"line"].toInt(), item[u"enabled"].toBool(true),
				item[u"condition"].toString(), item[u"hitCondition"].toString(), item[u"logMessage"].toString() };
			if (!breakpoint.path.isEmpty() && breakpoint.line > 0)
				project.breakpoints.append(breakpoint);
		}
		for (const QJsonValue& value : values[u"watches"].toArray())
			project.watches.append(value.toString());
		projects.insert(project.folder, project);
	}
}

bool Settings::save(const QString& path) const
{
	QJsonObject all;
	for (const Project& project : projects)
	{
		QJsonObject values;
		const auto addText = [](QJsonObject& object, const QString& key, const QString& value)
		{
			if (!value.isEmpty())
				object.insert(key, value);
		};
		addText(values, QStringLiteral("buildFlags"), project.buildFlags);
		addText(values, QStringLiteral("testFlags"), project.testFlags);
		addText(values, QStringLiteral("current"), project.current);
		if (!project.environment.isEmpty())
			values.insert(QStringLiteral("environment"), toJson(project.environment));
		QJsonArray configurations;
		for (const Configuration& configuration : project.configurations)
		{
			QJsonObject item{ { QStringLiteral("name"), configuration.name }, { QStringLiteral("target"), configuration.target } };
			addText(item, QStringLiteral("arguments"), configuration.arguments);
			addText(item, QStringLiteral("folder"), configuration.folder);
			addText(item, QStringLiteral("buildFlags"), configuration.buildFlags);
			addText(item, QStringLiteral("environmentFile"), configuration.environmentFile);
			addText(item, QStringLiteral("remote"), configuration.remote);
			addText(item, QStringLiteral("ssh"), configuration.ssh);
			if (configuration.isEndingRemote)
				item.insert(QStringLiteral("endRemote"), true);
			if (configuration.isRace)
				item.insert(QStringLiteral("race"), true);
			if (!configuration.environment.isEmpty())
				item.insert(QStringLiteral("environment"), toJson(configuration.environment));
			configurations.append(item);
		}
		if (!configurations.isEmpty())
			values.insert(QStringLiteral("configurations"), configurations);
		QJsonArray breakpoints;
		for (const Breakpoint& breakpoint : project.breakpoints)
		{
			QJsonObject item{ { QStringLiteral("path"), breakpoint.path }, { QStringLiteral("line"), breakpoint.line } };
			if (!breakpoint.isEnabled)
				item.insert(QStringLiteral("enabled"), false);
			addText(item, QStringLiteral("condition"), breakpoint.condition);
			addText(item, QStringLiteral("hitCondition"), breakpoint.hitCondition);
			addText(item, QStringLiteral("logMessage"), breakpoint.logMessage);
			breakpoints.append(item);
		}
		if (!breakpoints.isEmpty())
			values.insert(QStringLiteral("breakpoints"), breakpoints);
		if (!project.watches.isEmpty())
			values.insert(QStringLiteral("watches"), QJsonArray::fromStringList(project.watches));
		if (!values.isEmpty())
			all.insert(project.folder, values);
	}
	const QJsonObject json{ { QStringLiteral("go"), go }, { QStringLiteral("delve"), delve }, { QStringLiteral("saveBeforeRun"), savesBeforeRun },
		{ QStringLiteral("inlineValues"), showsInlineValues }, { QStringLiteral("hideSystemGoroutines"), hidesSystemGoroutines },
		{ QStringLiteral("linter"), linter }, { QStringLiteral("runtimeDetails"), hasRuntimeDetails }, { QStringLiteral("projects"), all } };
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly))
		return false;
	file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner); // the variables may have secrets
	return file.write(QJsonDocument(json).toJson()) >= 0 && file.commit();
}

QProcessEnvironment environmentOf(const QProcessEnvironment& base, const Project& project, const Configuration* configuration)
{
	QProcessEnvironment environment = base;
	const auto add = [&environment](const Variables& variables)
	{
		static const QRegularExpression reference(QStringLiteral(R"(\$(?:\$|\{(\w+)\}|(\w+)))"));
		for (const auto& [name, value] : variables)
		{
			QString expanded;
			qsizetype end = 0;
			for (QRegularExpressionMatchIterator matches = reference.globalMatch(value); matches.hasNext();)
			{
				const QRegularExpressionMatch match = matches.next();
				expanded += QStringView(value).mid(end, match.capturedStart() - end);
				const QString other = match.captured(1) + match.captured(2);
				expanded += other.isEmpty() ? QStringLiteral("$") : environment.value(other);
				end = match.capturedEnd();
			}
			expanded += QStringView(value).mid(end);
			if (expanded.startsWith(u"~/"))
				expanded = QDir::homePath() + expanded.mid(1);
			environment.insert(name, expanded);
		}
	};
	add(project.environment);
	if (configuration)
	{
		if (!configuration->environmentFile.isEmpty())
		{
			QFile file(QDir(project.folder).absoluteFilePath(configuration->environmentFile));
			if (file.open(QIODevice::ReadOnly))
				add(variablesIn(QString::fromUtf8(file.readAll())));
		}
		add(configuration->environment);
	}
	return environment;
}

QString findProgram(const QString& name, const QString& chosen, const QProcessEnvironment& environment)
{
	if (!chosen.isEmpty())
		return QFileInfo(chosen).isExecutable() ? chosen : QStandardPaths::findExecutable(chosen);
	const QString inPath = QStandardPaths::findExecutable(name, environment.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts));
	if (!inPath.isEmpty())
		return inPath;
	QStringList folders;
	if (const QString bin = environment.value(QStringLiteral("GOBIN")); !bin.isEmpty())
		folders.append(bin);
	for (const QString& folder : environment.value(QStringLiteral("GOPATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts))
		folders.append(folder + QStringLiteral("/bin"));
	folders.append(QDir::homePath() + QStringLiteral("/go/bin"));
#ifdef Q_OS_WIN
	folders.append(environment.value(QStringLiteral("ProgramFiles"), QStringLiteral("C:/Program Files")) + QStringLiteral("/Go/bin"));
#else
	folders.append(QStringLiteral("/usr/local/go/bin"));
#endif
	return QStandardPaths::findExecutable(name, folders);
}

}
