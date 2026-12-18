// The settings of the plugin, kept in Terminal.json in the plugins' Config folder.

#pragma once

#include <QString>

namespace terminal
{
	struct Settings
	{
		QString shell; // the user's own for nothing
		QString arguments; // as on a command line
		bool startsInDocumentFolder = true; // or else in the home folder
		QString fontFamily; // the system's fixed one for nothing
		int fontSize = 0; // the system's
		QString colorScheme; // Notepad++'s theme for nothing, or one of the terminal library's
		int historyLines = 10000; // -1 for no limit
		int cursorShape = 0; // block, underline, or a line
		bool cursorBlinks = false;
		bool copiesSelection = false;
		bool confirmsMultilinePaste = true;

		void load(const QString& path);
		bool save(const QString& path) const;
	};
}
