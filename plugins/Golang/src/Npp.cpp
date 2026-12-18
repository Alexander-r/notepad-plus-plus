#include "Npp.h"
#include "GoOutput.h"

#include <QDir>
#include <QAbstractScrollArea>
#include <QFileInfo>
#include <QSet>
#include <QWidget>

#include <vector>

namespace npp
{

namespace
{
	NppData nppData;

	QColor colorFrom(LRESULT value)
	{
		return QColor(static_cast<int>(value & 0xFF), static_cast<int>((value >> 8) & 0xFF), static_cast<int>((value >> 16) & 0xFF));
	}

	QString decode(HWND editor, const char* text, LRESULT length)
	{
		const QByteArrayView bytes(text, static_cast<qsizetype>(length));
		return (sci(editor, SCI_GETCODEPAGE) == SC_CP_UTF8) ? QString::fromUtf8(bytes) : QString::fromLatin1(bytes);
	}

	QString range(HWND editor, LRESULT start, LRESULT end)
	{
		return decode(editor, reinterpret_cast<const char*>(sci(editor, SCI_GETCHARACTERPOINTER)) + start, end - start);
	}
}

QString pathOf(UINT_PTR buffer)
{
	const LRESULT length = buffer ? send(NPPM_GETFULLPATHFROMBUFFERID, buffer, 0) : 0;
	if (length <= 0)
		return QString();
	std::vector<wchar_t> path(static_cast<size_t>(length) + 1, L'\0');
	send(NPPM_GETFULLPATHFROMBUFFERID, buffer, reinterpret_cast<LPARAM>(path.data()));
	const QString text = golang::pathFromSystem(QString::fromWCharArray(path.data()));
	return QDir::isAbsolutePath(text) && !text.startsWith(u':') ? text : QString(); // a document without a file has only a name
}

bool hasLanguageServer(const QString& path)
{
	// As the Language Client's PluginMain.cpp has it
	struct Question
	{
		const wchar_t* path;
		bool hasServer;
	};
	const std::wstring text = path.toStdWString();
	Question question{ text.c_str(), false };
#ifdef Q_OS_WIN
	CommunicationInfo info{ 1, L"Golang.dll", &question };
	send(NPPM_MSGTOPLUGIN, reinterpret_cast<WPARAM>(L"LanguageClient.dll"), reinterpret_cast<LPARAM>(&info));
#else
	CommunicationInfo info{ 1, L"Golang.so", &question };
	send(NPPM_MSGTOPLUGIN, reinterpret_cast<WPARAM>(L"LanguageClient.so"), reinterpret_cast<LPARAM>(&info));
#endif
	return question.hasServer;
}

void setData(const NppData& data)
{
	nppData = data;
}

HWND window()
{
	return nppData._nppHandle;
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

LRESULT send(UINT message, WPARAM wParam, LPARAM lParam)
{
	return ::SendMessage(nppData._nppHandle, message, wParam, lParam);
}

LRESULT sci(HWND editor, UINT message, WPARAM wParam, LPARAM lParam)
{
	return ::SendMessage(editor, message, wParam, lParam);
}

QWidget* viewportOf(HWND editor)
{
	auto* area = qobject_cast<QAbstractScrollArea*>(editor);
	return area ? area->viewport() : editor;
}

QString pluginsConfigDir()
{
	std::vector<wchar_t> text(4097, L'\0');
	send(NPPM_GETPLUGINSCONFIGDIR, text.size() - 1, reinterpret_cast<LPARAM>(text.data()));
	return QString::fromWCharArray(text.data());
}

QString currentPath()
{
	return pathOf(static_cast<UINT_PTR>(send(NPPM_GETCURRENTBUFFERID)));
}

QString pathIn(HWND editor)
{
	if (editor == currentEditor())
		return currentPath();
	const int view = (editor == nppData._scintillaSecondHandle) ? SUB_VIEW : MAIN_VIEW;
	const LRESULT index = send(NPPM_GETCURRENTDOCINDEX, 0, view);
	return (index < 0) ? QString() : pathOf(static_cast<UINT_PTR>(send(NPPM_GETBUFFERIDFROMPOS, static_cast<WPARAM>(index), view)));
}

QString textOf(HWND editor)
{
	return range(editor, 0, sci(editor, SCI_GETLENGTH));
}

int caretLine(HWND editor)
{
	return static_cast<int>(sci(editor, SCI_LINEFROMPOSITION, static_cast<WPARAM>(sci(editor, SCI_GETCURRENTPOS))));
}

QString selection(HWND editor)
{
	return range(editor, sci(editor, SCI_GETSELECTIONSTART), sci(editor, SCI_GETSELECTIONEND));
}

QString expressionAt(HWND editor, qsizetype position)
{
	const LRESULT selectionStart = sci(editor, SCI_GETSELECTIONSTART);
	const LRESULT selectionEnd = sci(editor, SCI_GETSELECTIONEND);
	if (selectionStart < selectionEnd && position >= selectionStart && position <= selectionEnd)
	{
		const QString selected = selection(editor).trimmed();
		return selected.contains(u'\n') ? QString() : selected;
	}
	const LRESULT line = sci(editor, SCI_LINEFROMPOSITION, static_cast<WPARAM>(position));
	const LRESULT lineStart = sci(editor, SCI_POSITIONFROMLINE, static_cast<WPARAM>(line));
	const QString text = range(editor, lineStart, sci(editor, SCI_GETLINEENDPOSITION, static_cast<WPARAM>(line)));
	const auto at = static_cast<qsizetype>(range(editor, lineStart, position).size());
	const auto isWord = [&text](qsizetype index) { return index >= 0 && index < text.size() && (text[index].isLetterOrNumber() || text[index] == u'_'); };
	if (!isWord(at) && !isWord(at - 1))
		return QString();
	qsizetype end = at;
	while (isWord(end))
		++end;
	qsizetype start = at;
	while (isWord(start - 1) || (start > 1 && text[start - 1] == u'.' && isWord(start - 2)))
		--start;
	const QString expression = text.mid(start, end - start);
	return (expression.isEmpty() || expression[0].isDigit()) ? QString() : expression;
}

bool open(const QString& path, int line, int column)
{
	if (!QFileInfo(path).isFile() || !send(NPPM_DOOPEN, 0, reinterpret_cast<LPARAM>(QDir::toNativeSeparators(path).toStdWString().c_str())))
		return false;
	HWND editor = currentEditor();
	if (line > 0)
	{
		const LRESULT start = sci(editor, SCI_POSITIONFROMLINE, static_cast<WPARAM>(line - 1));
		const LRESULT end = sci(editor, SCI_GETLINEENDPOSITION, static_cast<WPARAM>(line - 1));
		const LRESULT position = (start < 0) ? sci(editor, SCI_GETLENGTH) : qMin<LRESULT>(start + qMax(0, column - 1), end); // Go counts bytes
		sci(editor, SCI_ENSUREVISIBLE, static_cast<WPARAM>(line - 1));
		sci(editor, SCI_GOTOPOS, static_cast<WPARAM>(position));
		sci(editor, SCI_VERTICALCENTRECARET);
	}
	return true;
}

void saveGoFiles()
{
	QSet<QString> paths;
	for (const auto& [view, files] : { std::pair(MAIN_VIEW, PRIMARY_VIEW), std::pair(SUB_VIEW, SECOND_VIEW) })
	{
		const LRESULT count = send(NPPM_GETNBOPENFILES, 0, files);
		for (LRESULT i = 0; i < count; ++i)
			paths.insert(pathOf(static_cast<UINT_PTR>(send(NPPM_GETBUFFERIDFROMPOS, static_cast<WPARAM>(i), view))));
	}
	for (const QString& path : std::as_const(paths))
	{
		if (path.endsWith(u".go") || path.endsWith(u"/go.mod") || path.endsWith(u"/go.work"))
			send(NPPM_SAVEFILE, 0, reinterpret_cast<LPARAM>(QDir::toNativeSeparators(path).toStdWString().c_str())); // which leaves one alone that is not changed
	}
}

bool isDark()
{
	return editorBackground().lightness() < 128;
}

QColor editorForeground()
{
	return colorFrom(send(NPPM_GETEDITORDEFAULTFOREGROUNDCOLOR));
}

QColor editorBackground()
{
	return colorFrom(send(NPPM_GETEDITORDEFAULTBACKGROUNDCOLOR));
}

}
