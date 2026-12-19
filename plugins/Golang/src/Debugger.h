// A session of Delve, the Go debugger, over the Debug Adapter Protocol.
//
// Delve calls back on a socket that only this user can open, rather than listen on a port. On Windows, where Delve has
// no such sockets, it calls back on a port of this computer, which is closed once it has.

#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QLocalServer>
#ifdef Q_OS_WIN
#include <QTcpServer>
#endif
#include <QTemporaryDir>
#include <QTimer>

#include <functional>
#include <memory>

#include "Process.h"
#include "Settings.h"

class QIODevice;

namespace golang
{
	struct Goroutine
	{
		int id = 0;
		QString name;
	};

	struct Frame
	{
		int id = 0;
		QString function;
		Place place;
		bool isSubtle = false; // of the runtime
	};

	struct Variable
	{
		QString name;
		QString value;
		QString type;
		QString expression; // that gives it, if there is one
		int reference = 0; // for what is in it
		int indexed = 0; // how many elements it has
		int container = 0; // what it is in, for changing it
	};

	// The messages of the protocol, which have a header like HTTP's
	class DapMessages
	{
	public:
		static QByteArray pack(const QJsonObject& message);
		QList<QJsonObject> add(const QByteArray& bytes);

	private:
		QByteArray _buffer;
	};

	class Debugger : public QObject
	{
		Q_OBJECT

	public:
		enum class State { none, starting, running, paused, ending };
		struct Target
		{
			enum class Kind { program, process, core, remote } kind = Kind::program;
			QString program;
			QStringList arguments;
			QString folder;
			qint64 process = 0;
			QString core;
			QProcessEnvironment environment;
			// Of a remote one
			QString host;
			quint16 port = 0;
			QString ssh; // the machine that the address is reached through
			bool isEnding = false; // with the session
			QStringList projectFiles; // from the folder
			QString goRoot;
			QString moduleCache;
		};

		explicit Debugger(QObject* parent = nullptr);
		~Debugger() override;

		void start(const QString& delve, const Target& target, const Settings& settings); // without a Delve here for a remote one
		void stop(); // ends the program, or leaves one that was attached to
		void kill();
		void endNow(); // when Notepad++ ends, and waits for it
		State state() const { return _state; }
		bool isActive() const { return _state != State::none; }
		bool isPaused() const { return _state == State::paused; }
		qint64 processId() const { return _processId; }

		void setBreakpoints(const QList<Breakpoint>& breakpoints);
		bool isVerified(const QString& path, int line) const { return _verified.value({ path, line }, true); }
		QString whyNotVerified(const QString& path, int line) const { return _reasons.value({ path, line }); }

		void resume();
		void pause();
		void stepOver() { step(QStringLiteral("next")); }
		void stepInto() { step(QStringLiteral("stepIn")); }
		void stepOut() { step(QStringLiteral("stepOut")); }
		void runTo(const QString& path, int line);

		const QList<Goroutine>& goroutines() const { return _goroutines; }
		const QList<Frame>& frames() const { return _frames; }
		int goroutine() const { return _goroutine; }
		int frame() const { return _frame; } // an index into frames()
		void selectGoroutine(int id);
		void selectFrame(int index);

		// These answer only while the program stays where it is. An error is in the variable's value.
		using VariablesAnswer = std::function<void(const QList<Variable>&)>;
		using ValueAnswer = std::function<void(bool isValid, const Variable&)>;
		void variables(int reference, VariablesAnswer answer, int start = 0, int count = 0);
		void locals(VariablesAnswer answer);
		void evaluate(const QString& expression, const QString& context, ValueAnswer answer);
		void setVariable(const Variable& variable, const QString& value, ValueAnswer answer);

		void writeInput(const QByteArray& input);
		void closeInput();

	signals:
		void stateChanged();
		void stopped(const QString& why);
		void frameChanged(); // and what can be seen from it
		void goroutinesChanged();
		void breakpointsChanged();
		void output(const QString& text, bool isError);
		void message(const QString& text); // of the debugger, not the program
		void ended(const QString& how);

	private:
		using Answer = std::function<void(bool isSuccess, const QJsonObject& body)>;
		void request(const QString& command, const QJsonObject& arguments, Answer answer = {});
		void received(const QJsonObject& message);
		void handleEvent(const QString& event, const QJsonObject& body);
		void step(const QString& command);
		void connectRemote();
		void begin(QIODevice* socket); // which is connected
		void configure();
		void leaveRunning(bool isPaused);
		void sendBreakpoints(const QString& path);
		void setState(State state);
		void finish(const QString& how);
		void loadStack();
		void setVariableIn(int container, const QString& name, const Variable& variable, const QString& value, ValueAnswer answer);
		static Variable variableFrom(const QJsonObject& json, int container);

		Process* _delve = nullptr;
		std::unique_ptr<QTemporaryDir> _folder; // with the sockets
#ifdef Q_OS_WIN
		QTcpServer _server;
#else
		QLocalServer _server;
#endif
		QIODevice* _socket = nullptr;
		bool _isConnected = false;
		FolderPairs _folders; // of a remote program
		DapMessages _messages;
		QHash<int, Answer> _answers;
		int _sequence = 0;
		int _moment = 0; // counts the stops, so that late answers are known
		State _state = State::none;
		Target _target;
		QJsonObject _launch;
		qint64 _processId = 0;
		// The pipe that the program reads
#ifdef Q_OS_WIN
		QLocalServer _inputServer;
		QIODevice* _input = nullptr;
#else
		int _input = -1;
#endif
		QByteArray _pendingInput;
		QTimer _inputTimer;
		QTimer _endTimer;
		QString _how;

		QHash<QString, QList<Breakpoint>> _breakpoints;
		Place _temporary; // of runTo()
		QHash<std::pair<QString, int>, bool> _verified;
		QHash<std::pair<QString, int>, QString> _reasons;
		QList<Goroutine> _goroutines;
		QList<Frame> _frames;
		int _goroutine = 0;
		int _stoppedGoroutine = 0; // where the program has stopped, while another one may be chosen
		int _frame = 0;
		bool _isConfigured = false;
		bool _choosesGoroutine = false;
		bool _leavesLibrary = false; // for the first frame that is not of Go itself
	};
}
