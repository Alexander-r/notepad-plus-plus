// This file is part of Notepad++ project
//
// The Windows names that Qt for Windows declares in its own way in QtGui/qwindowdefs_win.h, such as HWND, which here
// is a QWidget pointer. Qt leaves out each name that is a macro already, so naming them as macros of themselves keeps
// Qt's declarations away. That has to happen before any Qt header, so the Windows build includes this file first in
// every source file (NPP_FIRST_INCLUDE in cmake/NppWindows.cmake). Files that use the real Windows API do not get it,
// and cannot include NppPlatform.h: see NppWindows.h.

#pragma once

#if defined(_WIN32) && defined(__cplusplus)

class QWidget;
class QMenu;
class QIcon;
class QPixmap;

using HWND = QWidget*;
using HMENU = QMenu*;
using HICON = QIcon*;
using HBITMAP = QPixmap*;
using HINSTANCE = void*;
using HMODULE = void*;
using HRESULT = int;

#define HWND HWND
#define HICON HICON
#define HBITMAP HBITMAP
#define HINSTANCE HINSTANCE
#define HMODULE HMODULE
#ifndef _HRESULT_DEFINED
#define _HRESULT_DEFINED
#endif

#endif
