// What the plugin asks of Notepad++ and its editors.

#pragma once

#include <QColor>
#include <QString>
#include <QStringList>

#include "PluginInterface.h"

class QIcon;

namespace npp
{
	void setData(const NppData& data);
	HWND window();
	QList<HWND> editors();
	HWND currentEditor();
	bool isEditor(const void* handle);
	LRESULT send(UINT message, WPARAM wParam = 0, LPARAM lParam = 0);
	LRESULT sci(HWND editor, UINT message, WPARAM wParam = 0, LPARAM lParam = 0);
	QWidget* viewportOf(HWND editor);

	QString pluginsConfigDir();
	QString currentPath();
	QString pathOf(UINT_PTR buffer); // empty for a document without a file
	bool hasLanguageServer(const QString& path); // of the Language Client, which shows its problems
	QString pathIn(HWND editor); // of the document that it shows, or empty
	QString textOf(HWND editor);
	int caretLine(HWND editor); // counted from 0
	QString selection(HWND editor);
	// What a place in the text stands for as an expression: "server.config" at its second word. Empty in between.
	QString expressionAt(HWND editor, qsizetype position);
	bool open(const QString& path, int line = 0, int column = 0); // counted from 1, or 0 to leave the caret where it was
	void saveGoFiles(); // those that are open and changed
	bool isDark(); // the editor's theme
	QColor editorForeground();
	QColor editorBackground();
}
