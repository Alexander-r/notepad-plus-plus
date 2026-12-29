// This file is part of Notepad++ project
//
// What Notepad++ needs of Windows itself and neither Qt nor the C library offers. Only NppWindows.cpp includes
// <windows.h>, whose names collide with those of NppPlatform.h, so this header has only types of C++ and Qt.
// Available on Windows only.

#pragma once

#ifdef _WIN32

#include <QString>
#include <QStringList>

// The code page of "ANSI" text, such as 1252
unsigned int nppAnsiCodePage();

bool nppHasAdminRights();

// Tells apart the sessions of one user, of which each has its own Notepad++
unsigned long nppSessionId();

// Lets the running Notepad++ come to the front, which Windows grants only to the program the user is working in
void nppAllowOthersToForeground();

// Keeps Windows from showing message boxes of its own in the calling thread, such as "There is no disk in the drive"
void nppSuppressDiskErrorBoxes();

// ShellExecute "open": runs a program, in a console if it needs one, or opens a document or link with its program.
// args is a command line. False if that failed, with the reason in error.
bool nppShellOpen(const QString& file, const QString& args, const QString& folder, QString* error = nullptr);

// Explorer, with the file or folder selected in it
bool nppShowInExplorer(const QString& path);

// Runs this program with administrator rights for one file operation, after Windows has asked the user, and gives its
// result, which is an errno value or 0. What the operations are is known only to NppElevation.cpp.
int nppRunElevated(const QStringList& arguments);

// Whether this process was started by nppRunElevated(), in which case arguments has what was passed. Any other
// program starting it gets no operation done.
bool nppIsElevatedHelper(QStringList& arguments);

#endif
