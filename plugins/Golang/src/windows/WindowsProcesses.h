// What the plugin needs of Windows' own API, which is compiled apart from the rest, as its names collide with those of
// the plugin headers. On Windows only.

#pragma once

#include <QList>
#include <QString>

#include <optional>

namespace golang::windows
{
	// Programs that end together, with all that they start
	class Job
	{
	public:
		Job();
		~Job(); // ends them
		Job(const Job&) = delete;
		Job& operator=(const Job&) = delete;
		void add(qint64 process);
		void end();

	private:
		void* _job;
	};

	constexpr unsigned long newProcessGroup = 0x00000200; // CREATE_NEW_PROCESS_GROUP, which interrupt() needs

	// As Ctrl+Break in the console that the program has, which Go's programs take for an interrupt
	bool interrupt(qint64 process);

	struct ProcessEntry
	{
		qint64 id = 0;
		qint64 parent = 0;
		QString name;
		int threads = 0;
	};
	QList<ProcessEntry> processes();

	struct ProcessUsage
	{
		quint64 started = 0; // in units of 100 ns, as the next
		quint64 time = 0; // of the processors
		double memory = 0;
		double handles = 0;
		quint64 read = 0; // bytes, of files and all else
		quint64 written = 0;
	};
	std::optional<ProcessUsage> usageOf(qint64 process); // none if it has ended, or is not this user's

	QString programOf(qint64 process);
}
