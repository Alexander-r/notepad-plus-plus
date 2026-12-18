// A program that the plugin runs, with all that it starts in a group of its own.

#pragma once

#include <QObject>
#include <QProcess>
#include <QStringDecoder>

#ifdef Q_OS_WIN
#include "windows/WindowsProcesses.h"
#endif

namespace golang
{
	class Process : public QObject
	{
		Q_OBJECT

	public:
		struct Command
		{
			QString program;
			QStringList arguments;
			QString folder;
			QProcessEnvironment environment;
			QString text() const; // as it would be typed
		};

		explicit Process(QObject* parent = nullptr);
		~Process() override; // kills it

		void start(const Command& command);
		void stop(); // asks it to end, as Ctrl+C does, and when asked again kills it
		void kill();
		void write(const QByteArray& input) { _process.write(input); }
		void closeInput() { _process.closeWriteChannel(); }
		bool waitForFinished(int milliseconds) { return _process.waitForFinished(milliseconds); }
		bool isRunning() const { return _process.state() != QProcess::NotRunning; }
		bool isStopping() const { return _isStopping; }
		qint64 id() const { return _process.processId(); }

	signals:
		void started();
		void output(const QString& text, bool isError);
		// When it has ended or has not started, for which the code is -1. The text says how, for a person.
		void finished(int code, const QString& how);

	private:
		void read(bool isError);
		enum class Signal { interrupt, kill };
		void signalGroup(Signal signal);
#ifdef Q_OS_WIN
		windows::Job _job;
#endif
		QProcess _process;
		QStringDecoder _decoders[2]{ QStringDecoder(QStringDecoder::Utf8), QStringDecoder(QStringDecoder::Utf8) };
		qint64 _group = 0;
		bool _isStopping = false;
	};
}
