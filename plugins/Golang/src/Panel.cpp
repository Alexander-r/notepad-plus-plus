#include "Panel.h"

#include <QAction>
#include <QComboBox>
#include <QFile>
#include <QHBoxLayout>
#include <QMenu>
#include <QMessageBox>
#ifdef Q_OS_WIN
#include <QLocalSocket>
#include <QUuid>
#else
#include <QSocketNotifier>
#endif
#include <QTabBar>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#ifndef Q_OS_WIN
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "Docking.h"
#include "dockingResource.h"

#include "DebugView.h"
#include "Monitor.h"
#include "Npp.h"
#include "ProfileView.h"
#include "Views.h"

namespace golang
{

// ---- What the helper tells ----

#ifdef Q_OS_WIN
StatisticsPipe::StatisticsPipe(const QString&, QObject* parent) : QObject(parent)
{
	_server.setSocketOptions(QLocalServer::UserAccessOption);
	if (!_server.listen(QStringLiteral("npp-go-statistics-") + QUuid::createUuid().toString(QUuid::WithoutBraces)))
		return;
	_name = _server.fullServerName();
	connect(&_server, &QLocalServer::newConnection, this, [this]()
	{
		QLocalSocket* socket = _server.nextPendingConnection();
		connect(socket, &QLocalSocket::readyRead, this, [this, socket]() { add(socket->readAll()); });
		connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
	});
}

StatisticsPipe::~StatisticsPipe() = default;
#else
StatisticsPipe::StatisticsPipe(const QString& path, QObject* parent) : QObject(parent)
{
	const QByteArray name = QFile::encodeName(path);
	if (::mkfifo(name.constData(), 0600) != 0)
		return;
	// For writing too, as it would be at its end before the program opens it
	_file = ::open(name.constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (_file < 0)
		return;
	_name = path;
	_notifier = new QSocketNotifier(_file, QSocketNotifier::Read, this);
	connect(_notifier, &QSocketNotifier::activated, this, &StatisticsPipe::read);
}

StatisticsPipe::~StatisticsPipe()
{
	delete _notifier;
	if (_file >= 0)
		::close(_file);
}

void StatisticsPipe::read()
{
	char bytes[4096];
	const ssize_t size = ::read(_file, bytes, sizeof(bytes));
	if (size > 0)
		add(QByteArray(bytes, size));
}
#endif

void StatisticsPipe::add(const QByteArray& bytes)
{
	_buffer.append(bytes);
	const qsizetype end = _buffer.lastIndexOf('\n');
	if (end < 0)
		return;
	const QList<QByteArray> fields = _buffer.left(end).split('\n').last().split(' ');
	_buffer.remove(0, end + 1);
	if (fields.size() >= 3)
		emit told({ fields[0].toDouble(), fields[1].toDouble(), fields[2].toDouble() });
}

// ---- A run ----

RunPage::RunPage(const QString& name, QWidget* parent) : QWidget(parent), _name(name)
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	_console = new ConsoleView(this);
	layout->addWidget(_console);
	connect(_console, &ConsoleView::entered, this, [this](const QString& line)
	{
		if (isRunning())
			_process->write(line.toUtf8() + '\n');
	});
	connect(_console, &ConsoleView::endOfInput, this, [this]()
	{
		if (isRunning())
			_process->closeInput();
	});
}

QString RunPage::folder()
{
	if (!_folder)
		_folder = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/npp-go-XXXXXX"));
	return _folder->path();
}

void RunPage::reset()
{
	++_number;
	delete _process;
	_process = nullptr;
	_folder.reset();
	_isFinishing = false;
	beforeStop = {};
	_console->text()->clearAll();
	emit stateChanged();
}

void RunPage::run(const Process::Command& command, bool isProgram, Finished finished)
{
	delete _process;
	_process = new Process(this);
	const int number = ++_number; // as the end of one before may still be told
	_output.clear();
	_console->text()->add(command.text() + u'\n', OutputText::Kind::message);
	connect(_process, &Process::output, this, [this, isProgram](const QString& text, bool isError)
	{
		if (!isProgram) // a tool's is looked through for problems, while a program may write without end
			_output += text;
		_console->text()->add(text, isError && isProgram ? OutputText::Kind::error : OutputText::Kind::output);
	});
	connect(_process, &Process::started, this, [this, isProgram]()
	{
		emit stateChanged();
		if (isProgram)
			emit programStarted(_process->id());
	});
	connect(_process, &Process::finished, this, [this, number, isProgram, finished](int code, const QString& how)
	{
		if (number != _number)
			return;
		_console->setRunning(false);
		if (isProgram || code != 0)
			_console->text()->add(QStringLiteral("\n%1\n").arg(how), OutputText::Kind::message);
		emit stateChanged();
		if (finished) // which may start the next one
		{
			const QString output = _output;
			finished(code, output);
		}
	}, Qt::QueuedConnection);
	_console->setRunning(isProgram);
	_process->start(command);
}

void RunPage::stop()
{
	if (!isRunning())
		return;
	if (beforeStop && !_isFinishing)
	{
		_isFinishing = true;
		beforeStop([this]()
		{
			if (isRunning())
				_process->stop();
		});
	}
	else
		_process->stop();
}

// ---- The panel ----

Panel::Panel(Debugger* debugger, const QList<QAction*>& actions)
{
	setObjectName(QStringLiteral("goPanel"));
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	_tools = new QToolBar(this);
	_tools->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	_tools->setIconSize(QSize(16, 16));
	layout->addWidget(_tools);
	_configurations = new QComboBox(_tools);
	_configurations->setObjectName(QStringLiteral("goConfigurationChoice"));
	_configurations->setMinimumContentsLength(16);
	_configurations->setSizeAdjustPolicy(QComboBox::AdjustToContents);
	_configurations->setToolTip(tr("What is run, debugged and profiled"));
	_tools->addWidget(_configurations);
	for (QAction* action : actions)
	{
		if (!action)
		{
			_tools->addSeparator();
			continue;
		}
		_tools->addAction(action);
		if (action->menu())
		{
			if (auto* button = qobject_cast<QToolButton*>(_tools->widgetForAction(action)))
				button->setPopupMode(QToolButton::InstantPopup);
		}
	}

	_pages = new QTabWidget(this);
	_pages->setObjectName(QStringLiteral("goPages"));
	_pages->setDocumentMode(true);
	layout->addWidget(_pages, 1);
	_runs = new QTabWidget(_pages);
	_runs->setObjectName(QStringLiteral("goRuns"));
	_runs->setDocumentMode(true);
	_runs->setTabsClosable(true);
	_runs->setTabPosition(QTabWidget::South);
	_pages->addTab(_runs, tr("Run"));
	_debug = new DebugView(debugger, _pages);
	_pages->addTab(_debug, tr("Debug"));
	_tests = new TestsView(_pages);
	_pages->addTab(_tests, tr("Tests"));
	_problems = new ProblemsView(_pages);
	_pages->addTab(_problems, tr("Problems"));
	_coverage = new CoverageView(_pages);
	_pages->addTab(_coverage, tr("Coverage"));
	_profile = new ProfileView(_pages);
	_pages->addTab(_profile, tr("Profile"));
	_monitor = new MonitorView(_pages);
	_pages->addTab(_monitor, tr("Monitor"));

	connect(_runs, &QTabWidget::tabCloseRequested, this, &Panel::closeRun);
	connect(_runs, &QTabWidget::currentChanged, this, &Panel::runStateChanged);
	connect(_pages, &QTabWidget::currentChanged, this, &Panel::runStateChanged);
	connect(_debug, &DebugView::placeClicked, this, &Panel::placeClicked);
	connect(_tests, &TestsView::placeClicked, this, &Panel::placeClicked);
	connect(_problems, &ProblemsView::placeClicked, this, &Panel::placeClicked);
	connect(_coverage, &CoverageView::placeClicked, this, &Panel::placeClicked);
	connect(_profile, &ProfileView::placeClicked, this, &Panel::placeClicked);
}

void Panel::dock(int commandIndex, int commandId)
{
	_commandId = commandId;
	_title = tr("Golang").toStdWString();
	_moduleName = L"Golang.so";
	setWindowTitle(tr("Golang"));
	DockedWidgetData data;
	data.hClient = this;
	data.pszName = _title.c_str();
	data.dlgID = commandIndex;
	data.uMask = DWS_DF_CONT_BOTTOM;
	data.pszModuleName = _moduleName.c_str();
	npp::send(NPPM_DMMREGASDCKDLG, 0, reinterpret_cast<LPARAM>(&data));
}

void Panel::setShown(bool isShown)
{
	npp::send(isShown ? NPPM_DMMSHOW : NPPM_DMMHIDE, 0, reinterpret_cast<LPARAM>(static_cast<HWND>(this)));
	npp::send(NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(_commandId), isShown);
	_isShown = isShown;
}

void Panel::toggle()
{
	setShown(!_isShown);
}

bool Panel::event(QEvent* event)
{
	if (event->type() == NppMessageEvent::eventType)
	{
		const auto* message = static_cast<NppMessageEvent*>(event);
		if (message->message == WM_NOTIFY && LOWORD(reinterpret_cast<const NMHDR*>(message->lParam)->code) == DMN_CLOSE)
		{
			npp::send(NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(_commandId), FALSE);
			_isShown = false;
		}
		return true;
	}
	return QWidget::event(event);
}

void Panel::showPage(QWidget* page)
{
	if (!_isShown)
		setShown(true);
	if (auto* run = qobject_cast<RunPage*>(page))
	{
		_runs->setCurrentWidget(run);
		page = _runs;
	}
	_pages->setCurrentWidget(page);
}

QList<RunPage*> Panel::runs() const
{
	QList<RunPage*> pages;
	for (int i = 0; i < _runs->count(); ++i)
		pages.append(static_cast<RunPage*>(_runs->widget(i)));
	return pages;
}

RunPage* Panel::currentRun() const
{
	return static_cast<RunPage*>(_runs->currentWidget());
}

RunPage* Panel::runPage(const QString& name)
{
	RunPage* page = nullptr;
	for (RunPage* one : runs())
	{
		if (one->name() == name)
			page = one;
	}
	if (!page)
	{
		page = new RunPage(name, _runs);
		_runs->addTab(page, name);
		connect(page, &RunPage::stateChanged, this, &Panel::updateRuns);
		connect(page, &RunPage::programStarted, this, [this, page](qint64 process) { emit programStarted(page, process); });
		connect(page->console()->text(), &OutputText::placeClicked, this, &Panel::placeClicked);
	}
	showPage(page);
	return page;
}

void Panel::updateRuns()
{
	for (int i = 0; i < _runs->count(); ++i)
	{
		const auto* page = static_cast<const RunPage*>(_runs->widget(i));
		QString name = page->name();
		name.replace(u'&', QStringLiteral("&&"));
		_runs->setTabText(i, page->isRunning() ? QStringLiteral("\u25b6 ") + name : name);
	}
	emit runStateChanged();
}

void Panel::closeRun(int index)
{
	const QPointer<RunPage> page = static_cast<RunPage*>(_runs->widget(index));
	if (page->isRunning() && QMessageBox::question(npp::window(), tr("Golang"), tr("%1 is still running. End it?").arg(page->name())) != QMessageBox::Yes)
		return;
	if (!page)
		return;
	_runs->removeTab(_runs->indexOf(page));
	page->deleteLater(); // which ends what runs
	emit runStateChanged();
}

}
