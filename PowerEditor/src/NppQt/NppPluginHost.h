// This file is part of Notepad++ project
//
// What a plugin on Windows gets from NppPluginHost.cpp, besides the SendMessage() and PostMessage() of NppMessages.h

#pragma once

#ifdef _WIN32

#include <string>

// The full path of the plugin's own library
std::wstring nppPluginFile();

#endif
