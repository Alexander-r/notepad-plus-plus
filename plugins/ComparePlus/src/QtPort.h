// The Windows names of ComparePlus's source that compat/windows.h does not have, written for the Qt port, so that the
// source stays close to the original. Those that end with W are the ones of the compat headers without it. What makes
// a window or draws has been rewritten with Qt instead.

#pragma once

#include <windows.h>
#include <shlwapi.h>

#include "NppKeys.h"

#include <cstdint>
#include <string>

class QAction;
class QTabBar;

#define SendMessageW SendMessage
#define MessageBoxW MessageBox
#define PathFileExistsW PathFileExists
#define PathFindExtensionW PathFindExtension
#define PathFindFileNameW PathFindFileName
#define PathRemoveExtensionW PathRemoveExtension
#define GetPrivateProfileIntW GetPrivateProfileInt
#define GetPrivateProfileStringW GetPrivateProfileString
#define WritePrivateProfileStringW WritePrivateProfileString

constexpr UINT MB_DEFBUTTON1 = 0;

DWORD GetTickCount();
bool IsCharAlphaNumericW(wchar_t ch);

// The path with the name after it
bool PathAppendW(wchar_t* path, const wchar_t* name);

#ifndef _WIN32 // where the C library has these
// Only decimal numbers
void _itow_s(int value, wchar_t* buffer, size_t size, int radix);

template <typename... Args>
int _snwprintf_s(wchar_t* buffer, size_t size, size_t /*count*/, const wchar_t* format, Args... args)
{
	const int length = std::swprintf(buffer, size, nppCompatWideFormat(format).c_str(), args...);

	if (length < 0)
		buffer[size - 1] = L'\0'; // cut

	return length;
}
#endif


/**
 *  \brief	Text of an editor to characters and back. A byte that is not of a character becomes a lone surrogate (U+DC80
 *			to U+DCFF) and comes back as that byte, so that positions in the text stay right and such bytes compare
 *			as different, while on Windows they all become U+FFFD. All of these can be called by any thread.
 */
int bytesToChars(int codepage, const char* text, int len, wchar_t* chars);
// How many bytes the characters take, and the bytes themselves
int charsToBytes(int codepage, const wchar_t* chars, int len, char* text = nullptr);
wchar_t lowerCase(wchar_t ch);


// The menus and the tool bar, whose items are found by their command
QAction* menuCommand(HMENU menu, int cmdId);
QAction* toolbarCommand(int cmdId);

void enableMenuCommand(int whichMenu, int cmdId, bool enable);
void enableToolbarCommand(int cmdId, bool enable);
bool isMenuCommandChecked(HMENU menu, int cmdId);

// The tab bar of a view, or null when the tabs are hidden
QTabBar* getTabBar(int viewId);
std::wstring getTabText(int viewId, int pos);
void setTabText(int viewId, int pos, const std::wstring& text);

bool isViewShown(HWND view);
void setFocus(HWND window);

// Paints the view and waits, without letting the user do anything meanwhile
void paintAndWait(HWND view, int time_ms);

// The folder of this plugin, where its translations are
std::wstring getPluginFolder();

// A folder of this process alone for the temporary files, and its removal
std::wstring getTempFolder();
void removeTempFolder();

// A copy that can be written and removed
bool copyFile(const std::wstring& from, const std::wstring& to);
bool removeFile(const std::wstring& path);
