#include "Ide.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHelpEvent>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QToolTip>
#include <QUrl>

#include <memory>

#include "DebugView.h"
#include "Dialogs.h"
#include "Monitor.h"
#include "Npp.h"
#include "Panel.h"
#include "ProfileView.h"

namespace golang
{

namespace
{
	struct Tool
	{
		const char* name;
		const char* package;
		const char* what;
	};
	constexpr Tool tools[] = {
		{ "dlv", "github.com/go-delve/delve/cmd/dlv@latest", QT_TRANSLATE_NOOP("golang::Ide", "Delve (dlv), the debugger for Go") },
		{ "staticcheck", "honnef.co/go/tools/cmd/staticcheck@latest", QT_TRANSLATE_NOOP("golang::Ide", "staticcheck, which finds mistakes in code") },
		{ "golangci-lint", "github.com/golangci/golangci-lint/v2/cmd/golangci-lint@latest", QT_TRANSLATE_NOOP("golang::Ide", "golangci-lint, which runs many linters") },
		{ "govulncheck", "golang.org/x/vuln/cmd/govulncheck@latest", QT_TRANSLATE_NOOP("golang::Ide", "govulncheck, which finds known vulnerabilities") } };

	QString fileNameOf(QString name)
	{
		static const QRegularExpression odd(QStringLiteral("[^\\w.\\-]+"));
		name.replace(odd, QStringLiteral("_"));
		return name.isEmpty() ? QStringLiteral("program") : name;
	}

#ifdef Q_OS_WIN
	const QString programSuffix = QStringLiteral(".exe");
#else
	const QString programSuffix;
#endif

	bool isLibrary(const QString& folder) // whose code is looked at but not worked on
	{
		if (folder.contains(u"/pkg/mod/"))
			return true;
		QFile file(folder + QStringLiteral("/go.mod"));
		const QString name = file.open(QIODevice::ReadOnly) ? moduleNameIn(QString::fromUtf8(file.readAll())) : QString();
		return name == u"std" || name == u"cmd";
	}

	// Drawn here, as the desktop's icons suit the desktop's colours, and Notepad++ may have others
	enum class Sign { none, run, debug, stop };
	QIcon iconOf(Sign sign)
	{
		if (sign == Sign::none)
			return QIcon();
		QIcon icon;
		for (const int size : { 16, 32, 48 })
		{
			QPixmap picture(size, size);
			picture.fill(Qt::transparent);
			QPainter painter(&picture);
			painter.setRenderHint(QPainter::Antialiasing);
			painter.scale(size / 16.0, size / 16.0);
			painter.setPen(Qt::NoPen);
			const QColor green(0x2ea043);
			const QColor red(0xe5534b);
			painter.setBrush(sign == Sign::stop ? red : green);
			if (sign == Sign::stop)
				painter.drawRoundedRect(QRectF(3, 3, 10, 10), 1.5, 1.5);
			else
				painter.drawPolygon(QPolygonF({ QPointF(4, 2), QPointF(14, 8), QPointF(4, 14) }));
			if (sign == Sign::debug)
			{
				painter.setBrush(red);
				painter.drawEllipse(QRectF(1, 8, 7, 7));
			}
			painter.end();
			icon.addPixmap(picture);
		}
		return icon;
	}

	QByteArray contentOf(const QString& path)
	{
		QFile file(path);
		return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
	}
}

Ide::Ide(int panelCommand, int (*commandId)(int)) : _panelCommand(panelCommand), _commandId(commandId)
{
	_settings.load(settingsPath());
	_saveTimer.setSingleShot(true);
	_saveTimer.setInterval(1000);
	connect(&_saveTimer, &QTimer::timeout, this, &Ide::save);

	_lintTimer.setSingleShot(true);
	_lintTimer.setInterval(300);
	connect(&_lintTimer, &QTimer::timeout, this, &Ide::lint);

	connect(&_marks, &EditorMarks::breakpointClicked, this, [this](const QString& path, int line)
	{
		const QList<Breakpoint>& breakpoints = project().breakpoints;
		const bool isSet = std::any_of(breakpoints.cbegin(), breakpoints.cend(), [&](const Breakpoint& one) { return one.path == path && one.line == line; });
		setBreakpoint(path, line, !isSet);
	});
	connect(&_marks, &EditorMarks::runnableClicked, this, &Ide::showRunnableMenu);
	connect(&_marks, &EditorMarks::menuRequested, this, &Ide::showMarginMenu);
	connect(&_marks, &EditorMarks::linesChanged, this, [this](const QString& path, int line, int added, bool isAtLineStart)
	{
		QList<Breakpoint>& breakpoints = project().breakpoints;
		if (std::none_of(breakpoints.cbegin(), breakpoints.cend(), [&path](const Breakpoint& one) { return one.path == path; }))
			return;
		breakpoints = movedBreakpoints(breakpoints, path, line, added, isAtLineStart);
		breakpointsChanged();
	});

	connect(&_debugger, &Debugger::frameChanged, this, &Ide::showFrame);
	connect(&_debugger, &Debugger::breakpointsChanged, this, &Ide::breakpointsChanged);
	connect(&_debugger, &Debugger::stopped, this, [this]()
	{
		panel()->showPage(panel()->debug());
		QApplication::alert(npp::window());
	});
	connect(&_debugger, &Debugger::stateChanged, this, [this, watched = qint64(0)]() mutable
	{
		// Its keys and the values under the mouse. The filter goes before those of other plugins, such as a language client's.
		const bool isActive = _debugger.isActive();
		if (isActive != _isFilteringTooltips)
		{
			_isFilteringTooltips = isActive;
			for (HWND editor : npp::editors())
			{
				npp::viewportOf(editor)->removeEventFilter(this);
				npp::viewportOf(editor)->installEventFilter(this);
			}
			if (isActive)
				qApp->installEventFilter(this);
			else
				qApp->removeEventFilter(this);
		}
		if (!isActive)
			watched = 0;
		else if (const qint64 process = _debugger.processId(); process && process != watched)
		{
			watched = process;
			panel()->monitor()->addProcess(process, tr("debugged"));
		}
		updateActions();
	});
	connect(&_debugger, &Debugger::ended, this, [this]()
	{
		_marks.setExecution(Place(), true);
		breakpointsChanged();
		if (const std::function<void()> next = std::exchange(_afterDebugging, {}))
			QTimer::singleShot(0, this, next);
	});
}

Ide::~Ide()
{
	_debugger.disconnect(this);
}

QString Ide::settingsPath() const
{
	return npp::pluginsConfigDir() + QStringLiteral("/Golang.json");
}

void Ide::save()
{
	_saveTimer.stop();
	QDir().mkpath(npp::pluginsConfigDir());
	_settings.save(settingsPath());
}

void Ide::start()
{
	_isReady = true;
	for (HWND editor : npp::editors())
		npp::viewportOf(editor)->installEventFilter(this);
	updateProject();
	_marks.refresh();
	breakpointsChanged();
}

void Ide::shutDown()
{
	_isReady = false;
	if (_saveTimer.isActive())
		save();
	_debugger.disconnect(this);
	_afterDebugging = {};
	if (_debugger.isActive())
	{
		qApp->removeEventFilter(this);
		_debugger.endNow();
	}
	delete _testing;
	_testing = nullptr;
	_lintTimer.stop();
	delete _linting;
	_linting = nullptr;
	for (HWND editor : npp::editors())
		npp::viewportOf(editor)->removeEventFilter(this);
	if (_panel)
	{
		_panel->disconnect(this);
		for (RunPage* page : _panel->runs()) // the panel itself is never deleted
		{
			page->disconnect();
			page->reset();
		}
	}
}

void Ide::handleNotification(const SCNotification& notification)
{
	if (!_isReady)
		return;
	if (notification.nmhdr.code == NPPN_BUFFERACTIVATED)
		updateProject();
	else if (notification.nmhdr.code == NPPN_FILESAVED && !_settings.linter.isEmpty())
	{
		const QString path = npp::pathOf(notification.nmhdr.idFrom);
		if (path.endsWith(u".go") && !_folder.isEmpty() && path.startsWith(_folder + u'/'))
		{
			_unlinted.insert(QFileInfo(path).path());
			_lintTimer.start();
		}
	}
	else if (notification.nmhdr.code == NPPN_WORDSTYLESUPDATED || notification.nmhdr.code == NPPN_DARKMODECHANGED)
		_marks.applyTheme();
	_marks.handleNotification(notification);
}

// ---- The project ----

Project& Ide::project()
{
	Project& project = _settings.projects[_folder];
	project.folder = _folder;
	return project;
}

void Ide::updateProject()
{
	const QString path = npp::currentPath();
	if (path.isEmpty() || _debugger.isActive()) // which leads into other projects' code
		return;
	QString folder;
	for (QDir at(QFileInfo(path).path()); folder.isEmpty(); )
	{
		if (QFileInfo(at.filePath(QStringLiteral("go.mod"))).isFile())
			folder = at.path();
		else if (!at.cdUp())
			break;
	}
	if (folder.isEmpty() && path.endsWith(u".go")) // without a module
		folder = QFileInfo(path).path();
	if (folder.isEmpty() || folder == _folder || (!_folder.isEmpty() && isLibrary(folder)))
		return;
	_folder = folder;
	updateConfigurations();
	breakpointsChanged();
}

QString Ide::go()
{
	return findProgram(QStringLiteral("go"), _settings.go, environment());
}

QProcessEnvironment Ide::environment(const Configuration* configuration)
{
	return environmentOf(QProcessEnvironment::systemEnvironment(), project(), configuration);
}

QStringList Ide::goEnv(const QStringList& names)
{
	QProcess ask;
	ask.setProcessEnvironment(environment());
	ask.setWorkingDirectory(_folder);
	ask.start(go(), QStringList{ QStringLiteral("env") } + names);
	if (!ask.waitForFinished(3000))
		return QStringList();
	QStringList values = QString::fromUtf8(ask.readAllStandardOutput()).split(u'\n');
	for (QString& value : values)
		value = pathFromSystem(value);
	return values;
}

QString Ide::relative(const QString& path)
{
	const QString name = QDir(_folder).relativeFilePath(path);
	return (name.isEmpty() || name == u".") ? QStringLiteral(".") : name.startsWith(u"..") ? name : QStringLiteral("./") + name;
}

bool Ide::prepare()
{
	updateProject();
	if (_folder.isEmpty())
	{
		QMessageBox::information(npp::window(), tr("Golang"), tr("Open a file of a Go project first."));
		return false;
	}
	if (go().isEmpty())
	{
		QMessageBox::warning(npp::window(), tr("Golang"), tr("Go is not found. Install it, or choose its program in Plugins > Golang > Settings."));
		return false;
	}
	if (_settings.savesBeforeRun)
		npp::saveGoFiles();
	return true;
}

void Ide::goList(const QStringList& arguments, std::function<void(const QStringList&)> answer)
{
	auto* process = new Process(this);
	auto output = std::make_shared<QString>();
	connect(process, &Process::output, process, [output](const QString& text, bool isError)
	{
		if (!isError)
			*output += text;
	});
	connect(process, &Process::finished, this, [process, output, answer]()
	{
		process->deleteLater();
#ifdef Q_OS_WIN
		output->replace(u'\\', u'/'); // folders and the names of packages
#endif
		answer(output->split(u'\n', Qt::SkipEmptyParts));
	});
	process->start({ go(), QStringList{ QStringLiteral("list"), QStringLiteral("-e") } + arguments, _folder, environment() });
}

// ---- The panel ----

QAction* Ide::action(const QString& text, const QString& tip, std::function<void()> run)
{
	auto* action = new QAction(text, this);
	action->setToolTip(tip);
	if (run)
		connect(action, &QAction::triggered, this, run);
	return action;
}

Panel* Ide::panel()
{
	if (_panel)
		return _panel;

	_runAction = action(tr("Run"), tr("Run (Shift+F10)"), [this]() { run(); });
	_debugAction = action(tr("Debug"), tr("Debug (Shift+F9)"), [this]() { debug(); });
	_stopAction = action(tr("Stop"), tr("Stop the program that is shown, and end it at once when used again (Ctrl+Shift+F2)"), [this]() { stop(); });

	_runAction->setIcon(iconOf(Sign::run));
	_debugAction->setIcon(iconOf(Sign::debug));
	_stopAction->setIcon(iconOf(Sign::stop));

	QAction* testAction = action(tr("Test"), QString(), {});
	auto* testMenu = new QMenu(npp::window());
	testMenu->addAction(tr("Test at Caret"), this, [this]() { runTestAtCaret(); });
	testMenu->addAction(tr("Debug Test at Caret"), this, [this]() { debugTestAtCaret(); });
	testMenu->addSeparator();
	testMenu->addAction(tr("Test Package"), this, [this]() { testPackage(); });
	testMenu->addAction(tr("Test Project"), this, [this]() { testProject(); });
	testAction->setMenu(testMenu);

	QAction* coverageAction = action(tr("Coverage"), QString(), {});
	auto* coverageMenu = new QMenu(npp::window());
	coverageMenu->addAction(tr("Test Project with Coverage"), this, [this]() { coverTests(); });
	coverageMenu->addAction(tr("Run with Coverage"), this, [this]() { runWithCoverage(); });
	coverageAction->setMenu(coverageMenu);

	QAction* profileAction = action(tr("Profile"), QString(), {});
	auto* profileMenu = new QMenu(npp::window());
	profileMenu->setObjectName(QStringLiteral("goProfileMenu"));
	for (const ProfileKind kind : profileKinds)
		profileMenu->addAction(profileName(kind), this, [this, kind]() { runCurrent(Mode::profile, kind); });
	profileAction->setMenu(profileMenu);

	QAction* toolsAction = action(tr("Tools"), QString(), {});
	auto* toolsMenu = new QMenu(npp::window());
	toolsMenu->setObjectName(QStringLiteral("goToolsMenu"));
	fillTools(toolsMenu);
	toolsAction->setMenu(toolsMenu);

	_panel = new Panel(&_debugger, { _runAction, _debugAction, _stopAction, nullptr, testAction, coverageAction, profileAction, nullptr,
		action(tr("Build"), tr("Build all packages of the project"), [this]() { build(); }), toolsAction,
		action(tr("Configurations..."), tr("Programs, arguments and environment"), [this]() { editConfigurations(); }) });
	_panel->dock(_panelCommand, _commandId(_panelCommand));

	connect(_panel, &Panel::placeClicked, this, &Ide::showPlace);
	connect(_panel, &Panel::runStateChanged, this, &Ide::updateActions);
	connect(_panel, &Panel::programStarted, this, [this](const RunPage* page, qint64 process) { panel()->monitor()->addProcess(process, page->name()); });
	connect(_panel->configurations(), &QComboBox::activated, this, [this](int index)
	{
		project().current = (index > 0) ? _panel->configurations()->itemText(index) : QString();
		saveLater();
	});

	DebugView* debugView = _panel->debug();
	connect(debugView, &DebugView::watchesChanged, this, [this](const QStringList& watches)
	{
		project().watches = watches;
		saveLater();
	});
	connect(debugView, &DebugView::breakpointToggled, this, [this](const Place& place, bool isEnabled)
	{
		for (Breakpoint& breakpoint : project().breakpoints)
		{
			if (breakpoint.path == place.path && breakpoint.line == place.line)
				breakpoint.isEnabled = isEnabled;
		}
		QTimer::singleShot(0, this, &Ide::breakpointsChanged); // as it fills the list anew
	});
	connect(debugView, &DebugView::breakpointEdited, this, [this](const Place& place) { editBreakpoint(place.path, place.line); });
	connect(debugView, &DebugView::breakpointRemoved, this, [this](const Place& place) { setBreakpoint(place.path, place.line, false); });
	connect(debugView, &DebugView::runToCaretRequested, this, &Ide::runToCaret);
	connect(debugView, &DebugView::stopRequested, this, [this]() { _debugger.stop(); });
	connect(debugView, &DebugView::restartRequested, this, [this]()
	{
		if (_debugAgain)
			_debugAgain();
		else
			debug();
	});
	connect(debugView, &DebugView::localsChanged, this, [this](const QList<Variable>& locals)
	{
		_marks.setValues(_settings.showsInlineValues ? locals : QList<Variable>());
		if (!_debugger.isPaused())
			_marks.setExecution(Place(), true);
	});

	TestsView* tests = _panel->tests();
	connect(tests, &TestsView::runRequested, this, &Ide::runTests);
	connect(tests, &TestsView::rerunRequested, this, [this]()
	{
		if (_lastTests && prepare())
			test(*_lastTests);
		else if (!_lastTests)
			testProject();
	});
	connect(_panel->problems(), &ProblemsView::inspectRequested, this, &Ide::inspectWith);
	connect(_panel->coverage(), &CoverageView::cleared, this, [this]() { _marks.setCoverage({}); });
	connect(_panel->profile(), &ProfileView::openRequested, this, &Ide::openProfile);
	connect(_panel->profile(), &ProfileView::browserRequested, this, [this](const QString& file)
	{
		runTool(QStringLiteral("pprof"), go(), { QStringLiteral("tool"), QStringLiteral("pprof"), QStringLiteral("-http=localhost:0"), file });
	});
	_panel->monitor()->setDetailsWanted(_settings.hasRuntimeDetails);
	connect(_panel->monitor(), &MonitorView::detailsWantedChanged, this, [this](bool isWanted)
	{
		_settings.hasRuntimeDetails = isWanted;
		saveLater();
	});
	connect(_panel->monitor(), &MonitorView::processPicked, this, [this]()
	{
		ProcessDialog dialog(tr("Watch a Process"), npp::window());
		if (dialog.exec() == QDialog::Accepted && dialog.process())
			panel()->monitor()->addProcess(dialog.process(), dialog.name());
	});
	updateConfigurations();
	breakpointsChanged();
	updateActions();
	return _panel;
}

void Ide::togglePanel()
{
	panel()->toggle();
}

void Ide::updateConfigurations()
{
	if (!_panel)
		return;
	QComboBox* box = _panel->configurations();
	box->clear();
	box->addItem(tr("Current Package"));
	for (const Configuration& configuration : std::as_const(project().configurations))
		box->addItem(configuration.name);
	box->setCurrentIndex(qMax(0, box->findText(project().current)));
	_panel->debug()->setWatches(project().watches);
}

void Ide::updateActions()
{
	if (!_stopAction || !_panel)
		return;
	bool isRunning = _debugger.isActive() || (_testing && _testing->isRunning());
	for (const RunPage* page : _panel->runs())
		isRunning |= page->isRunning();
	_stopAction->setEnabled(isRunning);
}

void Ide::showPlace(const Place& place)
{
	if (npp::open(place.path, place.line, place.column))
		npp::currentEditor()->setFocus();
}

// ---- Running ----

void Ide::withConfiguration(std::function<void(const Configuration&)> go)
{
	if (const Configuration* chosen = project().configuration(project().current))
	{
		go(*chosen);
		return;
	}
	const auto configurationOf = [this](const QString& target)
	{
		Configuration configuration;
		configuration.target = target;
		configuration.name = (target == u".") ? QFileInfo(_folder).fileName() : QFileInfo(target).completeBaseName();
		return configuration;
	};
	const QString path = npp::currentPath();
	if (path.endsWith(u".go") && !isLibrary(QFileInfo(path).path()))
	{
		const QString text = npp::textOf(npp::currentEditor());
		static const QRegularExpression ignored(QStringLiteral("^//go:build\\s+ignore\\s*$"), QRegularExpression::MultilineOption);
		if (packageNameIn(text) == u"main")
		{
			const bool isAlone = !QFileInfo::exists(_folder + QStringLiteral("/go.mod")) || text.contains(ignored);
			go(configurationOf(relative(isAlone ? path : QFileInfo(path).path())));
			return;
		}
	}
	goList({ QStringLiteral("-f"), QStringLiteral("{{if eq .Name \"main\"}}{{.Dir}}{{end}}"), QStringLiteral("./...") }, [this, configurationOf, go](const QStringList& folders)
	{
		QStringList targets;
		for (const QString& folder : folders)
			targets.append(relative(folder));
		QString target = targets.value(0);
		if (targets.isEmpty())
		{
			QMessageBox::information(npp::window(), tr("Golang"), tr("There is no main package in %1 to run.").arg(_folder));
			return;
		}
		if (targets.size() > 1)
		{
			bool isChosen = false;
			target = QInputDialog::getItem(npp::window(), tr("Golang"), tr("Program:"), targets, 0, false, &isChosen);
			if (!isChosen)
				return;
		}
		go(configurationOf(target));
	});
}

void Ide::runCurrent(Mode mode, ProfileKind kind)
{
	if (!prepare())
		return;
	if (mode == Mode::build)
	{
		runTool(QStringLiteral("go build"), go(), QStringList{ QStringLiteral("build") } + splitArguments(project().buildFlags) + QStringList{ QStringLiteral("./...") }, [this](int code, const QString& output)
		{
			panel()->problems()->setProblems(QStringLiteral("go build"), problemsIn(output, QStringLiteral("go build")), { _folder });
			if (code != 0 && panel()->problems()->count())
				panel()->showPage(panel()->problems());
		});
		return;
	}
	withConfiguration([this, mode, kind](const Configuration& configuration) { launch(configuration, mode, kind); });
}

void Ide::launch(const Configuration& configuration, Mode mode, ProfileKind kind)
{
	const auto again = [this, configuration, mode, kind]()
	{
		if (prepare())
			launch(configuration, mode, kind);
	};
	if (mode == Mode::debug && _debugger.isActive())
	{
		_afterDebugging = again;
		_debugger.stop();
		return;
	}
	if (configuration.isRemote())
	{
		if (mode == Mode::debug)
			debugRemote(configuration, again);
		else
			QMessageBox::information(npp::window(), tr("Golang"), tr("%1 is a program on another machine, which can only be debugged.").arg(configuration.name));
		return;
	}
	if (mode == Mode::debug && !_hasDelve)
	{
		withTool(QStringLiteral("dlv"), [this, again](const QString&)
		{
			_hasDelve = true;
			again();
		});
		return;
	}
	_hasDelve = false;
	// The debugger has a page of its own for what the program writes
	RunPage* page = panel()->runPage(mode == Mode::debug ? tr("%1 (build)").arg(configuration.name) : configuration.name);
	if (page->isRunning())
	{
		connect(page->process(), &Process::finished, this, again, static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection));
		const QPointer<Process> process = page->process();
		page->stop();
		QTimer::singleShot(5000, this, [process]()
		{
			if (process)
				process->kill();
		});
		return;
	}
	buildThen(page, configuration, mode, [this, page = QPointer<RunPage>(page), configuration, mode, kind, again](const QString& program)
	{
		if (!page)
			return;
		if (mode != Mode::debug)
		{
			execute(page, configuration, program, mode, kind);
			return;
		}
		Debugger::Target target;
		target.program = program;
		target.arguments = splitArguments(configuration.arguments);
		target.folder = QDir(_folder).absoluteFilePath(configuration.folder);
		target.environment = environment(&configuration);
		debugProgram(target, again);
	});
}

void Ide::buildThen(RunPage* page, const Configuration& configuration, Mode mode, std::function<void(const QString&)> then)
{
	page->reset();
	const QString folder = page->folder();
	const QString program = folder + u'/' + fileNameOf(configuration.name.isEmpty() ? QFileInfo(configuration.target).completeBaseName() : configuration.name) + programSuffix;
	QString target = configuration.target;
	if (!target.startsWith(u'.') && !QDir::isAbsolutePath(target) && QFileInfo::exists(_folder + u'/' + target))
		target.prepend(QStringLiteral("./"));

	QStringList arguments{ QStringLiteral("build"), QStringLiteral("-o"), program };
	arguments += splitArguments(project().buildFlags) + splitArguments(configuration.buildFlags);
	if (configuration.isRace)
		arguments.append(QStringLiteral("-race"));
	if (mode == Mode::debug)
		arguments.append(QStringLiteral("-gcflags=all=-N -l")); // without optimizations, which hide variables
	if (mode == Mode::coverage)
		arguments += { QStringLiteral("-cover"), QStringLiteral("-covermode=atomic") };
	QStringList targets{ target };
	if (mode == Mode::coverage)
	{
		QDir().mkpath(folder + QStringLiteral("/overlay"));
		const QString overlay = coverageOverlay(goEnv({ QStringLiteral("GOROOT") }).value(0), folder + QStringLiteral("/overlay"));
		if (!overlay.isEmpty())
			arguments.append(QStringLiteral("-overlay=") + overlay);
	}
	else if (mode == Mode::profile || (mode == Mode::run && _settings.hasRuntimeDetails))
	{
		const QString path = QDir::cleanPath(QDir(_folder).absoluteFilePath(target));
		QDir().mkpath(folder + QStringLiteral("/overlay"));
		const Instrumentation helper = instrument(configuration.isFile() ? QFileInfo(path).path() : path, configuration.isFile() ? QStringList{ path } : QStringList(), folder + QStringLiteral("/overlay"));
		if (!helper.overlay.isEmpty())
		{
			arguments.append(QStringLiteral("-overlay=") + helper.overlay);
			if (configuration.isFile())
				targets.append(helper.helper);
		}
		else if (mode == Mode::profile)
		{
			page->console()->text()->add(helper.error + u'\n', OutputText::Kind::error);
			return;
		}
	}
	page->run({ go(), arguments + targets, _folder, environment(&configuration) }, false, [this, page, program, then](int code, const QString& output)
	{
		panel()->problems()->setProblems(QStringLiteral("go build"), problemsIn(output, QStringLiteral("go build")), { _folder });
		if (code == 0 && QFileInfo::exists(program))
			then(program);
		else if (code == 0)
			page->console()->text()->add(tr("This is not a program, as its package is not main.\n"), OutputText::Kind::error);
		else if (panel()->problems()->count())
			panel()->showPage(panel()->problems());
	});
}

void Ide::execute(RunPage* page, const Configuration& configuration, const QString& program, Mode mode, ProfileKind kind)
{
	const QString own = page->folder();
	const QString folder = QDir::cleanPath(QDir(_folder).absoluteFilePath(configuration.folder));
	QProcessEnvironment variables = environment(&configuration);
	page->console()->text()->setFolders({ folder, _folder });

	const QString profile = own + QStringLiteral("/profile");
	const QString counters = own + QStringLiteral("/coverage");
	if (mode == Mode::profile || mode == Mode::coverage)
	{
		static constexpr const char* names[] = { "cpu", "memory", "block", "mutex", "trace" };
		variables.insert(QString::fromUtf16(profileFileVariable), profile);
		variables.insert(QString::fromUtf16(profileKindVariable), QString::fromLatin1(names[static_cast<int>(kind)]));
		// A signal ends the program before it could write anything, so it is asked to do that first
		page->beforeStop = [page, profile](const std::function<void()>& goOn)
		{
			QFile ask(profile + QStringLiteral(".ask"));
			const bool isAsked = ask.open(QIODevice::WriteOnly);
			auto* timer = new QTimer(page->process());
			connect(timer, &QTimer::timeout, page, [timer, profile, goOn, left = isAsked ? 60 : 0]() mutable
			{
				if (--left > 0 && !QFileInfo::exists(profile))
					return;
				timer->deleteLater();
				timer->stop();
				goOn();
			});
			timer->start(50);
		};
	}
	if (mode == Mode::coverage)
	{
		QDir().mkpath(counters);
		variables.insert(QStringLiteral("GOCOVERDIR"), counters);
	}
	StatisticsPipe* pipe = nullptr;
	if (mode == Mode::run && _settings.hasRuntimeDetails)
	{
		const QString path = own + QStringLiteral("/statistics");
		pipe = new StatisticsPipe(path, page);
		if (pipe->isOpen())
			variables.insert(QString::fromUtf16(statisticsVariable), pipe->name());
		connect(pipe, &StatisticsPipe::told, page, [this, page](const RuntimeDetails& details)
		{
			if (page->isRunning())
				panel()->monitor()->addDetails(page->process()->id(), details);
		});
	}

	const QString title = configuration.name;
	page->run({ program, splitArguments(configuration.arguments), folder, variables }, true, [this, page, pipe, mode, kind, profile, counters, own, title](int, const QString&)
	{
		delete pipe;
		if (mode == Mode::profile)
		{
			if (!QFileInfo::exists(profile))
			{
				page->console()->text()->add(tr("There is no profile, as the program ended without returning from main(). os.Exit and log.Fatal do that. Use Stop while it runs, or let main() return.\n"), OutputText::Kind::error);
				return;
			}
			if (!_profiles)
				_profiles = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/npp-go-XXXXXX"));
			const QString kept = _profiles->filePath(QStringLiteral("%1-%2.pprof").arg(fileNameOf(title)).arg(++_profileNumber));
			QFile::rename(profile, kept);
			if (kind == ProfileKind::trace)
				runTool(QStringLiteral("trace"), go(), { QStringLiteral("tool"), QStringLiteral("trace"), kept });
			else
				showProfile(QStringLiteral("%1, %2").arg(title, profileName(kind)), kept);
		}
		else if (mode == Mode::coverage)
		{
			auto* convert = new Process(this);
			const QString text = own + QStringLiteral("/coverage.txt");
			connect(convert, &Process::finished, this, [this, convert, text]()
			{
				convert->deleteLater();
				showCoverage(contentOf(text));
			});
			convert->start({ go(), { QStringLiteral("tool"), QStringLiteral("covdata"), QStringLiteral("textfmt"), QStringLiteral("-i=") + counters, QStringLiteral("-o=") + text }, _folder, environment() });
		}
	});
}

void Ide::stop()
{
	const bool isDebugShown = _panel && _panel->page() == _panel->debug();
	const bool areTestsShown = _panel && _panel->page() == _panel->tests();
	const bool isTesting = _testing && _testing->isRunning();
	if (_debugger.isActive() && isDebugShown)
		_debugger.stop();
	else if (isTesting && areTestsShown)
		_testing->stop();
	else if (_panel && _panel->currentRun() && _panel->currentRun()->isRunning())
		_panel->currentRun()->stop();
	else if (_debugger.isActive())
		_debugger.stop();
	else if (isTesting)
		_testing->stop();
	else if (_panel)
	{
		for (RunPage* page : _panel->runs())
		{
			if (page->isRunning())
			{
				page->stop();
				break;
			}
		}
	}
}

void Ide::profile()
{
	QMenu menu(npp::window());
	for (const ProfileKind kind : profileKinds)
		menu.addAction(tr("%1 of the Program").arg(profileName(kind)), this, [this, kind]() { runCurrent(Mode::profile, kind); });
	if (const std::optional<Runnable> runnable = runnableAtCaret(); runnable && !runnable->isMain())
	{
		menu.addSeparator();
		for (const ProfileKind kind : profileKinds)
		{
			menu.addAction(tr("%1 of %2").arg(profileName(kind), runnable->name), this, [this, kind, runnable]()
			{
				if (!prepare())
					return;
				const QString package = relative(QFileInfo(npp::currentPath()).path());
				test({ runnable->name, { package }, u'^' + runnable->name + u'$', runnable->isBenchmark(), false, kind });
			});
		}
	}
	menu.addSeparator();
	menu.addAction(tr("Open a Profile..."), this, &Ide::openProfile);
	menu.exec(QCursor::pos());
}

// ---- Tools ----

void Ide::withTool(const QString& name, std::function<void(const QString&)> then)
{
	const QString chosen = (name == u"dlv") ? _settings.delve : QString();
	const auto find = [this, name, chosen]()
	{
		QString program = findProgram(name, chosen, environment());
		if (program.isEmpty()) // it may be where go env -w has it
		{
			const QStringList folders = goEnv({ QStringLiteral("GOBIN"), QStringLiteral("GOPATH") });
			QProcessEnvironment variables;
			variables.insert(QStringLiteral("GOBIN"), folders.value(0));
			variables.insert(QStringLiteral("GOPATH"), folders.value(1));
			program = findProgram(name, chosen, variables);
		}
		return program;
	};
	if (const QString program = find(); !program.isEmpty())
	{
		then(program);
		return;
	}
	const auto tool = std::find_if(std::begin(tools), std::end(tools), [&name](const Tool& one) { return name == QLatin1String(one.name); });
	if (tool == std::end(tools))
		return;
	const QString package = QString::fromLatin1(tool->package);
	QMessageBox question(QMessageBox::Question, tr("Golang"), tr("%1, is not installed.\n\nInstall it with Go now? It is downloaded and built by:\ngo install %2").arg(tr(tool->what), package), QMessageBox::Cancel, npp::window());
	QPushButton* install = question.addButton(tr("Install"), QMessageBox::AcceptRole);
	question.exec();
	if (question.clickedButton() != static_cast<QAbstractButton*>(install))
		return;
	RunPage* page = panel()->runPage(tr("install %1").arg(name));
	page->reset();
	// For this machine and the user, whatever the project is built for
	page->run({ go(), { QStringLiteral("install"), package }, QDir::homePath(), QProcessEnvironment::systemEnvironment() }, false, [page, find, then](int code, const QString&)
	{
		const QString program = find();
		if (code == 0 && !program.isEmpty())
			then(program);
		else
			page->console()->text()->add(tr("It could not be installed.\n"), OutputText::Kind::error);
	});
}

RunPage* Ide::runTool(const QString& name, const QString& program, const QStringList& arguments, std::function<void(int, const QString&)> finished)
{
	RunPage* page = panel()->runPage(name);
	page->reset();
	page->console()->text()->setFolders({ _folder });
	page->run({ program, arguments, _folder, environment() }, false, [page, finished](int code, const QString& output)
	{
		if (code == 0)
			page->console()->text()->add(tr("Done\n"), OutputText::Kind::message);
		if (finished)
			finished(code, output);
	});
	return page;
}

void Ide::inspectWith(const QString& tool)
{
	if (!prepare())
		return;
	const auto inspect = [this, tool](const QString& program, const QStringList& arguments)
	{
		runTool(tool, program, arguments, [this, tool](int code, const QString& output)
		{
			// golangci-lint shows the code after each problem, which is not part of it
			const QList<Problem> problems = problemsIn(output, tool, tool != u"golangci-lint");
			if (code != 0 && problems.isEmpty())
				return; // its output tells why
			panel()->problems()->setProblems(tool, problems, { _folder });
			panel()->showPage(panel()->problems());
			noteProblems(tool, _folder, problems);
		});
	};
	if (tool == u"go vet")
		inspect(go(), QStringList{ QStringLiteral("vet") } + splitArguments(project().buildFlags) + QStringList{ QStringLiteral("./...") });
	else
		withTool(tool, [inspect, tool](const QString& program)
		{
			inspect(program, (tool == u"golangci-lint") ? QStringList{ QStringLiteral("run"), QStringLiteral("--color=never") } : QStringList{ QStringLiteral("./...") });
		});
}

void Ide::noteProblems(const QString& tool, const QString& folder, const QList<Problem>& problems)
{
	for (auto file = _problems.begin(); file != _problems.end();)
	{
		if (file.key().startsWith(folder + u'/'))
			file->removeIf([&tool](const Problem& problem) { return problem.tool == tool; });
		file = file->isEmpty() ? _problems.erase(file) : std::next(file);
	}
	for (const Problem& problem : problems)
	{
		const QString path = resolvePath(problem.path, { _folder });
		// What gopls finds too is shown by the Language Client
		static const QRegularExpression known(QStringLiteral("\\((?:govet|staticcheck|gosimple|stylecheck|typecheck)\\)$"));
		const bool isKnown = (tool == u"go vet" || tool == u"staticcheck" || known.match(problem.message).hasMatch()) && npp::hasLanguageServer(path);
		if (path.isEmpty() || isKnown)
			continue;
		Problem noted = problem;
		noted.path = path;
		_problems[path].append(noted);
	}
	_marks.setProblems(_problems);
}

// In the background, and silently where the linter is not installed
void Ide::lint()
{
	if (_linting) // what was saved meanwhile comes next
		return;
	const auto next = _unlinted.cbegin();
	if (next == _unlinted.cend())
		return;
	const QString folder = *next;
	_unlinted.erase(next);
	const QString tool = _settings.linter;
	const QString program = findProgram(tool, QString(), environment());
	if (program.isEmpty() || go().isEmpty() || !folder.startsWith(_folder) || (tool == u"staticcheck" && npp::hasLanguageServer(npp::currentPath())))
	{
		_unlinted.clear();
		return;
	}
	QStringList arguments;
	if (tool == u"golangci-lint")
		arguments = { QStringLiteral("run"), QStringLiteral("--color=never"), QStringLiteral("--allow-parallel-runners") };
	arguments.append(relative(folder));
	_linting = new Process(this);
	auto output = std::make_shared<QString>();
	connect(_linting, &Process::output, this, [output](const QString& text, bool) { *output += text; });
	connect(_linting, &Process::finished, this, [this, output, tool, folder](int code, const QString&)
	{
		_linting->deleteLater();
		_linting = nullptr;
		const QList<Problem> problems = problemsIn(*output, tool, tool != u"golangci-lint");
		if (code == 0 || !problems.isEmpty()) // or else it could not check, such as when there is an error
		{
			noteProblems(tool, folder, problems);
			if (_panel && (_panel->problems()->count() == 0 || _panel->problems()->title() == tool))
			{
				QList<Problem> all;
				for (const QList<Problem>& some : std::as_const(_problems))
				{
					for (const Problem& problem : some)
					{
						if (problem.tool == tool)
							all.append(problem);
					}
				}
				std::sort(all.begin(), all.end(), [](const Problem& a, const Problem& b) { return std::tie(a.path, a.line) < std::tie(b.path, b.line); });
				_panel->problems()->setProblems(tool, all, { _folder });
			}
		}
		lint();
	});
	_linting->start({ program, arguments, _folder, environment() });
}

bool Ide::showProblemAt(HWND editor, const QPoint& point, const QPoint& global)
{
	const LRESULT position = npp::sci(editor, SCI_POSITIONFROMPOINTCLOSE, static_cast<WPARAM>(point.x()), point.y());
	const std::optional<Problem> problem = (position < 0) ? std::nullopt : _marks.problemAt(editor, position);
	if (problem)
		QToolTip::showText(global, QStringLiteral("%1<br><i>%2</i>").arg(problem->message.toHtmlEscaped().replace(u'\n', QStringLiteral("<br>")), problem->tool), npp::viewportOf(editor));
	return problem.has_value();
}

void Ide::fillTools(QMenu* menu)
{
	const auto add = [this, menu](const QString& text, const QStringList& arguments)
	{
		menu->addAction(text, this, [this, arguments]()
		{
			if (prepare())
				runTool(QStringLiteral("go ") + arguments.first(), go(), arguments);
		});
	};
	const auto addAsking = [this, menu](const QString& text, const QString& question, const QStringList& arguments)
	{
		menu->addAction(text, this, [this, text, question, arguments]()
		{
			const QString more = QInputDialog::getText(npp::window(), QString(text).remove(QStringLiteral("...")), question).trimmed();
			if (!more.isEmpty() && prepare())
			{
				const QStringList all = arguments + splitArguments(more);
				runTool(QStringLiteral("go ") + all.first(), go(), all);
			}
		});
	};
	add(tr("Format All (go fmt)"), { QStringLiteral("fmt"), QStringLiteral("./...") });
	add(tr("Generate (go generate)"), { QStringLiteral("generate"), QStringLiteral("./...") });
	add(tr("Modernize (go fix)"), { QStringLiteral("fix"), QStringLiteral("./...") });
	menu->addSeparator();
	add(tr("Tidy Modules (go mod tidy)"), { QStringLiteral("mod"), QStringLiteral("tidy") });
	add(tr("Download Modules (go mod download)"), { QStringLiteral("mod"), QStringLiteral("download") });
	add(tr("Verify Modules (go mod verify)"), { QStringLiteral("mod"), QStringLiteral("verify") });
	add(tr("List Updates of Modules"), { QStringLiteral("list"), QStringLiteral("-m"), QStringLiteral("-u"), QStringLiteral("all") });
	addAsking(tr("Get a Module..."), tr("Module, such as golang.org/x/text@latest:"), { QStringLiteral("get") });
	menu->addSeparator();
	for (const char* tool : { "go vet", "staticcheck", "golangci-lint", "govulncheck" })
		menu->addAction(tr("Inspect with %1").arg(QString::fromLatin1(tool)), this, [this, tool]() { inspectWith(QString::fromLatin1(tool)); });
	menu->addSeparator();
	menu->addAction(tr("Build Program as File..."), this, [this]()
	{
		if (!prepare())
			return;
		withConfiguration([this](const Configuration& configuration)
		{
			if (configuration.isRemote())
				return;
			const QString path = QFileDialog::getSaveFileName(npp::window(), tr("Build Program"), _folder + u'/' + fileNameOf(configuration.name) + programSuffix);
			if (path.isEmpty())
				return;
			RunPage* page = panel()->runPage(QStringLiteral("go build"));
			page->reset();
			page->run({ go(), QStringList{ QStringLiteral("build"), QStringLiteral("-o"), path } + splitArguments(project().buildFlags) + splitArguments(configuration.buildFlags) + QStringList{ configuration.target },
				_folder, environment(&configuration) }, false, [page, path](int code, const QString&)
			{
				if (code == 0)
					page->console()->text()->add(tr("Built %1\n").arg(path), OutputText::Kind::message);
			});
		});
	});
	add(tr("Show Environment (go env)"), { QStringLiteral("env") });
	addAsking(tr("Documentation..."), tr("Package or symbol, such as net/http.Client:"), { QStringLiteral("doc") });
	addAsking(tr("Other Go Command..."), QStringLiteral("go "), {});
}

void Ide::showTools()
{
	QMenu menu(npp::window());
	fillTools(&menu);
	menu.exec(QCursor::pos());
}

// ---- Tests ----

std::optional<Runnable> Ide::runnableAtCaret() const
{
	HWND editor = npp::currentEditor();
	const QString path = npp::currentPath();
	if (!path.endsWith(u".go"))
		return std::nullopt;
	const int line = npp::caretLine(editor);
	for (const Runnable& runnable : runnablesIn(npp::textOf(editor), path.endsWith(u"_test.go")))
	{
		if (line >= runnable.line && line <= runnable.endLine)
			return runnable;
	}
	return std::nullopt;
}

void Ide::testAtCaret(bool isDebug)
{
	if (!prepare())
		return;
	const QString path = npp::currentPath();
	const std::optional<Runnable> runnable = path.endsWith(u"_test.go") ? runnableAtCaret() : std::nullopt;
	if (isDebug)
		debugTest(QFileInfo(path).path(), runnable ? u'^' + runnable->name + u'$' : QString(), runnable && runnable->isBenchmark());
	else if (runnable)
		test({ runnable->name, { relative(QFileInfo(path).path()) }, u'^' + runnable->name + u'$', runnable->isBenchmark(), false, std::nullopt });
	else
		testPackage();
}

void Ide::testPackage()
{
	if (!prepare())
		return;
	const QString path = npp::currentPath();
	const QString package = path.endsWith(u".go") ? relative(QFileInfo(path).path()) : QStringLiteral(".");
	test({ package, { package }, QString(), false, false, std::nullopt });
}

void Ide::testProject()
{
	if (prepare())
		test({ QFileInfo(_folder).fileName(), { QStringLiteral("./...") }, QString(), false, false, std::nullopt });
}

void Ide::coverTests()
{
	if (prepare())
		test({ QFileInfo(_folder).fileName(), { QStringLiteral("./...") }, QString(), false, true, std::nullopt });
}

void Ide::runTests(const QList<TestsView::Test>& tests, bool isDebug)
{
	if (tests.isEmpty() || !prepare())
		return;
	if (isDebug)
	{
		const TestsView::Test one = tests.first();
		goList({ QStringLiteral("-f"), QStringLiteral("{{.Dir}}"), one.package }, [this, one](const QStringList& folders)
		{
			if (!folders.isEmpty())
				debugTest(folders.first(), one.name.isEmpty() ? QString() : testPattern(one.name), one.name.startsWith(u"Benchmark"));
		});
		return;
	}
	TestRun run;
	QStringList names;
	bool isAll = false;
	for (const TestsView::Test& one : tests)
	{
		if (!run.packages.contains(one.package))
			run.packages.append(one.package);
		names.append(one.name);
		isAll |= one.name.isEmpty();
	}
	run.title = (tests.size() == 1) ? (isAll ? run.packages.first() : names.first()) : tr("Failed tests");
	if (!isAll)
	{
		if (tests.size() == 1)
			run.pattern = testPattern(names.first());
		else
		{
			names.removeDuplicates();
			run.pattern = QStringLiteral("^(%1)$").arg(names.join(u'|'));
		}
		run.isBenchmark = std::all_of(names.cbegin(), names.cend(), [](const QString& name) { return name.startsWith(u"Benchmark"); });
	}
	test(run);
}

void Ide::test(const TestRun& run)
{
	_lastTests = run;
	delete _testing;
	_testing = new Process(this);
	_testFolder = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/npp-go-XXXXXX"));
	TestsView* view = panel()->tests();
	view->start(run.title);
	panel()->showPage(view);

	QStringList arguments{ QStringLiteral("test"), QStringLiteral("-json") };
	arguments += splitArguments(project().buildFlags) + splitArguments(project().testFlags);
	if (run.isBenchmark)
		arguments += { QStringLiteral("-run=^$"), QStringLiteral("-bench=") + run.pattern, QStringLiteral("-benchmem") };
	else if (!run.pattern.isEmpty())
		arguments.append(QStringLiteral("-run=") + run.pattern);
	const QString coverage = _testFolder->filePath(QStringLiteral("coverage"));
	if (run.hasCoverage)
		arguments.append(QStringLiteral("-coverprofile=") + coverage);
	QString profile;
	if (run.profile)
	{
		if (!_profiles)
			_profiles = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/npp-go-XXXXXX"));
		profile = _profiles->filePath(QStringLiteral("%1-%2.pprof").arg(fileNameOf(run.title)).arg(++_profileNumber));
		// With profiles Go leaves the test's program, which would be in the project
		arguments += { testProfileFlag(*run.profile) + u'=' + profile, QStringLiteral("-o=") + _testFolder->filePath(QStringLiteral("test")) };
	}
	arguments += run.packages;

	goList(QStringList{ QStringLiteral("-find"), QStringLiteral("-f"), QStringLiteral("{{.ImportPath}}\t{{.Dir}}") } + run.packages, [this](const QStringList& lines)
	{
		QHash<QString, QString> folders;
		for (const QString& line : lines)
			folders.insert(line.section(u'\t', 0, 0), line.section(u'\t', 1));
		panel()->tests()->setPackageFolders(folders);
	});

	struct State { QString rest; QString build; };
	auto state = std::make_shared<State>();
	const auto take = [view, state](const QString& line)
	{
		const std::optional<TestEvent> event = testEventOf(line.toUtf8());
		if (!event)
		{
			view->addText(line + u'\n', false);
			return;
		}
		if (event->action == TestEvent::Action::buildOutput)
			state->build += event->output;
		view->add(*event);
	};
	connect(_testing, &Process::output, this, [view, state, take](const QString& text, bool isError)
	{
		if (isError)
		{
			state->build += text;
			view->addText(text, true);
			return;
		}
		state->rest += text;
		qsizetype start = 0;
		for (qsizetype end; (end = state->rest.indexOf(u'\n', start)) >= 0; start = end + 1)
			take(state->rest.mid(start, end - start));
		state->rest.remove(0, start);
	});
	connect(_testing, &Process::finished, this, [this, view, state, take, run, coverage, profile](int, const QString& how)
	{
		if (!state->rest.isEmpty())
			take(state->rest);
		view->finish(how);
		updateActions();
		const QList<Problem> problems = problemsIn(state->build, QStringLiteral("go test"));
		if (!problems.isEmpty())
			panel()->problems()->setProblems(QStringLiteral("go test"), problems, { _folder });
		if (run.hasCoverage && QFileInfo(coverage).size() > 0)
			showCoverage(contentOf(coverage));
		if (run.profile && QFileInfo(profile).size() > 0)
		{
			if (*run.profile == ProfileKind::trace)
				runTool(QStringLiteral("trace"), go(), { QStringLiteral("tool"), QStringLiteral("trace"), profile });
			else
				showProfile(QStringLiteral("%1, %2").arg(run.title, profileName(*run.profile)), profile);
		}
	});
	_testing->start({ go(), arguments, _folder, environment() });
	updateActions();
}

void Ide::debugTest(const QString& folder, const QString& pattern, bool isBenchmark)
{
	const auto again = [this, folder, pattern, isBenchmark]()
	{
		if (prepare())
			debugTest(folder, pattern, isBenchmark);
	};
	if (_debugger.isActive())
	{
		_afterDebugging = again;
		_debugger.stop();
		return;
	}
	if (!_hasDelve)
	{
		withTool(QStringLiteral("dlv"), [this, again](const QString&)
		{
			_hasDelve = true;
			again();
		});
		return;
	}
	_hasDelve = false;
	RunPage* page = panel()->runPage(tr("%1 (build)").arg(QFileInfo(folder).fileName() + QStringLiteral(".test")));
	page->reset();
	const QString program = page->folder() + u'/' + fileNameOf(QFileInfo(folder).fileName()) + QStringLiteral(".test") + programSuffix;
	const QStringList arguments = QStringList{ QStringLiteral("test"), QStringLiteral("-c"), QStringLiteral("-o"), program, QStringLiteral("-gcflags=all=-N -l") }
		+ splitArguments(project().buildFlags) + QStringList{ relative(folder) };
	page->run({ go(), arguments, _folder, environment() }, false, [this, page, program, folder, pattern, isBenchmark, again](int code, const QString& output)
	{
		panel()->problems()->setProblems(QStringLiteral("go test"), problemsIn(output, QStringLiteral("go test")), { _folder });
		if (code != 0 || !QFileInfo::exists(program))
		{
			if (panel()->problems()->count())
				panel()->showPage(panel()->problems());
			else if (code == 0)
				page->console()->text()->add(tr("There are no tests in this package.\n"), OutputText::Kind::error);
			return;
		}
		Debugger::Target target;
		target.program = program;
		target.arguments = { QStringLiteral("-test.v"), QStringLiteral("-test.run=") + (isBenchmark ? QStringLiteral("^$") : pattern) };
		if (isBenchmark)
			target.arguments.append(QStringLiteral("-test.bench=") + pattern);
		target.folder = folder;
		target.environment = environment();
		debugProgram(target, again);
	});
}

void Ide::showRunnableMenu(const QString& path, const Runnable& runnable)
{
	QMenu menu(npp::window());
	const QString folder = QFileInfo(path).path();
	if (runnable.isMain())
	{
		// The one that was clicked, whatever is chosen in the panel
		const auto start = [this, path, folder](Mode mode, ProfileKind kind)
		{
			if (!prepare())
				return;
			const bool isAlone = !QFileInfo::exists(_folder + QStringLiteral("/go.mod"));
			const QString target = relative(isAlone ? path : folder);
			for (const Configuration& known : std::as_const(project().configurations))
			{
				if (QDir::cleanPath(known.target) == QDir::cleanPath(target))
				{
					launch(Configuration(known), mode, kind);
					return;
				}
			}
			Configuration configuration;
			configuration.target = target;
			configuration.name = (target == u".") ? QFileInfo(_folder).fileName() : QFileInfo(target).completeBaseName();
			launch(configuration, mode, kind);
		};
		menu.addAction(tr("Run"), this, [start]() { start(Mode::run, ProfileKind::cpu); });
		menu.addAction(tr("Debug"), this, [start]() { start(Mode::debug, ProfileKind::cpu); });
		menu.addAction(tr("Run with Coverage"), this, [start]() { start(Mode::coverage, ProfileKind::cpu); });
		menu.addAction(tr("Profile CPU"), this, [start]() { start(Mode::profile, ProfileKind::cpu); });
		menu.addAction(tr("Profile Memory"), this, [start]() { start(Mode::profile, ProfileKind::memory); });
	}
	else
	{
		const auto start = [this, folder, runnable](bool hasCoverage, std::optional<ProfileKind> kind)
		{
			if (prepare())
				test({ runnable.name, { relative(folder) }, u'^' + runnable.name + u'$', runnable.isBenchmark(), hasCoverage, kind });
		};
		menu.addAction(tr("Run %1").arg(runnable.name), this, [start]() { start(false, std::nullopt); });
		menu.addAction(tr("Debug %1").arg(runnable.name), this, [this, folder, runnable]()
		{
			if (prepare())
				debugTest(folder, u'^' + runnable.name + u'$', runnable.isBenchmark());
		});
		menu.addAction(tr("Run with Coverage"), this, [start]() { start(true, std::nullopt); });
		menu.addAction(tr("Profile CPU"), this, [start]() { start(false, ProfileKind::cpu); });
		menu.addAction(tr("Profile Memory"), this, [start]() { start(false, ProfileKind::memory); });
	}
	menu.addSeparator();
	menu.addAction(tr("Set Breakpoint"), this, [this, path, runnable]() { setBreakpoint(path, runnable.line + 1, true); });
	menu.exec(QCursor::pos());
}

// ---- Coverage and profiles ----

void Ide::showCoverage(const QByteArray& profile)
{
	const Coverage coverage = coverageIn(profile);
	QStringList packages;
	for (const QString& name : coverage.keys())
		packages.append(name.section(u'/', 0, -2));
	packages.removeDuplicates();
	if (packages.isEmpty())
		packages.append(QStringLiteral("."));
	goList(QStringList{ QStringLiteral("-find"), QStringLiteral("-f"), QStringLiteral("{{.ImportPath}}\t{{.Dir}}") } + packages, [this, coverage](const QStringList& lines)
	{
		QHash<QString, QString> folders;
		for (const QString& line : lines)
			folders.insert(line.section(u'\t', 0, 0), line.section(u'\t', 1));
		Coverage byPath;
		QHash<QString, QMap<int, FileCoverage::Line>> marks;
		for (auto file = coverage.cbegin(); file != coverage.cend(); ++file)
		{
			const QString folder = folders.value(file.key().section(u'/', 0, -2));
			const QString path = resolvePath(file.key().section(u'/', -1), { folder, _folder });
			if (path.isEmpty()) // the helper's
				continue;
			byPath.insert(path, *file);
			marks.insert(path, file->lines());
		}
		panel()->coverage()->setCoverage(byPath);
		_marks.setCoverage(marks);
		panel()->showPage(panel()->coverage());
	});
}

void Ide::showProfile(const QString& title, const QString& file)
{
	panel()->showPage(panel()->profile());
	panel()->profile()->setMessage(tr("Reading the profile..."));
	if (!_profiles)
		_profiles = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/npp-go-XXXXXX"));
	QProcessEnvironment variables = environment();
	variables.insert(QStringLiteral("PPROF_TMPDIR"), _profiles->path());
	auto* read = new Process(this);
	struct Output { QString text; QString errors; };
	auto output = std::make_shared<Output>();
	connect(read, &Process::output, this, [output](const QString& text, bool isError) { (isError ? output->errors : output->text) += text; });
	connect(read, &Process::finished, this, [this, read, output, title, file](int code, const QString&)
	{
		read->deleteLater();
		Profile profile = profileIn(output->text);
		if (code != 0 || profile.types.isEmpty())
		{
			panel()->profile()->setMessage(tr("The profile cannot be read: %1").arg(output->errors.trimmed().section(u'\n', -1)));
			return;
		}
		// The program's own main() is called by the helper's under another name
		for (ProfileFrame& frame : profile.frames)
		{
			if (frame.function == u"main.main" && frame.file.endsWith(u"npp_go_helper.go"))
				frame.function.clear();
			else if (frame.function.startsWith(u"main.nppProgramMain"))
				frame.function.replace(QStringLiteral("nppProgramMain"), QStringLiteral("main"));
		}
		// What it did itself is not the program's
		profile.samples.removeIf([&profile](const ProfileSample& sample)
		{
			return std::any_of(sample.frames.cbegin(), sample.frames.cend(), [&profile](int index) { return profile.frames[index].function.startsWith(u"main.nppHelper"); });
		});
		for (ProfileSample& sample : profile.samples)
			sample.frames.removeIf([&profile](int index) { return profile.frames[index].function.isEmpty(); });
		QFile mod(_folder + QStringLiteral("/go.mod"));
		const QString module = mod.open(QIODevice::ReadOnly) ? moduleNameIn(QString::fromUtf8(mod.readAll())) : QString();
		panel()->profile()->setProfile(title, file, profile, module);
	});
	read->start({ go(), { QStringLiteral("tool"), QStringLiteral("pprof"), QStringLiteral("-raw"), file }, _folder, variables });
}

void Ide::openProfile()
{
	bool isGiven = false;
	const QString from = QInputDialog::getText(npp::window(), tr("Open a Profile"),
		tr("A file, or the address of a program that serves net/http/pprof:"), QLineEdit::Normal, QStringLiteral("http://localhost:6060/debug/pprof/profile?seconds=10"), &isGiven).trimmed();
	if (!isGiven || from.isEmpty() || !prepare())
		return;
	showProfile(QFileInfo(from).fileName(), from);
}

// ---- Debugging ----

void Ide::debug()
{
	runCurrent(Mode::debug);
}

void Ide::debugProgram(const Debugger::Target& target, std::function<void()> again)
{
	withTool(QStringLiteral("dlv"), [this, target, again](const QString& delve) { startDebugging(delve, target, again); });
}

void Ide::startDebugging(const QString& delve, const Debugger::Target& target, std::function<void()> again)
{
	if (_debugger.isActive())
		return;
	_debugAgain = again;
	panel()->debug()->start();
	panel()->debug()->console()->text()->setFolders({ target.folder, _folder });
	_debugger.setBreakpoints(project().breakpoints);
	panel()->showPage(panel()->debug());
	_debugger.start(delve, target, _settings);
}

void Ide::debugRemote(const Configuration& configuration, std::function<void()> again)
{
	const QUrl address(QStringLiteral("tcp://") + configuration.remote);
	Debugger::Target target;
	target.kind = Debugger::Target::Kind::remote;
	target.host = address.host();
	target.port = static_cast<quint16>(address.port(2345));
	target.ssh = configuration.ssh;
	target.isEnding = configuration.isEndingRemote;
	target.folder = _folder;
	if (target.host.isEmpty())
	{
		QMessageBox::warning(npp::window(), tr("Golang"), tr("%1 is no address such as 127.0.0.1:2345.").arg(configuration.remote));
		return;
	}
	// What the files there are matched with. Delve itself is only needed there.
	const QStringList folders = goEnv({ QStringLiteral("GOROOT"), QStringLiteral("GOMODCACHE") });
	target.goRoot = folders.value(0);
	target.moduleCache = folders.value(1);
	goList({ QStringLiteral("-f"), QStringLiteral("{{$d := .Dir}}{{range .GoFiles}}{{$d}}/{{.}}\n{{end}}"), QStringLiteral("./...") }, [this, target, again](const QStringList& files) mutable
	{
		for (const QString& file : files)
			target.projectFiles.append(QDir(_folder).relativeFilePath(file));
		startDebugging(QString(), target, again);
	});
}

void Ide::attach()
{
	if (!prepare())
		return;
	ProcessDialog dialog(tr("Debug a Running Program"), npp::window());
	if (dialog.exec() != QDialog::Accepted || !dialog.process())
		return;
	Debugger::Target target;
	target.kind = Debugger::Target::Kind::process;
	target.process = dialog.process();
	target.folder = _folder;
	target.environment = environment();
	const auto start = [this, target]() { debugProgram(target, {}); };
	if (_debugger.isActive())
	{
		_afterDebugging = start;
		_debugger.stop();
	}
	else
		start();
}

void Ide::openCore()
{
	if (!prepare() || _debugger.isActive())
		return;
	Debugger::Target target;
	target.kind = Debugger::Target::Kind::core;
	target.folder = _folder;
	target.environment = environment();
	target.core = QFileDialog::getOpenFileName(npp::window(), tr("Core Dump"), _folder);
	if (target.core.isEmpty())
		return;
	target.program = QFileDialog::getOpenFileName(npp::window(), tr("The Program That It Is Of"), _folder);
	if (!target.program.isEmpty())
		debugProgram(target, {});
}

void Ide::showFrame()
{
	const Frame frame = _debugger.frames().value(_debugger.frame());
	if (!_debugger.isPaused() || !frame.place.isValid() || !npp::open(frame.place.path, frame.place.line))
	{
		_marks.setExecution(Place(), true);
		return;
	}
	_marks.setExecution(frame.place, _debugger.frame() == 0);
	// The panel may just have been shown, and takes its place from the editor after this
	QTimer::singleShot(50, this, [this, line = frame.place.line]()
	{
		HWND editor = npp::currentEditor();
		if (_debugger.isPaused() && npp::caretLine(editor) == line - 1)
			npp::sci(editor, SCI_SCROLLCARET);
	});
}

void Ide::runToCaret()
{
	const QString path = npp::currentPath();
	if (path.endsWith(u".go"))
		_debugger.runTo(path, npp::caretLine(npp::currentEditor()) + 1);
}

void Ide::evaluate()
{
	if (!_debugger.isPaused())
		return;
	HWND editor = npp::currentEditor();
	panel()->showPage(panel()->debug());
	panel()->debug()->evaluate(npp::expressionAt(editor, npp::sci(editor, SCI_GETCURRENTPOS)));
}

void Ide::watch()
{
	HWND editor = npp::currentEditor();
	const QString expression = npp::expressionAt(editor, npp::sci(editor, SCI_GETCURRENTPOS));
	panel()->showPage(panel()->debug());
	panel()->debug()->addWatch(expression);
}

void Ide::toggleBreakpoint()
{
	const QString path = npp::currentPath();
	if (!path.endsWith(u".go"))
		return;
	updateProject();
	const int line = npp::caretLine(npp::currentEditor()) + 1;
	const QList<Breakpoint>& breakpoints = project().breakpoints;
	setBreakpoint(path, line, std::none_of(breakpoints.cbegin(), breakpoints.cend(), [&](const Breakpoint& one) { return one.path == path && one.line == line; }));
}

void Ide::setBreakpoint(const QString& path, int line, bool isSet)
{
	QList<Breakpoint>& breakpoints = project().breakpoints;
	breakpoints.removeIf([&](const Breakpoint& one) { return one.path == path && one.line == line; });
	if (isSet)
	{
		Breakpoint breakpoint;
		breakpoint.path = path;
		breakpoint.line = line;
		breakpoints.append(breakpoint);
	}
	breakpointsChanged();
}

void Ide::breakpointsChanged()
{
	if (_folder.isEmpty())
		return;
	QList<Breakpoint>& breakpoints = project().breakpoints;
	std::sort(breakpoints.begin(), breakpoints.end(), [](const Breakpoint& a, const Breakpoint& b) { return std::tie(a.path, a.line) < std::tie(b.path, b.line); });
	_debugger.setBreakpoints(breakpoints);
	QHash<QString, QList<EditorMarks::ShownBreakpoint>> shown;
	using Look = EditorMarks::ShownBreakpoint::Look;
	for (const Breakpoint& breakpoint : std::as_const(breakpoints))
	{
		const bool isActive = breakpoint.isEnabled && (!_debugger.isActive() || _debugger.isVerified(breakpoint.path, breakpoint.line));
		shown[breakpoint.path].append({ breakpoint.line, !isActive ? Look::inactive : breakpoint.isPlain() ? Look::plain : Look::conditional });
	}
	_marks.setBreakpoints(shown);
	if (_panel)
		_panel->debug()->setBreakpoints(breakpoints, _folder);
	saveLater();
}

void Ide::editBreakpoint(const QString& path, int line)
{
	Breakpoint breakpoint;
	breakpoint.path = path;
	breakpoint.line = line;
	for (const Breakpoint& one : std::as_const(project().breakpoints))
	{
		if (one.path == path && one.line == line)
			breakpoint = one;
	}
	BreakpointDialog dialog(breakpoint, npp::window());
	if (dialog.exec() != QDialog::Accepted)
		return;
	QList<Breakpoint>& breakpoints = project().breakpoints;
	breakpoints.removeIf([&](const Breakpoint& one) { return one.path == path && one.line == line; });
	breakpoints.append(dialog.breakpoint());
	breakpointsChanged();
}

void Ide::editBreakpointAtCaret()
{
	if (const QString path = npp::currentPath(); path.endsWith(u".go"))
	{
		updateProject();
		editBreakpoint(path, npp::caretLine(npp::currentEditor()) + 1);
	}
}

void Ide::showMarginMenu(const QString& path, int line)
{
	QMenu menu(npp::window());
	const QList<Breakpoint>& breakpoints = project().breakpoints;
	const auto found = std::find_if(breakpoints.cbegin(), breakpoints.cend(), [&](const Breakpoint& one) { return one.path == path && one.line == line; });
	if (found == breakpoints.cend())
	{
		menu.addAction(tr("Set Breakpoint"), this, [this, path, line]() { setBreakpoint(path, line, true); });
		menu.addAction(tr("Set Breakpoint with Condition..."), this, [this, path, line]() { editBreakpoint(path, line); });
	}
	else
	{
		const bool isEnabled = found->isEnabled;
		menu.addAction(tr("Edit Breakpoint..."), this, [this, path, line]() { editBreakpoint(path, line); });
		menu.addAction(isEnabled ? tr("Disable Breakpoint") : tr("Enable Breakpoint"), this, [this, path, line, isEnabled]()
		{
			for (Breakpoint& one : project().breakpoints)
			{
				if (one.path == path && one.line == line)
					one.isEnabled = !isEnabled;
			}
			breakpointsChanged();
		});
		menu.addAction(tr("Remove Breakpoint"), this, [this, path, line]() { setBreakpoint(path, line, false); });
	}
	if (_debugger.isPaused())
	{
		menu.addSeparator();
		menu.addAction(tr("Run to Here"), this, [this, path, line]() { _debugger.runTo(path, line); });
	}
	menu.exec(QCursor::pos());
}

bool Ide::showValueAt(HWND editor, const QPoint& point, const QPoint& global)
{
	if (!_debugger.isPaused() || !npp::pathIn(editor).endsWith(u".go"))
		return false;
	const LRESULT position = npp::sci(editor, SCI_POSITIONFROMPOINTCLOSE, static_cast<WPARAM>(point.x()), point.y());
	const QString expression = (position < 0) ? QString() : npp::expressionAt(editor, position);
	if (expression.isEmpty())
		return false;
	const QPointer<QWidget> viewport = npp::viewportOf(editor);
	_debugger.evaluate(expression, QStringLiteral("hover"), [this, viewport, expression, point, global](bool isValid, const Variable& variable)
	{
		if (!viewport)
			return;
		if (isValid)
		{
			QToolTip::showText(global, QStringLiteral("<b>%1</b> = %2<br><i>%3</i>").arg(expression.toHtmlEscaped(), variable.value.left(1500).toHtmlEscaped(), variable.type.toHtmlEscaped()), viewport);
			return;
		}
		// Not a value, so others may have something to tell about it
		_passesTooltip = true;
		QHelpEvent event(QEvent::ToolTip, point, global);
		QCoreApplication::sendEvent(viewport, &event);
		_passesTooltip = false;
	});
	return true;
}

bool Ide::eventFilter(QObject* watched, QEvent* event)
{
	switch (event->type())
	{
		case QEvent::ToolTip:
			if (!_passesTooltip)
			{
				for (HWND editor : npp::editors())
				{
					const auto* help = static_cast<QHelpEvent*>(event);
					if (watched == npp::viewportOf(editor) && showValueAt(editor, help->pos(), help->globalPos()))
						return true;
					if (watched == npp::viewportOf(editor))
						showProblemAt(editor, help->pos(), help->globalPos()); // beside what the Language Client tells of it
				}
			}
			break;
		// F7 and F8 are steps while a program is debugged, as in GoLand, and Notepad++'s own otherwise
		case QEvent::ShortcutOverride:
		case QEvent::KeyPress:
		{
			const auto* key = static_cast<QKeyEvent*>(event);
			if (!_debugger.isActive())
				break;
			if ((key->key() != Qt::Key_F7 && key->key() != Qt::Key_F8) || key->modifiers() != Qt::NoModifier || QApplication::activeModalWidget() || QApplication::activePopupWidget())
				break;
			if (QWidget* focused = QApplication::focusWidget(); focused && focused->inherits("Konsole::TerminalDisplay"))
				break; // a program in the Terminal may use them
			if (event->type() == QEvent::ShortcutOverride)
				event->accept();
			else if (key->key() == Qt::Key_F7)
				_debugger.stepInto();
			else
				_debugger.stepOver();
			return true;
		}
		default:
			break;
	}
	return QObject::eventFilter(watched, event);
}

// ---- Settings ----

void Ide::editConfigurations()
{
	updateProject();
	if (_folder.isEmpty())
	{
		QMessageBox::information(npp::window(), tr("Golang"), tr("Open a file of a Go project first."));
		return;
	}
	const auto show = [this](const QStringList& folders)
	{
		QStringList targets;
		for (const QString& folder : folders)
			targets.append(relative(folder));
		Project edited = project();
		QString selected = edited.current;
		if (edited.configurations.isEmpty() && !targets.isEmpty()) // one to begin with
		{
			const QString current = relative(QFileInfo(npp::currentPath()).path());
			Configuration configuration;
			configuration.target = targets.contains(current) ? current : targets.first();
			configuration.name = (configuration.target == u".") ? QFileInfo(_folder).fileName() : QFileInfo(configuration.target).completeBaseName();
			edited.configurations.append(configuration);
			selected = configuration.name;
		}
		ConfigurationsDialog dialog(edited, targets, selected, npp::window());
		if (dialog.exec() != QDialog::Accepted)
			return;
		const Project changed = dialog.project();
		Project& project = this->project();
		project.configurations = changed.configurations;
		project.environment = changed.environment;
		project.buildFlags = changed.buildFlags;
		project.testFlags = changed.testFlags;
		project.current = dialog.selected();
		updateConfigurations();
		save();
	};
	if (go().isEmpty())
		show({});
	else
		goList({ QStringLiteral("-f"), QStringLiteral("{{if eq .Name \"main\"}}{{.Dir}}{{end}}"), QStringLiteral("./...") }, show);
}

void Ide::editSettings()
{
	SettingsDialog dialog(_settings, npp::window());
	if (dialog.exec() != QDialog::Accepted)
		return;
	dialog.apply(_settings);
	if (_panel)
		_panel->monitor()->setDetailsWanted(_settings.hasRuntimeDetails);
	save();
}

}
