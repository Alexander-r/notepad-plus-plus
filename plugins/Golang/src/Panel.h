// The docked panel: a tool bar over the pages for running, debugging, tests, problems, coverage, profiles and the monitor.

#pragma once

#include <QPointer>
#ifdef Q_OS_WIN
#include <QLocalServer>
#endif
#include <QTabWidget>
#include <QTemporaryDir>
#include <QWidget>

#include <functional>
#include <memory>
#include <string>

#include "GoOutput.h"
#include "Process.h"

class QAction;
class QComboBox;
class QMenu;
class QSocketNotifier;
class QToolBar;

namespace golang
{
	class ConsoleView;
	class CoverageView;
	class DebugView;
	class Debugger;
	class MonitorView;
	class ProblemsView;
	class ProfileView;
	class TestsView;
	struct RuntimeDetails;

	// The pipe in which the helper of a program tells its goroutines and heap
	class StatisticsPipe : public QObject
	{
		Q_OBJECT

	public:
		StatisticsPipe(const QString& path, QObject* parent);
		~StatisticsPipe() override;
		bool isOpen() const { return !_name.isEmpty(); }
		const QString& name() const { return _name; } // which the program opens. On Windows pipes are not in folders.

	signals:
		void told(const golang::RuntimeDetails& details);

	private:
		void add(const QByteArray& bytes);
		QString _name;
#ifdef Q_OS_WIN
		QLocalServer _server;
#else
		void read();
		int _file = -1;
		QSocketNotifier* _notifier = nullptr;
#endif
		QByteArray _buffer;
	};

	// A program or tool that runs, or has run, with its output
	class RunPage : public QWidget
	{
		Q_OBJECT

	public:
		RunPage(const QString& name, QWidget* parent);
		const QString& name() const { return _name; }
		ConsoleView* console() const { return _console; }
		bool isRunning() const { return _process && _process->isRunning(); }
		Process* process() const { return _process; }
		QString folder(); // of its own, for what it needs, until it runs again
		void reset(); // for running again
		using Finished = std::function<void(int code, const QString& output)>;
		void run(const Process::Command& command, bool isProgram, Finished finished);
		void stop();

		std::function<void(std::function<void()>)> beforeStop; // lets the program finish what it writes, and then goes on

	signals:
		void stateChanged();
		void programStarted(qint64 process);

	private:
		QString _name;
		ConsoleView* _console = nullptr;
		Process* _process = nullptr;
		std::unique_ptr<QTemporaryDir> _folder;
		QString _output;
		bool _isFinishing = false;
		int _number = 0;
	};

	class Panel : public QWidget
	{
		Q_OBJECT

	public:
		Panel(Debugger* debugger, const QList<QAction*>& actions);
		void dock(int commandIndex, int commandId);
		void toggle();
		void setShown(bool isShown);
		bool isShown() const { return _isShown; }
		void showPage(QWidget* page); // and the panel

		RunPage* runPage(const QString& name); // that is there or a new one, and is shown
		RunPage* currentRun() const;
		QList<RunPage*> runs() const;
		void updateRuns();

		QComboBox* configurations() const { return _configurations; }
		QTabWidget* runTabs() const { return _runs; }
		DebugView* debug() const { return _debug; }
		TestsView* tests() const { return _tests; }
		ProblemsView* problems() const { return _problems; }
		CoverageView* coverage() const { return _coverage; }
		ProfileView* profile() const { return _profile; }
		MonitorView* monitor() const { return _monitor; }
		QWidget* page() const { return _pages->currentWidget(); }
		QSize sizeHint() const override { return QSize(900, 290); } // rather than that of its largest page

	signals:
		void runStateChanged();
		void programStarted(const golang::RunPage* page, qint64 process);
		void placeClicked(const golang::Place& place);

	protected:
		bool event(QEvent* event) override;

	private:
		void closeRun(int index);
		QToolBar* _tools = nullptr;
		QComboBox* _configurations = nullptr;
		QTabWidget* _pages = nullptr;
		QTabWidget* _runs = nullptr;
		DebugView* _debug = nullptr;
		TestsView* _tests = nullptr;
		ProblemsView* _problems = nullptr;
		CoverageView* _coverage = nullptr;
		ProfileView* _profile = nullptr;
		MonitorView* _monitor = nullptr;
		bool _isShown = false;
		int _commandId = 0;
		std::wstring _title;
		std::wstring _moduleName;
	};
}
