#include "Npp.h"
#include "Protocol.h"

#include <QAbstractScrollArea>
#include <QDir>
#include <QFileInfo>
#include <QWidget>

#include <algorithm>
#include <vector>

namespace npp
{

namespace
{
	NppData nppData;

	QString stringFrom(UINT message, WPARAM size)
	{
		std::vector<wchar_t> text(size + 1, L'\0');
		send(message, size, reinterpret_cast<LPARAM>(text.data()));
		return QString::fromWCharArray(text.data());
	}
}

void setData(const NppData& data)
{
	nppData = data;
}

HWND window()
{
	return nppData._nppHandle;
}

LRESULT send(UINT message, WPARAM wParam, LPARAM lParam)
{
	return ::SendMessage(nppData._nppHandle, message, wParam, lParam);
}

LRESULT sci(HWND editor, UINT message, WPARAM wParam, LPARAM lParam)
{
	return ::SendMessage(editor, message, wParam, lParam);
}

QList<HWND> editors()
{
	return { nppData._scintillaMainHandle, nppData._scintillaSecondHandle };
}

HWND currentEditor()
{
	int which = 0;
	send(NPPM_GETCURRENTSCINTILLA, 0, reinterpret_cast<LPARAM>(&which));
	return (which == 1) ? nppData._scintillaSecondHandle : nppData._scintillaMainHandle;
}

bool isEditor(const void* handle)
{
	return handle == nppData._scintillaMainHandle || handle == nppData._scintillaSecondHandle;
}

BufferId currentBuffer()
{
	return static_cast<BufferId>(send(NPPM_GETCURRENTBUFFERID));
}

BufferId bufferOf(HWND editor)
{
	if (editor == currentEditor())
		return currentBuffer();
	const int view = (editor == nppData._scintillaSecondHandle) ? SUB_VIEW : MAIN_VIEW;
	const LRESULT index = send(NPPM_GETCURRENTDOCINDEX, 0, view);
	return (index < 0) ? 0 : static_cast<BufferId>(send(NPPM_GETBUFFERIDFROMPOS, static_cast<WPARAM>(index), view));
}

HWND editorShowing(BufferId buffer)
{
	if (!buffer)
		return nullptr;
	HWND current = currentEditor();
	if (bufferOf(current) == buffer)
		return current;
	HWND other = (current == nppData._scintillaMainHandle) ? nppData._scintillaSecondHandle : nppData._scintillaMainHandle;
	return (bufferOf(other) == buffer) ? other : nullptr;
}

QWidget* viewportOf(HWND editor)
{
	auto* area = qobject_cast<QAbstractScrollArea*>(editor);
	return area ? area->viewport() : editor;
}

QList<BufferId> openBuffers()
{
	QList<BufferId> buffers;
	for (const auto& [view, files] : { std::pair(MAIN_VIEW, PRIMARY_VIEW), std::pair(SUB_VIEW, SECOND_VIEW) })
	{
		const LRESULT count = send(NPPM_GETNBOPENFILES, 0, files);
		for (LRESULT i = 0; i < count; ++i)
		{
			const auto buffer = static_cast<BufferId>(send(NPPM_GETBUFFERIDFROMPOS, static_cast<WPARAM>(i), view));
			if (buffer && !buffers.contains(buffer))
				buffers.append(buffer);
		}
	}
	return buffers;
}

QString pathOf(BufferId buffer)
{
	const LRESULT length = send(NPPM_GETFULLPATHFROMBUFFERID, buffer, 0);
	if (length <= 0)
		return QString();
	std::vector<wchar_t> path(static_cast<size_t>(length) + 1, L'\0');
	send(NPPM_GETFULLPATHFROMBUFFERID, buffer, reinterpret_cast<LPARAM>(path.data()));
	return lsp::pathFromSystem(QString::fromWCharArray(path.data()));
}

BufferId bufferOfPath(const QString& path)
{
	const QList<BufferId> buffers = openBuffers();
	for (const BufferId buffer : buffers)
	{
		if (pathOf(buffer) == path)
			return buffer;
	}
	// The server may know the file by another name, through a link
	const QString canonical = QFileInfo(path).canonicalFilePath();
	if (canonical.isEmpty())
		return 0;
	for (const BufferId buffer : buffers)
	{
		const QString other = pathOf(buffer);
		if (lsp::isFilePath(other) && QFileInfo(other).canonicalFilePath() == canonical)
			return buffer;
	}
	return 0;
}

int langTypeOf(BufferId buffer)
{
	return static_cast<int>(send(NPPM_GETBUFFERLANGTYPE, buffer));
}

bool switchTo(const QString& path)
{
	return send(NPPM_SWITCHTOFILE, 0, reinterpret_cast<LPARAM>(QDir::toNativeSeparators(path).toStdWString().c_str())) != 0;
}

bool open(const QString& path)
{
	if (const BufferId buffer = bufferOfPath(path))
		return switchTo(pathOf(buffer));
	if (!QFileInfo(path).isFile()) // Notepad++ would offer to make it
		return false;
	return send(NPPM_DOOPEN, 0, reinterpret_cast<LPARAM>(QDir::toNativeSeparators(path).toStdWString().c_str())) != 0;
}

QString pluginsConfigDir()
{
	return stringFrom(NPPM_GETPLUGINSCONFIGDIR, 4096);
}

void setMenuItemCheck(int commandId, bool isChecked)
{
	send(NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(commandId), isChecked);
}

lsp::DocumentText textOf(HWND editor)
{
	const auto length = static_cast<qsizetype>(sci(editor, SCI_GETLENGTH));
	const auto* text = reinterpret_cast<const char*>(sci(editor, SCI_GETCHARACTERPOINTER));
	return lsp::DocumentText(QByteArray(text, length), sci(editor, SCI_GETCODEPAGE) == SC_CP_UTF8);
}

qsizetype caretOf(HWND editor)
{
	return static_cast<qsizetype>(sci(editor, SCI_GETCURRENTPOS));
}

qsizetype wordStart(HWND editor, qsizetype position)
{
	return static_cast<qsizetype>(sci(editor, SCI_WORDSTARTPOSITION, static_cast<WPARAM>(position), true));
}

qsizetype wordEnd(HWND editor, qsizetype position)
{
	return static_cast<qsizetype>(sci(editor, SCI_WORDENDPOSITION, static_cast<WPARAM>(position), true));
}

QRect caretRect(HWND editor, qsizetype position)
{
	const auto x = static_cast<int>(sci(editor, SCI_POINTXFROMPOSITION, 0, position));
	const auto y = static_cast<int>(sci(editor, SCI_POINTYFROMPOSITION, 0, position));
	const LRESULT line = sci(editor, SCI_LINEFROMPOSITION, static_cast<WPARAM>(position));
	const auto height = static_cast<int>(sci(editor, SCI_TEXTHEIGHT, static_cast<WPARAM>(line)));
	return QRect(viewportOf(editor)->mapToGlobal(QPoint(x, y)), QSize(1, height));
}

QFont fontOf(HWND editor)
{
	char name[256]{};
	sci(editor, SCI_STYLEGETFONT, STYLE_DEFAULT, reinterpret_cast<LPARAM>(name));
	QFont font(QString::fromUtf8(name));
	const auto zoom = static_cast<int>(sci(editor, SCI_GETZOOM));
	font.setPointSize(std::max(6, static_cast<int>(sci(editor, SCI_STYLEGETSIZE, STYLE_DEFAULT)) + zoom));
	return font;
}

bool isEditorDark()
{
	const auto color = static_cast<COLORREF>(send(NPPM_GETEDITORDEFAULTBACKGROUNDCOLOR));
	return QColor(static_cast<int>(color & 0xFF), static_cast<int>((color >> 8) & 0xFF), static_cast<int>((color >> 16) & 0xFF)).lightness() < 128;
}

void applyEdits(HWND editor, const QList<lsp::OffsetEdit>& edits)
{
	if (edits.isEmpty())
		return;
	sci(editor, SCI_BEGINUNDOACTION);
	for (qsizetype i = edits.size() - 1; i >= 0; --i)
	{
		const lsp::OffsetEdit& edit = edits[i];
		if (i + 1 < edits.size() && edit.end > edits[i + 1].start) // overlaps, which the protocol does not allow
			continue;
		sci(editor, SCI_SETTARGETRANGE, static_cast<WPARAM>(edit.start), edit.end);
		sci(editor, SCI_REPLACETARGET, static_cast<WPARAM>(edit.text.size()), reinterpret_cast<LPARAM>(edit.text.constData()));
	}
	sci(editor, SCI_ENDUNDOACTION);
}

void select(HWND editor, qsizetype start, qsizetype end)
{
	const LRESULT line = sci(editor, SCI_LINEFROMPOSITION, static_cast<WPARAM>(start));
	sci(editor, SCI_ENSUREVISIBLE, static_cast<WPARAM>(line));
	sci(editor, SCI_SETSEL, static_cast<WPARAM>(start), end);
	sci(editor, SCI_VERTICALCENTRECARET);
	sci(editor, SCI_SCROLLCARET);
	sci(editor, SCI_CHOOSECARETX);
}

}
