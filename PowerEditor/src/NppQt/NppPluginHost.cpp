// This file is part of Notepad++ project
//
// For plugins on Windows, which build this file in. Elsewhere a plugin's SendMessage() and PostMessage() are those of
// the program that loads it, while a library on Windows has to look them up there. See NppMessages.cpp.
//
// This file has the real <windows.h>, so it is compiled apart from the plugin's own code.

#include "NppPluginHost.h"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// The names of NppMessages.h, not the macros of <windows.h>
#undef SendMessage
#undef PostMessage

#include <cstdint>

class QWidget;

namespace
{
	template <typename Function>
	Function* hostFunction(const char* name)
	{
		return reinterpret_cast<Function*>(reinterpret_cast<void*>(::GetProcAddress(::GetModuleHandleW(nullptr), name)));
	}
}

std::intptr_t SendMessage(QWidget* target, unsigned int message, std::uintptr_t wParam, std::intptr_t lParam)
{
	static const auto function = hostFunction<std::intptr_t(QWidget*, unsigned int, std::uintptr_t, std::intptr_t)>("nppPluginSendMessage");
	return function ? function(target, message, wParam, lParam) : 0;
}

bool PostMessage(QWidget* target, unsigned int message, std::uintptr_t wParam, std::intptr_t lParam)
{
	static const auto function = hostFunction<int(QWidget*, unsigned int, std::uintptr_t, std::intptr_t)>("nppPluginPostMessage");
	return function && function(target, message, wParam, lParam) != 0;
}

std::wstring nppPluginFile()
{
	HMODULE module = nullptr;
	if (!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<const wchar_t*>(&nppPluginFile), &module))
		return {};
	std::wstring path(32768, L'\0');
	path.resize(::GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size())));
	return path;
}

#endif
