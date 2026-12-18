// Notepad++ and its two editors, through the plugin messages and Scintilla's.

#pragma once

#include <QColor>
#include <QFont>
#include <QList>
#include <QRect>
#include <QString>

#include "PluginInterface.h"

#include "DocumentText.h"

namespace npp
{
	using BufferId = UINT_PTR; // 0 for none

	void setData(const NppData& data);
	HWND window();

	LRESULT send(UINT message, WPARAM wParam = 0, LPARAM lParam = 0);
	LRESULT sci(HWND editor, UINT message, WPARAM wParam = 0, LPARAM lParam = 0);

	QList<HWND> editors(); // both, whether shown or not
	HWND currentEditor();
	bool isEditor(const void* handle);
	BufferId currentBuffer();
	BufferId bufferOf(HWND editor); // the one that the editor shows, or 0 while it is hidden
	HWND editorShowing(BufferId buffer); // the current editor first
	QWidget* viewportOf(HWND editor);

	QList<BufferId> openBuffers();
	QString pathOf(BufferId buffer); // only the name for a document without a file
	BufferId bufferOfPath(const QString& path);
	int langTypeOf(BufferId buffer);
	bool switchTo(const QString& path); // to an open document
	bool open(const QString& path);

	QString pluginsConfigDir();
	void setMenuItemCheck(int commandId, bool isChecked);

	lsp::DocumentText textOf(HWND editor);
	qsizetype caretOf(HWND editor);
	// The start of the word that the position is in or behind, and its end
	qsizetype wordStart(HWND editor, qsizetype position);
	qsizetype wordEnd(HWND editor, qsizetype position);
	QRect caretRect(HWND editor, qsizetype position); // of the screen
	QFont fontOf(HWND editor);
	bool isEditorDark();

	// Edits one document at once, as one step to undo. The edits are in the order of the document.
	void applyEdits(HWND editor, const QList<lsp::OffsetEdit>& edits);
	void select(HWND editor, qsizetype start, qsizetype end); // and brings it into view
}
