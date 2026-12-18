#include "Process.h"

#include <QFileInfo>
#include <QRegularExpression>

#ifndef Q_OS_WIN
#include <csignal>
#include <cstring>
#ifdef Q_OS_LINUX
#include <sys/prctl.h>
#endif
#include <unistd.h>
#endif

namespace golang
{

QString Process::Command::text() const
{
	static const QRegularExpression plain(QStringLiteral("^[\\w./=:,@%+\\-]+$"));
	QStringList words{ QFileInfo(program).fileName() };
	for (const QString& argument : arguments)
		words.append(plain.match(argument).hasMatch() ? argument : u'\'' + QString(argument).replace(u'\'', QStringLiteral("'\\''")) + u'\'');
	return words.join(u' ');
}

Process::Process(QObject* parent) : QObject(parent)
{
#ifdef Q_OS_WIN
	_process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* arguments) { arguments->flags |= windows::newProcessGroup; });
#else
	_process.setChildProcessModifier([parent = ::getpid()]()
	{
		::setpgid(0, 0);
#ifdef PR_SET_PTRACER
		// Where the system lets a debugger only attach to what it started itself, this lets one that Notepad++ started
		::prctl(PR_SET_PTRACER, parent, 0, 0, 0);
#endif
	});
#endif
	connect(&_process, &QProcess::readyReadStandardOutput, this, [this]() { read(false); });
	connect(&_process, &QProcess::readyReadStandardError, this, [this]() { read(true); });
	connect(&_process, &QProcess::started, this, [this]()
	{
		_group = _process.processId();
#ifdef Q_OS_WIN
		_job.add(_group);
#endif
		emit started();
	});
	connect(&_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error)
	{
		if (error == QProcess::FailedToStart)
			emit finished(-1, tr("%1 cannot be started: %2").arg(_process.program(), _process.errorString()));
	});
	connect(&_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status)
	{
		read(false);
		read(true);
		signalGroup(Signal::kill); // what it has left behind
		if (status == QProcess::NormalExit)
			emit finished(code, tr("Ended with code %1").arg(code));
		else
#ifdef Q_OS_WIN
			emit finished(code, tr("Ended by an exception: 0x%1").arg(static_cast<quint32>(code), 8, 16, QLatin1Char('0')));
#else
			emit finished(128 + code, tr("Ended by a signal: %1").arg(QString::fromLocal8Bit(::strsignal(code))));
#endif
	});
}

Process::~Process()
{
	_process.disconnect(this);
	kill();
	if (isRunning())
		_process.waitForFinished(1000);
}

void Process::start(const Command& command)
{
	_isStopping = false;
	_process.setWorkingDirectory(command.folder);
	QProcessEnvironment environment = command.environment;
	environment.insert(QStringLiteral("PWD"), command.folder);
	_process.setProcessEnvironment(environment);
	_process.start(command.program, command.arguments);
}

void Process::read(bool isError)
{
	const QByteArray bytes = isError ? _process.readAllStandardError() : _process.readAllStandardOutput();
	if (!bytes.isEmpty())
		emit output(_decoders[isError].decode(bytes), isError);
}

void Process::signalGroup(Signal signal)
{
	if (_group <= 0)
		return;
#ifdef Q_OS_WIN
	if (signal == Signal::kill || !windows::interrupt(_group))
		_job.end();
#else
	::kill(static_cast<pid_t>(-_group), signal == Signal::kill ? SIGKILL : SIGINT);
#endif
}

void Process::stop()
{
	if (!isRunning())
		return;
	signalGroup(_isStopping ? Signal::kill : Signal::interrupt);
	_isStopping = true;
}

void Process::kill()
{
	if (isRunning())
		signalGroup(Signal::kill);
}

}
