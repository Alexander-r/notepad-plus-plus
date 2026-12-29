// The Golang plugin in Notepad++, with a small project that is run, debugged, tested and profiled by the real programs.
//
// Set NPP_TEST_PLUGINS_DIR=dir for pictures of the panel.

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHelpEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolTip>
#include <QTreeWidget>

#include <csignal>
#include <functional>
#include <memory>
#include <sys/prctl.h>
#include <unistd.h>

#include <ScintillaEditBase.h>

#include "Notepad_plus_Window.h"
#include "Notepad_plus_msgs.h"
#include "NppControls.h"
#include "NppDarkMode.h"
#include "NppMessageFilter.h"
#include "Parameters.h"
#include "menuCmdID.h"
#include "preference_rc.h"

std::chrono::steady_clock::time_point g_nppStartTimePoint{};

namespace
{
	constexpr int goMargin = 4; // the plugin's
	constexpr int slow = 20000; // also when others run at the same time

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

	constexpr char mainSource[] = R"(package main

import (
	"bufio"
	"fmt"
	"os"
	"time"

	"example.com/sample/calc"
)

type point struct {
	X, Y int
	Name string
}

func sum(n int) int {
	total := 0
	for i := 0; i < n; i++ {
		total = calc.Add(total, i)
	}
	return total
}

func main() {
	mode := ""
	if len(os.Args) > 1 {
		mode = os.Args[1]
	}
	switch mode {
	case "echo":
		lines := bufio.NewScanner(os.Stdin)
		for lines.Scan() {
			fmt.Println("got", lines.Text())
		}
		fmt.Println("end of input")
	case "serve":
		data := make([][]byte, 0)
		for {
			data = append(data, make([]byte, 100000))
			sum(1000000)
			time.Sleep(10 * time.Millisecond)
		}
	case "workers":
		results := make(chan int)
		n := 2 // as in sum()
		for id := 1; id <= n; id++ {
			go func() {
				results <- sum(id)
			}()
		}
		both := <-results + <-results
		fmt.Println("both", both)
	case "panic":
		var p *point
		fmt.Println(p.X)
	default:
		p := point{1, 2, "first"}
		list := make([]int, 250)
		list[120] = 7
		n := 6 // as in sum()
		_ = n
		result := sum(5)
		fmt.Println("result", result, p.Name, list[120], os.Getenv("SAMPLE"), os.Getenv("GOPATH"))
		fmt.Fprintln(os.Stderr, "an error at main.go:17")
	}
}
)";
	constexpr char calcSource[] = R"(package calc

// Add adds.
func Add(a, b int) int {
	return a + b
}

// Max is the larger one.
func Max(a, b int) int {
	if a > b {
		return a
	}
	return b
}
)";
	constexpr char testSource[] = R"(package calc

import "testing"

func TestAdd(t *testing.T) {
	got := Add(1, 2)
	if got != 3 {
		t.Error("wrong")
	}
}

func TestMax(t *testing.T) {
	t.Run("good", func(t *testing.T) {
		if Max(2, 1) != 2 {
			t.Error("wrong")
		}
	})
	t.Run("bad one", func(t *testing.T) {
		t.Errorf("got %d", Max(3, 1))
	})
}

func TestSkipped(t *testing.T) { t.Skip("not now") }

func BenchmarkAdd(b *testing.B) {
	sum := 0
	for i := 0; i < b.N; i++ {
		sum = Add(sum, i)
	}
	_ = sum
}
)";

	int lineOf(const char* source, const QByteArray& text) // counted from 1
	{
		const QByteArray all(source);
		return static_cast<int>(all.left(all.indexOf(text)).count('\n')) + 1;
	}
}

class GolangTest : public QObject
{
	Q_OBJECT

private:
	const QString _first = qEnvironmentVariable("NPP_TEST_RESTART"); // the folder of the first start, for the second
	std::unique_ptr<QTemporaryDir> _own;
	QString _root;
	QString _project;
	QString _go;
	QString _delve;
	std::unique_ptr<Notepad_plus_Window> _npp;
	CmdLineParams _params;
	HWND _main = nullptr;
	HWND _sub = nullptr;
	bool _attachesAtEnd = false;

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

	void open(const QString& path, int line = 0) const // counted from 1
	{
		QVERIFY(send(NPPM_DOOPEN, 0, reinterpret_cast<LPARAM>(path.toStdWString().c_str())));
		if (line)
			sci(SCI_GOTOLINE, static_cast<WPARAM>(line - 1));
		QCoreApplication::processEvents();
	}

	int caretLine() const { return static_cast<int>(sci(SCI_LINEFROMPOSITION, static_cast<WPARAM>(sci(SCI_GETCURRENTPOS)))) + 1; }

	QAction* action(const QString& name) const
	{
		for (const QAction* menu : mainWindow()->menuBar()->actions())
		{
			if (!menu->menu() || menu->text().remove(u'&') != QStringLiteral("Plugins"))
				continue;
			for (const QAction* plugin : menu->menu()->actions())
			{
				if (!plugin->menu() || plugin->text().remove(u'&') != u"Golang")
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

	QWidget* panel() const { return mainWindow()->findChild<QWidget*>(QStringLiteral("goPanel")); }
	template <typename T> T* part(const char* name) const { return panel() ? panel()->findChild<T*>(QString::fromLatin1(name)) : nullptr; }
	QTabWidget* pages() const { return part<QTabWidget>("goPages"); }
	QString page() const { return pages() ? pages()->tabText(pages()->currentIndex()) : QString(); }
	QTabWidget* runs() const { return part<QTabWidget>("goRuns"); }
	QString output() const { return runs() && runs()->currentWidget() ? runs()->currentWidget()->findChild<QPlainTextEdit*>()->toPlainText() : QString(); }
	QString status(const char* name) const { return part<QLabel>(name) ? part<QLabel>(name)->text() : QString(); }

	QWidget* pageNamed(const QString& name) const
	{
		for (int i = 0; i < pages()->count(); ++i)
		{
			if (pages()->tabText(i) == name)
				return pages()->widget(i);
		}
		return nullptr;
	}
	QString debugOutput() const { return pageNamed(QStringLiteral("Debug"))->findChild<QPlainTextEdit*>()->toPlainText(); }

	QAction* tool(const QString& text) const
	{
		for (QAction* action : panel()->findChildren<QAction*>())
		{
			if (action->text() == text)
				return action;
		}
		for (QAction* action : mainWindow()->findChildren<QAction*>())
		{
			if (action->text() == text)
				return action;
		}
		return nullptr;
	}

	static QTreeWidgetItem* row(const QTreeWidget* tree, const QString& text)
	{
		const QList<QTreeWidgetItem*> rows = tree->findItems(text, Qt::MatchExactly | Qt::MatchRecursive);
		return rows.value(0);
	}

	QString value(const QString& variable) const
	{
		const QTreeWidgetItem* found = row(part<QTreeWidget>("goVariables"), variable);
		return found ? found->text(1) : QString();
	}

	// The process of the program that was just run, once it is there
	void waitForProgram(int* process) const
	{
		const auto running = [this]()
		{
			const QString text = part<QComboBox>("goMonitorProcesses")->currentText();
			const int id = text.section(u'(', -1).remove(u')').toInt();
			return (text.startsWith(u"sample (") && id > 0 && ::kill(id, 0) == 0) ? id : 0;
		};
		QTRY_VERIFY_WITH_TIMEOUT(running() != 0, slow);
		*process = running();
	}

	// Whether the coverage's mark of a line is the one for what was reached
	bool isCovered(int line) const
	{
		const auto mask = static_cast<unsigned>(sci(SCI_GETMARGINMASKN, goMargin));
		return (sci(SCI_MARKERGET, static_cast<WPARAM>(line - 1)) & (mask & ~(mask - 1))) != 0; // the first of them
	}

	// Changed as a user does, in the field of the value
	void change(const QString& name, const QString& text) const
	{
		auto* tree = part<QTreeWidget>("goVariables");
		QVERIFY(row(tree, name));
		tree->editItem(row(tree, name), 1);
		auto* field = tree->viewport()->findChild<QLineEdit*>();
		QVERIFY(field);
		field->setText(text);
		QTest::keyClick(field, Qt::Key_Return);
	}

	// Which of the plugin's marks a line has, by what they look like
	QList<int> marks(int line) const
	{
		QList<int> symbols;
		const LRESULT mask = sci(SCI_MARKERGET, static_cast<WPARAM>(line - 1)) & sci(SCI_GETMARGINMASKN, goMargin);
		for (int marker = 0; marker < 32; ++marker)
		{
			if (mask & (1LL << marker))
				symbols.append(static_cast<int>(sci(SCI_MARKERSYMBOLDEFINED, static_cast<WPARAM>(marker))));
		}
		return symbols;
	}

	void clickMargin(int line, Qt::MouseButton button = Qt::LeftButton) const
	{
		sci(SCI_ENSUREVISIBLE, static_cast<WPARAM>(line - 1));
		sci(SCI_GOTOLINE, static_cast<WPARAM>(line - 1));
		int x = 0;
		for (int i = 0; i < goMargin; ++i)
			x += static_cast<int>(sci(SCI_GETMARGINWIDTHN, static_cast<WPARAM>(i)));
		const LRESULT position = sci(SCI_POSITIONFROMLINE, static_cast<WPARAM>(line - 1));
		const int y = static_cast<int>(sci(SCI_POINTYFROMPOSITION, 0, position));
		QTest::mouseClick(qobject_cast<QAbstractScrollArea*>(editor())->viewport(), button, Qt::NoModifier, QPoint(x + 8, y + 5));
		QCoreApplication::processEvents();
	}

	// Takes the entry of a menu that the action opens
	void choose(const QString& entry, const std::function<void()>& opens)
	{
		bool isFound = false;
		if (QGuiApplication::platformName() == u"wayland") // which opens no menu without real input, so it is taken as it is to be shown
		{
			class Filter : public QObject
			{
			public:
				Filter(const QString& entry, bool& isFound) : _entry(entry), _isFound(isFound) {}
				bool eventFilter(QObject* watched, QEvent* event) override
				{
					auto* menu = qobject_cast<QMenu*>(watched);
					for (QAction* one : (menu && event->type() == QEvent::Show && !_isFound) ? menu->actions() : QList<QAction*>())
					{
						if (one->text() != _entry)
							continue;
						_isFound = true;
						one->trigger();
						QTimer::singleShot(0, menu, &QWidget::close);
					}
					return false;
				}

			private:
				QString _entry;
				bool& _isFound;
			} filter(entry, isFound);
			qApp->installEventFilter(&filter);
			opens();
			QVERIFY2(isFound, qPrintable(entry));
			return;
		}
		QTimer timer;
		connect(&timer, &QTimer::timeout, this, [&]()
		{
			auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
			if (!menu)
				return;
			timer.stop();
			for (QAction* one : menu->actions())
			{
				if (one->text() == entry)
				{
					isFound = true;
					menu->setActiveAction(one);
					QTest::keyClick(menu, Qt::Key_Return);
					return;
				}
			}
			menu->close();
		});
		timer.start(10);
		opens();
		QVERIFY2(isFound, qPrintable(entry));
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
		QTest::qWait(dir.isEmpty() ? 0 : 100);
		if (!dir.isEmpty())
			mainWindow()->grab().save(dir + QStringLiteral("/golang-") + name + QStringLiteral(".png"));
	}

	// Gives the configuration to run other arguments, in the dialog
	void setArguments(const QString& arguments)
	{
		answerNext([arguments](QDialog* dialog)
		{
			dialog->findChild<QLineEdit*>(QStringLiteral("goConfigurationArguments"))->setText(arguments);
			dialog->accept();
		});
		trigger(QStringLiteral("Edit Configurations..."));
		QTRY_VERIFY(!QApplication::activeModalWidget());
		QTRY_COMPARE(setting(QStringLiteral("configurations"))[0][u"arguments"].toString(), arguments);
	}

	QJsonValue setting(const QString& name) const
	{
		const QJsonObject json = QJsonDocument::fromJson(readFile(_root + QStringLiteral("/home/.config/notepad++/plugins/Config/Golang.json"))).object();
		return json[u"projects"][_project][name];
	}

	QString mainPath() const { return _project + QStringLiteral("/main.go"); }
	QString testPath() const { return _project + QStringLiteral("/calc/calc_test.go"); }
	bool isPaused() const { return status("goDebugStatus").startsWith(QStringLiteral("Paused")); }

	// The settings may name another Delve, from the test of their dialog
	void resetDelve()
	{
		answerNext([](QDialog* dialog)
		{
			dialog->findChild<QLineEdit*>(QStringLiteral("goDelve"))->clear();
			dialog->accept();
		});
		trigger(QStringLiteral("Settings..."));
	}

	void stopDebugging()
	{
		if (status("goDebugStatus") != u"Not debugging")
			trigger(QStringLiteral("Stop"));
		QTRY_VERIFY(!isPaused() && status("goDebugStatus") != u"Running" && status("goDebugStatus") != u"Ending...");
	}

private slots:
	void initTestCase()
	{
		nppInstallMessageFilter();
		_go = QStandardPaths::findExecutable(QStringLiteral("go"));
		_delve = QStandardPaths::findExecutable(QStringLiteral("dlv"));
		if (_go.isEmpty())
			QSKIP("Go is not installed");
		if (_first.isEmpty())
		{
			_own = std::make_unique<QTemporaryDir>();
			QVERIFY(_own->isValid());
		}
		_root = _own ? QFileInfo(_own->path()).canonicalFilePath() : _first;
		_project = _root + QStringLiteral("/sample");
		const QString home = _root + QStringLiteral("/home");
		QVERIFY(QDir().mkpath(home));
		qputenv("HOME", home.toUtf8());
		qputenv("XDG_CONFIG_HOME", (home + QStringLiteral("/.config")).toUtf8());
		qputenv("GOCACHE", NPP_TEST_GO_CACHE);
		qputenv("GOPATH", (home + QStringLiteral("/go")).toUtf8());
		qputenv("GOFLAGS", "-mod=mod");
		qputenv("GOPROXY", "off"); // nothing is to be downloaded
		qputenv("GOTELEMETRY", "off");
		qputenv("GOTOOLCHAIN", "local");
		qputenv("BROWSER", "true");

		QVERIFY(writeFile(_project + QStringLiteral("/go.mod"), "module example.com/sample\n\ngo 1.22\n"));
		QVERIFY(writeFile(mainPath(), mainSource));
		QVERIFY(writeFile(_project + QStringLiteral("/calc/calc.go"), calcSource));
		QVERIFY(writeFile(testPath(), testSource));
		const QString config = home + QStringLiteral("/.config/notepad++/plugins/Config");
		QVERIFY(writeFile(config + QStringLiteral("/LanguageClient.json"), "{ \"servers\": [] }"));

		QCoreApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
		QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
		NppParameters::getInstance().load();
		NppParameters::getInstance().setSystemPluginRootDir(std::wstring());
		NppDarkMode::initDarkMode();
		_npp = std::make_unique<Notepad_plus_Window>();
		_npp->init(nullptr, nullptr, L"", &_params);
		mainWindow()->resize(1250, 950);
		mainWindow()->activateWindow();
		QVERIFY(QTest::qWaitForWindowActive(mainWindow()));
		if (qEnvironmentVariableIsSet("NPP_TEST_DARK_MODE")) // for pictures
		{
			command(IDM_SETTING_PREFERENCE);
			QWidget* dark = nppFindControl(mainWindow(), IDC_RADIO_DARKMODE_DARKMODE);
			QVERIFY(dark);
			qobject_cast<QAbstractButton*>(dark)->click();
			dark->window()->hide();
		}
		const QList<ScintillaEditBase*> editors = mainWindow()->centralWidget()->findChildren<ScintillaEditBase*>();
		QCOMPARE(editors.size(), 2);
		_main = editors[0]->isVisible() ? editors[0] : editors[1];
		_sub = (_main == editors[0]) ? editors[1] : editors[0];
		QVERIFY(action(QStringLiteral("Run")));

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

	void init()
	{
		mainWindow()->activateWindow();
		QVERIFY(QTest::qWaitForWindowActive(mainWindow()));
	}

	void cleanup()
	{
		if (QTest::currentTestFailed() && panel())
		{
			qInfo().noquote() << "Page:" << page() << "\nOutput:\n" + output().right(3000) << "\nDebugger:" << status("goDebugStatus") << "\n" + debugOutput().right(2000);
			picture(QStringLiteral("failed-") + QString::fromLatin1(QTest::currentTestFunction()));
		}
	}

	void shortcuts()
	{
		QMultiHash<QString, QString> keys;
		const std::function<void(const QMenu*)> collect = [&](const QMenu* menu)
		{
			for (const QAction* item : menu->actions())
			{
				if (item->menu())
					collect(item->menu());
				else if (!item->shortcut().isEmpty())
					keys.insert(item->shortcut().toString(), item->text());
			}
		};
		for (const QAction* menu : mainWindow()->menuBar()->actions())
		{
			if (menu->menu())
				collect(menu->menu());
		}
		for (const char* key : { "Shift+F10", "Shift+F9", "Ctrl+Shift+F2", "Ctrl+F9", "Ctrl+Shift+F10", "Ctrl+Shift+F9", "Ctrl+F8", "Ctrl+Shift+F8", "F9", "Shift+F8", "Alt+F9", "Alt+F8" })
			QCOMPARE(keys.count(QString::fromLatin1(key)), 1); // no other command has it
	}

	// The document's package, without any configuration
	void runPackage()
	{
		open(mainPath());
		trigger(QStringLiteral("Run"));
		QVERIFY(panel() && panel()->isVisible());
		QTRY_VERIFY_WITH_TIMEOUT(output().contains(QStringLiteral("Ended with code 0")), slow);
		QVERIFY(output().contains(QStringLiteral("result 10 first 7")));
		QVERIFY(output().contains(QStringLiteral("an error at main.go:17")));
		QCOMPARE(runs()->tabText(0), QStringLiteral("sample"));
		QVERIFY(QDir(_project).entryList(QDir::Files) == QStringList({ QStringLiteral("go.mod"), QStringLiteral("main.go") }));
		picture(QStringLiteral("run"));
	}

	// A click on a place in the output opens it
	void outputLink()
	{
		auto* text = runs()->currentWidget()->findChild<QPlainTextEdit*>();
		QTextCursor cursor = text->document()->find(QStringLiteral("main.go:17"));
		QVERIFY(!cursor.isNull());
		cursor.setPosition(cursor.selectionStart() + 3);
		text->setTextCursor(cursor);
		text->ensureCursorVisible();
		const QPoint point = text->cursorRect().center();
		sci(SCI_GOTOLINE, 0);
		QTest::mouseMove(text->viewport(), point);
		QTest::mouseClick(text->viewport(), Qt::LeftButton, Qt::NoModifier, point);
		QTRY_COMPARE(caretLine(), 17);
		QVERIFY(editor()->hasFocus());
	}

	void buildErrors()
	{
		open(mainPath(), lineOf(mainSource, "total := 0"));
		const LRESULT start = sci(SCI_GETCURRENTPOS);
		sci(SCI_INSERTTEXT, static_cast<WPARAM>(start), reinterpret_cast<LPARAM>("\tunused := 1\n"));
		trigger(QStringLiteral("Run")); // which saves it
		QTRY_COMPARE_WITH_TIMEOUT(page(), QStringLiteral("Problems"), slow);
		const auto* problems = part<QTreeWidget>("goProblems");
		QCOMPARE(problems->topLevelItemCount(), 1);
		QVERIFY(problems->topLevelItem(0)->text(0).contains(QStringLiteral("unused")));
		QCOMPARE(problems->topLevelItem(0)->text(1), QStringLiteral("main.go:%1").arg(lineOf(mainSource, "total := 0")));
		sci(SCI_GOTOLINE, 0);
		emit const_cast<QTreeWidget*>(problems)->itemActivated(problems->topLevelItem(0), 0);
		QCOMPARE(caretLine(), lineOf(mainSource, "total := 0"));
		sci(SCI_UNDO);
		command(IDM_FILE_SAVE);
		trigger(QStringLiteral("Build"));
		QTRY_VERIFY_WITH_TIMEOUT(output().contains(QStringLiteral("Done")), slow);
		QCOMPARE(problems->topLevelItemCount(), 0);
		QCOMPARE(readFile(mainPath()), QByteArray(mainSource));
	}

	void configuration()
	{
		const QString variables = QStringLiteral("goConfigurationEnvironment");
		answerNext([&](QDialog* dialog)
		{
			QCOMPARE(dialog->objectName(), QStringLiteral("goConfigurations"));
			auto* list = dialog->findChild<QWidget*>(QStringLiteral("goConfigurationList"));
			QVERIFY(list);
			QCOMPARE(dialog->findChild<QLineEdit*>(QStringLiteral("goConfigurationName"))->text(), QStringLiteral("sample"));
			QCOMPARE(dialog->findChild<QComboBox*>(QStringLiteral("goConfigurationTarget"))->currentText(), QStringLiteral("."));
			auto* edit = dialog->findChild<QWidget*>(variables);
			auto* table = edit->findChild<QTableWidget*>();
			for (const auto& [name, text] : { std::pair("SAMPLE", "from the dialog"), std::pair("GOPATH", "$HOME/elsewhere") })
			{
				QTest::keyClick(edit->findChild<QPushButton*>(QStringLiteral("goAddVariable")), Qt::Key_Return); // not OK
				QVERIFY(dialog->isVisible());
				table->item(table->rowCount() - 1, 0)->setText(QString::fromLatin1(name));
				table->item(table->rowCount() - 1, 1)->setText(QString::fromLatin1(text));
			}
			if (const QString dir = qEnvironmentVariable("NPP_TEST_PLUGINS_DIR"); !dir.isEmpty())
				dialog->grab().save(dir + QStringLiteral("/golang-configurations.png"));
			dialog->accept();
		});
		trigger(QStringLiteral("Edit Configurations..."));
		QTRY_COMPARE(part<QComboBox>("goConfigurationChoice")->currentText(), QStringLiteral("sample"));
		QCOMPARE(setting(QStringLiteral("current")).toString(), QStringLiteral("sample"));
		trigger(QStringLiteral("Run"));
		QTRY_VERIFY_WITH_TIMEOUT(output().contains(QStringLiteral("Ended with code 0")), slow);
		QVERIFY(output().contains(QStringLiteral("from the dialog %1/home/elsewhere").arg(_root)));
	}

	void input()
	{
		setArguments(QStringLiteral("echo"));
		trigger(QStringLiteral("Run"));
		QLineEdit* line = nullptr;
		QTRY_VERIFY_WITH_TIMEOUT((line = runs()->currentWidget()->findChild<QLineEdit*>(QStringLiteral("goInput"))) && line->isVisible(), slow);
		line->setFocus();
		QTest::keyClicks(line, QStringLiteral("one line"));
		QTest::keyClick(line, Qt::Key_Return);
		QTRY_VERIFY(output().contains(QStringLiteral("got one line")));
		QTest::keyClick(line, Qt::Key_D, Qt::ControlModifier);
		QTRY_VERIFY(output().contains(QStringLiteral("end of input")));
		QTRY_VERIFY(output().contains(QStringLiteral("Ended with code 0")));
	}

	// What it uses, and that Stop ends it
	void monitorAndStop()
	{
		setArguments(QStringLiteral("serve"));
		trigger(QStringLiteral("Golang Panel")); // hidden, and Run brings it back
		QVERIFY(!panel()->isVisible());
		pages()->setCurrentWidget(pageNamed(QStringLiteral("Monitor")));
		part<QCheckBox>("goMonitorDetails")->setChecked(true);
		trigger(QStringLiteral("Run"));
		QVERIFY(panel()->isVisible());
		QTRY_VERIFY_WITH_TIMEOUT(status("goMonitorStatus").startsWith(QStringLiteral("Running for")), slow);
		pages()->setCurrentWidget(pageNamed(QStringLiteral("Monitor")));
		const auto chart = [this](const QString& name) -> QWidget*
		{
			for (QWidget* widget : pageNamed(QStringLiteral("Monitor"))->findChildren<QWidget*>())
			{
				if (widget->accessibleName() == name)
					return widget;
			}
			return nullptr;
		};
		QTRY_VERIFY_WITH_TIMEOUT(chart(QStringLiteral("Goroutines"))->isVisible(), 10000);
		QTRY_VERIFY_WITH_TIMEOUT(chart(QStringLiteral("Processor"))->accessibleDescription().section(u' ', 0, 0).toDouble() > 0, 10000);
		QVERIFY(chart(QStringLiteral("Memory"))->accessibleDescription().endsWith(QStringLiteral("MB")));
		QVERIFY(chart(QStringLiteral("Threads"))->accessibleDescription().toInt() > 1);
		QVERIFY(chart(QStringLiteral("Heap"))->accessibleDescription().endsWith(QStringLiteral("B")));
		QTest::qWait(qEnvironmentVariable("NPP_TEST_PLUGINS_DIR").isEmpty() ? 0 : 6000);
		picture(QStringLiteral("monitor"));
		trigger(QStringLiteral("Stop"));
		QTRY_VERIFY(output().contains(QStringLiteral("Ended by a signal")));
		QTRY_COMPARE_WITH_TIMEOUT(status("goMonitorStatus"), QStringLiteral("Has ended"), 5000);
		part<QCheckBox>("goMonitorDetails")->setChecked(false);
		QCOMPARE(readFile(mainPath()), QByteArray(mainSource)); // the helper is nowhere in the project
		QCOMPARE(QDir(_project).entryList(QDir::Files).size(), 2);
	}

	// ---- Breakpoints ----

	void breakpoints()
	{
		open(mainPath());
		QTRY_VERIFY(sci(SCI_GETMARGINWIDTHN, goMargin) > 0);
		const int line = lineOf(mainSource, "total = calc.Add");
		clickMargin(line);
		QTRY_COMPARE(marks(line), QList<int>{ SC_MARK_CIRCLE });
		QVERIFY(!(sci(SCI_MARKERGET, static_cast<WPARAM>(line - 1)) & (1 << 20))); // no bookmark
		QCOMPARE(marks(lineOf(mainSource, "func main()")), QList<int>{ SC_MARK_ARROW });

		// It goes with its line
		sci(SCI_GOTOLINE, static_cast<WPARAM>(line - 3));
		sci(SCI_INSERTTEXT, static_cast<WPARAM>(sci(SCI_GETCURRENTPOS)), reinterpret_cast<LPARAM>("\n\n"));
		QTRY_COMPARE(marks(line + 2), QList<int>{ SC_MARK_CIRCLE });
		QVERIFY(marks(line).isEmpty());
		sci(SCI_UNDO);
		QTRY_COMPARE(marks(line), QList<int>{ SC_MARK_CIRCLE });
		command(IDM_FILE_SAVE);

		// Other documents have no margin for them
		QVERIFY(writeFile(_root + QStringLiteral("/notes.txt"), "text\n"));
		open(_root + QStringLiteral("/notes.txt"));
		QTRY_COMPARE(sci(SCI_GETMARGINWIDTHN, goMargin), 0);
		open(mainPath());
		QTRY_COMPARE(marks(line), QList<int>{ SC_MARK_CIRCLE });
		if (!panel() || !panel()->isVisible())
			trigger(QStringLiteral("Golang Panel"));
		pages()->setCurrentWidget(pageNamed(QStringLiteral("Debug")));
		QVERIFY(row(part<QTreeWidget>("goBreakpoints"), QStringLiteral("main.go:%1").arg(line)));
	}

	void debugProgram()
	{
		if (_delve.isEmpty())
			QSKIP("Delve is not installed");
		setArguments(QString());
		open(mainPath(), 1);
		const int line = lineOf(mainSource, "total = calc.Add");
		trigger(QStringLiteral("Debug"));
		QTRY_VERIFY_WITH_TIMEOUT(isPaused(), slow);
		QCOMPARE(page(), QStringLiteral("Debug"));
		QTRY_COMPARE(caretLine(), line);
		QTRY_VERIFY(marks(line).contains(SC_MARK_SHORTARROW));
		QTRY_COMPARE(value(QStringLiteral("n")), QStringLiteral("5"));
		QCOMPARE(value(QStringLiteral("i")), QStringLiteral("0"));
		const auto* frames = part<QTreeWidget>("goFrames");
		QCOMPARE(frames->topLevelItem(0)->text(0), QStringLiteral("main.sum"));
		QCOMPARE(frames->topLevelItem(1)->text(0), QStringLiteral("main.main"));
		QTRY_VERIFY(part<QComboBox>("goGoroutines")->currentText().contains(QStringLiteral("Go 1")));
		// Beside the code
		const auto annotation = [this](int number)
		{
			QByteArray text(static_cast<qsizetype>(sci(SCI_EOLANNOTATIONGETTEXT, static_cast<WPARAM>(number - 1))), '\0');
			sci(SCI_EOLANNOTATIONGETTEXT, static_cast<WPARAM>(number - 1), reinterpret_cast<LPARAM>(text.data()));
			return QString::fromUtf8(text);
		};
		QTRY_VERIFY(annotation(line).contains(QStringLiteral("total = 0")));
		// The line where it is has a colour of its own, which the caret's line does not hide
		const auto colorOf = [this](int number)
		{
			QWidget* viewport = qobject_cast<QAbstractScrollArea*>(editor())->viewport();
			const QImage image = viewport->grab().toImage();
			const int y = static_cast<int>(sci(SCI_POINTYFROMPOSITION, 0, sci(SCI_POSITIONFROMLINE, static_cast<WPARAM>(number - 1)))) + 4;
			return image.pixelColor(QPoint(viewport->width() - 30, y) * image.devicePixelRatio());
		};
		const QColor here = colorOf(line);
		QVERIFY2(here.blue() + 30 < here.red(), qPrintable(here.name()));
		QCOMPARE(colorOf(line + 3).name(), colorOf(line + 4).name());
		picture(QStringLiteral("debug"));
	}

	void steps()
	{
		if (_delve.isEmpty())
			QSKIP("Delve is not installed");
		const int line = lineOf(mainSource, "total = calc.Add");
		// F7 and F8 while debugging, as the desktop sends them
		const auto press = [this](Qt::Key key)
		{
			QWindow* window = mainWindow()->windowHandle();
			QTest::simulateEvent(window, true, key, Qt::NoModifier, QString(), false);
			QTest::simulateEvent(window, false, key, Qt::NoModifier, QString(), false);
		};
		editor()->setFocus();
		press(Qt::Key_F8);
		QTRY_COMPARE(caretLine(), line - 1);
		QTRY_VERIFY(isPaused());
		press(Qt::Key_F8);
		QTRY_COMPARE(caretLine(), line);
		QTRY_COMPARE(value(QStringLiteral("i")), QStringLiteral("1"));
		QTRY_VERIFY(isPaused());
		press(Qt::Key_F7);
		QTRY_VERIFY(currentPath().endsWith(QStringLiteral("calc.go")));
		QTRY_COMPARE(value(QStringLiteral("b")), QStringLiteral("1"));
		trigger(QStringLiteral("Step Out"));
		QTRY_COMPARE(currentPath(), mainPath());
		QTRY_VERIFY(isPaused());
		QVERIFY(editor() == _main); // F8 would have gone to the other view otherwise
		// A caller's variables
		auto* frames = part<QTreeWidget>("goFrames");
		QTRY_VERIFY(frames->topLevelItemCount() > 1 && frames->topLevelItem(1)->text(0) == u"main.main");
		QTest::mouseClick(frames->viewport(), Qt::LeftButton, Qt::NoModifier, frames->visualItemRect(frames->topLevelItem(1)).center());
		QTRY_COMPARE(caretLine(), lineOf(mainSource, "result := sum(5)"));
		QTRY_COMPARE(value(QStringLiteral("p")), QStringLiteral("main.point {X: 1, Y: 2, Name: \"first\"}"));
	}

	void variables()
	{
		if (_delve.isEmpty())
			QSKIP("Delve is not installed");
		auto* tree = part<QTreeWidget>("goVariables");
		row(tree, QStringLiteral("p"))->setExpanded(true);
		QTRY_COMPARE(value(QStringLiteral("Name")), QStringLiteral("\"first\""));
		change(QStringLiteral("Y"), QStringLiteral("5"));
		QTRY_VERIFY(value(QStringLiteral("p")).contains(QStringLiteral("Y: 5")));
		QTRY_COMPARE(value(QStringLiteral("Y")), QStringLiteral("5")); // still open, from new values
		change(QStringLiteral("Name"), QStringLiteral("\"changed\"")); // which Delve cannot do in a caller
		QTRY_VERIFY(debugOutput().contains(QStringLiteral("Name cannot be changed: a text can only be changed in the function where")));
		QTRY_COMPARE(value(QStringLiteral("Name")), QStringLiteral("\"first\""));
		change(QStringLiteral("X"), QStringLiteral("nonsense"));
		QTRY_VERIFY(debugOutput().contains(QStringLiteral("X cannot be changed")));
		QTRY_COMPARE(value(QStringLiteral("X")), QStringLiteral("1"));

		// Of two variables with the same name, the one of the chosen function, and only from a plain value
		change(QStringLiteral("n"), QStringLiteral("n + 1"));
		QTRY_VERIFY(debugOutput().contains(QStringLiteral("n cannot be changed: other variables can only be used in the function where")));
		QTRY_COMPARE(value(QStringLiteral("n")), QStringLiteral("6"));
		change(QStringLiteral("n"), QStringLiteral("-0x10"));
		QTRY_COMPARE(value(QStringLiteral("n")), QStringLiteral("-16"));
		auto* frames = part<QTreeWidget>("goFrames");
		const auto choose = [frames](int frame)
		{
			QTest::mouseClick(frames->viewport(), Qt::LeftButton, Qt::NoModifier, frames->visualItemRect(frames->topLevelItem(frame)).center());
		};
		choose(0);
		QTRY_COMPARE(value(QStringLiteral("n")), QStringLiteral("5"));
		choose(1);
		QTRY_COMPARE(value(QStringLiteral("n")), QStringLiteral("-16"));
		row(tree, QStringLiteral("p"))->setExpanded(true);

		// A long list comes in parts
		row(tree, QStringLiteral("list"))->setExpanded(true);
		QTreeWidgetItem* part2 = nullptr;
		QTRY_VERIFY((part2 = row(tree, QStringLiteral("[100\u2026199]"))));
		part2->setExpanded(true);
		QTRY_COMPARE(value(QStringLiteral("[120]")), QStringLiteral("7"));
		row(tree, QStringLiteral("list"))->setExpanded(false);
		picture(QStringLiteral("variables"));

		// An expression, and a watch
		auto* field = part<QLineEdit>("goExpression");
		field->setFocus();
		field->setText(QStringLiteral("p.X + p.Y * 10"));
		QTest::keyClick(field, Qt::Key_Return);
		QTRY_VERIFY(debugOutput().contains(QStringLiteral("p.X + p.Y * 10 = 51")));
		editor()->setFocus();
		const LRESULT at = sci(SCI_POSITIONFROMLINE, static_cast<WPARAM>(lineOf(mainSource, "result\", result, p.Name") - 1));
		sci(SCI_SETTARGETRANGE, static_cast<WPARAM>(at), at + 100);
		const LRESULT name = sci(SCI_SEARCHINTARGET, 6, reinterpret_cast<LPARAM>("p.Name"));
		QVERIFY(name > 0);
		sci(SCI_GOTOPOS, static_cast<WPARAM>(name + 4));
		trigger(QStringLiteral("Watch Expression"));
		QTRY_COMPARE(value(QStringLiteral("p.Name")), QStringLiteral("\"first\""));

		// The value under the mouse
		const QPoint point(static_cast<int>(sci(SCI_POINTXFROMPOSITION, 0, name + 4)) + 2, static_cast<int>(sci(SCI_POINTYFROMPOSITION, 0, name + 4)) + 5);
		QWidget* viewport = qobject_cast<QAbstractScrollArea*>(editor())->viewport();
		QHelpEvent help(QEvent::ToolTip, point, viewport->mapToGlobal(point));
		QCoreApplication::sendEvent(viewport, &help);
		QTRY_VERIFY2(QToolTip::text().contains(QStringLiteral("first")), qPrintable(QToolTip::text()));
		QToolTip::hideText();
	}

	void runToCaretAndEnd()
	{
		if (_delve.isEmpty())
			QSKIP("Delve is not installed");
		// Without the breakpoint it goes to the caret
		const int line = lineOf(mainSource, "total = calc.Add");
		open(mainPath(), line);
		trigger(QStringLiteral("Toggle Breakpoint"));
		QTRY_VERIFY(!marks(line).contains(SC_MARK_CIRCLE));
		const int target = lineOf(mainSource, "fmt.Println(\"result");
		open(mainPath(), target);
		trigger(QStringLiteral("Run to Caret"));
		QTRY_VERIFY(marks(target).contains(SC_MARK_SHORTARROW));
		QTRY_COMPARE(value(QStringLiteral("result")), QStringLiteral("10"));
		QTRY_COMPARE(value(QStringLiteral("Name")), QStringLiteral("\"first\"")); // still open
		change(QStringLiteral("Name"), QStringLiteral("\"changed\""));
		QTRY_VERIFY(value(QStringLiteral("p")).contains(QStringLiteral("changed")));
		trigger(QStringLiteral("Resume"));
		QTRY_COMPARE(status("goDebugStatus"), QStringLiteral("Ended with code 0"));
		QVERIFY(debugOutput().contains(QStringLiteral("result 10 changed 7")));
		QTRY_VERIFY(!marks(target).contains(SC_MARK_SHORTARROW));
		QCOMPARE(sci(SCI_EOLANNOTATIONGETTEXT, static_cast<WPARAM>(target - 1)), 0);
	}

	void conditions()
	{
		if (_delve.isEmpty())
			QSKIP("Delve is not installed");
		const int line = lineOf(mainSource, "total = calc.Add");
		open(mainPath(), line);
		answerNext([](QDialog* dialog)
		{
			dialog->findChild<QLineEdit*>(QStringLiteral("goBreakpointCondition"))->setText(QStringLiteral("i == 3"));
			dialog->accept();
		});
		trigger(QStringLiteral("Edit Breakpoint..."));
		const int logged = lineOf(mainSource, "result := sum(5)");
		open(mainPath(), logged);
		answerNext([](QDialog* dialog)
		{
			dialog->findChild<QLineEdit*>(QStringLiteral("goBreakpointMessage"))->setText(QStringLiteral("the name is {p.Name}"));
			dialog->accept();
		});
		trigger(QStringLiteral("Edit Breakpoint..."));
		open(mainPath(), lineOf(mainSource, "X, Y int"));
		trigger(QStringLiteral("Toggle Breakpoint")); // where no code is
		trigger(QStringLiteral("Debug"));
		QTRY_VERIFY_WITH_TIMEOUT(isPaused(), slow);
		QTRY_COMPARE(value(QStringLiteral("i")), QStringLiteral("3"));
		QVERIFY2(debugOutput().contains(QStringLiteral("the name is")), qPrintable(debugOutput()));
		const QTreeWidgetItem* refused = row(part<QTreeWidget>("goBreakpoints"), QStringLiteral("main.go:%1").arg(lineOf(mainSource, "X, Y int")));
		QVERIFY(refused);
		QVERIFY2(refused->text(1).contains(QStringLiteral("could not find statement")), qPrintable(refused->text(1)));
		stopDebugging();
		for (const int number : { line, logged, lineOf(mainSource, "X, Y int") })
		{
			open(mainPath(), number);
			trigger(QStringLiteral("Toggle Breakpoint"));
		}
		QTRY_COMPARE(part<QTreeWidget>("goBreakpoints")->topLevelItemCount(), 0);
	}

	void pauseInputAndPanic()
	{
		if (_delve.isEmpty())
			QSKIP("Delve is not installed");
		setArguments(QStringLiteral("echo"));
		trigger(QStringLiteral("Debug"));
		QTRY_COMPARE_WITH_TIMEOUT(status("goDebugStatus"), QStringLiteral("Running"), slow);
		auto* line = pageNamed(QStringLiteral("Debug"))->findChild<QLineEdit*>(QStringLiteral("goInput"));
		QVERIFY(line->isVisible());
		line->setFocus();
		QTest::keyClicks(line, QStringLiteral("while debugging"));
		QTest::keyClick(line, Qt::Key_Return);
		QTRY_VERIFY(debugOutput().contains(QStringLiteral("got while debugging")));
		trigger(QStringLiteral("Pause"));
		QTRY_VERIFY(isPaused());
		QTRY_VERIFY(part<QTreeWidget>("goFrames")->topLevelItemCount() > 2);
		QTRY_COMPARE(currentPath(), mainPath()); // rather than in Go's own code, where it waits
		QTRY_COMPARE(caretLine(), lineOf(mainSource, "for lines.Scan()"));
		stopDebugging();

		setArguments(QStringLiteral("panic"));
		trigger(QStringLiteral("Debug"));
		QTRY_VERIFY_WITH_TIMEOUT(isPaused(), slow);
		QVERIFY2(debugOutput().contains(QStringLiteral("nil pointer dereference")), qPrintable(debugOutput()));
		QTRY_COMPARE(caretLine(), lineOf(mainSource, "fmt.Println(p.X)"));
		stopDebugging();
	}

	void goroutines()
	{
		if (_delve.isEmpty())
			QSKIP("Delve is not installed");
		setArguments(QStringLiteral("workers"));
		const int line = lineOf(mainSource, "return total");
		open(mainPath(), line);
		trigger(QStringLiteral("Toggle Breakpoint"));
		trigger(QStringLiteral("Debug"));
		QTRY_VERIFY_WITH_TIMEOUT(isPaused(), slow);
		auto* choice = part<QComboBox>("goGoroutines");
		QTRY_VERIFY(choice->count() >= 2);
		const auto* frames = part<QTreeWidget>("goFrames");
		QTRY_COMPARE(frames->topLevelItem(0)->text(0), QStringLiteral("main.sum"));
		QVERIFY(!choice->currentText().startsWith(QStringLiteral("[Go 1]")));
		// What main() waits for, in its own line rather than in Go's code
		int main = -1;
		for (int i = 0; i < choice->count(); ++i)
			main = choice->itemText(i).startsWith(QStringLiteral("[Go 1]")) ? i : main;
		QVERIFY(main >= 0);
		const int stopped = choice->currentIndex();
		const auto choose = [choice](int goroutine)
		{
			choice->setCurrentIndex(goroutine);
			emit choice->activated(goroutine);
		};
		QTRY_VERIFY(!value(QStringLiteral("n")).isEmpty());
		const QString n = value(QStringLiteral("n"));
		choose(main);
		QTRY_COMPARE(caretLine(), lineOf(mainSource, "both := <-results"));
		QTRY_VERIFY(value(QStringLiteral("results")).startsWith(QStringLiteral("chan int")));
		// Its variables, and not those of the same name where the program has stopped
		QTRY_COMPARE(value(QStringLiteral("n")), QStringLiteral("2"));
		change(QStringLiteral("n"), QStringLiteral("0x7")); // so that 7 is Delve's answer and not what was typed
		QTRY_COMPARE(value(QStringLiteral("n")), QStringLiteral("7"));
		// The innermost function of this goroutine is not where the program has stopped either
		QTest::mouseClick(frames->viewport(), Qt::LeftButton, Qt::NoModifier, frames->visualItemRect(frames->topLevelItem(0)).center());
		const QTreeWidgetItem* locals = part<QTreeWidget>("goVariables")->topLevelItem(0);
		QTRY_VERIFY(value(QStringLiteral("n")).isEmpty() && locals->childCount() > 0);
		const QString inner = locals->child(0)->text(0);
		change(inner, QStringLiteral("n + 1"));
		QTRY_VERIFY2(debugOutput().contains(inner + QStringLiteral(" cannot be changed: other variables can only be used in")), qPrintable(debugOutput()));
		choose(stopped);
		QTRY_COMPARE(frames->topLevelItem(0)->text(0), QStringLiteral("main.sum"));
		QTRY_COMPARE(value(QStringLiteral("n")), n);
		stopDebugging();
		open(mainPath(), line);
		trigger(QStringLiteral("Toggle Breakpoint"));
	}

	// ---- Another machine ----

	// A program that was built in another folder, with a Delve that waits for who connects
	bool startRemote(QProcess& delve, QString* address, QString* process)
	{
		const QString there = _root + QStringLiteral("/there");
		for (const char* file : { "go.mod", "main.go", "calc/calc.go" })
		{
			if (!writeFile(there + u'/' + QString::fromLatin1(file), readFile(_project + u'/' + QString::fromLatin1(file))))
				return false;
		}
		QProcess build;
		build.setWorkingDirectory(there);
		build.start(_go, { QStringLiteral("build"), QStringLiteral("-gcflags=all=-N -l"), QStringLiteral("-o"), QStringLiteral("program"), QStringLiteral(".") });
		if (!build.waitForFinished(slow) || build.exitCode() != 0)
			return false;
		delve.setProcessChannelMode(QProcess::MergedChannels);
		delve.start(_delve, { QStringLiteral("exec"), QStringLiteral("--headless"), QStringLiteral("--accept-multiclient"), QStringLiteral("--continue"), QStringLiteral("--check-go-version=false"),
			QStringLiteral("--listen=127.0.0.1:0"), there + QStringLiteral("/program"), QStringLiteral("--"), QStringLiteral("serve") });
		QByteArray output;
		while (!output.contains("listening at: ") || !output.contains('\n'))
		{
			if (!delve.waitForReadyRead(10000))
				return false;
			output += delve.readAll();
		}
		*address = QString::fromUtf8(output.mid(output.indexOf("listening at: ") + 14)).section(u'\n', 0, 0).trimmed();
		for (int i = 0; i < 100 && process->isEmpty(); ++i)
		{
			QTest::qWait(50);
			const QString tasks = QStringLiteral("/proc/%1/task").arg(delve.processId()); // any of which may have started it
			for (const QString& task : QDir(tasks).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
			{
				for (const QByteArray& child : readFile(tasks + u'/' + task + QStringLiteral("/children")).simplified().split(' '))
				{
					if (QFile::symLinkTarget(QStringLiteral("/proc/%1/exe").arg(QString::fromLatin1(child))) == there + QStringLiteral("/program"))
						*process = QString::fromLatin1(child);
				}
			}
		}
		return !process->isEmpty();
	}

	void remote()
	{
		if (_delve.isEmpty())
			QSKIP("Delve is not installed");
		QProcess delve;
		QString address;
		QString process;
		// It would go on without its Delve
		const auto end = qScopeGuard([&process]()
		{
			if (process.toInt() > 0)
				::kill(process.toInt(), SIGKILL);
		});
		QVERIFY(startRemote(delve, &address, &process));
		const auto isGoingOn = [&process]()
		{
			// Its processor time grows, which that of one that is stopped does not
			const auto ticks = [&process]() { return readFile(QStringLiteral("/proc/%1/stat").arg(process)).split(' ').value(13).toLongLong(); };
			const qlonglong before = ticks();
			return QTest::qWaitFor([&]() { return ticks() > before; }, 5000);
		};
		QVERIFY(isGoingOn());

		// ssh is played by a script that does the same with its arguments
		const QString script = _root + QStringLiteral("/bin/ssh");
		QVERIFY(writeFile(script, "#!/bin/bash\necho \"$@\" > '" + _root.toUtf8() + "/ssh-arguments'\nwhile [ \"$1\" != -W ]; do shift; done\nexec 3<>\"/dev/tcp/${2%:*}/${2##*:}\"\ncat <&3 &\nexec cat >&3\n"));
		QVERIFY(QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
		const QByteArray path = qgetenv("PATH");
		qputenv("PATH", (_root + QStringLiteral("/bin:")).toUtf8() + path);

		const int line = lineOf(mainSource, "total = calc.Add");
		open(mainPath(), line);
		trigger(QStringLiteral("Toggle Breakpoint"));
		const int watched = part<QComboBox>("goMonitorProcesses")->count();
		for (const bool isThroughSsh : { false, true })
		{
			answerNext([&](QDialog* dialog)
			{
				if (!isThroughSsh)
					dialog->findChild<QPushButton*>(QStringLiteral("goAddRemote"))->click();
				dialog->findChild<QLineEdit*>(QStringLiteral("goRemoteAddress"))->setText(address);
				dialog->findChild<QLineEdit*>(QStringLiteral("goRemoteSsh"))->setText(isThroughSsh ? QStringLiteral("me@there") : QString());
				if (const QString dir = qEnvironmentVariable("NPP_TEST_PLUGINS_DIR"); !dir.isEmpty())
					dialog->grab().save(dir + QStringLiteral("/golang-remote.png"));
				dialog->accept();
			});
			trigger(QStringLiteral("Edit Configurations..."));
			QTRY_COMPARE(part<QComboBox>("goConfigurationChoice")->currentText(), QStringLiteral("remote"));
			QTRY_COMPARE(setting(QStringLiteral("configurations")).toArray().last().toObject()[u"ssh"].toString(), isThroughSsh ? QStringLiteral("me@there") : QString());
			open(mainPath(), 1);
			trigger(QStringLiteral("Debug"));
			QTRY_VERIFY2_WITH_TIMEOUT(isPaused(), qPrintable(debugOutput()), slow);
			QTRY_COMPARE(caretLine(), line);
			QCOMPARE(currentPath(), mainPath()); // and not the file of the folder there
			QTRY_COMPARE(value(QStringLiteral("n")), QStringLiteral("1000000"));
			trigger(QStringLiteral("Step Into (F7 while debugging)"));
			QTRY_COMPARE(currentPath(), _project + QStringLiteral("/calc/calc.go"));
			QTRY_VERIFY(isPaused());
			QCOMPARE(part<QComboBox>("goMonitorProcesses")->count(), watched); // it is none of this machine
			// It goes on there when debugging is stopped, without the breakpoint
			stopDebugging();
			QVERIFY(isGoingOn());
		}
		QVERIFY2(readFile(_root + QStringLiteral("/ssh-arguments")).contains("-W " + address.toUtf8() + " -- me@there"), readFile(_root + QStringLiteral("/ssh-arguments")).constData());
		qputenv("PATH", path);
		trigger(QStringLiteral("Run")); // which it cannot be
		QTRY_VERIFY(!QApplication::activeModalWidget());

		// Ended with the session, if chosen
		answerNext([&](QDialog* dialog)
		{
			dialog->findChild<QLineEdit*>(QStringLiteral("goRemoteSsh"))->clear();
			dialog->findChild<QCheckBox*>(QStringLiteral("goRemoteEnds"))->setChecked(true);
			dialog->accept();
		});
		trigger(QStringLiteral("Edit Configurations..."));
		QTRY_COMPARE(setting(QStringLiteral("configurations")).toArray().last().toObject()[u"endRemote"].toBool(), true);
		trigger(QStringLiteral("Debug"));
		QTRY_VERIFY2_WITH_TIMEOUT(isPaused(), qPrintable(debugOutput()), slow);
		trigger(QStringLiteral("Stop"));
		QTRY_VERIFY_WITH_TIMEOUT(delve.state() == QProcess::NotRunning, slow);
		QTRY_VERIFY(::kill(process.toInt(), 0) != 0);
		process.clear();
		QTRY_VERIFY(!isPaused());

		// And with nobody there
		trigger(QStringLiteral("Debug"));
		QTRY_VERIFY2(status("goDebugStatus").contains(QStringLiteral("There is no connection to %1").arg(address)), qPrintable(status("goDebugStatus")));
		open(mainPath(), line);
		trigger(QStringLiteral("Toggle Breakpoint"));
		part<QComboBox>("goConfigurationChoice")->setCurrentIndex(1);
		emit part<QComboBox>("goConfigurationChoice")->activated(1);
	}

	// One that runs already
	void attach()
	{
		if (_delve.isEmpty())
			QSKIP("Delve is not installed");
		setArguments(QStringLiteral("serve"));
		trigger(QStringLiteral("Run"));
		int program = 0;
		waitForProgram(&program);
		const QString process = QString::number(program);
		answerNext([process](QDialog* dialog)
		{
			QCOMPARE(dialog->objectName(), QStringLiteral("goProcesses"));
			auto* tree = dialog->findChild<QTreeWidget*>();
			dialog->findChild<QLineEdit*>()->setText(process);
			QVERIFY(tree->currentItem());
			QCOMPARE(tree->currentItem()->text(1), QStringLiteral("sample"));
			QCOMPARE(tree->currentItem()->text(2), QStringLiteral("yes"));
			dialog->accept();
		});
		trigger(QStringLiteral("Debug a Running Program..."));
		QTRY_COMPARE(page(), QStringLiteral("Debug"));
		if (readFile(QStringLiteral("/proc/sys/kernel/yama/ptrace_scope")).trimmed().toInt() > 1)
			QSKIP("The system allows no debugger");
		QTRY_VERIFY2_WITH_TIMEOUT(status("goDebugStatus") == u"Running", qPrintable(debugOutput()), slow);
		trigger(QStringLiteral("Pause"));
		QTRY_VERIFY(isPaused());
		QTRY_VERIFY(!part<QTreeWidget>("goFrames")->findItems(QStringLiteral("main.main"), Qt::MatchExactly).isEmpty());
		stopDebugging();
		pages()->setCurrentIndex(0);
		QVERIFY(!output().contains(QStringLiteral("Ended"))); // it goes on
		trigger(QStringLiteral("Stop"));
		QTRY_VERIFY(output().contains(QStringLiteral("Ended by a signal")));
		setArguments(QString());
		_attachesAtEnd = true;
	}

	// ---- Tests ----

	void testProject()
	{
		open(testPath());
		trigger(QStringLiteral("Test Project"));
		QCOMPARE(page(), QStringLiteral("Tests"));
		QTRY_VERIFY_WITH_TIMEOUT(status("goTestsStatus").contains(QStringLiteral(" in ")), slow);
		QVERIFY2(status("goTestsStatus").startsWith(QStringLiteral("sample: 2 passed, 1 failed, 1 skipped")), qPrintable(status("goTestsStatus")));
		auto* tree = part<QTreeWidget>("goTests");
		QVERIFY(row(tree, QStringLiteral("TestAdd"))->text(1).startsWith(QStringLiteral("\u2713 passed")));
		QTreeWidgetItem* bad = row(tree, QStringLiteral("bad_one"));
		QVERIFY(bad && bad->text(1).startsWith(QStringLiteral("\u2717 failed")));
		QCOMPARE(tree->currentItem(), bad); // the first that failed
		QVERIFY(pageNamed(QStringLiteral("Tests"))->findChild<QPlainTextEdit*>()->toPlainText().contains(QStringLiteral("got 3")));
		sci(SCI_GOTOLINE, 0);
		emit tree->itemDoubleClicked(bad, 0);
		QCOMPARE(caretLine(), lineOf(testSource, "t.Errorf(\"got"));
		picture(QStringLiteral("tests"));

		// Those that failed again
		panel()->findChild<QWidget*>(QStringLiteral("goTestsFailed"))->setFocus();
		QTest::mouseClick(panel()->findChild<QWidget*>(QStringLiteral("goTestsFailed")), Qt::LeftButton);
		QTRY_VERIFY_WITH_TIMEOUT(status("goTestsStatus").contains(QStringLiteral(" in ")), slow);
		QVERIFY2(status("goTestsStatus").startsWith(QStringLiteral("TestMax: 1 passed, 1 failed in")), qPrintable(status("goTestsStatus")));
		QVERIFY(!row(tree, QStringLiteral("TestAdd")));
	}

	void testAtCaret()
	{
		open(testPath(), lineOf(testSource, "got := Add"));
		trigger(QStringLiteral("Run Test at Caret"));
		QTRY_VERIFY_WITH_TIMEOUT(status("goTestsStatus").contains(QStringLiteral(" in ")), slow);
		QVERIFY2(status("goTestsStatus").startsWith(QStringLiteral("TestAdd: 1 passed in")), qPrintable(status("goTestsStatus")));
		// A benchmark, from the arrow in the margin
		choose(QStringLiteral("Run BenchmarkAdd"), [this]() { clickMargin(lineOf(testSource, "func BenchmarkAdd")); });
		QTRY_VERIFY_WITH_TIMEOUT(status("goTestsStatus").contains(QStringLiteral(" in ")), slow);
		QVERIFY(row(part<QTreeWidget>("goTests"), QStringLiteral("BenchmarkAdd")));
		QVERIFY(row(part<QTreeWidget>("goTests"), QStringLiteral("BenchmarkAdd"))->text(1).contains(QStringLiteral("ns/op")));
		QCOMPARE(QDir(_project + QStringLiteral("/calc")).entryList(QDir::Files).size(), 2);
	}

	void debugTest()
	{
		if (_delve.isEmpty())
			QSKIP("Delve is not installed");
		const int line = lineOf(testSource, "if got != 3");
		open(testPath(), line);
		trigger(QStringLiteral("Toggle Breakpoint"));
		trigger(QStringLiteral("Debug Test at Caret"));
		QTRY_VERIFY_WITH_TIMEOUT(isPaused(), slow);
		QTRY_COMPARE(value(QStringLiteral("got")), QStringLiteral("3"));
		trigger(QStringLiteral("Resume"));
		QTRY_VERIFY(debugOutput().contains(QStringLiteral("--- PASS: TestAdd")));
		QTRY_COMPARE(status("goDebugStatus"), QStringLiteral("Ended with code 0"));
		open(testPath(), line);
		trigger(QStringLiteral("Toggle Breakpoint"));
	}

	void coverage()
	{
		trigger(QStringLiteral("Test Project with Coverage"));
		QTRY_VERIFY_WITH_TIMEOUT(status("goCoverageStatus").contains(QStringLiteral("are covered")), slow);
		QCOMPARE(page(), QStringLiteral("Coverage"));
		auto* tree = part<QTreeWidget>("goCoverage");
		const QTreeWidgetItem* file = row(tree, QStringLiteral("calc.go"));
		QVERIFY(file);
		QCOMPARE(file->text(2), QStringLiteral("3/4"));
		emit tree->itemActivated(const_cast<QTreeWidgetItem*>(file), 0);
		QVERIFY(currentPath().endsWith(QStringLiteral("calc.go")));
		QCOMPARE(caretLine(), lineOf(calcSource, "return b"));
		QTRY_COMPARE(marks(lineOf(calcSource, "return b")), QList<int>{ SC_MARK_LEFTRECT });
		QVERIFY(marks(lineOf(calcSource, "// Max")).isEmpty());
		picture(QStringLiteral("coverage"));

		// Of the program, which has not used Max()
		trigger(QStringLiteral("Run with Coverage"));
		QTRY_VERIFY_WITH_TIMEOUT(page() == u"Coverage" && row(tree, QStringLiteral("main.go")) && row(tree, QStringLiteral("calc.go"))->text(2) == u"1/4", slow);
		QVERIFY(!row(tree, QStringLiteral("npp_go_helper.go")));

		open(mainPath());
		QTRY_VERIFY(isCovered(lineOf(mainSource, "result := sum(5)")));
		QVERIFY(!isCovered(lineOf(mainSource, "sum(1000000)")));

		// And of one that goes on until it is stopped
		int process = 0;
		setArguments(QStringLiteral("serve"));
		trigger(QStringLiteral("Run with Coverage"));
		waitForProgram(&process);
		QTest::qWait(300);
		trigger(QStringLiteral("Stop"));
		QTRY_VERIFY_WITH_TIMEOUT(page() == u"Coverage", slow);
		open(mainPath());
		QTRY_VERIFY(isCovered(lineOf(mainSource, "sum(1000000)")));
		QVERIFY(!isCovered(lineOf(mainSource, "result := sum(5)")));
		QTest::mouseClick(panel()->findChild<QWidget*>(QStringLiteral("goCoverageClear")), Qt::LeftButton);
		QTRY_VERIFY(marks(lineOf(mainSource, "sum(1000000)")).isEmpty());
	}

	void profile()
	{
		// The program, which is asked for the profile before it is ended
		open(mainPath());
		choose(QStringLiteral("CPU of the Program"), [this]() { trigger(QStringLiteral("Profile...")); });
		int process = 0;
		waitForProgram(&process);
		QTest::qWait(1500);
		trigger(QStringLiteral("Stop"));
		QTRY_VERIFY_WITH_TIMEOUT(status("goProfileStatus").contains(QStringLiteral("in all")), slow);
		QCOMPARE(page(), QStringLiteral("Profile"));
		auto* functions = part<QTreeWidget>("goProfileFunctions");
		const QTreeWidgetItem* sum = row(functions, QStringLiteral("main.sum"));
		QVERIFY(sum || row(functions, QStringLiteral("example.com/sample/calc.Add")));
		QVERIFY(row(functions, QStringLiteral("main.main")));
		QVERIFY(functions->findItems(QStringLiteral("npp"), Qt::MatchContains).isEmpty());
		picture(QStringLiteral("profile"));
		const QTreeWidgetItem* main = row(functions, QStringLiteral("main.main"));
		emit functions->itemActivated(const_cast<QTreeWidgetItem*>(main), 0);
		QCOMPARE(currentPath(), mainPath()); // the file itself, not the copy that was built
		QVERIFY(caretLine() > lineOf(mainSource, "func main()"));

		// Memory of a test
		open(testPath(), lineOf(testSource, "got := Add"));
		choose(QStringLiteral("Memory of TestAdd"), [this]() { trigger(QStringLiteral("Profile...")); });
		QTRY_VERIFY_WITH_TIMEOUT(status("goProfileStatus").startsWith(QStringLiteral("TestAdd, Memory")), slow);
		QCOMPARE(part<QComboBox>("goProfileType")->count(), 4);
		QCOMPARE(QDir(_project + QStringLiteral("/calc")).entryList(QDir::Files).size(), 2); // no calc.test is left
		setArguments(QString());
	}

	void inspections()
	{
		const QString bad = _project + QStringLiteral("/calc/bad.go");
		QVERIFY(writeFile(bad, "package calc\n\nimport \"fmt\"\n\nfunc bad() {\n\tfmt.Printf(\"%d\\n\", \"text\")\n}\n"));
		trigger(QStringLiteral("Inspect Code"));
		QTRY_VERIFY_WITH_TIMEOUT(page() == u"Problems" && status("goProblemsStatus").startsWith(QStringLiteral("go vet: 1")), slow);
		QCOMPARE(part<QTreeWidget>("goProblems")->topLevelItem(0)->text(1), QStringLiteral("calc/bad.go:6"));
		for (const QString& name : { QStringLiteral("staticcheck"), QStringLiteral("golangci-lint") })
		{
			if (QStandardPaths::findExecutable(name).isEmpty())
				continue;
			QTest::mouseClick(panel()->findChild<QWidget*>(QStringLiteral("goInspect_") + name), Qt::LeftButton);
			QTRY_VERIFY_WITH_TIMEOUT(page() == u"Problems" && status("goProblemsStatus").startsWith(name + QStringLiteral(": ")), slow);
			QVERIFY(!part<QTreeWidget>("goProblems")->findItems(QStringLiteral("calc/bad.go:6"), Qt::MatchExactly, 1).isEmpty());
		}
		QVERIFY(QFile::remove(bad));
	}

	// Checked when it is saved, and underlined
	void lintOnSave()
	{
		const bool hasLinter = !QStandardPaths::findExecutable(QStringLiteral("golangci-lint")).isEmpty();
		const bool hasStaticcheck = !QStandardPaths::findExecutable(QStringLiteral("staticcheck")).isEmpty();
		if (!hasLinter && !hasStaticcheck)
			QSKIP("No linter is installed");
		if (!hasLinter)
		{
			answerNext([](QDialog* dialog)
			{
				auto* linter = dialog->findChild<QComboBox*>(QStringLiteral("goLinter"));
				linter->setCurrentIndex(linter->findData(QStringLiteral("staticcheck")));
				dialog->accept();
			});
			trigger(QStringLiteral("Settings..."));
		}
		const auto underlined = [this]()
		{
			QStringList parts;
			const QByteArray text(reinterpret_cast<const char*>(sci(SCI_GETCHARACTERPOINTER)), sci(SCI_GETLENGTH));
			for (int indicator = 9; indicator <= 20; ++indicator)
			{
				if (sci(SCI_INDICGETSTYLE, static_cast<WPARAM>(indicator)) != INDIC_SQUIGGLE)
					continue;
				for (LRESULT at = 0; at < text.size();)
				{
					const LRESULT end = sci(SCI_INDICATOREND, static_cast<WPARAM>(indicator), at);
					if (sci(SCI_INDICATORVALUEAT, static_cast<WPARAM>(indicator), at))
						parts.append(QString::fromUtf8(text.mid(at, end - at)));
					if (end <= at)
						break;
					at = end;
				}
			}
			return parts.join(u' ');
		};
		const QString path = _project + QStringLiteral("/calc/checked.go");
		QVERIFY(writeFile(path, "package calc\n"));
		open(path);
		const QByteArray code = "\n// Same is one that a linter knows better.\nfunc Same(a bool) bool {\n\tvalues := []int{1}\n\tfor _ = range values {\n\t\ta = a == true\n\t}\n\treturn a\n}\n";
		sci(SCI_APPENDTEXT, static_cast<WPARAM>(code.size()), reinterpret_cast<LPARAM>(code.constData()));
		QTest::qWait(400);
		QCOMPARE(underlined(), QString());
		command(IDM_FILE_SAVE);
		QTRY_VERIFY2_WITH_TIMEOUT(!underlined().isEmpty(), "nothing is underlined", slow);
		const QString found = underlined();
		picture(QStringLiteral("linter"));
		// It moves with the text, and its tooltip tells what it is
		sci(SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>("\n"));
		QCOMPARE(underlined(), found);
		sci(SCI_UNDO);
		LRESULT at = 0;
		const auto isUnderlined = [this](LRESULT position)
		{
			for (WPARAM indicator = 9; indicator <= 20; ++indicator)
			{
				if (sci(SCI_INDICGETSTYLE, indicator) == INDIC_SQUIGGLE && sci(SCI_INDICATORVALUEAT, indicator, position))
					return true;
			}
			return false;
		};
		while (at < sci(SCI_GETLENGTH) && !isUnderlined(at))
			++at;
		const QPoint point(static_cast<int>(sci(SCI_POINTXFROMPOSITION, 0, at)) + 2, static_cast<int>(sci(SCI_POINTYFROMPOSITION, 0, at)) + 5);
		QWidget* viewport = qobject_cast<QAbstractScrollArea*>(editor())->viewport();
		QHelpEvent help(QEvent::ToolTip, point, viewport->mapToGlobal(point));
		QCoreApplication::sendEvent(viewport, &help);
		QTRY_VERIFY2(QToolTip::text().contains(hasLinter ? QStringLiteral("golangci-lint") : QStringLiteral("staticcheck")), qPrintable(QToolTip::text()));
		QToolTip::hideText();
		// Gone once it is right
		sci(SCI_SETTEXT, 0, reinterpret_cast<LPARAM>("package calc\n"));
		command(IDM_FILE_SAVE);
		QTRY_VERIFY_WITH_TIMEOUT(underlined().isEmpty(), slow);
		command(IDM_FILE_CLOSE);
		QVERIFY(QFile::remove(path));
	}

	void tools()
	{
		open(mainPath());
		tool(QStringLiteral("Show Environment (go env)"))->trigger();
		QTRY_VERIFY(output().contains(QStringLiteral("GOMOD='%1/go.mod'").arg(_project)));
		// One that is missing is offered, and nothing happens when that is declined
		QString missing;
		for (const char* name : { "staticcheck", "govulncheck", "golangci-lint" })
		{
			if (QStandardPaths::findExecutable(QString::fromLatin1(name)).isEmpty())
				missing = QString::fromLatin1(name);
		}
		if (missing.isEmpty())
			QSKIP("All of the tools are installed");
		QString asked;
		answerNext([&asked](QDialog* dialog)
		{
			asked = qobject_cast<QMessageBox*>(dialog)->text();
			dialog->reject();
		});
		const int before = runs()->count();
		tool(QStringLiteral("Inspect with %1").arg(missing))->trigger();
		QTRY_VERIFY(asked.contains(QStringLiteral("go install ")) && asked.contains(u'/' + missing + QStringLiteral("@latest")));
		QCOMPARE(runs()->count(), before);
	}

	// A file without a module
	void singleFile()
	{
		const QString alone = _root + QStringLiteral("/alone/hello.go");
		QVERIFY(writeFile(alone, "package main\n\nfunc main() {\n\tprintln(\"hello\")\n}\n"));
		open(alone);
		trigger(QStringLiteral("Run"));
		QTRY_VERIFY_WITH_TIMEOUT(output().contains(QStringLiteral("Ended with code 0")), slow);
		QVERIFY(output().contains(QStringLiteral("hello")));
		QCOMPARE(QDir(_root + QStringLiteral("/alone")).entryList(QDir::Files).size(), 1);
	}

	void settingsDialog()
	{
		answerNext([](QDialog* dialog)
		{
			QCOMPARE(dialog->objectName(), QStringLiteral("goSettings"));
			if (const QString dir = qEnvironmentVariable("NPP_TEST_PLUGINS_DIR"); !dir.isEmpty())
				dialog->grab().save(dir + QStringLiteral("/golang-settings.png"));
			dialog->findChild<QLineEdit*>(QStringLiteral("goDelve"))->setText(QStringLiteral("/opt/dlv"));
			dialog->accept();
		});
		trigger(QStringLiteral("Settings..."));
		const QString path = _root + QStringLiteral("/home/.config/notepad++/plugins/Config/Golang.json");
		QCOMPARE(QJsonDocument::fromJson(readFile(path)).object()[u"delve"].toString(), QStringLiteral("/opt/dlv"));
		QCOMPARE(QFileInfo(path).permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions());
	}

	// Run in a process of its own after the first has ended, with the panel open
	void restart()
	{
		if (_first.isEmpty())
			QSKIP("only for the second start");
		QVERIFY(panel() && panel()->isVisible());
		QVERIFY(action(QStringLiteral("Golang Panel"))->isChecked());
		open(mainPath());
		QCOMPARE(part<QComboBox>("goConfigurationChoice")->currentText(), QStringLiteral("sample"));
		QTRY_COMPARE(marks(lineOf(mainSource, "total = calc.Add")), QList<int>{ SC_MARK_CIRCLE });
	}

	// What still runs ends with Notepad++, also what is being debugged
	void cleanupTestCase()
	{
		if (!_npp)
			return;
		QList<int> processes;
		QProcess outside; // a program that was not started here, and is attached to
		if (_first.isEmpty() && _attachesAtEnd)
		{
			setArguments(QStringLiteral("serve"));
			trigger(QStringLiteral("Run"));
			int process = 0;
			waitForProgram(&process);
			processes.append(process);
			const QString copy = _root + QStringLiteral("/outside");
			QVERIFY(QFile::copy(QFile::symLinkTarget(QStringLiteral("/proc/%1/exe").arg(process)), copy));
			outside.setChildProcessModifier([parent = ::getpid()]() { ::prctl(PR_SET_PTRACER, parent, 0, 0, 0); });
			outside.start(copy, { QStringLiteral("serve") });
			QVERIFY(outside.waitForStarted());
			answerNext([&outside](QDialog* dialog)
			{
				dialog->findChild<QLineEdit*>()->setText(QString::number(outside.processId()));
				dialog->accept();
			});
			trigger(QStringLiteral("Debug a Running Program..."));
			QTRY_COMPARE_WITH_TIMEOUT(status("goDebugStatus"), QStringLiteral("Running"), slow);
			trigger(QStringLiteral("Pause"));
			QTRY_VERIFY(isPaused());
			// One that it would run into when Delve left it there
			open(mainPath(), lineOf(mainSource, "total = calc.Add"));
			trigger(QStringLiteral("Toggle Breakpoint"));
			QTRY_VERIFY(marks(lineOf(mainSource, "total = calc.Add")).contains(SC_MARK_CIRCLE));
			QTest::qWait(200);
		}
		else if (_first.isEmpty())
		{
			open(mainPath(), lineOf(mainSource, "total = calc.Add"));
			trigger(QStringLiteral("Toggle Breakpoint"));
			setArguments(QStringLiteral("serve"));
			trigger(QStringLiteral("Run"));
			int process = 0;
			waitForProgram(&process);
			processes.append(process);
			if (!_delve.isEmpty())
			{
				resetDelve();
				trigger(QStringLiteral("Debug"));
				QTRY_VERIFY_WITH_TIMEOUT(isPaused(), slow);
				processes.append(part<QComboBox>("goMonitorProcesses")->currentText().section(u'(', -1).remove(u')').toInt());
				QVERIFY(processes.last() > 0 && processes.last() != process);
			}
		}
		while (currentPath().startsWith(u'/'))
		{
			sci(SCI_SETSAVEPOINT);
			command(IDM_FILE_CLOSE);
		}
		QElapsedTimer timer;
		timer.start();
		command(IDM_FILE_EXIT);
		QVERIFY2(timer.elapsed() < 3000, qPrintable(QString::number(timer.elapsed())));
		for (const int process : std::as_const(processes))
			QTRY_VERIFY(::kill(process, 0) != 0);
		if (outside.state() == QProcess::Running)
		{
			// It goes on, with nobody who traces it
			const QByteArray state = readFile(QStringLiteral("/proc/%1/status").arg(outside.processId()));
			QVERIFY2(state.contains("TracerPid:\t0\n"), state.constData());
			QVERIFY2(!state.contains("State:\tT") && !state.contains("State:\tt"), state.constData());
			QVERIFY(!outside.waitForFinished(300));
			outside.kill();
			outside.waitForFinished();
		}
		else
			QVERIFY(!_attachesAtEnd);

		if (_first.isEmpty() && !QTest::currentTestFailed())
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
			QVERIFY2(second.exitCode() == 0 && output.contains("PASS   : GolangTest::restart()"), output.constData());
		}
	}
};

QTEST_MAIN(GolangTest)
#include "golangTest.moc"
