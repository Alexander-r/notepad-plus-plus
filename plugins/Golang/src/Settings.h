// What the user has set: the programs, and for each project its environment, configurations, breakpoints and watches.

#pragma once

#include <QHash>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include "GoOutput.h"

namespace golang
{
	struct Configuration
	{
		QString name;
		QString target; // a package or a file from the project's folder, "./cmd/server" or "tools/gen.go"
		QString arguments;
		QString folder; // that it runs in, from the project's, or empty for the project's
		QString buildFlags;
		bool isRace = false;
		Variables environment;
		QString environmentFile;
		// For a program on another machine, where Delve waits at an address
		QString remote; // "host:port", and then nothing else of the above but the name counts
		QString ssh; // "user@host", through which the address is reached, or empty
		bool isEndingRemote = false; // when debugging it ends
		bool isRemote() const { return !remote.isEmpty(); }
		bool isFile() const { return target.endsWith(u".go"); }
	};

	struct Breakpoint
	{
		QString path;
		int line = 0; // counted from 1
		bool isEnabled = true;
		QString condition;
		QString hitCondition; // "> 5", "% 2"
		QString logMessage; // written in place of stopping, with {expressions}
		bool isPlain() const { return condition.isEmpty() && hitCondition.isEmpty() && logMessage.isEmpty(); }
	};

	// Where they are after lines were added, or removed if there are less than 0, at a place in their file
	QList<Breakpoint> movedBreakpoints(const QList<Breakpoint>& breakpoints, const QString& path, int line, int added, bool isAtLineStart);

	struct Project
	{
		QString folder; // with the go.mod or go.work, or the file's for a file without one
		Variables environment; // for all of Go's commands in it
		QString buildFlags;
		QString testFlags;
		QList<Configuration> configurations;
		QString current; // a configuration's name, or empty for the document's package
		QList<Breakpoint> breakpoints;
		QStringList watches;
		const Configuration* configuration(const QString& name) const;
	};

	struct Settings
	{
		QString go; // empty for the one of PATH
		QString delve;
		bool savesBeforeRun = true;
		bool showsInlineValues = true;
		bool hidesSystemGoroutines = true;
		QString linter = QStringLiteral("golangci-lint"); // that checks a package when a file of it is saved, or empty
		bool hasRuntimeDetails = false; // goroutines and heap in the monitor, for which a helper is built in
		QHash<QString, Project> projects; // by folder

		void load(const QString& path);
		bool save(const QString& path) const;
	};

	// The environment of a project's commands, and of a configuration's if one is given. A value may have $NAME of those
	// before it, and $NAME of itself, as in PATH=$PATH:/opt/bin.
	QProcessEnvironment environmentOf(const QProcessEnvironment& base, const Project& project, const Configuration* configuration = nullptr);

	QString findProgram(const QString& name, const QString& chosen, const QProcessEnvironment& environment); // also where go install puts them
}
