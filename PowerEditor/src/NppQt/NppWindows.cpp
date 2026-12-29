// This file is part of Notepad++ project

// The only file of the program with the real Windows API. It is compiled without NppWindowsTypes.h.

#include "NppWindows.h"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include <cerrno>
#include <memory>
#include <string>

#include <QDir>

namespace
{
	// The first argument of the process that nppRunElevated() starts. Windows shows it to the user.
	constexpr wchar_t elevatedSign[] = L"#NPP-ELEVATED#";

	struct HandleCloser
	{
		void operator()(HANDLE handle) const { ::CloseHandle(handle); }
	};
	using UniqueHandle = std::unique_ptr<void, HandleCloser>;

	struct LocalFreer
	{
		void operator()(wchar_t** list) const { ::LocalFree(list); }
	};

	std::wstring programOf(DWORD processId)
	{
		const UniqueHandle process(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId));
		if (!process)
			return {};
		std::wstring path(32768, L'\0');
		DWORD size = static_cast<DWORD>(path.size());
		if (!::QueryFullProcessImageNameW(process.get(), 0, path.data(), &size))
			return {};
		path.resize(size);
		return path;
	}

	DWORD parentProcess()
	{
		const HANDLE snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
		if (snapshot == INVALID_HANDLE_VALUE)
			return 0;
		const UniqueHandle closer(snapshot);
		PROCESSENTRY32W entry{};
		entry.dwSize = sizeof(entry);
		const DWORD self = ::GetCurrentProcessId();
		for (BOOL more = ::Process32FirstW(snapshot, &entry); more; more = ::Process32NextW(snapshot, &entry))
		{
			if (entry.th32ProcessID == self)
				return entry.th32ParentProcessID;
		}
		return 0;
	}

	// As CommandLineToArgvW reads it back: backslashes count only in front of a quotation mark
	std::wstring quoted(const QString& argument)
	{
		std::wstring result = L"\"";
		size_t backslashes = 0;
		for (const wchar_t c : argument.toStdWString())
		{
			if (c == L'\\')
			{
				++backslashes;
				continue;
			}
			result.append(c == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
			backslashes = 0;
			result += c;
		}
		result.append(backslashes * 2, L'\\');
		result += L'"';
		return result;
	}

	QString messageOf(DWORD error)
	{
		wchar_t* text = nullptr;
		const DWORD length = ::FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
			nullptr, error, 0, reinterpret_cast<wchar_t*>(&text), 0, nullptr);
		const QString result = QString::fromWCharArray(text, static_cast<int>(length)).trimmed();
		::LocalFree(text);
		return result;
	}

	const wchar_t* orNull(const std::wstring& text)
	{
		return text.empty() ? nullptr : text.c_str();
	}
}

unsigned int nppAnsiCodePage()
{
	return ::GetACP();
}

bool nppHasAdminRights()
{
	HANDLE opened = nullptr;
	if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &opened))
		return false;
	const UniqueHandle token(opened);
	TOKEN_ELEVATION elevation{};
	DWORD size = 0;
	return ::GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation), &size) && elevation.TokenIsElevated;
}

unsigned long nppSessionId()
{
	DWORD session = 0;
	return ::ProcessIdToSessionId(::GetCurrentProcessId(), &session) ? session : 0;
}

void nppAllowOthersToForeground()
{
	::AllowSetForegroundWindow(ASFW_ANY);
}

void nppSuppressDiskErrorBoxes()
{
	::SetThreadErrorMode(::GetThreadErrorMode() | SEM_FAILCRITICALERRORS, nullptr);
}

bool nppShellOpen(const QString& file, const QString& args, const QString& folder, QString* error)
{
	const std::wstring fileW = file.toStdWString();
	const std::wstring argsW = args.toStdWString();
	const std::wstring folderW = QDir::toNativeSeparators(folder).toStdWString();

	SHELLEXECUTEINFOW info{};
	info.cbSize = sizeof(info);
	info.fMask = SEE_MASK_FLAG_NO_UI;
	info.lpVerb = L"open";
	info.lpFile = fileW.c_str();
	info.lpParameters = orNull(argsW);
	info.lpDirectory = orNull(folderW);
	info.nShow = SW_SHOWNORMAL;
	if (::ShellExecuteExW(&info))
		return true;
	if (error)
		*error = messageOf(::GetLastError());
	return false;
}

bool nppShowInExplorer(const QString& path)
{
	const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
	PIDLIST_ABSOLUTE item = ::ILCreateFromPathW(native.c_str());
	if (!item)
		return false;
	const bool isShown = SUCCEEDED(::SHOpenFolderAndSelectItems(item, 0, nullptr, 0));
	::ILFree(item);
	return isShown;
}

int nppRunElevated(const QStringList& arguments)
{
	const std::wstring program = programOf(::GetCurrentProcessId());
	std::wstring commandLine = elevatedSign;
	for (const QString& argument : arguments)
		commandLine += L' ' + quoted(argument);

	SHELLEXECUTEINFOW info{};
	info.cbSize = sizeof(info);
	info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
	info.lpVerb = L"runas";
	info.lpFile = program.c_str();
	info.lpParameters = commandLine.c_str();
	info.nShow = SW_HIDE;
	if (!::ShellExecuteExW(&info) || !info.hProcess)
		return EACCES; // also when the user says no

	const UniqueHandle process(info.hProcess);
	DWORD exitCode = EIO;
	::WaitForSingleObject(process.get(), INFINITE);
	::GetExitCodeProcess(process.get(), &exitCode);
	return static_cast<int>(exitCode);
}

bool nppIsElevatedHelper(QStringList& arguments)
{
	int count = 0;
	const std::unique_ptr<wchar_t*, LocalFreer> list(::CommandLineToArgvW(::GetCommandLineW(), &count));
	if (!list || count < 2 || std::wstring(list.get()[1]) != elevatedSign)
		return false;

	arguments.clear();
	const std::wstring parent = programOf(parentProcess());
	if (!parent.empty() && ::CompareStringOrdinal(parent.c_str(), -1, programOf(::GetCurrentProcessId()).c_str(), -1, TRUE) == CSTR_EQUAL)
	{
		for (int i = 2; i < count; ++i)
			arguments << QString::fromWCharArray(list.get()[i]);
	}
	return true;
}

#endif
