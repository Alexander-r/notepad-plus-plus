// What the plugin asks of Notepad++ and its editors.

#pragma once

#include <QColor>
#include <QString>

#include "PluginInterface.h"

namespace npp
{
	void setData(const NppData& data);
	HWND window();
	HWND currentEditor();
	LRESULT send(UINT message, WPARAM wParam = 0, LPARAM lParam = 0);

	QString pluginsConfigDir();
	QString documentFolder(); // empty for a document without a file
	QString selectedText(); // of the editor, or else the caret's line
	bool open(const QString& path, int line, int column); // counted from 1, or 0 to leave the caret where it was
	QColor editorForeground();
	QColor editorBackground();
}
