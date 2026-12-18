#include "TerminalPanel.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QSplitter>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

#include "Docking.h"
#include "dockingResource.h"

#include "Npp.h"
#include "SettingsDialog.h"

namespace terminal
{

TerminalPanel::TerminalPanel()
{
	_settings.load(settingsPath());

	// The terminal library looks for its colour schemes where it was installed, which an AppImage moves
	wchar_t module[4096]{};
	::GetModuleFileName(nullptr, module, 4096);
	const QString schemes = QDir::cleanPath(QFileInfo(QString::fromWCharArray(module)).path() + QStringLiteral("/../../../../share/qtermwidget6/color-schemes"));
	if (schemes != u"/usr/share/qtermwidget6/color-schemes" && QFileInfo(schemes).isDir())
		QTermWidget::addCustomColorSchemeDir(schemes);

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	_tabs = new QTabWidget(this);
	_tabs->setObjectName(QStringLiteral("terminalTabs"));
	_tabs->setDocumentMode(true);
	_tabs->setTabsClosable(true);
	_tabs->setMovable(true);
	_tabs->setElideMode(Qt::ElideMiddle);
	layout->addWidget(_tabs);

	auto* add = new QToolButton(_tabs);
	add->setText(QStringLiteral("+"));
	add->setToolTip(tr("New Tab (Ctrl+Shift+T)"));
	add->setAutoRaise(true);
	_tabs->setCornerWidget(add, Qt::TopRightCorner);
	connect(add, &QToolButton::clicked, this, [this]() { addTab(startFolder()); });
	connect(_tabs, &QTabWidget::tabCloseRequested, this, &TerminalPanel::closeTab);
	connect(_tabs, &QTabWidget::currentChanged, this, [this]()
	{
		if (TerminalView* terminal = current(); terminal && _tabs->isVisible())
			terminal->setFocus();
	});
}

QString TerminalPanel::settingsPath() const
{
	return npp::pluginsConfigDir() + QStringLiteral("/Terminal.json");
}

void TerminalPanel::dock(int commandIndex, int commandId)
{
	_commandId = commandId;
	_title = tr("Terminal").toStdWString();
	_moduleName = L"Terminal.so";
	setWindowTitle(tr("Terminal"));

	DockedWidgetData data;
	data.hClient = this;
	data.pszName = _title.c_str();
	data.dlgID = commandIndex;
	data.uMask = DWS_DF_CONT_BOTTOM;
	data.pszModuleName = _moduleName.c_str();
	npp::send(NPPM_DMMREGASDCKDLG, 0, reinterpret_cast<LPARAM>(&data));
}

void TerminalPanel::setShown(bool isShown)
{
	npp::send(isShown ? NPPM_DMMSHOW : NPPM_DMMHIDE, 0, reinterpret_cast<LPARAM>(static_cast<HWND>(this)));
	npp::send(NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(_commandId), isShown);
	_isShown = isShown;
}

bool TerminalPanel::event(QEvent* event)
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

void TerminalPanel::setReady()
{
	if (_isReady)
		return;
	_isReady = true;

	// Its key can be changed in the Shortcut Mapper, so the action is asked for it each time
	const auto* plugins = reinterpret_cast<QMenu*>(npp::send(NPPM_GETMENUHANDLE, NPPPLUGINMENU));
	if (plugins)
	{
		for (QAction* action : plugins->findChildren<QAction*>())
		{
			if (action->data().toInt() == _commandId)
				_toggleAction = action;
		}
		for (const QAction* plugin : plugins->actions())
		{
			for (QAction* action : plugin->menu() ? plugin->menu()->actions() : QList<QAction*>())
			{
				if (action->data().toInt() == _commandId)
					_toggleAction = action;
			}
		}
	}
	for (TerminalView* terminal : findChildren<TerminalView*>())
		terminal->setToggleAction(_toggleAction);
	if (_isShown && _tabs->count() == 0) // at the start, where the editor keeps the focus
	{
		addTab(startFolder());
		npp::currentEditor()->setFocus();
	}
}

void TerminalPanel::shutDown()
{
	_isReady = false;
	_tabs->disconnect(this);
	while (QWidget* page = _tabs->widget(0))
	{
		for (TerminalView* terminal : terminalsOf(page))
			terminal->disconnect(this);
		_tabs->removeTab(0);
		delete page; // the shells hear that their terminal is gone
	}
}

void TerminalPanel::toggle()
{
	if (!_isReady) // brought back at the start
		setShown(true);
	else if (!_isShown || !current() || !current()->focusProxy()->hasFocus())
		showTerminal();
	else
	{
		setShown(false);
		npp::currentEditor()->setFocus();
	}
}

void TerminalPanel::showTerminal()
{
	setShown(true);
	if (_tabs->count() == 0)
		addTab(startFolder());
	if (TerminalView* terminal = current())
		terminal->setFocus();
}

// ---- The terminals ----

QString TerminalPanel::startFolder() const
{
	const QString folder = _settings.startsInDocumentFolder ? npp::documentFolder() : QString();
	return folder.isEmpty() ? QDir::homePath() : folder;
}

QList<TerminalView*> TerminalPanel::terminalsOf(const QWidget* page) const
{
	return page ? page->findChildren<TerminalView*>() : QList<TerminalView*>();
}

TerminalView* TerminalPanel::current() const
{
	const QList<TerminalView*> terminals = terminalsOf(_tabs->currentWidget());
	return terminals.contains(_last) ? _last.data() : terminals.value(0);
}

TerminalView* TerminalPanel::createTerminal(const QString& folder)
{
	auto* terminal = new TerminalView(_settings, folder);
	terminal->setToggleAction(_toggleAction);
	terminal->apply(_settings, schemeFor());
	connect(terminal, &QTermWidget::termGetFocus, this, [this, terminal]()
	{
		_last = terminal;
		updateTitles();
	});
	connect(terminal, &QTermWidget::titleChanged, this, &TerminalPanel::updateTitles);
	// Not from within its own signal, as this deletes it
	connect(terminal, &QTermWidget::finished, this, [this, terminal]() { remove(terminal); }, Qt::QueuedConnection);
	connect(terminal, &TerminalView::closeRequested, this, [this, terminal]()
	{
		if (confirmClosing({ terminal }))
			remove(terminal);
	}, Qt::QueuedConnection);
	connect(terminal, &TerminalView::newTabRequested, this, [this, terminal]() { addTab(terminal->workingDirectory()); });
	connect(terminal, &TerminalView::splitRequested, this, &TerminalPanel::split);
	connect(terminal, &TerminalView::nextTerminalRequested, this, &TerminalPanel::nextTerminal);
	connect(terminal, &TerminalView::nextTabRequested, this, [this](int step)
	{
		_tabs->setCurrentIndex((_tabs->currentIndex() + step + _tabs->count()) % _tabs->count());
	});
	connect(terminal, &TerminalView::settingsRequested, this, &TerminalPanel::editSettings);
	return terminal;
}

TerminalView* TerminalPanel::addTab(const QString& folder)
{
	TerminalView* terminal = createTerminal(folder);
	auto* page = new QSplitter(Qt::Horizontal);
	page->setChildrenCollapsible(false);
	page->addWidget(terminal);
	_tabs->setCurrentIndex(_tabs->addTab(page, terminal->name()));
	terminal->start();
	terminal->setFocus();
	updateTitles();
	return terminal;
}

void TerminalPanel::split(Qt::Orientation orientation)
{
	TerminalView* old = current();
	auto* parent = old ? qobject_cast<QSplitter*>(old->parentWidget()) : nullptr;
	if (!parent)
	{
		showTerminal();
		return;
	}

	if (!_isShown)
		setShown(true);
	TerminalView* terminal = createTerminal(old->workingDirectory());
	if (parent->orientation() != orientation && parent->count() == 1)
		parent->setOrientation(orientation);
	const int index = parent->indexOf(old);
	if (parent->orientation() == orientation)
	{
		// The two share the place that the one had
		QList<int> sizes = parent->sizes();
		sizes[index] /= 2;
		sizes.insert(index + 1, sizes[index]);
		parent->insertWidget(index + 1, terminal);
		parent->setSizes(sizes);
	}
	else
	{
		const QList<int> sizes = parent->sizes();
		auto* inner = new QSplitter(orientation);
		inner->setChildrenCollapsible(false);
		parent->insertWidget(index, inner);
		inner->addWidget(old);
		inner->addWidget(terminal);
		inner->setSizes({ 1000, 1000 });
		parent->setSizes(sizes);
	}
	terminal->start();
	terminal->setFocus();
}

void TerminalPanel::nextTerminal()
{
	const QList<TerminalView*> terminals = terminalsOf(_tabs->currentWidget());
	if (!terminals.isEmpty())
		terminals[(terminals.indexOf(current()) + 1) % terminals.size()]->setFocus();
}

bool TerminalPanel::confirmClosing(const QList<TerminalView*>& terminals)
{
	QStringList programs;
	for (TerminalView* terminal : terminals)
	{
		if (const QString program = terminal->runningProgram(); !program.isEmpty())
			programs.append(program);
	}
	return programs.isEmpty() || QMessageBox::question(npp::window(), tr("Terminal"),
		tr("%1 is still running. Close the terminal anyway?").arg(programs.join(QStringLiteral(", ")))) == QMessageBox::Yes;
}

void TerminalPanel::closeCurrent()
{
	if (TerminalView* terminal = current(); terminal && confirmClosing({ terminal }))
		remove(terminal);
}

void TerminalPanel::closeTab(int index)
{
	const QPointer<QWidget> page = _tabs->widget(index);
	const QList<TerminalView*> terminals = terminalsOf(page);
	if (!confirmClosing(terminals) || !page)
		return;
	for (TerminalView* terminal : terminalsOf(page)) // a shell may have ended while the question was open
		remove(terminal);
}

void TerminalPanel::remove(TerminalView* terminal)
{
	QWidget* page = nullptr;
	for (int i = 0; i < _tabs->count(); ++i)
	{
		if (terminalsOf(_tabs->widget(i)).contains(terminal))
			page = _tabs->widget(i);
	}
	if (!page) // removed already, as a shell that was closed ends too
		return;

	const bool hadFocus = terminal->focusProxy()->hasFocus();
	terminal->disconnect(this);
	QWidget* splitter = terminal->parentWidget();
	terminal->hide();
	terminal->setParent(nullptr);
	terminal->deleteLater();
	while (splitter != page && qobject_cast<QSplitter*>(splitter)->count() == 0)
	{
		QWidget* empty = splitter;
		splitter = splitter->parentWidget();
		empty->setParent(nullptr);
		empty->deleteLater();
	}

	if (terminalsOf(page).isEmpty())
	{
		_tabs->removeTab(_tabs->indexOf(page));
		page->deleteLater();
	}
	if (_tabs->count() == 0)
	{
		setShown(false);
		npp::currentEditor()->setFocus();
	}
	else if (hadFocus)
		current()->setFocus();
	updateTitles();
}

void TerminalPanel::updateTitles()
{
	for (int i = 0; i < _tabs->count(); ++i)
	{
		const QList<TerminalView*> terminals = terminalsOf(_tabs->widget(i));
		TerminalView* terminal = terminals.contains(_last) ? _last.data() : terminals.value(0);
		if (!terminal)
			continue;
		QString name = terminal->name();
		_tabs->setTabToolTip(i, name);
		if (name.size() > 40)
			name = u'\u2026' + name.right(39);
		if (terminals.size() > 1)
			name += QStringLiteral(" (%1)").arg(terminals.size());
		_tabs->setTabText(i, name.replace(u'&', QStringLiteral("&&")));
	}
}

// ---- Looks ----

// A scheme with the editor's colours as a file, which is how the terminal library takes one. It keeps a scheme by its
// name, so each has one of its own.
QString TerminalPanel::schemeFor() const
{
	if (!_settings.colorScheme.isEmpty() && QTermWidget::availableColorSchemes().contains(_settings.colorScheme))
		return _settings.colorScheme;

	const QColor background = npp::editorBackground();
	const QColor foreground = npp::editorForeground();
	const bool isDark = background.lightness() < 128;
	// Black, red, green, yellow, blue, magenta, cyan and white, and then the bright ones
	static constexpr QRgb darkColors[] = { 0x3b4048, 0xe06c75, 0x98c379, 0xe5c07b, 0x61afef, 0xc678dd, 0x56b6c2, 0xc8ccd4,
		0x7f8794, 0xff7b86, 0xb1e18b, 0xffd98c, 0x7cc3ff, 0xe090f5, 0x6bd5e1, 0xffffff };
	static constexpr QRgb lightColors[] = { 0x2e3436, 0xc01c28, 0x1e7b34, 0x8f6400, 0x1a5fb4, 0x8b3a9c, 0x0e7780, 0x9a9996,
		0x5e6468, 0xd9303c, 0x26913f, 0xa87600, 0x2f76cf, 0xa34fb5, 0x12909b, 0xc9c8c5 };
	const QRgb* colors = isDark ? darkColors : lightColors;

	QByteArray content = "[General]\nDescription=Notepad++\nOpacity=1\n";
	const auto add = [&content](const QByteArray& name, const QColor& color)
	{
		content += "\n[" + name + "]\nColor=" + QByteArray::number(color.red()) + ',' + QByteArray::number(color.green()) + ',' + QByteArray::number(color.blue()) + '\n';
	};
	for (const char* suffix : { "", "Intense", "Faint" })
	{
		add(QByteArray("Background") + suffix, background);
		add(QByteArray("Foreground") + suffix, foreground);
		const int offset = (qstrcmp(suffix, "Intense") == 0) ? 8 : 0;
		for (int i = 0; i < 8; ++i)
			add("Color" + QByteArray::number(i) + suffix, QColor(colors[i + offset]));
	}
	const QString path = _themes.filePath(QStringLiteral("notepad-%1.colorscheme").arg(
		QString::fromLatin1(QCryptographicHash::hash(content, QCryptographicHash::Sha1).toHex().left(12))));
	if (!QFileInfo::exists(path))
	{
		QFile file(path);
		if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size())
			return QString();
	}
	return path;
}

void TerminalPanel::applyTheme()
{
	const QString scheme = schemeFor();
	for (TerminalView* terminal : findChildren<TerminalView*>())
		terminal->setColorScheme(scheme);
}

void TerminalPanel::editSettings()
{
	SettingsDialog dialog(_settings, npp::window());
	if (dialog.exec() != QDialog::Accepted)
		return;
	_settings = dialog.settings();
	QDir().mkpath(npp::pluginsConfigDir());
	if (!_settings.save(settingsPath()))
		QMessageBox::warning(npp::window(), tr("Terminal"), tr("The settings cannot be saved in %1").arg(settingsPath()));
	const QString scheme = schemeFor();
	for (TerminalView* terminal : findChildren<TerminalView*>())
		terminal->apply(_settings, scheme);
}

}
