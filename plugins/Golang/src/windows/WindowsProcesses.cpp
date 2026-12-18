#include "WindowsProcesses.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>

#include <memory>

namespace golang::windows
{

namespace
{
	struct Closer
	{
		void operator()(HANDLE handle) const { ::CloseHandle(handle); }
	};
	using Handle = std::unique_ptr<void, Closer>;

	Handle open(qint64 process, DWORD access)
	{
		return Handle(::OpenProcess(access, FALSE, static_cast<DWORD>(process)));
	}

	quint64 numberOf(const FILETIME& time)
	{
		return (static_cast<quint64>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
	}
}

Job::Job() : _job(::CreateJobObjectW(nullptr, nullptr))
{
	if (!_job)
		return;
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
	limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; // also when Notepad++ ends in any way
	::SetInformationJobObject(_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
}

Job::~Job()
{
	if (_job)
		::CloseHandle(_job);
}

void Job::add(qint64 process)
{
	if (const Handle handle = open(process, PROCESS_SET_QUOTA | PROCESS_TERMINATE); _job && handle)
		::AssignProcessToJobObject(_job, handle.get());
}

void Job::end()
{
	if (_job)
		::TerminateJobObject(_job, 1);
}

bool interrupt(qint64 process)
{
	// The event goes to a console, and a program without a window has one of its own that is not seen. This process can be
	// with one console at a time, and as a program with windows it usually has none.
	if (!::AttachConsole(static_cast<DWORD>(process)))
		return false;
	const bool isSent = ::GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, static_cast<DWORD>(process)) != FALSE;
	::FreeConsole();
	return isSent;
}

QList<ProcessEntry> processes()
{
	QList<ProcessEntry> all;
	const HANDLE snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snapshot == INVALID_HANDLE_VALUE)
		return all;
	const Handle closer(snapshot);
	PROCESSENTRY32W entry{};
	entry.dwSize = sizeof(entry);
	for (BOOL more = ::Process32FirstW(snapshot, &entry); more; more = ::Process32NextW(snapshot, &entry))
		all.append({ entry.th32ProcessID, entry.th32ParentProcessID, QString::fromWCharArray(entry.szExeFile), static_cast<int>(entry.cntThreads) });
	return all;
}

std::optional<ProcessUsage> usageOf(qint64 process)
{
	const Handle handle = open(process, PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ);
	DWORD exitCode = 0;
	if (!handle || !::GetExitCodeProcess(handle.get(), &exitCode) || exitCode != STILL_ACTIVE)
		return std::nullopt;
	ProcessUsage usage;
	FILETIME started{}, ended{}, kernel{}, user{};
	if (::GetProcessTimes(handle.get(), &started, &ended, &kernel, &user))
	{
		usage.started = numberOf(started);
		usage.time = numberOf(kernel) + numberOf(user);
	}
	PROCESS_MEMORY_COUNTERS memory{};
	if (::GetProcessMemoryInfo(handle.get(), &memory, sizeof(memory)))
		usage.memory = static_cast<double>(memory.WorkingSetSize);
	DWORD handles = 0;
	if (::GetProcessHandleCount(handle.get(), &handles))
		usage.handles = handles;
	IO_COUNTERS counters{};
	if (::GetProcessIoCounters(handle.get(), &counters))
	{
		usage.read = counters.ReadTransferCount;
		usage.written = counters.WriteTransferCount;
	}
	return usage;
}

QString programOf(qint64 process)
{
	const Handle handle = open(process, PROCESS_QUERY_LIMITED_INFORMATION);
	std::wstring path(32768, L'\0');
	DWORD size = static_cast<DWORD>(path.size());
	if (!handle || !::QueryFullProcessImageNameW(handle.get(), 0, path.data(), &size))
		return QString();
	return QString::fromWCharArray(path.data(), static_cast<qsizetype>(size));
}

}
