#include "Npp.h"

#include <QFileInfo>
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

	QString stringFrom(UINT message)
	{
		std::vector<wchar_t> text(4097, L'\0');
		send(message, text.size() - 1, reinterpret_cast<LPARAM>(text.data()));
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

HWND currentEditor()
{
	int which = 0;
	send(NPPM_GETCURRENTSCINTILLA, 0, reinterpret_cast<LPARAM>(&which));
	return (which == 1) ? nppData._scintillaSecondHandle : nppData._scintillaMainHandle;
}

LRESULT send(UINT message, WPARAM wParam, LPARAM lParam)
{
	return ::SendMessage(nppData._nppHandle, message, wParam, lParam);
}

QString pluginsConfigDir()
{
	return stringFrom(NPPM_GETPLUGINSCONFIGDIR);
}

QString documentFolder()
{
	const QString path = stringFrom(NPPM_GETFULLCURRENTPATH);
	const QFileInfo folder(QFileInfo(path).path());
	return (path.startsWith(u'/') && folder.isDir()) ? folder.filePath() : QString();
}

QString selectedText()
{
	HWND editor = currentEditor();
	LRESULT start = ::SendMessage(editor, SCI_GETSELECTIONSTART);
	LRESULT end = ::SendMessage(editor, SCI_GETSELECTIONEND);
	if (start == end)
	{
		const LRESULT line = ::SendMessage(editor, SCI_LINEFROMPOSITION, static_cast<WPARAM>(start));
		start = ::SendMessage(editor, SCI_POSITIONFROMLINE, static_cast<WPARAM>(line));
		end = ::SendMessage(editor, SCI_GETLINEENDPOSITION, static_cast<WPARAM>(line));
	}
	const auto* text = reinterpret_cast<const char*>(::SendMessage(editor, SCI_GETCHARACTERPOINTER));
	const QByteArrayView bytes(text + start, static_cast<qsizetype>(end - start));
	return (::SendMessage(editor, SCI_GETCODEPAGE) == SC_CP_UTF8) ? QString::fromUtf8(bytes) : QString::fromLatin1(bytes);
}

bool open(const QString& path, int line, int column)
{
	if (!QFileInfo(path).isFile() || !send(NPPM_DOOPEN, 0, reinterpret_cast<LPARAM>(path.toStdWString().c_str())))
		return false;
	HWND editor = currentEditor();
	if (line > 0)
	{
		const LRESULT start = ::SendMessage(editor, SCI_POSITIONFROMLINE, static_cast<WPARAM>(line - 1));
		const LRESULT end = ::SendMessage(editor, SCI_GETLINEENDPOSITION, static_cast<WPARAM>(line - 1));
		const LRESULT position = (start < 0) ? ::SendMessage(editor, SCI_GETLENGTH) : qMin<LRESULT>(start + qMax(0, column - 1), end);
		::SendMessage(editor, SCI_ENSUREVISIBLE, static_cast<WPARAM>(line - 1));
		::SendMessage(editor, SCI_GOTOPOS, static_cast<WPARAM>(position));
		::SendMessage(editor, SCI_VERTICALCENTRECARET);
	}
	editor->setFocus();
	return true;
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
