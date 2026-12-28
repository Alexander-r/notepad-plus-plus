// See QtPort.h

#include "QtPort.h"
#include "Compare.h"
#include "NppHelpers.h"

#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QMenu>
#include <QStringDecoder>
#include <QStringEncoder>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>

#include <memory>


DWORD GetTickCount()
{
	static const QElapsedTimer timer = []()
	{
		QElapsedTimer started;
		started.start();
		return started;
	}();

	return static_cast<DWORD>(timer.elapsed());
}


bool IsCharAlphaNumericW(wchar_t ch)
{
	const auto code = static_cast<char32_t>(ch);

	return QChar::isLetter(code) || QChar::isDigit(code);
}


bool PathAppendW(wchar_t* path, const wchar_t* name)
{
	std::wstring whole = path;

	if (!whole.empty() && whole.back() != nppPathSep)
		whole += nppPathSep;

	whole += name;

	if (whole.size() >= MAX_PATH)
		return false;

	std::wcscpy(path, whole.c_str());

	return true;
}


#ifndef _WIN32
void _itow_s(int value, wchar_t* buffer, size_t size, int /*radix*/)
{
	wcsncpy_s(buffer, size, std::to_wstring(value).c_str(), _TRUNCATE);
}
#endif


namespace // anonymous namespace
{

// The length of the UTF-8 character at the start of the text, or 0 when there is none
int utf8Length(const unsigned char* text, int len)
{
	const unsigned char lead = text[0];

	if (lead < 0x80)
		return 1;

	const int count = (lead >= 0xC2 && lead <= 0xDF) ? 2 : (lead >= 0xE0 && lead <= 0xEF) ? 3 :
			(lead >= 0xF0 && lead <= 0xF4) ? 4 : 0;

	if (count == 0 || count > len)
		return 0;

	for (int i = 1; i < count; ++i)
		if ((text[i] & 0xC0) != 0x80)
			return 0;

	// Longer than needed, a surrogate, or after the last character
	if ((lead == 0xE0 && text[1] < 0xA0) || (lead == 0xED && text[1] > 0x9F) ||
			(lead == 0xF0 && text[1] < 0x90) || (lead == 0xF4 && text[1] > 0x8F))
		return 0;

	return count;
}


#ifdef _WIN32
// A text without UTF-8 is in the system's code page, as in Scintilla. Elsewhere that is UTF-8 too.
constexpr bool isUtf8(int codepage)
{
	return (codepage == static_cast<int>(CP_UTF8));
}
#endif


#ifndef _WIN32
constexpr
#endif
bool isLoneByte(const wchar_t* chars, int pos)
{
	return chars[pos] >= 0xDC80 && chars[pos] <= 0xDCFF &&
			(sizeof(wchar_t) == 4 || pos == 0 || (chars[pos - 1] & 0xFC00) != 0xD800);
}

} // anonymous namespace


int bytesToChars([[maybe_unused]] int codepage, const char* text, int len, wchar_t* chars)
{
#ifdef _WIN32
	if (!isUtf8(codepage))
	{
		const QString decoded = QStringDecoder(QStringDecoder::System)(QByteArrayView(text, len));

		return static_cast<int>(decoded.toWCharArray(chars));
	}
#endif

	const auto* bytes = reinterpret_cast<const unsigned char*>(text);
	int count = 0;

	for (int pos = 0; pos < len;)
	{
		const int length = utf8Length(bytes + pos, len - pos);

		if (length == 0)
		{
			chars[count++] = static_cast<wchar_t>(0xDC00 + bytes[pos++]);
			continue;
		}

		char32_t code = bytes[pos];

		if (length == 2)
			code = ((code & 0x1F) << 6) | (bytes[pos + 1] & 0x3F);
		else if (length == 3)
			code = ((code & 0x0F) << 12) | ((bytes[pos + 1] & 0x3F) << 6) | (bytes[pos + 2] & 0x3F);
		else if (length == 4)
			code = ((code & 0x07) << 18) | ((bytes[pos + 1] & 0x3F) << 12) | ((bytes[pos + 2] & 0x3F) << 6) |
					(bytes[pos + 3] & 0x3F);

		if (sizeof(wchar_t) == 2 && code > 0xFFFF)
		{
			chars[count++] = static_cast<wchar_t>(QChar::highSurrogate(code));
			chars[count++] = static_cast<wchar_t>(QChar::lowSurrogate(code));
		}
		else
		{
			chars[count++] = static_cast<wchar_t>(code);
		}

		pos += length;
	}

	return count;
}


int charsToBytes([[maybe_unused]] int codepage, const wchar_t* chars, int len, char* text)
{
#ifdef _WIN32
	if (!isUtf8(codepage))
	{
		const QByteArray encoded = QStringEncoder(QStringEncoder::System)(QString::fromWCharArray(chars, len));

		if (text)
			std::memcpy(text, encoded.constData(), encoded.size());

		return static_cast<int>(encoded.size());
	}
#endif

	int count = 0;
	const auto put = [&count, text](char32_t byte)
	{
		if (text)
			text[count] = static_cast<char>(byte);
		++count;
	};

	for (int i = 0; i < len; ++i)
	{
		if (isLoneByte(chars, i))
		{
			put(chars[i] & 0xFF);
			continue;
		}

		auto code = static_cast<char32_t>(chars[i]);

		if (sizeof(wchar_t) == 2)
		{
			// The halves of a pair may come one by one, and then each has two of the four bytes
			if ((code & 0xFC00) == 0xD800)
			{
				if (i + 1 < len && (chars[i + 1] & 0xFC00) == 0xDC00)
				{
					code = QChar::surrogateToUcs4(static_cast<char16_t>(code), static_cast<char16_t>(chars[++i]));
				}
				else
				{
					count += 2;
					continue;
				}
			}
			else if ((code & 0xFC00) == 0xDC00)
			{
				count += 2;
				continue;
			}
		}

		if (code < 0x80)
		{
			put(code);
		}
		else if (code < 0x800)
		{
			put(0xC0 | (code >> 6));
			put(0x80 | (code & 0x3F));
		}
		else if (code < 0x10000)
		{
			put(0xE0 | (code >> 12));
			put(0x80 | ((code >> 6) & 0x3F));
			put(0x80 | (code & 0x3F));
		}
		else
		{
			put(0xF0 | (code >> 18));
			put(0x80 | ((code >> 12) & 0x3F));
			put(0x80 | ((code >> 6) & 0x3F));
			put(0x80 | (code & 0x3F));
		}
	}

	return count;
}


wchar_t lowerCase(wchar_t ch)
{
	if (ch < 0x80)
		return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch + (L'a' - L'A')) : ch;

	return static_cast<wchar_t>(QChar::toLower(static_cast<char32_t>(ch)));
}


QAction* menuCommand(HMENU menu, int cmdId)
{
	if (!menu)
		return nullptr;

	for (QAction* action : menu->actions())
	{
		if (action->menu())
		{
			if (QAction* found = menuCommand(action->menu(), cmdId))
				return found;
		}
		else if (!action->isSeparator() && action->data().toInt() == cmdId)
		{
			return action;
		}
	}

	return nullptr;
}


QAction* toolbarCommand(int cmdId)
{
	const auto* toolbar = nppData._nppHandle->findChild<QToolBar*>(QStringLiteral("mainToolBar"));

	if (toolbar)
	{
		for (QAction* action : toolbar->actions())
			if (!action->isSeparator() && action->data().toInt() == cmdId)
				return action;
	}

	return nullptr;
}


void enableMenuCommand(int whichMenu, int cmdId, bool enable)
{
	if (QAction* action = menuCommand((HMENU)::SendMessage(nppData._nppHandle, NPPM_GETMENUHANDLE, whichMenu, 0), cmdId))
		action->setEnabled(enable);
}


void enableToolbarCommand(int cmdId, bool enable)
{
	if (QAction* action = toolbarCommand(cmdId))
		action->setEnabled(enable);
}


bool isMenuCommandChecked(HMENU menu, int cmdId)
{
	const QAction* action = menuCommand(menu, cmdId);

	return action && action->isChecked();
}


QTabBar* getTabBar(int viewId)
{
	if (::SendMessage(nppData._nppHandle, NPPM_ISTABBARHIDDEN, 0, 0))
		return nullptr;

	return nppData._nppHandle->findChild<QTabBar*>(
			(viewId == MAIN_VIEW) ? QStringLiteral("mainTabBar") : QStringLiteral("subTabBar"));
}


std::wstring getTabText(int viewId, int pos)
{
	const QTabBar* tabs = getTabBar(viewId);

	return tabs ? tabs->tabText(pos).replace(QStringLiteral("&&"), QStringLiteral("&")).toStdWString() : std::wstring();
}


void setTabText(int viewId, int pos, const std::wstring& text)
{
	// A single ampersand would underline the letter after it
	if (QTabBar* tabs = getTabBar(viewId))
		tabs->setTabText(pos, QString::fromStdWString(text).replace(u'&', QStringLiteral("&&")));
}


bool isViewShown(HWND view)
{
	return view->isVisibleTo(view->window());
}


void setFocus(HWND window)
{
	if (window)
		window->setFocus();
}


void paintAndWait(HWND view, int time_ms)
{
	if (auto* area = qobject_cast<QAbstractScrollArea*>(view))
		area->viewport()->update();

	// Not a mere wait, as on Wayland what is painted gets to the screen through the event loop
	QEventLoop loop;
	QTimer::singleShot(time_ms, &loop, &QEventLoop::quit);
	loop.exec(QEventLoop::ExcludeUserInputEvents);
}


std::wstring getPluginFolder()
{
	wchar_t path[MAX_PATH] {};

	::GetModuleFileName(nullptr, path, MAX_PATH);
	::PathRemoveFileSpec(path);

	return path;
}


namespace // anonymous namespace
{

std::unique_ptr<QTemporaryDir> tempFolder;

} // anonymous namespace


std::wstring getTempFolder()
{
	if (!tempFolder || !QFileInfo::exists(tempFolder->path()))
		tempFolder = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/ComparePlus-XXXXXX"));

	return tempFolder->isValid() ? QDir::toNativeSeparators(tempFolder->path()).toStdWString() : std::wstring();
}


void removeTempFolder()
{
	tempFolder.reset();
}


bool copyFile(const std::wstring& from, const std::wstring& to)
{
	const QString copy = QString::fromStdWString(to);

	return QFile::copy(QString::fromStdWString(from), copy) &&
			QFile::setPermissions(copy, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}


bool removeFile(const std::wstring& path)
{
	return QFile::remove(QString::fromStdWString(path));
}
