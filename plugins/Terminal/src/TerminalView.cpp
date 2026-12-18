#include "TerminalView.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QProcess>
#include <QRegularExpression>
#include <QUrl>

#include "Npp.h"

namespace terminal
{

TerminalView::TerminalView(const Settings& settings, const QString& folder, QWidget* parent) : QTermWidget(0, parent)
{
	if (!settings.shell.isEmpty())
		setShellProgram(settings.shell);
	else if (const QString own = qEnvironmentVariable("SHELL"); !own.isEmpty())
		setShellProgram(own);
	setArgs(QProcess::splitCommand(settings.arguments));
	setWorkingDirectory(folder);
	setEnvironment({ QStringLiteral("TERM=xterm-256color"), QStringLiteral("COLORTERM=truecolor"), QStringLiteral("TERM_PROGRAM=notepad++") });
	setScrollBarPosition(QTermWidget::ScrollBarRight);
	setTerminalSizeHint(false);
	setFlowControlEnabled(false); // Ctrl+S would stop the output, which is a riddle to who does not know it
	setAutoClose(true);

	QWidget* display = focusProxy();
	display->installEventFilter(this);
	connect(this, &QTermWidget::urlActivated, this, [this](const QUrl& url, bool isFromMenu)
	{
		if (isFromMenu || QApplication::keyboardModifiers().testFlag(Qt::ControlModifier))
			openUrl(url);
	});
}

void TerminalView::apply(const Settings& settings, const QString& colorScheme)
{
	QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	if (!settings.fontFamily.isEmpty())
		font.setFamily(settings.fontFamily);
	if (settings.fontSize > 0)
		font.setPointSize(settings.fontSize);
	setTerminalFont(font);
	setColorScheme(colorScheme);
	setHistorySize(settings.historyLines);
	setKeyboardCursorShape(static_cast<KeyboardCursorShape>(settings.cursorShape));
	setBlinkingCursor(settings.cursorBlinks);
	setConfirmMultilinePaste(settings.confirmsMultilinePaste);
	disconnect(this, &QTermWidget::copyAvailable, this, nullptr);
	if (settings.copiesSelection)
	{
		connect(this, &QTermWidget::copyAvailable, this, [this](bool isAvailable)
		{
			if (isAvailable && !_isFollowingLink)
				copyClipboard();
		});
	}
}

QString TerminalView::name()
{
	const QString own = isTitleChanged() ? title().simplified() : QString();
	if (!own.isEmpty())
		return own;
	const QString program = QFile::symLinkTarget(QStringLiteral("/proc/%1/exe").arg(getShellPID()));
	return program.isEmpty() ? tr("Terminal") : QFileInfo(program).fileName();
}

QString TerminalView::runningProgram()
{
	const int shell = getShellPID();
	const int foreground = getForegroundProcessId();
	if (shell <= 0 || foreground <= 0 || foreground == shell)
		return QString();
	QFile file(QStringLiteral("/proc/%1/comm").arg(foreground));
	const QString program = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
	return program.isEmpty() ? tr("A program") : program;
}

void TerminalView::run(const QString& text)
{
	QString lines = text;
	lines.replace(QStringLiteral("\r\n"), QStringLiteral("\r")).replace(u'\n', u'\r');
	while (lines.endsWith(u'\r'))
		lines.chop(1);
	bracketText(lines); // so that a shell that knows this takes several lines as one entry
	sendText(lines + u'\r');
}

bool TerminalView::goToFolder(const QString& folder)
{
	static const QRegularExpression control(QStringLiteral("[\\x00-\\x1f\\x7f]"));
	if (!runningProgram().isEmpty() || folder.contains(control)) // which would be keys to the shell, whatever the quotes
		return false;
	QString quoted = folder;
	quoted.replace(u'\'', QStringLiteral("'\\''"));
	sendText(QStringLiteral(" cd -- '%1'\r").arg(quoted)); // with a space, which keeps it out of the history of many shells
	return true;
}

// ---- Keys ----

bool TerminalView::handleKey(const QKeyEvent* event, bool isPress)
{
	const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
	const auto act = [isPress](auto&& action)
	{
		if (isPress)
			action();
		return true;
	};
	if (modifiers == (Qt::ControlModifier | Qt::ShiftModifier))
	{
		switch (event->key())
		{
			case Qt::Key_C: return act([this]() { copyClipboard(); });
			case Qt::Key_V: return act([this]() { pasteClipboard(); });
			case Qt::Key_F: return act([this]() { toggleShowSearchBar(); });
			case Qt::Key_T: return act([this]() { emit newTabRequested(); });
			case Qt::Key_W: return act([this]() { emit closeRequested(); });
			case Qt::Key_E: return act([this]() { emit splitRequested(Qt::Horizontal); });
			case Qt::Key_O: return act([this]() { emit splitRequested(Qt::Vertical); });
			case Qt::Key_N: return act([this]() { emit nextTerminalRequested(); });
			case Qt::Key_Plus:
			case Qt::Key_Equal: return act([this]() { zoomIn(); });
			case Qt::Key_Minus:
			case Qt::Key_Underscore: return act([this]() { zoomOut(); });
			default: break;
		}
	}
	if (modifiers == Qt::ControlModifier && (event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown))
		return act([this, step = (event->key() == Qt::Key_PageUp) ? -1 : 1]() { emit nextTabRequested(step); });
	return false;
}

bool TerminalView::eventFilter(QObject* watched, QEvent* event)
{
	if (watched != focusProxy())
		return QTermWidget::eventFilter(watched, event);

	switch (event->type())
	{
		case QEvent::ShortcutOverride:
		{
			// Every key is the terminal's, where Notepad++ would close the document with Ctrl+W, but for the one that
			// shows and hides the panel, as there would be no way back by the keyboard
			const auto* key = static_cast<QKeyEvent*>(event);
			const QKeySequence pressed(QKeyCombination(key->modifiers() & ~Qt::KeypadModifier, static_cast<Qt::Key>(key->key())));
			if (_toggleAction && !_toggleAction->shortcut().isEmpty() && _toggleAction->shortcut() == pressed)
			{
				event->ignore();
				return true;
			}
			event->accept();
			return true;
		}
		case QEvent::KeyPress:
			return handleKey(static_cast<QKeyEvent*>(event), true);
		case QEvent::ContextMenu:
			showContextMenu(static_cast<QContextMenuEvent*>(event)->pos());
			return true;
		case QEvent::MouseButtonPress:
		{
			const auto* mouse = static_cast<QMouseEvent*>(event);
			return !_isFollowingLink && mouse->button() == Qt::LeftButton && mouse->modifiers() == Qt::ControlModifier
				&& openFileAt(mouse->position().toPoint());
		}
		default:
			return false;
	}
}

// ---- Files and links ----

// A file as compilers and other tools name it, with a line and column, as in "src/main.cpp:12:5:"
bool TerminalView::openFileAt(const QPoint& position)
{
	QWidget* display = focusProxy();
	if (getHotSpotAt(display->mapTo(this, position))) // a link, which the terminal opens itself
		return false;

	// A double click selects what the terminal takes for a word, which has the characters of paths and the line in it
	_isFollowingLink = true;
	QMouseEvent doubleClick(QEvent::MouseButtonDblClick, position, display->mapToGlobal(position), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
	QApplication::sendEvent(display, &doubleClick);
	QMouseEvent release(QEvent::MouseButtonRelease, position, display->mapToGlobal(position), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
	QApplication::sendEvent(display, &release);
	_isFollowingLink = false;

	static const QRegularExpression pattern(QStringLiteral("^(.+?)(?::(\\d+))?(?::(\\d+))?[:.]*$"));
	const QRegularExpressionMatch match = pattern.match(selectedText(false).trimmed());
	if (!match.hasMatch())
		return true;
	QString path = match.captured(1);
	if (path.startsWith(u"~/"))
		path = QDir::homePath() + path.mid(1);
	const QDir folder(workingDirectory());
	QStringList candidates{ folder.absoluteFilePath(path) };
	if (path.startsWith(u"a/") || path.startsWith(u"b/")) // as diffs name them
		candidates.append(folder.absoluteFilePath(path.mid(2)));
	for (const QString& candidate : std::as_const(candidates))
	{
		if (npp::open(QDir::cleanPath(candidate), match.captured(2).toInt(), match.captured(3).toInt()))
			break;
	}
	return true;
}

void TerminalView::openUrl(const QUrl& url)
{
	// What a program prints is not to start anything: files are only shown
	if (url.isLocalFile())
	{
		const QString path = url.toLocalFile();
		if (QFileInfo(path).isDir())
			QDesktopServices::openUrl(url);
		else
			npp::open(path, 0, 0);
	}
	else if (url.scheme() == u"http" || url.scheme() == u"https" || url.scheme() == u"mailto")
		QDesktopServices::openUrl(url);
}

void TerminalView::showContextMenu(const QPoint& position)
{
	QWidget* display = focusProxy();
	auto* menu = new QMenu(this);
	menu->setObjectName(QStringLiteral("terminalMenu"));
	menu->setAttribute(Qt::WA_DeleteOnClose);
	const QList<QAction*> links = filterActions(position); // of a link there
	if (!links.isEmpty())
	{
		menu->addActions(links);
		menu->addSeparator();
	}
	const auto add = [menu](const QString& text, const QKeySequence& key, auto&& action)
	{
		QAction* item = menu->addAction(text);
		item->setShortcut(key); // only to show it: the terminal hears the keys itself
		item->setShortcutContext(Qt::WidgetShortcut);
		connect(item, &QAction::triggered, menu, action);
		return item;
	};
	add(tr("Copy"), QKeySequence(QStringLiteral("Ctrl+Shift+C")), [this]() { copyClipboard(); })->setEnabled(!selectedText().isEmpty());
	add(tr("Paste"), QKeySequence(QStringLiteral("Ctrl+Shift+V")), [this]() { pasteClipboard(); })->setEnabled(!QApplication::clipboard()->text().isEmpty());
	add(tr("Find..."), QKeySequence(QStringLiteral("Ctrl+Shift+F")), [this]() { toggleShowSearchBar(); });
	add(tr("Clear"), QKeySequence(), [this]() { clear(); });
	menu->addSeparator();
	add(tr("New Tab"), QKeySequence(QStringLiteral("Ctrl+Shift+T")), [this]() { emit newTabRequested(); });
	add(tr("Split Right"), QKeySequence(QStringLiteral("Ctrl+Shift+E")), [this]() { emit splitRequested(Qt::Horizontal); });
	add(tr("Split Down"), QKeySequence(QStringLiteral("Ctrl+Shift+O")), [this]() { emit splitRequested(Qt::Vertical); });
	add(tr("Next Terminal"), QKeySequence(QStringLiteral("Ctrl+Shift+N")), [this]() { emit nextTerminalRequested(); });
	add(tr("Close Terminal"), QKeySequence(QStringLiteral("Ctrl+Shift+W")), [this]() { emit closeRequested(); });
	menu->addSeparator();
	add(tr("Zoom In"), QKeySequence(QStringLiteral("Ctrl+Shift++")), [this]() { zoomIn(); });
	add(tr("Zoom Out"), QKeySequence(QStringLiteral("Ctrl+Shift+-")), [this]() { zoomOut(); });
	menu->addSeparator();
	add(tr("Settings..."), QKeySequence(), [this]() { emit settingsRequested(); });
	menu->popup(display->mapToGlobal(position));
}

}
