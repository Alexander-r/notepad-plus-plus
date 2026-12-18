// The Terminal plugin in Notepad++, with real shells that are typed in as a user does.
//
// Set NPP_TEST_PLUGINS_DIR=dir for pictures of the panel.

#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProcess>
#include <QRegularExpression>
#include <QSpinBox>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <csignal>
#include <functional>
#include <memory>

#include <ScintillaEditBase.h>
#include <qtermwidget.h>

#include "Notepad_plus_Window.h"
#include "Notepad_plus_msgs.h"
#include "NppDarkMode.h"
#include "NppMessageFilter.h"
#include "Parameters.h"
#include "menuCmdID.h"
#include "resource.h"

std::chrono::steady_clock::time_point g_nppStartTimePoint{};

namespace
{
	QByteArray readFile(const QString& path)
	{
		QFile file(path);
		return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
	}

	bool writeFile(const QString& path, const QByteArray& content)
	{
		QDir().mkpath(QFileInfo(path).path());
		QFile file(path);
		return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
	}
}

class TerminalTest : public QObject
{
	Q_OBJECT

private:
	const QString _first = qEnvironmentVariable("NPP_TEST_RESTART"); // the folder of the first start, for the second
	std::unique_ptr<QTemporaryDir> _own;
	QString _root;
	std::unique_ptr<Notepad_plus_Window> _npp;
	CmdLineParams _params;
	HWND _main = nullptr;
	HWND _sub = nullptr;
	bool _restartsAfter = false;

	QMainWindow* mainWindow() const { return _npp->mainWindow(); }
	LRESULT send(UINT message, WPARAM wParam = 0, LPARAM lParam = 0) const { return ::SendMessage(_npp->getHSelf(), message, wParam, lParam); }

	void command(int id) const
	{
		send(WM_COMMAND, id);
		QCoreApplication::processEvents();
	}

	HWND editor() const
	{
		int which = -1;
		send(NPPM_GETCURRENTSCINTILLA, 0, reinterpret_cast<LPARAM>(&which));
		return (which == 0) ? _main : _sub;
	}

	LRESULT sci(UINT message, WPARAM wParam = 0, LPARAM lParam = 0) const { return ::SendMessage(editor(), message, wParam, lParam); }

	QString currentPath() const
	{
		wchar_t path[MAX_PATH]{};
		send(NPPM_GETFULLCURRENTPATH, MAX_PATH, reinterpret_cast<LPARAM>(path));
		return QString::fromWCharArray(path);
	}

	void open(const QString& path) const
	{
		QVERIFY(send(NPPM_DOOPEN, 0, reinterpret_cast<LPARAM>(path.toStdWString().c_str())));
		QCoreApplication::processEvents();
	}

	QAction* action(const QString& name) const
	{
		for (const QAction* menu : mainWindow()->menuBar()->actions())
		{
			if (!menu->menu() || menu->text().remove(u'&') != QStringLiteral("Plugins"))
				continue;
			for (const QAction* plugin : menu->menu()->actions())
			{
				if (!plugin->menu() || plugin->text().remove(u'&') != u"Terminal")
					continue;
				for (QAction* item : plugin->menu()->actions())
				{
					if (item->text().section(u'\t', 0, 0).remove(u'&') == name)
						return item;
				}
			}
		}
		return nullptr;
	}

	void trigger(const QString& name) const
	{
		QAction* item = action(name);
		QVERIFY2(item, qPrintable(name));
		item->trigger();
		QCoreApplication::processEvents();
	}

	QTabWidget* tabs() const { return mainWindow()->findChild<QTabWidget*>(QStringLiteral("terminalTabs")); }
	QList<QTermWidget*> terminals() const { return tabs() && tabs()->currentWidget() ? tabs()->currentWidget()->findChildren<QTermWidget*>() : QList<QTermWidget*>(); }

	QTermWidget* terminal() const
	{
		for (QTermWidget* widget : terminals())
		{
			if (widget->focusProxy()->hasFocus())
				return widget;
		}
		return terminals().value(0);
	}

	// All lines, those scrolled out of view too
	static QString screen(QTermWidget* terminal)
	{
		QBuffer buffer;
		buffer.open(QIODevice::WriteOnly);
		terminal->saveHistory(&buffer);
		static const QRegularExpression padding(QStringLiteral(" +(?=\n)"));
		return QString::fromUtf8(buffer.data()).remove(padding);
	}

	QString screen() const { return terminal() ? screen(terminal()) : QString(); }

	void type(const QString& keys) const
	{
		QWidget* display = terminal()->focusProxy();
		for (const QChar key : keys)
		{
			if (key == u'\n')
				QTest::keyClick(display, Qt::Key_Return);
			else
				QTest::keyClicks(display, QString(key));
		}
	}

	// Interrupts what runs. The system drops what was typed ahead, so this waits for the prompt that follows.
	void interrupt() const
	{
		const auto prompts = [this]() { return screen().count(QStringLiteral("\n$\n")); };
		const auto before = prompts();
		press(terminal()->focusProxy(), Qt::Key_C, Qt::ControlModifier, QStringLiteral("\x03"));
		QTRY_VERIFY(prompts() > before);
		QTest::qWait(50);
	}

	// A key as the desktop sends it, to the window, where the shortcuts are tried before the focused widget gets it
	void press(QWidget* target, Qt::Key key, Qt::KeyboardModifiers modifiers, const QString& text = QString()) const
	{
		QVERIFY(target->hasFocus());
		QWindow* window = mainWindow()->windowHandle();
		QTest::simulateEvent(window, true, key, modifiers, text, false);
		QTest::simulateEvent(window, false, key, modifiers, text, false);
		QCoreApplication::processEvents();
	}

	void answerNext(const std::function<void(QDialog*)>& answer)
	{
		auto* poll = new QTimer(this);
		connect(poll, &QTimer::timeout, this, [poll, answer]()
		{
			auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
			if (!dialog)
				return;
			poll->stop();
			poll->deleteLater();
			answer(dialog);
		});
		poll->start(10);
	}

	void picture(const QString& name) const
	{
		const QString dir = qEnvironmentVariable("NPP_TEST_PLUGINS_DIR");
		if (!dir.isEmpty())
			mainWindow()->grab().save(dir + QStringLiteral("/terminal-") + name + QStringLiteral(".png"));
	}

	// The middle of the text's first character, as it is on the screen
	QPoint pointOf(const QString& text) const
	{
		QTermWidget* widget = terminal();
		const QStringList lines = screen().split(u'\n');
		int row = -1;
		for (int i = 0; i < lines.size(); ++i)
		{
			if (lines[i].contains(text))
				row = i;
		}
		const qsizetype column = (row < 0) ? 0 : lines[row].indexOf(text);
		const QFontMetrics metrics(widget->getTerminalFont());
		row -= widget->historyLinesCount();
		return QPoint(static_cast<int>((static_cast<double>(column) + 0.5) * metrics.horizontalAdvance(u'M')) + 1, static_cast<int>((row + 0.5) * metrics.height()) + 1);
	}

private slots:
	void initTestCase()
	{
		nppInstallMessageFilter();
		if (_first.isEmpty())
		{
			_own = std::make_unique<QTemporaryDir>();
			QVERIFY(_own->isValid());
		}
		_root = _own ? _own->path() : _first;
		const QString home = _root + QStringLiteral("/home");
		QVERIFY(QDir().mkpath(home));
		qputenv("HOME", home.toUtf8());
		qputenv("XDG_CONFIG_HOME", (home + QStringLiteral("/.config")).toUtf8());
		// A shell that is the same everywhere, with a title as distributions set it
		qputenv("SHELL", "/bin/bash");
		qunsetenv("HISTFILE"); // or the shells would write to the history of the user who runs this
		QVERIFY(writeFile(home + QStringLiteral("/.bashrc"), "PS1='\\[\\e]0;at \\w\\a\\]$ '\nunset PROMPT_COMMAND\n"));

		const QString config = home + QStringLiteral("/.config/notepad++/plugins/Config");
		QVERIFY(writeFile(config + QStringLiteral("/LanguageClient.json"), "{ \"servers\": [] }"));

		QCoreApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
		QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
		NppParameters::getInstance().load();
		NppParameters::getInstance().setSystemPluginRootDir(std::wstring());
		NppDarkMode::initDarkMode();
		_npp = std::make_unique<Notepad_plus_Window>();
		_npp->init(nullptr, nullptr, L"", &_params);
		mainWindow()->resize(1100, 800);
		mainWindow()->activateWindow(); // which shortcuts need
		QVERIFY(QTest::qWaitForWindowActive(mainWindow()));

		const QList<ScintillaEditBase*> editors = mainWindow()->centralWidget()->findChildren<ScintillaEditBase*>();
		QCOMPARE(editors.size(), 2);
		_main = editors[0]->isVisible() ? editors[0] : editors[1];
		_sub = (_main == editors[0]) ? editors[1] : editors[0];
		QVERIFY(action(QStringLiteral("Terminal")));

		auto* watchdog = new QTimer(this);
		connect(watchdog, &QTimer::timeout, this, [last = QPointer<QWidget>()]() mutable
		{
			QWidget* modal = QApplication::activeModalWidget();
			if (modal && modal == last)
			{
				const auto* box = qobject_cast<QMessageBox*>(modal);
				qWarning() << "An unexpected dialog is closed:" << modal->windowTitle() << (box ? box->text() : QString());
				modal->close();
			}
			last = modal;
		});
		watchdog->start(5000);
	}

	// The window that a dialog was over is not active again by itself without a window manager
	void init()
	{
		mainWindow()->activateWindow();
		QVERIFY(QTest::qWaitForWindowActive(mainWindow()));
	}

	void cleanup()
	{
		if (QTest::currentTestFailed())
			qInfo().noquote() << "Screen:\n" + screen().right(3000);
	}

	void shell()
	{
		QVERIFY(writeFile(_root + QStringLiteral("/work/it's here/notes.txt"), "echo from the editor\nfor i in 1 2; do\n  echo line $i\ndone\n"));
		open(_root + QStringLiteral("/work/it's here/notes.txt"));
		trigger(QStringLiteral("Terminal"));
		QVERIFY(tabs() && tabs()->isVisible());
		QVERIFY(action(QStringLiteral("Terminal"))->isChecked());
		QVERIFY(terminal()->focusProxy()->hasFocus());
		QTRY_VERIFY(screen().contains(u'$'));
		type(QStringLiteral("pwd; tty; echo $TERM $COLORTERM\n"));
		QTRY_VERIFY(screen().contains(QStringLiteral("/work/it's here\n/dev/pts/")));
		QTRY_VERIFY(screen().contains(QStringLiteral("xterm-256color truecolor")));
		QTRY_VERIFY(tabs()->tabText(0).endsWith(QStringLiteral("it's here"))); // the title that the shell sets
	}

	// What the size is to the programs is what the panel has
	void size()
	{
		const auto check = [this]()
		{
			type(QStringLiteral("clear; stty size\n"));
			const QString expected = QStringLiteral("%1 %2").arg(terminal()->screenLinesCount()).arg(terminal()->screenColumnsCount());
			QTRY_VERIFY2(screen().contains(expected), qPrintable(expected));
		};
		check();
		const int columns = terminal()->screenColumnsCount();
		mainWindow()->resize(800, 800);
		QTRY_VERIFY(terminal()->screenColumnsCount() < columns);
		check();
		mainWindow()->resize(1100, 800);
		QTRY_COMPARE(terminal()->screenColumnsCount(), columns);
	}

	// Keys that are Notepad++'s shortcuts go to the program in the terminal
	void keys()
	{
		const QString path = currentPath();
		QWidget* display = terminal()->focusProxy();
		type(QStringLiteral("echo one two"));
		press(display, Qt::Key_W, Qt::ControlModifier, QStringLiteral("\x17")); // deletes a word, and closes no document
		type(QStringLiteral("three\n"));
		QTRY_VERIFY(screen().contains(QStringLiteral("\none three\n")));
		QCOMPARE(currentPath(), path);

		type(QStringLiteral("sleep 100\n"));
		QTest::qWait(200);
		interrupt();
		type(QStringLiteral("echo status $?\n"));
		QTRY_VERIFY(screen().contains(QStringLiteral("status 130")));

		press(display, Qt::Key_R, Qt::ControlModifier, QStringLiteral("\x12")); // the history's search
		type(QStringLiteral("stat"));
		QTRY_VERIFY(screen().contains(QStringLiteral("reverse-i-search")));
		interrupt();

		// The keys that have no character of their own
		type(QStringLiteral("cho moved"));
		press(display, Qt::Key_Home, Qt::NoModifier);
		type(QStringLiteral("e"));
		press(display, Qt::Key_End, Qt::NoModifier);
		press(display, Qt::Key_Left, Qt::NoModifier);
		type(QStringLiteral("X\n"));
		QTRY_VERIFY(screen().contains(QStringLiteral("\nmoveXd\n")));
		type(QStringLiteral("cat -v\n"));
		QTest::qWait(100);
		press(display, Qt::Key_F3, Qt::NoModifier); // Find Next in Notepad++
		press(display, Qt::Key_F5, Qt::NoModifier); // Run
		type(QStringLiteral("\n"));
		QTRY_VERIFY(screen().contains(QStringLiteral("^[OR^[[15~")));
		QVERIFY(!QApplication::activeModalWidget());
		press(display, Qt::Key_D, Qt::ControlModifier, QStringLiteral("\x04"));
	}

	// Of the 24-bit kind, drawn as they are
	void colours()
	{
		QWidget* display = terminal()->focusProxy();
		type(QStringLiteral("clear; printf '\\e[48;2;18;52;200m%40s\\e[0m\\n'\n"));
		const auto has = [display](const QColor& color)
		{
			const QImage image = display->grab().toImage().convertToFormat(QImage::Format_RGB32);
			qsizetype count = 0;
			for (int y = 0; y < image.height(); y += 2)
			{
				for (int x = 0; x < image.width(); x += 2)
					count += (image.pixelColor(x, y) == color);
			}
			return count > 200;
		};
		QTRY_VERIFY(has(QColor(18, 52, 200)));
		// The background is the editor's
		const auto background = static_cast<COLORREF>(send(NPPM_GETEDITORDEFAULTBACKGROUNDCOLOR));
		QVERIFY(has(QColor(GetRValue(background), GetGValue(background), GetBValue(background))));
		picture(QStringLiteral("colours"));
	}

	// As full-screen programs do: another screen, with the first one back afterwards
	void fullScreenProgram()
	{
		type(QStringLiteral("clear; echo before\n"));
		QTRY_VERIFY(screen().contains(QStringLiteral("before")));
		type(QStringLiteral("printf '\\e[?1049h\\e[2J\\e[3;5Hfull'; read -n 1; printf '\\e[?1049l'\n"));
		QTRY_VERIFY(screen().contains(QStringLiteral("    full")));
		QVERIFY(!screen().contains(QStringLiteral("before")));
		type(QStringLiteral("q"));
		QTRY_VERIFY(screen().contains(QStringLiteral("before")));
		type(QStringLiteral("\n"));
	}

	void scrollingBack()
	{
		type(QStringLiteral("clear; seq 1 3000\n"));
		QTRY_VERIFY(screen().contains(QStringLiteral("\n3000\n")));
		QVERIFY(terminal()->historyLinesCount() > 2900);
		QVERIFY(screen().contains(QStringLiteral("\n17\n")));
		// With its search
		press(terminal()->focusProxy(), Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
		QLineEdit* field = nullptr;
		for (auto* edit : terminal()->findChildren<QLineEdit*>())
			field = edit->isVisible() ? edit : field;
		QVERIFY(field);
		QTermWidget* searched = terminals().value(0);
		field->setText(QStringLiteral("1234"));
		QTRY_COMPARE(searched->selectedText(), QStringLiteral("1234"));
		searched->toggleShowSearchBar();
		searched->setFocus();
		QVERIFY(terminal()->focusProxy()->hasFocus());
	}

	void clipboard()
	{
		QWidget* display = terminal()->focusProxy();
		QApplication::clipboard()->setText(QStringLiteral("echo pasted text"));
		press(display, Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier);
		type(QStringLiteral("\n"));
		QTRY_VERIFY(screen().contains(QStringLiteral("\npasted text\n")));
		const QPoint point = pointOf(QStringLiteral("pasted text"));
		QTest::mouseDClick(display, Qt::LeftButton, Qt::NoModifier, point);
		QCOMPARE(terminal()->selectedText(), QStringLiteral("pasted"));
		press(display, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
		QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("pasted"));
	}

	// Several lines are one entry for a shell that knows bracketed paste, and the caret's line is taken without a selection
	void runFromEditor()
	{
		sci(SCI_GOTOPOS, 2);
		trigger(QStringLiteral("Run Selection or Line in Terminal"));
		QTRY_VERIFY(screen().contains(QStringLiteral("\nfrom the editor\n")));
		sci(SCI_SETSEL, static_cast<WPARAM>(sci(SCI_POSITIONFROMLINE, 1)), sci(SCI_GETLENGTH));
		trigger(QStringLiteral("Run Selection or Line in Terminal"));
		QTRY_VERIFY(screen().contains(QStringLiteral("\nline 1\nline 2\n")));
	}

	// Ctrl and a click on what a compiler prints opens the file at the place
	void openingFiles()
	{
		QVERIFY(writeFile(_root + QStringLiteral("/work/src/main.cpp"), "one\ntwo\nthree four\n"));
		type(QStringLiteral("cd ../src; clear; echo ./main.cpp:3:7: error; echo a/main.cpp; echo nothing.cpp:1\n"));
		QTRY_VERIFY(screen().contains(QStringLiteral("\nnothing.cpp:1")));
		QTRY_COMPARE(terminal()->workingDirectory(), _root + QStringLiteral("/work/src"));
		QWidget* display = terminal()->focusProxy();
		const QString before = currentPath();
		QTest::mouseClick(display, Qt::LeftButton, Qt::ControlModifier, pointOf(QStringLiteral("nothing.cpp:1")));
		QCOMPARE(currentPath(), before);
		QVERIFY(!QApplication::activeModalWidget()); // Notepad++ does not offer to make it
		QTest::qWait(QApplication::doubleClickInterval() + 50);
		QTest::mouseClick(display, Qt::LeftButton, Qt::ControlModifier, pointOf(QStringLiteral("./main.cpp:3:7")) + QPoint(20, 0));
		QCOMPARE(currentPath(), _root + QStringLiteral("/work/src/main.cpp"));
		QCOMPARE(sci(SCI_GETCURRENTPOS), 14);
		QVERIFY(editor()->hasFocus());
	}

	void goingToTheDocument()
	{
		open(_root + QStringLiteral("/work/it's here/notes.txt"));
		trigger(QStringLiteral("Go to the Document's Folder"));
		QTRY_COMPARE(terminal()->workingDirectory(), _root + QStringLiteral("/work/it's here"));
		QCOMPARE(tabs()->count(), 1);
		// Not typed into a program that runs
		type(QStringLiteral("cat\n"));
		QTest::qWait(200);
		open(_root + QStringLiteral("/work/src/main.cpp"));
		trigger(QStringLiteral("Go to the Document's Folder"));
		QCOMPARE(tabs()->count(), 2);
		QTRY_COMPARE(terminal()->workingDirectory(), _root + QStringLiteral("/work/src"));
	}

	void tabsAndSplits()
	{
		QWidget* display = terminal()->focusProxy();
		press(display, Qt::Key_E, Qt::ControlModifier | Qt::ShiftModifier);
		QCOMPARE(terminals().size(), 2);
		QVERIFY(terminal()->focusProxy() != display); // the new one has the focus
		QTRY_COMPARE(terminal()->workingDirectory(), _root + QStringLiteral("/work/src"));
		press(terminal()->focusProxy(), Qt::Key_O, Qt::ControlModifier | Qt::ShiftModifier);
		QCOMPARE(terminals().size(), 3);
		QTRY_VERIFY(screen().contains(u'$'));
		type(QStringLiteral("echo third\n"));
		QTRY_VERIFY(screen().contains(QStringLiteral("\nthird\n")));
		for (QTermWidget* widget : terminals())
			QVERIFY2(widget->width() > 200 && widget->height() > 40, qPrintable(QStringLiteral("%1 x %2").arg(widget->width()).arg(widget->height())));
		picture(QStringLiteral("splits"));

		press(terminal()->focusProxy(), Qt::Key_N, Qt::ControlModifier | Qt::ShiftModifier);
		QVERIFY(terminal()->focusProxy()->hasFocus());
		type(QStringLiteral("exit\n"));
		QTRY_COMPARE(terminals().size(), 2);
		QVERIFY(terminal()->focusProxy()->hasFocus());
		press(terminal()->focusProxy(), Qt::Key_W, Qt::ControlModifier | Qt::ShiftModifier);
		QTRY_COMPARE(terminals().size(), 1);
		press(terminal()->focusProxy(), Qt::Key_PageUp, Qt::ControlModifier);
		QCOMPARE(tabs()->currentIndex(), 0);
	}

	// Closing asks first while a program runs, and ends it
	void closing()
	{
		type(QStringLiteral("x\n")); // to the cat of goingToTheDocument()
		QTRY_VERIFY(screen().contains(QStringLiteral("x\nx\n")));
		const int shell = terminal()->getShellPID();
		QVERIFY(shell > 0);
		for (const bool isAccepted : { false, true })
		{
			bool isAsked = false;
			answerNext([isAccepted, &isAsked](QDialog* dialog)
			{
				auto* box = qobject_cast<QMessageBox*>(dialog);
				QVERIFY(box);
				QVERIFY(box->text().startsWith(QStringLiteral("cat ")));
				isAsked = true;
				box->button(isAccepted ? QMessageBox::Yes : QMessageBox::No)->click();
			});
			trigger(QStringLiteral("Close Terminal"));
			QVERIFY(isAsked);
			QCOMPARE(tabs()->count(), isAccepted ? 1 : 2);
		}
		QTRY_VERIFY(::kill(shell, 0) != 0);
	}

	// Ctrl+Shift+Y from the editor to the terminal, and from there back
	void toggling()
	{
		QAction* toggle = action(QStringLiteral("Terminal"));
		QCOMPARE(toggle->shortcut(), QKeySequence(QStringLiteral("Ctrl+Shift+Y")));
		editor()->setFocus();
		press(editor(), Qt::Key_Y, Qt::ControlModifier | Qt::ShiftModifier, QStringLiteral("\x19"));
		QVERIFY(tabs()->isVisible() && terminal()->focusProxy()->hasFocus());
		press(terminal()->focusProxy(), Qt::Key_Y, Qt::ControlModifier | Qt::ShiftModifier, QStringLiteral("\x19"));
		QVERIFY(!tabs()->isVisible() && editor()->hasFocus());
		QVERIFY(!toggle->isChecked());
		press(editor(), Qt::Key_Y, Qt::ControlModifier | Qt::ShiftModifier, QStringLiteral("\x19"));
		QVERIFY(tabs()->isVisible() && terminal()->focusProxy()->hasFocus());
		QCOMPARE(tabs()->count(), 1); // the same shell
	}

	void contextMenu()
	{
		QWidget* display = terminal()->focusProxy();
		type(QStringLiteral("clear; echo https://example.org/x\n"));
		QTRY_VERIFY(screen().startsWith(QStringLiteral("https://example.org/x")));
		const QPoint point = pointOf(QStringLiteral("https://example.org/x")) + QPoint(30, 0);
		QTest::qWait(100);
		QContextMenuEvent event(QContextMenuEvent::Mouse, point, display->mapToGlobal(point));
		QApplication::sendEvent(display, &event);
		const auto* menu = terminal()->findChild<QMenu*>(QStringLiteral("terminalMenu"));
		QVERIFY(menu);
		QStringList names;
		for (const QAction* item : menu->actions())
			names.append(item->text());
		QVERIFY2(names.contains(QStringLiteral("Split Right")) && names.size() > 14, qPrintable(names.join(u'|'))); // and those of the link
		const_cast<QMenu*>(menu)->close();
		QCoreApplication::processEvents();
	}

	void settings()
	{
		const QFont before = terminal()->getTerminalFont();
		answerNext([](QDialog* dialog)
		{
			QCOMPARE(dialog->objectName(), QStringLiteral("terminalSettings"));
			const QString dir = qEnvironmentVariable("NPP_TEST_PLUGINS_DIR");
			if (!dir.isEmpty())
				dialog->grab().save(dir + QStringLiteral("/terminal-settings.png"));
			for (auto* box : dialog->findChildren<QCheckBox*>())
			{
				if (box->text().startsWith(QStringLiteral("Another font")))
					box->setChecked(true);
			}
			for (auto* box : dialog->findChildren<QSpinBox*>())
			{
				if (box->maximum() == 72)
					box->setValue(20);
			}
			dialog->accept();
		});
		trigger(QStringLiteral("Settings..."));
		QCOMPARE(terminal()->getTerminalFont().pointSize(), 20);
		QVERIFY(terminal()->getTerminalFont() != before);
		QCOMPARE(QJsonDocument::fromJson(readFile(_root + QStringLiteral("/home/.config/notepad++/plugins/Config/Terminal.json"))).object()[u"fontSize"].toInt(), 20);
	}

	// With "Update silently" a file that a command changes is loaded again, while the terminal keeps the keys
	void fileChangedInTerminal()
	{
		const QString path = _root + QStringLiteral("/work/changed.txt");
		QVERIFY(writeFile(path, "before\n"));
		open(path);
		int& detection = NppParameters::getInstance().getNppGUI()._fileAutoDetection;
		const int before = detection;
		detection = cdEnabled4CurrentFile | cdAutoUpdate;
		send(NPPM_INTERNAL_FILEAUTODETECTIONCHANGED);
		trigger(QStringLiteral("New Terminal"));
		QTRY_VERIFY(screen().contains(u'$'));
		type(QStringLiteral("echo after >> %1\n").arg(path));
		QTRY_COMPARE(QByteArray(reinterpret_cast<const char*>(sci(SCI_GETCHARACTERPOINTER)), sci(SCI_GETLENGTH)), QByteArray("before\nafter\n"));
		QVERIFY(terminal()->focusProxy()->hasFocus());
		detection = before;
		send(NPPM_INTERNAL_FILEAUTODETECTIONCHANGED);
		type(QStringLiteral("exit\n"));
		QTRY_COMPARE(tabs()->count(), 1);
	}

	// The last shell takes the panel with it
	void lastShell()
	{
		type(QStringLiteral("exit\n"));
		QTRY_COMPARE(tabs()->count(), 0);
		QVERIFY(!tabs()->isVisible());
		QTRY_VERIFY(editor()->hasFocus());
		trigger(QStringLiteral("New Terminal"));
		QCOMPARE(tabs()->count(), 1);
		trigger(QStringLiteral("New Terminal"));
		QCOMPARE(tabs()->count(), 2);
		_restartsAfter = true;
	}

	// Run in a process of its own after the first has ended, with the panel open
	void restart()
	{
		if (_first.isEmpty())
			QSKIP("only for the second start");
		QVERIFY(tabs() && tabs()->isVisible());
		QVERIFY(action(QStringLiteral("Terminal"))->isChecked());
		QTRY_VERIFY(screen().contains(u'$'));
		QVERIFY(editor()->hasFocus());
		QCOMPARE(terminal()->getTerminalFont().pointSize(), 20);
	}

	void cleanupTestCase()
	{
		QList<int> shells;
		for (QTermWidget* widget : mainWindow()->findChildren<QTermWidget*>())
			shells.append(widget->getShellPID());
		QVERIFY(QTest::currentTestFailed() || !shells.isEmpty());
		while (currentPath().startsWith(u'/'))
		{
			sci(SCI_SETSAVEPOINT);
			command(IDM_FILE_CLOSE);
		}
		QElapsedTimer timer;
		timer.start();
		command(IDM_FILE_EXIT);
		QVERIFY2(timer.elapsed() < 3000, qPrintable(QString::number(timer.elapsed())));
		for (const int shell : std::as_const(shells))
			QTRY_VERIFY(shell <= 0 || ::kill(shell, 0) != 0); // none is left behind

		if (_restartsAfter)
		{
			QProcess second;
			QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
			environment.insert(QStringLiteral("NPP_TEST_RESTART"), _root);
			second.setProcessEnvironment(environment);
			second.setProcessChannelMode(QProcess::MergedChannels);
			second.start(QCoreApplication::applicationFilePath(), { QStringLiteral("restart") });
			// With its events running, as on X11 the second asks this one for the clipboard
			QVERIFY(QTest::qWaitFor([&second]() { return second.state() == QProcess::NotRunning; }, 30000));
			const QByteArray output = second.readAll();
			QVERIFY2(second.exitCode() == 0 && output.contains("PASS   : TerminalTest::restart()"), output.constData());
		}
	}
};

QTEST_MAIN(TerminalTest)
#include "terminalTest.moc"
