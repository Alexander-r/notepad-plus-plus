// What the commands of the plugin do, between the editors, the panel, Go's programs and the debugger.

#pragma once

#include <QObject>
#include <QPointer>
#include <QProcessEnvironment>
#include <QTimer>

#include <functional>
#include <optional>

#include "Debugger.h"
#include "EditorMarks.h"
#include "Instrument.h"
#include "Settings.h"
#include "Views.h"

class QAction;
class QMenu;

namespace golang
{
	class Panel;
	class RunPage;

	class Ide : public QObject
	{
		Q_OBJECT

	public:
		Ide(int panelCommand, int (*commandId)(int));
		~Ide() override;
		void start(); // once Notepad++ is ready
		void shutDown();
		void handleNotification(const SCNotification& notification);

		enum class Mode { build, run, debug, coverage, profile };

		// The commands
		void run() { runCurrent(Mode::run); }
		void debug();
		void stop();
		void runWithCoverage() { runCurrent(Mode::coverage); }
		void profile(); // asks what to look at
		void build() { runCurrent(Mode::build); }
		void runTestAtCaret() { testAtCaret(false); }
		void debugTestAtCaret() { testAtCaret(true); }
		void testPackage();
		void testProject();
		void coverTests();
		void toggleBreakpoint();
		void editBreakpointAtCaret();
		void resume() { _debugger.resume(); }
		void pause() { _debugger.pause(); }
		void stepOver() { _debugger.stepOver(); }
		void stepInto() { _debugger.stepInto(); }
		void stepOut() { _debugger.stepOut(); }
		void runToCaret();
		void evaluate();
		void watch();
		void attach();
		void openCore();
		void inspect() { inspectWith(QStringLiteral("go vet")); }
		void showTools();
		void togglePanel();
		void editConfigurations();
		void editSettings();

	protected:
		bool eventFilter(QObject* watched, QEvent* event) override;

	private:
		struct TestRun
		{
			QString title;
			QStringList packages;
			QString pattern; // of tests, empty for all
			bool isBenchmark = false;
			bool hasCoverage = false;
			std::optional<ProfileKind> profile;
		};

		// The project and its environment
		Project& project();
		void updateProject();
		bool prepare(); // before anything of Go's runs
		QString go();
		QStringList goEnv(const QStringList& names); // what Go itself takes them to be
		QProcessEnvironment environment(const Configuration* configuration = nullptr);
		QString relative(const QString& path); // as a package or file is named from the project's folder
		void saveLater() { _saveTimer.start(); }
		void save();
		QString settingsPath() const;
		void goList(const QStringList& arguments, std::function<void(const QStringList& lines)> answer);

		// Running
		void runCurrent(Mode mode, ProfileKind kind = ProfileKind::cpu);
		void withConfiguration(std::function<void(const Configuration&)> go);
		void launch(const Configuration& configuration, Mode mode, ProfileKind kind);
		void buildThen(RunPage* page, const Configuration& configuration, Mode mode, std::function<void(const QString& program)> then);
		void execute(RunPage* page, const Configuration& configuration, const QString& program, Mode mode, ProfileKind kind);
		void showBuildProblems(const QString& output);
		void debugProgram(const Debugger::Target& target, std::function<void()> again);
		void withTool(const QString& name, std::function<void(const QString& program)> then);
		RunPage* runTool(const QString& name, const QString& program, const QStringList& arguments, std::function<void(int, const QString&)> finished = {});
		void inspectWith(const QString& tool);
		void fillTools(QMenu* menu);
		void lint(); // the packages where files were saved
		// In place of what the tool has found before, in a folder or everywhere
		void noteProblems(const QString& tool, const QString& folder, const QList<Problem>& problems);
		void debugRemote(const Configuration& configuration, std::function<void()> again);
		void startDebugging(const QString& delve, const Debugger::Target& target, std::function<void()> again);
		bool showProblemAt(HWND editor, const QPoint& point, const QPoint& global);

		// Tests
		void test(const TestRun& run);
		void testAtCaret(bool isDebug);
		void debugTest(const QString& folder, const QString& pattern, bool isBenchmark);
		void runTests(const QList<TestsView::Test>& tests, bool isDebug);
		std::optional<Runnable> runnableAtCaret() const;
		void showRunnableMenu(const QString& path, const Runnable& runnable);

		void showCoverage(const QByteArray& profile);
		void showProfile(const QString& title, const QString& file);
		void openProfile();

		// Debugging
		void breakpointsChanged();
		void setBreakpoint(const QString& path, int line, bool isSet);
		void editBreakpoint(const QString& path, int line);
		void showMarginMenu(const QString& path, int line);
		void showFrame();
		bool showValueAt(HWND editor, const QPoint& point, const QPoint& global);

		Panel* panel();
		void showPlace(const Place& place);
		void updateConfigurations();
		void updateActions();
		QAction* action(const QString& text, const QString& tip, std::function<void()> run);

		int _panelCommand;
		int (*_commandId)(int);
		Settings _settings;
		QString _folder; // of the current project
		Debugger _debugger;
		EditorMarks _marks;
		QPointer<Panel> _panel;
		QTimer _saveTimer;
		std::function<void()> _debugAgain;
		bool _hasDelve = false; // looked for before the program is built for it
		std::function<void()> _afterDebugging;
		std::optional<TestRun> _lastTests;
		Process* _testing = nullptr;
		std::unique_ptr<QTemporaryDir> _testFolder;
		std::unique_ptr<QTemporaryDir> _profiles;
		int _profileNumber = 0;
		Process* _linting = nullptr;
		QTimer _lintTimer;
		QSet<QString> _unlinted; // folders
		QHash<QString, QList<Problem>> _problems; // by file
		QAction* _runAction = nullptr;
		QAction* _debugAction = nullptr;
		QAction* _stopAction = nullptr;
		bool _isReady = false;
		bool _isFilteringTooltips = false;
		bool _passesTooltip = false;
	};
}
