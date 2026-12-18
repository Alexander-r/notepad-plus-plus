// The settings of the plugin, kept in LanguageClient.json in the plugins' Config folder.

#pragma once

#include <QColor>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace lsp
{
	struct ServerConfig
	{
		QString name;
		bool isEnabled = true;
		QStringList languages; // the protocol's language IDs, such as "cpp", which follow the Language menu of Notepad++
		QStringList patterns; // of file names, for the files of a project and those whose language says nothing
		QString command;
		QString arguments; // as on a command line
		// Also when a project with files for it is opened, in place of only with the first such file
		bool startsWithProject = true;
		QStringList rootMarkers; // files that tell the root folder of a file that is in no open project
		QJsonObject initializationOptions;
		QJsonObject settings; // given by section when the server asks

		bool matches(const QString& path, const QString& languageId) const;
		bool matchesName(const QString& path) const; // by the patterns alone
		bool operator==(const ServerConfig&) const = default;
	};

	struct Settings
	{
		QList<ServerConfig> servers;
		QStringList projects; // the open ones

		bool completesWhileTyping = true;
		int completionLength = 2;
		// Notepad++'s own completion and hints stay away, and its keys for them ask the server
		bool replacesOwnCompletion = true;
		bool showsSignatures = true;
		bool showsTooltips = true;
		bool highlightsSymbol = true;
		bool highlightsSemantics = true;
		bool showsInlineHints = true;
		bool usesStaticcheck = true; // all of it, of which gopls does a part by itself
		bool formatsOnSave = false;
		bool followsCtrlClick = false;

		// By token type, as "#rrggbb", over those of defaultTokenColor()
		QJsonObject lightColors;
		QJsonObject darkColors;

		void load(const QString& path);
		bool save(const QString& path) const;
		QColor tokenColor(const QString& type, bool isDark) const; // invalid for what the lexer colours well by itself

		static QList<ServerConfig> defaultServers();
		// With what gopls only does when it is told to, unless the server's own settings say something about it
		ServerConfig withFeatures(const ServerConfig& server) const;
	};

	// The language ID for a file, by its name or by its LangType in Notepad++
	QString languageIdOf(const QString& path, int langType);
}
