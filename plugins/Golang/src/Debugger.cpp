#include "Debugger.h"

#include <QDir>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QPointer>
#include <QRegularExpression>
#include <QTcpSocket>

#ifdef Q_OS_WIN
#include <QUuid>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace golang
{

// ---- The messages ----

QByteArray DapMessages::pack(const QJsonObject& message)
{
	const QByteArray content = QJsonDocument(message).toJson(QJsonDocument::Compact);
	return "Content-Length: " + QByteArray::number(content.size()) + "\r\n\r\n" + content;
}

QList<QJsonObject> DapMessages::add(const QByteArray& bytes)
{
	_buffer += bytes;
	QList<QJsonObject> messages;
	while (true)
	{
		const qsizetype headerEnd = _buffer.indexOf("\r\n\r\n");
		if (headerEnd < 0)
			break;
		qsizetype length = 0;
		for (const QByteArray& line : _buffer.left(headerEnd).split('\n'))
		{
			if (line.toLower().startsWith("content-length:"))
				length = line.mid(15).trimmed().toLongLong();
		}
		if (_buffer.size() < headerEnd + 4 + length)
			break;
		messages.append(QJsonDocument::fromJson(_buffer.mid(headerEnd + 4, length)).object());
		_buffer.remove(0, headerEnd + 4 + length);
	}
	return messages;
}

// ---- The session ----

Debugger::Debugger(QObject* parent) : QObject(parent)
{
#ifdef Q_OS_WIN
	_inputServer.setSocketOptions(QLocalServer::UserAccessOption);
	connect(&_inputServer, &QLocalServer::newConnection, this, [this]()
	{
		if (_input)
			return;
		_input = _inputServer.nextPendingConnection();
		_inputServer.close();
		writeInput(QByteArray()); // what has been typed already
	});
	connect(&_server, &QTcpServer::newConnection, this, [this]()
#else
	_server.setSocketOptions(QLocalServer::UserAccessOption);
	connect(&_server, &QLocalServer::newConnection, this, [this]()
#endif
	{
		if (_socket)
			return;
		QIODevice* socket = _server.nextPendingConnection();
		_server.close();
		begin(socket);
	});

	_endTimer.setSingleShot(true);
	_endTimer.setInterval(3000);
	connect(&_endTimer, &QTimer::timeout, this, &Debugger::kill);
	_inputTimer.setInterval(50);
	connect(&_inputTimer, &QTimer::timeout, this, [this]() { writeInput(QByteArray()); });
}

void Debugger::begin(QIODevice* socket)
{
	_socket = socket;
	_isConnected = true;
	connect(_socket, &QIODevice::readyRead, this, [this]()
	{
		const QPointer<QIODevice> socket = _socket;
		for (const QJsonObject& message : _messages.add(_socket->readAll()))
		{
			received(message);
			if (!socket || socket != _socket) // the session has ended over it
				return;
		}
	});
	request(QStringLiteral("initialize"), { { QStringLiteral("adapterID"), QStringLiteral("go") }, { QStringLiteral("clientID"), QStringLiteral("notepad++") },
		{ QStringLiteral("linesStartAt1"), true }, { QStringLiteral("columnsStartAt1"), true }, { QStringLiteral("pathFormat"), QStringLiteral("path") },
		{ QStringLiteral("supportsVariableType"), true }, { QStringLiteral("supportsVariablePaging"), true } }, [this](bool, const QJsonObject&)
	{
		const bool isAttach = _target.kind == Target::Kind::process || _target.kind == Target::Kind::remote;
		request(isAttach ? QStringLiteral("attach") : QStringLiteral("launch"), _launch, [this](bool isSuccess, const QJsonObject& body)
		{
			if (isSuccess)
				return;
			QString reason = body[u"error"].toObject()[u"format"].toString();
			if (_target.kind == Target::Kind::process && reason.contains(u"operation not permitted"))
				reason += tr("\nThe system lets a debugger only attach to programs that were started here, with Run. To allow others until the next start of the system: sudo sysctl kernel.yama.ptrace_scope=0");
			_how = reason.isEmpty() ? tr("The debugger cannot start the program.") : reason;
			emit message(_how + u'\n');
			stop();
		});
	});
}

// Delve there has a program already, and talks to who connects
void Debugger::connectRemote()
{
	_launch[QStringLiteral("mode")] = QStringLiteral("remote");
	const QString address = QStringLiteral("%1:%2").arg(_target.host.contains(u':') ? u'[' + _target.host + u']' : _target.host).arg(_target.port);
	const auto close = [this, address]()
	{
		if (_state != State::ending && _how.isEmpty())
			_how = _isConnected ? tr("The connection to %1 was closed.").arg(address) : tr("There is no connection to %1.").arg(address);
		finish(_how);
	};
	if (_target.ssh.isEmpty())
	{
		auto* socket = new QTcpSocket(this);
		_socket = socket;
		connect(socket, &QTcpSocket::connected, this, [this, socket]() { begin(socket); });
		connect(socket, &QTcpSocket::errorOccurred, this, [this, socket, address, close]()
		{
			if (!_isConnected)
				_how = tr("There is no connection to %1: %2").arg(address, socket->errorString());
			close();
		}, Qt::QueuedConnection);
		emit message(tr("Connecting to %1\n").arg(address));
		socket->connectToHost(_target.host, _target.port);
		return;
	}
	// ssh passes on what goes through its input and output, so no port is opened here. It cannot ask for a password.
	auto* tunnel = new QProcess(this);
	_socket = tunnel;
	connect(tunnel, &QProcess::readyReadStandardError, this, [this, tunnel]() { emit message(QString::fromLocal8Bit(tunnel->readAllStandardError())); });
	connect(tunnel, &QProcess::started, this, [this, tunnel]() { begin(tunnel); });
	connect(tunnel, &QProcess::finished, this, close, Qt::QueuedConnection);
	connect(tunnel, &QProcess::errorOccurred, this, [this, close](QProcess::ProcessError error)
	{
		if (error == QProcess::FailedToStart)
		{
			_how = tr("ssh is not installed.");
			close();
		}
	}, Qt::QueuedConnection);
	emit message(tr("Connecting to %1 through %2\n").arg(address, _target.ssh));
	tunnel->start(QStringLiteral("ssh"), { QStringLiteral("-o"), QStringLiteral("BatchMode=yes"), QStringLiteral("-W"), address, QStringLiteral("--"), _target.ssh });
}

Debugger::~Debugger()
{
	disconnect();
	closeInput();
	delete _delve;
}

void Debugger::setState(State state)
{
	if (_state == state)
		return;
	_state = state;
	emit stateChanged();
}

void Debugger::start(const QString& delve, const Target& target, const Settings& settings)
{
	Q_ASSERT(_state == State::none);
	_target = target;
	_messages = DapMessages();
	_answers.clear();
	_verified.clear();
	_reasons.clear();
	_goroutines.clear();
	_frames.clear();
	_temporary = Place();
	_processId = 0;
	_folders.clear();
	_isConnected = false;
	_isConfigured = false;
	_how.clear();
	++_moment;

	if (target.kind == Target::Kind::remote)
	{
		_launch = { { QStringLiteral("stackTraceDepth"), 100 }, { QStringLiteral("hideSystemGoroutines"), settings.hidesSystemGoroutines } };
		setState(State::starting);
		connectRemote();
		return;
	}

	_folder = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/npp-go-XXXXXX"));
#ifdef Q_OS_WIN
	const bool isListening = _server.listen(QHostAddress::LocalHost);
	const QString socket = QStringLiteral("127.0.0.1:%1").arg(_server.serverPort());
#else
	const QString path = _folder->filePath(QStringLiteral("dap"));
	const bool isListening = _server.listen(path);
	const QString socket = QStringLiteral("unix:") + path;
#endif
	if (!_folder->isValid() || !isListening)
	{
		emit ended(tr("The debugger cannot be started: %1").arg(_server.errorString()));
		return;
	}

	_launch = { { QStringLiteral("stackTraceDepth"), 100 }, { QStringLiteral("hideSystemGoroutines"), settings.hidesSystemGoroutines } };
	switch (target.kind)
	{
		case Target::Kind::program:
		{
			_launch[QStringLiteral("mode")] = QStringLiteral("exec");
			_launch[QStringLiteral("program")] = target.program;
			_launch[QStringLiteral("args")] = QJsonArray::fromStringList(target.arguments);
			_launch[QStringLiteral("cwd")] = target.folder;
			_launch[QStringLiteral("outputMode")] = QStringLiteral("remote");
#ifdef Q_OS_WIN
			if (_inputServer.listen(QStringLiteral("npp-go-input-") + QUuid::createUuid().toString(QUuid::WithoutBraces)))
				_launch[QStringLiteral("stdinFrom")] = _inputServer.fullServerName();
#else
			const QString input = _folder->filePath(QStringLiteral("input"));
			if (::mkfifo(QFile::encodeName(input).constData(), 0600) == 0)
			{
				// For reading too, or opening would wait for the program
				_input = ::open(QFile::encodeName(input).constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
				_launch[QStringLiteral("stdinFrom")] = input;
			}
#endif
			break;
		}
		case Target::Kind::process:
			_launch[QStringLiteral("mode")] = QStringLiteral("local");
			_launch[QStringLiteral("processId")] = target.process;
			break;
		case Target::Kind::core:
			_launch[QStringLiteral("mode")] = QStringLiteral("core");
			_launch[QStringLiteral("program")] = target.program;
			_launch[QStringLiteral("coreFilePath")] = target.core;
			break;
		case Target::Kind::remote:
			break;
	}

	setState(State::starting);
	_delve = new Process(this);
	connect(_delve, &Process::output, this, [this](const QString& text, bool) { emit message(text); });
	connect(_delve, &Process::finished, this, [this](int code, const QString& how)
	{
		if (_socket) // what it has written last, such as the program's output
		{
			for (const QJsonObject& message : _messages.add(_socket->readAll()))
				received(message);
		}
		finish(_how.isEmpty() && code != 0 ? tr("The debugger ended unexpectedly. %1").arg(how) : _how);
	});
	// A Go of another version than Delve knows mostly works, and is better than nothing
	_delve->start({ delve, { QStringLiteral("dap"), QStringLiteral("--check-go-version=false"), QStringLiteral("--client-addr=") + socket },
		target.folder.isEmpty() ? QDir::homePath() : target.folder, target.environment });
}

void Debugger::finish(const QString& how)
{
	if (_state == State::none)
		return;
	_endTimer.stop();
	_inputTimer.stop();
	_pendingInput.clear();
	_server.close();
	_answers.clear();
	++_moment;
	if (_socket)
	{
		_socket->disconnect(this);
		if (auto* tunnel = qobject_cast<QProcess*>(_socket))
			tunnel->kill();
		_socket->deleteLater();
		_socket = nullptr;
	}
	_isConnected = false;
	if (_delve)
	{
		_delve->disconnect(this);
		_delve->deleteLater();
		_delve = nullptr;
	}
	closeInput();
	_folder.reset();
	_goroutines.clear();
	_frames.clear();
	_verified.clear();
	_reasons.clear();
	setState(State::none);
	emit ended(how);
}

void Debugger::stop()
{
	if (_state == State::none)
		return;
	if (_state == State::ending || !_isConnected)
	{
		kill();
		return;
	}
	const bool isPaused = _state == State::paused;
	setState(State::ending);
	_endTimer.start();
	// A program there would stay where it is, and run into the breakpoints with nobody there
	if (_target.kind == Target::Kind::remote && !_target.isEnding)
		leaveRunning(isPaused);
	request(QStringLiteral("disconnect"), { { QStringLiteral("terminateDebuggee"), _target.kind == Target::Kind::program || _target.isEnding } });
}

void Debugger::leaveRunning(bool isPaused)
{
	for (const QString& path : _breakpoints.keys())
		request(QStringLiteral("setBreakpoints"), { { QStringLiteral("source"), QJsonObject{ { QStringLiteral("path"), pathThere(path, _folders) } } }, { QStringLiteral("breakpoints"), QJsonArray() } });
	if (isPaused)
		request(QStringLiteral("continue"), { { QStringLiteral("threadId"), _goroutine } });
}

void Debugger::kill()
{
	// Delve gives the program a process group of its own. One that is paused may stay so for ever when only Delve ends.
#ifndef Q_OS_WIN // where it ends with Delve, in whose job it is
	if (_target.kind == Target::Kind::program && _processId > 0)
		::kill(static_cast<pid_t>(-_processId), SIGKILL);
#endif
	_processId = 0;
	if (_delve && _delve->isRunning())
		_delve->kill();
	else
		finish(_how);
}

void Debugger::endNow()
{
	if (_state == State::none)
		return;
	// A program that was only attached to goes on, for which Delve has to take its breakpoints out and let go of it
	if (_target.kind == Target::Kind::process && _socket && _delve)
	{
		if (_state != State::ending)
			request(QStringLiteral("disconnect"), { { QStringLiteral("terminateDebuggee"), false } });
		_state = State::ending;
		_socket->waitForBytesWritten(500);
		if (_delve->waitForFinished(2000))
			return;
	}
	if (_target.kind == Target::Kind::remote && _isConnected && _state != State::ending)
	{
		const bool isPaused = _state == State::paused;
		_state = State::ending;
		if (!_target.isEnding)
			leaveRunning(isPaused);
		request(QStringLiteral("disconnect"), { { QStringLiteral("terminateDebuggee"), _target.isEnding } });
		// Until it has closed the connection
		QElapsedTimer waited;
		waited.start();
		_socket->disconnect(this);
		while (waited.elapsed() < 2000 && _socket->waitForReadyRead(static_cast<int>(2000 - waited.elapsed())))
			_socket->readAll();
	}
	kill();
}

void Debugger::request(const QString& command, const QJsonObject& arguments, Answer answer)
{
	if (!_socket)
		return;
	const int sequence = ++_sequence;
	if (answer)
		_answers.insert(sequence, std::move(answer));
	_socket->write(DapMessages::pack({ { QStringLiteral("seq"), sequence }, { QStringLiteral("type"), QStringLiteral("request") },
		{ QStringLiteral("command"), command }, { QStringLiteral("arguments"), arguments } }));
}

void Debugger::received(const QJsonObject& message)
{
	const QString type = message[u"type"].toString();
	if (type == u"response")
	{
		if (const Answer answer = _answers.take(message[u"request_seq"].toInt()))
			answer(message[u"success"].toBool(), message[u"body"].toObject());
	}
	else if (type == u"event")
		handleEvent(message[u"event"].toString(), message[u"body"].toObject());
}

void Debugger::configure()
{
	for (const QString& path : _breakpoints.keys())
		sendBreakpoints(path);
	_isConfigured = true;
	request(QStringLiteral("setExceptionBreakpoints"), { { QStringLiteral("filters"), QJsonArray{ QStringLiteral("unrecovered-panic"), QStringLiteral("runtime-fatal-throw") } } });
	request(QStringLiteral("configurationDone"), {}, [this](bool, const QJsonObject&)
	{
		if (_state == State::starting)
			setState(State::running);
	});
}

void Debugger::handleEvent(const QString& event, const QJsonObject& body)
{
	if (event == u"process" && _target.kind == Target::Kind::remote)
		return; // it is none of this machine
	if (event == u"process")
	{
		_processId = body[u"systemProcessId"].toInteger();
		emit stateChanged(); // for who follows the process
	}
	else if (event == u"initialized")
	{
		if (_target.kind != Target::Kind::remote)
		{
			configure();
			return;
		}
		// The files have other folders there, which are found by their names
		request(QStringLiteral("evaluate"), { { QStringLiteral("expression"), QStringLiteral("dlv sources") }, { QStringLiteral("context"), QStringLiteral("repl") } },
			[this](bool isSuccess, const QJsonObject& body)
		{
			QStringList sources;
			for (const QString& line : body[u"result"].toString().split(u'\n', Qt::SkipEmptyParts))
				sources.append(line.trimmed());
			if (isSuccess)
				_folders = matchFolders(sources, _target.projectFiles, _target.folder, _target.goRoot, _target.moduleCache);
			if (isSuccess && (_folders.isEmpty() || _folders.first().second != _target.folder))
				emit message(tr("None of the project's files is in the program there. Was it built from another project?\n"));
			configure();
		});
	}
	else if (event == u"output")
	{
		const QString text = body[u"output"].toString();
		const QString category = body[u"category"].toString();
		if (category == u"stdout" || category == u"stderr")
		{
			// What log points write comes as the program's, with the place
			emit output(text, category == u"stderr");
		}
		else if (!text.startsWith(u"Type 'dlv help'") && !text.startsWith(u"Detaching"))
		{
			static const QRegularExpression exited(QStringLiteral(R"(^Process \d+ has exited with status (-?\d+))"));
			if (const QRegularExpressionMatch match = exited.match(text); match.hasMatch())
				_how = tr("Ended with code %1").arg(match.captured(1));
			else
				emit message(text);
		}
	}
	else if (event == u"stopped")
	{
		if (_state == State::ending)
			return;
		++_moment;
		_goroutine = _stoppedGoroutine = body[u"threadId"].toInt();
		if (_temporary.isValid())
		{
			const QString path = _temporary.path;
			_temporary = Place();
			sendBreakpoints(path);
		}
		const QString reason = body[u"reason"].toString();
		_leavesLibrary = reason != u"step" && reason != u"breakpoint";
		_choosesGoroutine = reason == u"pause";
		QString why = body[u"text"].toString();
		if (why.isEmpty())
			why = body[u"description"].toString();
		if (reason == u"breakpoint" || reason == u"step" || reason == u"pause" || reason == u"goto" || reason == u"function breakpoint")
			why.clear();
		else if (why.isEmpty())
			why = reason;
		setState(State::paused);
		emit stopped(why);
		const int moment = _moment;
		request(QStringLiteral("threads"), {}, [this, moment](bool isSuccess, const QJsonObject& body)
		{
			if (!isSuccess || moment != _moment)
				return;
			_goroutines.clear();
			for (const QJsonValue& value : body[u"threads"].toArray())
				_goroutines.append({ value[u"id"].toInt(), value[u"name"].toString().remove(QStringLiteral("* ")) });
			// A thread may have stopped that runs no goroutine at the moment
			const bool hasNone = _goroutine == 0 && !_goroutines.isEmpty();
			if (hasNone)
				_goroutine = _goroutines.first().id;
			emit goroutinesChanged();
			if (hasNone)
				loadStack();
		});
		if (_goroutine != 0)
			loadStack();
	}
	else if (event == u"continued")
	{
		++_moment;
		if (_state == State::paused)
			setState(State::running);
	}
	else if (event == u"exited")
	{
		_how = tr("Ended with code %1").arg(body[u"exitCode"].toInt());
		_processId = 0; // which another program may have from now on
	}
	else if (event == u"terminated")
	{
		if (_state != State::ending)
			stop(); // the program has ended, and Delve waits to be told
	}
}

// ---- Breakpoints ----

void Debugger::setBreakpoints(const QList<Breakpoint>& breakpoints)
{
	QHash<QString, QList<Breakpoint>> byPath;
	for (const Breakpoint& breakpoint : breakpoints)
	{
		if (breakpoint.isEnabled)
			byPath[breakpoint.path].append(breakpoint);
	}
	const auto isSame = [](const QList<Breakpoint>& a, const QList<Breakpoint>& b)
	{
		return std::equal(a.cbegin(), a.cend(), b.cbegin(), b.cend(), [](const Breakpoint& one, const Breakpoint& other)
		{
			return one.line == other.line && one.condition == other.condition && one.hitCondition == other.hitCondition && one.logMessage == other.logMessage;
		});
	};
	QStringList changed;
	for (auto one = byPath.cbegin(); one != byPath.cend(); ++one)
	{
		if (!isSame(*one, _breakpoints.value(one.key())))
			changed.append(one.key());
	}
	for (auto one = _breakpoints.cbegin(); one != _breakpoints.cend(); ++one)
	{
		if (!byPath.contains(one.key()))
			changed.append(one.key());
	}
	_breakpoints = byPath;
	if (_isConfigured)
	{
		for (const QString& path : std::as_const(changed))
			sendBreakpoints(path);
	}
}

void Debugger::sendBreakpoints(const QString& path)
{
	if (_state == State::none || _state == State::ending)
		return;
	QJsonArray breakpoints;
	QList<int> lines;
	for (const Breakpoint& breakpoint : _breakpoints.value(path))
	{
		QJsonObject item{ { QStringLiteral("line"), breakpoint.line } };
		if (!breakpoint.condition.isEmpty())
			item.insert(QStringLiteral("condition"), breakpoint.condition);
		if (!breakpoint.hitCondition.isEmpty())
			item.insert(QStringLiteral("hitCondition"), breakpoint.hitCondition);
		if (!breakpoint.logMessage.isEmpty())
			item.insert(QStringLiteral("logMessage"), breakpoint.logMessage);
		const bool isTemporary = _temporary.path == path && _temporary.line == breakpoint.line;
		breakpoints.append(isTemporary ? QJsonObject{ { QStringLiteral("line"), breakpoint.line } } : item);
		lines.append(breakpoint.line);
	}
	if (_temporary.path == path && !lines.contains(_temporary.line))
	{
		breakpoints.append(QJsonObject{ { QStringLiteral("line"), _temporary.line } });
		lines.append(_temporary.line);
	}
	request(QStringLiteral("setBreakpoints"), { { QStringLiteral("source"), QJsonObject{ { QStringLiteral("path"), pathThere(path, _folders) } } }, { QStringLiteral("breakpoints"), breakpoints } },
		[this, path, lines](bool isSuccess, const QJsonObject& body)
	{
		const QJsonArray answers = body[u"breakpoints"].toArray();
		for (qsizetype i = 0; i < lines.size(); ++i)
		{
			const QJsonObject answer = answers.at(i).toObject();
			_verified[{ path, lines[i] }] = isSuccess && answer[u"verified"].toBool();
			_reasons[{ path, lines[i] }] = answer[u"message"].toString();
		}
		emit breakpointsChanged();
	});
}

// ---- Going on ----

void Debugger::step(const QString& command)
{
	if (_state != State::paused)
		return;
	++_moment;
	setState(State::running);
	request(command, { { QStringLiteral("threadId"), _goroutine } }, [this](bool isSuccess, const QJsonObject& body)
	{
		if (isSuccess)
			return;
		emit message(body[u"error"].toObject()[u"format"].toString() + u'\n');
		if (_state == State::running)
		{
			setState(State::paused);
			loadStack();
		}
	});
}

void Debugger::resume()
{
	step(QStringLiteral("continue"));
}

void Debugger::pause()
{
	if (_state == State::running)
		request(QStringLiteral("pause"), { { QStringLiteral("threadId"), 1 } });
}

void Debugger::runTo(const QString& path, int line)
{
	if (_state != State::paused)
		return;
	_temporary.path = path;
	_temporary.line = line;
	sendBreakpoints(path);
	resume();
}

// ---- What it looks like where it has stopped ----

void Debugger::loadStack()
{
	const int moment = _moment;
	request(QStringLiteral("stackTrace"), { { QStringLiteral("threadId"), _goroutine }, { QStringLiteral("startFrame"), 0 }, { QStringLiteral("levels"), 100 } },
		[this, moment](bool isSuccess, const QJsonObject& body)
	{
		if (moment != _moment)
			return;
		_frames.clear();
		if (!isSuccess)
			emit message(body[u"error"].toObject()[u"format"].toString() + u'\n');
		for (const QJsonValue& value : body[u"stackFrames"].toArray())
		{
			Frame frame;
			frame.id = value[u"id"].toInt();
			frame.function = value[u"name"].toString();
			frame.place.path = pathHere(value[u"source"][u"path"].toString(), _folders);
			frame.place.line = value[u"line"].toInt();
			frame.isSubtle = value[u"presentationHint"].toString() == u"subtle";
			_frames.append(frame);
		}
		// A pause or a panic is within Go's own code, where there is little to see. A step may lead into it.
		_frame = 0;
		QString library;
		for (const Frame& frame : std::as_const(_frames))
		{
			if (const qsizetype at = frame.place.path.lastIndexOf(QStringLiteral("/src/runtime/")); at >= 0 && frame.function.startsWith(u"runtime."))
				library = frame.place.path.left(at + 5);
		}
		bool isFound = false;
		for (int i = 0; _leavesLibrary && !isFound && i < _frames.size(); ++i)
		{
			if (!_frames[i].isSubtle && !_frames[i].function.startsWith(u"runtime.") && (library.isEmpty() || !_frames[i].place.path.startsWith(library)))
			{
				_frame = i;
				isFound = true;
			}
		}
		// A pause may find a thread that does nothing, and then shows what main() does
		if (_choosesGoroutine && !isFound)
		{
			_choosesGoroutine = false;
			const bool hasMain = std::any_of(_goroutines.cbegin(), _goroutines.cend(), [](const Goroutine& one) { return one.id == 1; });
			const int other = hasMain ? 1 : _goroutines.isEmpty() ? _goroutine : _goroutines.first().id;
			if (other != _goroutine)
			{
				_goroutine = other;
				emit goroutinesChanged();
				loadStack();
				return;
			}
		}
		emit frameChanged();
	});
}

void Debugger::selectGoroutine(int id)
{
	if (_state != State::paused || id == _goroutine)
		return;
	_goroutine = id;
	_leavesLibrary = true;
	_choosesGoroutine = false;
	++_moment;
	loadStack();
}

void Debugger::selectFrame(int index)
{
	if (_state != State::paused || index < 0 || index >= _frames.size() || index == _frame)
		return;
	_frame = index;
	++_moment;
	emit frameChanged();
}

Variable Debugger::variableFrom(const QJsonObject& json, int container)
{
	Variable variable;
	variable.name = json[u"name"].toString();
	variable.value = json[u"value"].toString();
	if (variable.value.isEmpty())
		variable.value = json[u"result"].toString();
	variable.type = json[u"type"].toString();
	variable.expression = json[u"evaluateName"].toString();
	variable.reference = json[u"variablesReference"].toInt();
	variable.indexed = json[u"indexedVariables"].toInt();
	variable.container = container;
	return variable;
}

void Debugger::variables(int reference, VariablesAnswer answer, int start, int count)
{
	QJsonObject arguments{ { QStringLiteral("variablesReference"), reference } };
	if (count > 0)
	{
		arguments.insert(QStringLiteral("filter"), QStringLiteral("indexed"));
		arguments.insert(QStringLiteral("start"), start);
		arguments.insert(QStringLiteral("count"), count);
	}
	const int moment = _moment;
	request(QStringLiteral("variables"), arguments, [this, moment, reference, answer](bool isSuccess, const QJsonObject& body)
	{
		if (moment != _moment || !isSuccess)
			return;
		QList<Variable> variables;
		for (const QJsonValue& value : body[u"variables"].toArray())
			variables.append(variableFrom(value.toObject(), reference));
		answer(variables);
	});
}

void Debugger::locals(VariablesAnswer answer)
{
	if (_state != State::paused || _frame >= _frames.size())
		return;
	const int moment = _moment;
	request(QStringLiteral("scopes"), { { QStringLiteral("frameId"), _frames[_frame].id } }, [this, moment, answer](bool isSuccess, const QJsonObject& body)
	{
		if (moment != _moment)
			return;
		const QJsonArray scopes = body[u"scopes"].toArray();
		if (!isSuccess || scopes.isEmpty())
			answer({});
		else
			variables(scopes[0][u"variablesReference"].toInt(), answer);
	});
}

void Debugger::evaluate(const QString& expression, const QString& context, ValueAnswer answer)
{
	QJsonObject arguments{ { QStringLiteral("expression"), expression }, { QStringLiteral("context"), context } };
	if (_state == State::paused && _frame < _frames.size())
		arguments.insert(QStringLiteral("frameId"), _frames[_frame].id);
	const int moment = _moment;
	request(QStringLiteral("evaluate"), arguments, [this, moment, expression, answer](bool isSuccess, const QJsonObject& body)
	{
		if (moment != _moment)
			return;
		Variable variable = variableFrom(body, 0);
		variable.name = expression;
		if (variable.expression.isEmpty())
			variable.expression = expression;
		if (!isSuccess)
			variable.value = body[u"error"].toObject()[u"format"].toString().remove(QStringLiteral("Unable to evaluate expression: "));
		answer(isSuccess, variable);
	});
}

void Debugger::setVariable(const Variable& variable, const QString& value, ValueAnswer answer)
{
	const auto refuse = [&variable, &answer](const QString& why)
	{
		Variable same = variable;
		same.value = why;
		answer(false, same);
	};
	// Delve before 1.27.2 looks for the variable, and for what is in the new value, in the function where the program has stopped. From
	// another one it would not find them, or change another variable of that name. An address is the same everywhere.
	if ((_frame == 0 && _goroutine == _stoppedGoroutine) || variable.expression.isEmpty())
	{
		setVariableIn(variable.container, variable.name, variable, value, answer);
		return;
	}
	if (variable.value.startsWith(u'"')) // for which Delve calls a function of the program
	{
		refuse(tr("a text can only be changed in the function where the program has stopped, the first one in the list"));
		return;
	}
	static const QRegularExpression names(QStringLiteral(R"((?<![\w.'\\])(?!(?:true|false|nil)\b)[^\W\d]\w*)"), QRegularExpression::UseUnicodePropertiesOption);
	if (names.match(value).hasMatch())
	{
		refuse(tr("other variables can only be used in the function where the program has stopped, the first one in the list"));
		return;
	}
	evaluate(QStringLiteral("unsafe.Pointer(&%1)").arg(variable.expression), QStringLiteral("watch"), [this, variable, value, answer](bool isValid, const Variable& place)
	{
		static const QRegularExpression number(QStringLiteral("0x[0-9a-f]+"));
		const QString address = number.match(place.value).captured();
		if (!isValid || address.isEmpty())
		{
			answer(false, place);
			return;
		}
		evaluate(QStringLiteral("(*\"%1\")(%2)").arg(variable.type, address), QStringLiteral("watch"), [this, variable, value, answer](bool isValid, const Variable& pointer)
		{
			if (isValid)
				setVariableIn(pointer.reference, QString(), variable, value, answer); // what it points to has no name
			else
				answer(false, pointer);
		});
	});
}

void Debugger::setVariableIn(int container, const QString& name, const Variable& variable, const QString& value, ValueAnswer answer)
{
	const int moment = _moment;
	request(QStringLiteral("setVariable"), { { QStringLiteral("variablesReference"), container }, { QStringLiteral("name"), name },
		{ QStringLiteral("value"), value } }, [this, moment, variable, answer](bool isSuccess, const QJsonObject& body)
	{
		if (moment != _moment)
			return;
		Variable changed = variable;
		changed.value = isSuccess ? body[u"value"].toString() : body[u"error"].toObject()[u"format"].toString().remove(QStringLiteral("Unable to set variable: "));
		answer(isSuccess, changed);
	});
}

// ---- The program's input ----

void Debugger::writeInput(const QByteArray& input)
{
	_pendingInput += input;
#ifdef Q_OS_WIN
	if (_input)
	{
		_input->write(_pendingInput);
		_pendingInput.clear();
	}
#else
	while (_input >= 0 && !_pendingInput.isEmpty())
	{
		const ssize_t written = ::write(_input, _pendingInput.constData(), static_cast<size_t>(qMin<qsizetype>(_pendingInput.size(), 4096)));
		if (written < 0)
		{
			if (errno == EINTR)
				continue;
			break; // the pipe is full
		}
		_pendingInput.remove(0, written);
	}
	if (_input >= 0 && !_pendingInput.isEmpty())
		_inputTimer.start();
	else
		_inputTimer.stop();
#endif
}

void Debugger::closeInput()
{
#ifdef Q_OS_WIN
	_inputServer.close();
	if (_input)
	{
		_input->close();
		_input->deleteLater();
	}
	_input = nullptr;
#else
	if (_input >= 0)
		::close(_input);
	_input = -1;
#endif
}

}
