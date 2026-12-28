// The ComparePlus plugin in Notepad++: comparisons of files, selections, the clipboard, Git and Subversion, what can be
// done with them, and the plugin's dialogs.
//
// Set NPP_TEST_PLUGINS_DIR=dir for pictures, and NPP_TEST_DARK_MODE=1 to have them in dark mode.

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QLibrary>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProcess>
#include <QProgressBar>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolBar>

#include <functional>
#include <memory>

#include <ScintillaEditBase.h>

#include "Notepad_plus_Window.h"
#include "Notepad_plus_msgs.h"
#include "NppControls.h"
#include "NppDarkMode.h"
#include "NppMessageFilter.h"
#include "Parameters.h"
#include "menuCmdID.h"
#include "preference_rc.h"

#include "../ComparePlus/src/resource.h"

std::chrono::steady_clock::time_point g_nppStartTimePoint{};

namespace
{
	constexpr qint64 bit = 1;
	constexpr int firstMarker = 32; // the plugin's: changed, added, removed and moved lines
	constexpr int symbolMargin = 6;

	bool writeFile(const QString& path, const QByteArray& content)
	{
		QDir().mkpath(QFileInfo(path).path());
		QFile file(path);
		return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
	}

	QByteArray readFile(const QString& path)
	{
		QFile file(path);
		return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
	}
}

class ComparePlusTest : public QObject
{
	Q_OBJECT

private:
	QTemporaryDir _own;
	QString _root;
	std::unique_ptr<Notepad_plus_Window> _npp;
	CmdLineParams _params;
	HWND _main = nullptr;
	HWND _sub = nullptr;
	QStringList _asked; // the questions and messages since the last look
	std::function<void(QDialog*)> _answer; // for the next dialog that is no message
	QMessageBox::StandardButton _reply = QMessageBox::Yes;

	static constexpr char oldText[] = "one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten\n";
	static constexpr char newText[] = "one\ntwo and more\nthree\nfour\nfive\nnew\nnewer\nsix\nseven\nnine\nten\n";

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

	static LRESULT sci(HWND of, UINT message, WPARAM wParam = 0, LPARAM lParam = 0) { return ::SendMessage(of, message, wParam, lParam); }
	static QByteArray text(HWND of) { return QByteArray(reinterpret_cast<const char*>(sci(of, SCI_GETCHARACTERPOINTER)), sci(of, SCI_GETLENGTH)); }

	void open(const QString& path) const
	{
		QVERIFY(send(NPPM_DOOPEN, 0, reinterpret_cast<LPARAM>(path.toStdWString().c_str())));
		QCoreApplication::processEvents();
	}

	QString currentPath() const
	{
		wchar_t path[MAX_PATH] {};
		send(NPPM_GETFULLCURRENTPATH, MAX_PATH, reinterpret_cast<LPARAM>(path));
		return QString::fromWCharArray(path);
	}

	// Two files, of which the second one is the new one, as the settings are at first
	void openPair(const QByteArray& oldContent, const QByteArray& newContent, const QString& extension = QStringLiteral("txt"))
	{
		const QString path = _root + u'/' + QString::fromLatin1(QTest::currentTestFunction());
		QVERIFY(writeFile(path + QStringLiteral("-old.") + extension, oldContent) && writeFile(path + QStringLiteral("-new.") + extension, newContent));
		open(path + QStringLiteral("-old.") + extension);
		open(path + QStringLiteral("-new.") + extension);
	}

	// "2~ 6+ 8- 9>": the lines that are changed, added, removed and moved, counted from 1
	static QString marks(HWND of)
	{
		QStringList lines;
		for (LRESULT line = 0; line < sci(of, SCI_GETLINECOUNT); ++line)
		{
			const qint64 set = sci(of, SCI_MARKERGET, static_cast<WPARAM>(line));
			for (int i = 0; i < 4; ++i)
			{
				if (set & (bit << (firstMarker + i)))
					lines.append(QString::number(line + 1) + QStringLiteral("~+->")[i]);
			}
		}
		return lines.join(u' ');
	}

	static int caretLine(HWND of) { return static_cast<int>(sci(of, SCI_LINEFROMPOSITION, static_cast<WPARAM>(sci(of, SCI_GETCURRENTPOS)))) + 1; }

	// The lines that are seen, counted from 1
	static QString shownLines(HWND of)
	{
		QStringList lines;
		for (LRESULT line = 0; line < sci(of, SCI_GETLINECOUNT); ++line)
		{
			if (sci(of, SCI_GETLINEVISIBLE, static_cast<WPARAM>(line)))
				lines.append(QString::number(line + 1));
		}
		return lines.join(u' ');
	}

	static void selectLines(HWND of, int first, int last)
	{
		sci(of, SCI_SETSEL, static_cast<WPARAM>(sci(of, SCI_POSITIONFROMLINE, static_cast<WPARAM>(first - 1))), sci(of, SCI_GETLINEENDPOSITION, static_cast<WPARAM>(last - 1)));
	}

	QMenu* menu() const
	{
		for (const QAction* top : mainWindow()->menuBar()->actions())
		{
			if (!top->menu() || top->text().remove(u'&') != QStringLiteral("Plugins"))
				continue;
			for (const QAction* plugin : top->menu()->actions())
			{
				if (plugin->menu() && plugin->text().remove(u'&') == u"ComparePlus")
					return plugin->menu();
			}
		}
		return nullptr;
	}

	QAction* action(const QString& name) const
	{
		for (QAction* item : menu()->actions())
		{
			if (item->text().section(u'\t', 0, 0).remove(u'&') == name)
				return item;
		}
		return nullptr;
	}

	void trigger(const char* name) const
	{
		QAction* item = action(QString::fromLatin1(name));
		QVERIFY2(item, name);
		QVERIFY2(item->isEnabled(), name);
		item->trigger();
		QTest::qWait(150); // the comparison brings the views in line with timers
	}

	QAction* button(const char* name) const
	{
		const int id = action(QString::fromLatin1(name))->data().toInt();
		for (QAction* item : mainWindow()->findChild<QToolBar*>(QStringLiteral("mainToolBar"))->actions())
		{
			if (!item->isSeparator() && item->data().toInt() == id)
				return item;
		}
		return nullptr;
	}

	QString tabText(int view) const
	{
		const auto* tabs = mainWindow()->findChild<QTabBar*>(view ? QStringLiteral("subTabBar") : QStringLiteral("mainTabBar"));
		return tabs->tabText(tabs->currentIndex());
	}

	QStringList asked()
	{
		return std::exchange(_asked, {});
	}

	// A click on the symbol of the line in the plugin's margin. As on Windows, a click in the other view only goes there,
	// as the plugin brings the views in line first. For up to 0.6 seconds after a comparison it also goes back to the first
	// difference.
	void clickMargin(HWND of, int line, Qt::KeyboardModifiers modifiers) const
	{
		of->setFocus();
		QTest::qWait(800);
		int x = 0;
		for (int i = 0; i < symbolMargin; ++i)
			x += static_cast<int>(sci(of, SCI_GETMARGINWIDTHN, static_cast<WPARAM>(i)));
		QVERIFY(sci(of, SCI_GETMARGINWIDTHN, symbolMargin) > 0);
		const int y = static_cast<int>(sci(of, SCI_POINTYFROMPOSITION, 0, sci(of, SCI_POSITIONFROMLINE, static_cast<WPARAM>(line - 1))));
		QTest::mouseClick(qobject_cast<QAbstractScrollArea*>(of)->viewport(), Qt::LeftButton, modifiers, QPoint(x + 4, y + 5));
		QTest::qWait(150);
	}

	void picture(const QString& name, QWidget* of = nullptr) const
	{
		const QString dir = qEnvironmentVariable("NPP_TEST_PLUGINS_DIR");
		if (dir.isEmpty())
			return;
		(of ? of : mainWindow())->grab().save(dir + QStringLiteral("/compare-") + name + QStringLiteral(".png"));
	}

	template <typename Widget>
	static Widget* control(QWidget* in, int id)
	{
		auto* found = qobject_cast<Widget*>(nppFindControl(in, id));
		if (!found)
			qWarning() << "No control" << id;
		return found;
	}

	static void click(QWidget* in, int id) { control<QAbstractButton>(in, id)->click(); }

	QImage pictureOf(HWND of) const { return qobject_cast<QAbstractScrollArea*>(of)->viewport()->grab().toImage(); }

	bool git(const QString& folder, const QStringList& arguments) const
	{
		QProcess process;
		process.setWorkingDirectory(folder);
		process.start(QStringLiteral("git"), QStringList{ QStringLiteral("-c"), QStringLiteral("user.name=test"), QStringLiteral("-c"), QStringLiteral("user.email=test@example.com"),
			QStringLiteral("-c"), QStringLiteral("commit.gpgsign=false") } + arguments);
		return process.waitForFinished(10000) && process.exitCode() == 0;
	}

private slots:
	void initTestCase()
	{
		nppInstallMessageFilter();
		QVERIFY(_own.isValid());
		_root = QFileInfo(_own.path()).canonicalFilePath();
		const QString home = _root + QStringLiteral("/home");
		QVERIFY(QDir().mkpath(home));
		qputenv("HOME", home.toUtf8());
		qputenv("XDG_CONFIG_HOME", (home + QStringLiteral("/.config")).toUtf8());
		qputenv("GIT_CONFIG_NOSYSTEM", "1");
		const QString config = home + QStringLiteral("/.config/notepad++/plugins/Config");
		QVERIFY(writeFile(config + QStringLiteral("/LanguageClient.json"), "{ \"servers\": [] }"));

		QCoreApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
		QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
		NppParameters::getInstance().load();
		NppParameters::getInstance().setSystemPluginRootDir(std::wstring());
		NppDarkMode::initDarkMode();
		_npp = std::make_unique<Notepad_plus_Window>();
		_npp->init(nullptr, nullptr, L"", &_params);
		mainWindow()->resize(1100, 700);
		mainWindow()->activateWindow();
		QVERIFY(QTest::qWaitForWindowActive(mainWindow()));
		if (qEnvironmentVariableIsSet("NPP_TEST_DARK_MODE"))
		{
			command(IDM_SETTING_PREFERENCE);
			auto* dark = nppFindControl(mainWindow(), IDC_RADIO_DARKMODE_DARKMODE);
			QVERIFY(dark);
			qobject_cast<QAbstractButton*>(dark)->click();
			dark->window()->hide();
		}
		const QList<ScintillaEditBase*> editors = mainWindow()->centralWidget()->findChildren<ScintillaEditBase*>();
		QCOMPARE(editors.size(), 2);
		_main = editors[0]->isVisible() ? editors[0] : editors[1];
		_sub = (_main == editors[0]) ? editors[1] : editors[0];
		QVERIFY(menu());

		auto* answers = new QTimer(this);
		connect(answers, &QTimer::timeout, this, [this]()
		{
			QWidget* modal = QApplication::activeModalWidget();
			if (auto* message = qobject_cast<QMessageBox*>(modal))
			{
				_asked.append(message->text());
				QAbstractButton* reply = message->button(_reply);
				(reply ? reply : message->buttons().constFirst())->click();
			}
			else if (auto* dialog = qobject_cast<QDialog*>(modal); dialog && _answer)
			{
				// Not from this timer, which would not tick for a message that the answer brings up
				QTimer::singleShot(0, dialog, [dialog, answer = std::exchange(_answer, nullptr)]() { answer(dialog); });
			}
			else if (modal && !modal->findChild<QProgressBar*>() && nppFindControl(modal, IDNO))
			{
				click(modal, IDNO); // whether to save a file that is closed
			}
		});
		answers->start(20);
	}

	void cleanup()
	{
		if (QTest::currentTestFailed())
			qInfo().noquote() << "Main:" << marks(_main) << "Sub:" << marks(_sub) << "Asked:" << _asked << "\n" + text(_main).left(300) + "\n----\n" + text(_sub).left(300);
		_answer = nullptr;
		_reply = QMessageBox::Yes;
		if (!_npp)
			return;
		if (action(QStringLiteral("Clear All Compares"))->isEnabled())
			action(QStringLiteral("Clear All Compares"))->trigger();
		QTest::qWait(50);
		command(IDM_FILE_CLOSEALL);
		QTest::qWait(50);
		_asked.clear();
	}

	// Its commands show in the menu and on the tool bar, and what needs a comparison waits for one
	void menuAndToolBar()
	{
		for (const char* name : { "Compare", "Set as First to Compare", "Find Unique Lines", "Settings...", "Apply Patch on current file" })
			QVERIFY2(action(QString::fromLatin1(name)) && action(QString::fromLatin1(name))->isEnabled(), name);
		for (const char* name : { "Clear Active Compare", "Clear All Compares", "Next Diff Block", "Generate Patch", "Active Compare Summary" })
			QVERIFY2(action(QString::fromLatin1(name)) && !action(QString::fromLatin1(name))->isEnabled(), name);
		for (const char* name : { "Set as First to Compare", "Compare", "Compare Selections", "Compare Options (ignore, etc.)...", "Diffs Visual Filters...", "Navigation Bar" })
			QVERIFY2(button(name) && button(name)->isEnabled() && !button(name)->icon().isNull(), name);
		for (const char* name : { "Clear Active Compare", "First Diff Block", "Previous Diff Block", "Next Diff Block", "Last Diff Block" })
			QVERIFY2(button(name) && !button(name)->isEnabled(), name);

		// Its keys are free: those of the others go by the first command that has them
		QHash<QString, QString> keys;
		QStringList taken;
		const std::function<void(const QMenu*)> collect = [&](const QMenu* of)
		{
			for (QAction* item : of->actions())
			{
				if (item->menu())
					collect(item->menu());
				const QString key = item->shortcut().toString();
				if (key.isEmpty() || item->menu())
					continue;
				const QString name = of->title() + u'/' + item->text().section(u'\t', 0, 0);
				if (keys.contains(key) && (of == menu() || keys[key].startsWith(u"ComparePlus")))
					taken.append(key + u' ' + keys[key] + u' ' + name);
				keys.insert(key, name);
			}
		};
		for (const QAction* top : mainWindow()->menuBar()->actions())
		{
			if (top->menu())
				collect(top->menu());
		}
		QCOMPARE(taken, QStringList());
	}

	void compareFiles()
	{
		openPair(oldText, newText);
		trigger("Compare");
		QCOMPARE(asked(), QStringList());
		// The old one on the left and the new one on the right
		QVERIFY(_main->isVisible() && _sub->isVisible());
		QCOMPARE(text(_main), QByteArray(oldText));
		QCOMPARE(text(_sub), QByteArray(newText));
		QCOMPARE(marks(_main), QStringLiteral("2~ 8-"));
		QCOMPARE(marks(_sub), QStringLiteral("2~ 6+ 7+"));
		QVERIFY(sci(_main, SCI_GETMARGINWIDTHN, symbolMargin) > 0);
		QCOMPARE(sci(_main, SCI_GETMARGINMASKN, symbolMargin) & 0xFFFFFFFF, 0);
		// Blank lines stand in for what the other one has
		QCOMPARE(sci(_main, SCI_ANNOTATIONGETLINES, 4), 2);
		QCOMPARE(sci(_sub, SCI_ANNOTATIONGETLINES, 8), 1);
		// Colours, of which the added line has the green one
		const QImage image = pictureOf(_sub);
		const double ratio = image.devicePixelRatio();
		const int y = static_cast<int>(sci(_sub, SCI_POINTYFROMPOSITION, 0, sci(_sub, SCI_POSITIONFROMLINE, 5)));
		const QColor added = image.pixelColor(static_cast<int>((image.width() / ratio - 30) * ratio), static_cast<int>((y + 3) * ratio));
		QVERIFY2(added.green() > added.red() && added.green() > added.blue(), qPrintable(added.name()));
		QVERIFY(button("Next Diff Block")->isEnabled() && button("Clear Active Compare")->isEnabled());
		picture(QStringLiteral("files"));

		trigger("Active Compare Summary");
		const QString summary = asked().join(u' ');
		QVERIFY2(summary.contains(QStringLiteral("Added: 2")) && summary.contains(QStringLiteral("Removed: 1")) && summary.contains(QStringLiteral("Changed: 1")), qPrintable(summary));

		trigger("Clear Active Compare");
		QCOMPARE(marks(_main), QString());
		QCOMPARE(sci(_main, SCI_ANNOTATIONGETLINES, 4), 0);
		QCOMPARE(sci(_main, SCI_GETMARGINWIDTHN, symbolMargin), 0);
		QVERIFY(!_sub->isVisible()); // both are back in the view they were in
		QVERIFY(!action(QStringLiteral("Next Diff Block"))->isEnabled());
	}

	void navigate()
	{
		openPair(oldText, newText);
		trigger("Compare");
		trigger("First Diff Block");
		QCOMPARE(caretLine(editor()), 2);
		trigger("Next Diff Block");
		QCOMPARE(caretLine(_sub), 6);
		trigger("Last Diff Block");
		QCOMPARE(caretLine(_sub), 10); // below the blank line that stands for the removed one
		trigger("Previous Diff Block");
		QCOMPARE(caretLine(_sub), 7); // the end of that block
		trigger("First Diff Block");
		trigger("Next Diff in Changed Line");
		QCOMPARE(caretLine(_sub), 2);
	}

	// A comparison takes the marker numbers that no other plugin can get, and leaves theirs alone
	void markersOfOtherPlugins()
	{
		openPair(oldText, newText);
		sci(editor(), SCI_MARKERADD, 5, 0); // which the original has for changed lines
		trigger("Compare");
		QVERIFY(sci(_sub, SCI_MARKERGET, 5) & bit);
		QVERIFY(sci(_sub, SCI_MARKERGET, 5) & (bit << (firstMarker + 1)));
		// Change Marks still sees a change of the file, while Compare marks what it did
		sci(_sub, SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>("start\n"));
		QTest::qWait(400);
		const qint64 changeMarks = sci(_sub, SCI_GETMARGINMASKN, 5);
		QVERIFY(changeMarks != 0);
		QVERIFY(sci(_sub, SCI_MARKERGET, 0) & changeMarks);
		trigger("Clear Active Compare");
		QVERIFY(sci(editor(), SCI_MARKERGET, 6) & bit);
		QVERIFY(sci(editor(), SCI_MARKERGET, 0) & changeMarks);
	}

	void sameFiles()
	{
		openPair(oldText, oldText);
		trigger("Compare");
		const QStringList messages = asked();
		QCOMPARE(messages.size(), 1);
		QVERIFY2(messages[0].contains(QStringLiteral("'sameFiles-new.txt' and 'sameFiles-old.txt' match")), qPrintable(messages[0]));
		QVERIFY(!action(QStringLiteral("Next Diff Block"))->isEnabled());
	}

	// Moved lines, and a line that is the same but for the case and the spaces
	void movesAndIgnoring()
	{
		openPair("one line here\nthe two lines\nthree of them\nfour more lines\nLast  Line\n", "one line here\nthree of them\nfour more lines\nthe two lines\nlast line\n");
		_answer = [this](QDialog* dialog)
		{
			picture(QStringLiteral("options"), dialog);
			click(dialog, IDC_IGNORE_CASE);
			click(dialog, IDC_IGNORE_CHANGED_SPACES);
			click(dialog, IDC_DETECT_MOVES);
			control<QAbstractButton>(dialog, IDC_DETECT_MOVES)->setChecked(true);
			click(dialog, IDOK);
		};
		trigger("Compare Options (ignore, etc.)...");
		QVERIFY(!_answer);
		QVERIFY(action(QStringLiteral("Compare Options (ignore, etc.)..."))->isChecked());
		trigger("Compare");
		QCOMPARE(marks(_main), QStringLiteral("2>"));
		QCOMPARE(marks(_sub), QStringLiteral("4>"));

		// Without them the last line differs
		_answer = [](QDialog* dialog)
		{
			click(dialog, IDC_IGNORE_CASE);
			click(dialog, IDC_IGNORE_CHANGED_SPACES);
			click(dialog, IDOK);
		};
		trigger("Compare Options (ignore, etc.)...");
		trigger("Compare");
		QCOMPARE(marks(_main), QStringLiteral("2> 5-"));
	}

	void ignoreRegex()
	{
		openPair("a = 1 // été\nb = 2\n", "a = 1 // ÉTÉ été\nb = 3\n");
		int tries = 0;
		std::function<void(QDialog*)> fill = [&](QDialog* dialog)
		{
			++tries;
			auto* use = control<QAbstractButton>(dialog, IDC_IGNORE_REGEX);
			use->setChecked(true);
			auto* regex = control<QComboBox>(dialog, IDC_IGNORE_REGEX_STR);
			QVERIFY(!control<QWidget>(dialog, IDC_REGEX_INCL_NOMATCH_LINES)->isEnabled());
			regex->setEditText(QStringLiteral("// [a"));
			click(dialog, IDOK); // tells what is wrong and stays
			QVERIFY(dialog->isVisible());
			regex->setEditText(QStringLiteral("//( \\w+)+"));
			click(dialog, IDOK);
		};
		_answer = fill;
		trigger("Compare Options (ignore, etc.)...");
		QCOMPARE(tries, 1);
		QCOMPARE(asked().size(), 1);
		trigger("Compare");
		QCOMPARE(marks(_main), QStringLiteral("2~"));
		_answer = [](QDialog* dialog)
		{
			QCOMPARE(control<QComboBox>(dialog, IDC_IGNORE_REGEX_STR)->itemText(0), QStringLiteral("//( \\w+)+"));
			click(dialog, IDC_IGNORE_REGEX);
			click(dialog, IDOK);
		};
		trigger("Compare Options (ignore, etc.)...");
		trigger("Compare");
		QCOMPARE(marks(_main), QStringLiteral("1~ 2~"));
	}

	void selections()
	{
		openPair("a\nb\nc\nd\n", "x\nb\nC\ny\n");
		command(IDM_VIEW_GOTO_ANOTHER_VIEW);
		selectLines(_main, 2, 3);
		selectLines(_sub, 2, 3);
		trigger("Compare Selections");
		QCOMPARE(asked(), QStringList());
		QCOMPARE(marks(_main), QStringLiteral("3-"));
		QCOMPARE(marks(_sub), QStringLiteral("3+"));
	}

	void findUnique()
	{
		openPair("same\nonly here\nsame too\n", "same too\nsame\nand this one\n");
		trigger("Find Unique Lines");
		QCOMPARE(marks(_main), QStringLiteral("2-"));
		QCOMPARE(marks(_sub), QStringLiteral("3+"));
		trigger("Generate Patch");
		QVERIFY(asked().join(u' ').contains(QStringLiteral("not supported")));
	}

	// Ctrl and a click copies the other side's block, and Undo brings its marks back
	void copyBlocks()
	{
		openPair(oldText, newText);
		trigger("Auto Re-Compare on Change");
		trigger("Compare");
		clickMargin(_sub, 2, Qt::NoModifier);
		QCOMPARE(sci(_sub, SCI_GETSELECTIONSTART), sci(_sub, SCI_POSITIONFROMLINE, 1));
		QCOMPARE(sci(_sub, SCI_GETSELECTIONEND), sci(_sub, SCI_POSITIONFROMLINE, 2));
		clickMargin(_main, 2, Qt::ControlModifier);
		QCOMPARE(text(_main), QByteArray(oldText).replace("two\n", "two and more\n"));
		QCOMPARE(marks(_main), QStringLiteral("8-"));
		QCOMPARE(marks(_sub), QStringLiteral("6+ 7+"));
		sci(_main, SCI_UNDO);
		QTest::qWait(150);
		QCOMPARE(text(_main), QByteArray(oldText));
		QCOMPARE(marks(_main), QStringLiteral("2~ 8-"));
		QCOMPARE(marks(_sub), QStringLiteral("2~ 6+ 7+"));
		trigger("Auto Re-Compare on Change");
	}

	void autoRecompare()
	{
		openPair(oldText, newText);
		QVERIFY(action(QStringLiteral("Auto Re-Compare on Change"))->isChecked()); // by default
		trigger("Compare");
		sci(_sub, SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>("start\n"));
		QTRY_COMPARE(marks(_sub), QStringLiteral("1+ 3~ 7+ 8+"));
	}

	void patches()
	{
		openPair(oldText, newText);
		trigger("Compare");
		const QString patch = _root + QStringLiteral("/täst.diff");
		const auto choose = [patch](QDialog* dialog)
		{
			auto* files = qobject_cast<QFileDialog*>(dialog);
			QVERIFY(files);
			auto* name = files->findChild<QLineEdit*>(QStringLiteral("fileNameEdit"));
			QVERIFY(name);
			name->setText(patch);
			QTest::keyClick(name, Qt::Key_Return);
		};
		_answer = choose;
		trigger("Generate Patch");
		const QByteArray content = readFile(patch);
		QVERIFY2(content.contains("@@") && content.contains("-two\n") && content.contains("+two and more\n") && content.contains("-eight\n"), content.constData());
		trigger("Clear Active Compare");

		// Another program understands it
		const QString copy = _root + QStringLiteral("/copy.txt");
		QVERIFY(writeFile(copy, oldText));
		if (!QStandardPaths::findExecutable(QStringLiteral("patch")).isEmpty())
		{
			QCOMPARE(QProcess::execute(QStringLiteral("patch"), { QStringLiteral("-s"), copy, patch }), 0);
			QCOMPARE(readFile(copy), QByteArray(newText));
			QVERIFY(writeFile(copy, oldText));
		}
		open(copy);
		_answer = choose;
		trigger("Apply Patch on current file");
		QCOMPARE(text(editor()), QByteArray(newText));
		_answer = choose;
		trigger("Revert Patch on current file");
		QCOMPARE(text(editor()), QByteArray(oldText));
	}

	void visualFilters()
	{
		openPair(oldText, newText);
		trigger("Compare");
		_answer = [this](QDialog* dialog)
		{
			click(dialog, IDC_HIDE_ALL_DIFFS);
			QVERIFY(control<QAbstractButton>(dialog, IDC_HIDE_MOVED_LINES)->isChecked());
			QVERIFY(!control<QAbstractButton>(dialog, IDC_HIDE_MATCHES)->isEnabled());
			click(dialog, IDC_HIDE_ALL_DIFFS);
			click(dialog, IDC_HIDE_MATCHES);
			picture(QStringLiteral("filters"), dialog);
			click(dialog, IDOK);
		};
		trigger("Diffs Visual Filters...");
		QCOMPARE(shownLines(_main), QStringLiteral("1 2 8")); // the first line can never be hidden
		QCOMPARE(shownLines(_sub), QStringLiteral("1 2 6 7"));
		_answer = [](QDialog* dialog)
		{
			click(dialog, IDC_HIDE_MATCHES);
			click(dialog, IDOK);
		};
		trigger("Diffs Visual Filters...");
		QCOMPARE(shownLines(_main), QStringLiteral("1 2 3 4 5 6 7 8 9 10 11"));
	}

	void lastSave()
	{
		const QString path = _root + QStringLiteral("/a & b.txt");
		QVERIFY(writeFile(path, oldText));
		open(path);
		trigger("Diff since last Save");
		QVERIFY(asked().join(u' ').contains(QStringLiteral("has not been modified")));
		sci(editor(), SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>("start\n"));
		trigger("Diff since last Save");
		QCOMPARE(marks(_sub), QStringLiteral("1+"));
		QCOMPARE(text(_main), QByteArray(oldText));
		QCOMPARE(tabText(0), QStringLiteral("a && b.txt ** Last Save"));
		// The file it made is read-only here and goes away with the comparison
		QVERIFY(sci(_main, SCI_GETREADONLY));
		wchar_t name[MAX_PATH] {};
		send(NPPM_GETFULLPATHFROMBUFFERID, static_cast<WPARAM>(send(NPPM_GETBUFFERIDFROMPOS, 0, 0)), reinterpret_cast<LPARAM>(name));
		const QString made = QString::fromWCharArray(name);
		QVERIFY2(made.contains(QStringLiteral("LastSave")) && QFileInfo::exists(made), qPrintable(made));
		QCOMPARE(QFileInfo(QFileInfo(made).path()).permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions());
		command(IDM_FILE_SAVE);
		QTRY_COMPARE(tabText(0), QStringLiteral("a && b.txt ** Last Save - Outdated"));
		trigger("Clear Active Compare");
		QVERIFY(!QFileInfo::exists(made));
		QCOMPARE(currentPath(), path);
	}

	// The line ends of the clipboard do not count
	void clipboard()
	{
		const QString path = _root + QStringLiteral("/clip.txt");
		QVERIFY(writeFile(path, "a\r\nb\r\nc\r\n"));
		open(path);
		QApplication::clipboard()->setText(QStringLiteral("a\nB2\nc\n"));
		trigger("Compare file/selection to Clipboard");
		QCOMPARE(asked(), QStringList());
		QCOMPARE(text(_main), QByteArray("a\r\nB2\r\nc\r\n"));
		QCOMPARE(marks(_sub), QStringLiteral("2+"));
		QCOMPARE(marks(_main), QStringLiteral("2-"));
		trigger("Clear Active Compare");
		QApplication::clipboard()->setText(QStringLiteral("b"));
		selectLines(editor(), 2, 2);
		trigger("Compare file/selection to Clipboard");
		QVERIFY(asked().join(u' ').contains(QStringLiteral("no changes against clipboard")));
	}

	void gitDiff()
	{
		if (QStandardPaths::findExecutable(QStringLiteral("git")).isEmpty())
			QSKIP("Git is not installed");
		const QString folder = _root + QStringLiteral("/repository");
		const QString path = folder + QStringLiteral("/sub/ä b.txt");
		QVERIFY(writeFile(path, "a\nb\n"));
		QVERIFY(git(folder, { QStringLiteral("init"), QStringLiteral("-q"), QStringLiteral("-b"), QStringLiteral("main") }) && git(folder, { QStringLiteral("add"), QStringLiteral(".") }) && git(folder, { QStringLiteral("commit"), QStringLiteral("-qm"), QStringLiteral("1") }));
		QVERIFY(writeFile(path, "a\nb\nc\n"));
		QVERIFY(git(folder, { QStringLiteral("commit"), QStringLiteral("-qam"), QStringLiteral("2") }));
		open(path);
		trigger("Git Diff");
		QVERIFY(asked().join(u' ').contains(QStringLiteral("no changes against Git")));
		sci(editor(), SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>("new\n"));
		trigger("Git Diff");
		QCOMPARE(text(_main), QByteArray("a\nb\nc\n"));
		QCOMPARE(marks(_sub), QStringLiteral("1+"));
		QCOMPARE(tabText(0), QStringLiteral("ä b.txt ** Git"));
		trigger("Clear Active Compare");
		for (const char* commit : { "HEAD~1", "main~1" })
		{
			_answer = [this, commit](QDialog* dialog)
			{
				control<QLineEdit>(dialog, IDC_GIT_COMMIT_EDIT)->setText(QString::fromLatin1(commit));
				picture(QStringLiteral("commit"), dialog);
				click(dialog, IDOK);
			};
			trigger("Git Diff since Commit");
			QCOMPARE(text(_main), QByteArray("a\nb\n"));
			QCOMPARE(marks(_sub), QStringLiteral("1+ 4+"));
			trigger("Clear Active Compare");
		}
		_answer = [](QDialog* dialog)
		{
			control<QLineEdit>(dialog, IDC_GIT_COMMIT_EDIT)->setText(QStringLiteral("--output=x"));
			click(dialog, IDOK);
		};
		trigger("Git Diff since Commit");
		QVERIFY(asked().join(u' ').contains(QStringLiteral("No Git data")));
	}

	// With a working copy made by hand, as Subversion keeps it
	void svnDiff()
	{
		if (QStandardPaths::findExecutable(QStringLiteral("sqlite3")).isEmpty() || !action(QStringLiteral("SVN Diff"))->isEnabled())
			QSKIP("SQLite is not installed");
		const QString folder = _root + QStringLiteral("/svn");
		const QString path = folder + QStringLiteral("/sub/it's.txt");
		QVERIFY(writeFile(path, "a\nb\n"));
		QVERIFY(writeFile(folder + QStringLiteral("/.svn/pristine/12/1234567890123456789012345678901234567890.svn-base"), "a\n"));
		QCOMPARE(QProcess::execute(QStringLiteral("sqlite3"), { folder + QStringLiteral("/.svn/wc.db"),
			QStringLiteral("CREATE TABLE nodes_current (local_relpath TEXT, checksum TEXT); INSERT INTO nodes_current VALUES ('sub/it''s.txt', '$sha1$1234567890123456789012345678901234567890');") }), 0);
		open(path);
		trigger("SVN Diff");
		QCOMPARE(asked(), QStringList());
		QCOMPARE(text(_main), QByteArray("a\n"));
		QCOMPARE(marks(_sub), QStringLiteral("2+"));
		trigger("Clear Active Compare");
		const QString other = _root + QStringLiteral("/none.txt");
		QVERIFY(writeFile(other, "a\n"));
		open(other);
		trigger("SVN Diff");
		QVERIFY(asked().join(u' ').contains(QStringLiteral("No SVN data")));
	}

	void navigationBar()
	{
		QByteArray old, changed;
		for (int i = 0; i < 3000; ++i)
		{
			old += "line " + QByteArray::number(i) + '\n';
			changed += (i == 2500 ? "quite another text\n" : "line " + QByteArray::number(i) + '\n');
		}
		openPair(old, changed);
		trigger("Compare");
		auto* bar = mainWindow()->findChild<QWidget*>(QStringLiteral("navigationBar"));
		if (!bar || !bar->isVisible())
		{
			trigger("Navigation Bar");
			bar = mainWindow()->findChild<QWidget*>(QStringLiteral("navigationBar"));
		}
		QVERIFY(bar && bar->isVisible());
		QVERIFY(action(QStringLiteral("Navigation Bar"))->isChecked());
		QTest::qWait(100);
		picture(QStringLiteral("navigation"));
		// Both views show the difference in it
		const QImage image = bar->grab().toImage();
		int marked[2] = {};
		const QColor plain = image.pixelColor(image.width() / 4, image.height() / 2);
		for (int half = 0; half < 2; ++half)
			for (int y = image.height() * 3 / 4; y < image.height() * 9 / 10; ++y)
				marked[half] += (image.pixelColor(image.width() * (1 + 2 * half) / 4, y) != plain);
		QVERIFY(marked[0] > 0 && marked[1] > 0);
		// A click goes there, once the views have settled after the comparison
		QTest::qWait(400);
		QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier, QPoint(bar->width() * 3 / 4, 1));
		QTest::qWait(150);
		QVERIFY(sci(_sub, SCI_GETFIRSTVISIBLELINE) < 50);
		QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier, QPoint(bar->width() * 3 / 4, bar->height() / 2));
		QTest::qWait(150);
		QVERIFY(sci(_sub, SCI_GETFIRSTVISIBLELINE) > 1000 && sci(_sub, SCI_GETFIRSTVISIBLELINE) < 2000);
		QCOMPARE(sci(_main, SCI_GETFIRSTVISIBLELINE), sci(_sub, SCI_GETFIRSTVISIBLELINE)); // in step
		trigger("Navigation Bar");
		QVERIFY(!bar->isVisible());
		trigger("Navigation Bar");
		QVERIFY(bar->isVisible());
		trigger("Clear Active Compare");
		QVERIFY(!bar->isVisible());
	}

	// Escape stops a long comparison
	void cancel()
	{
		QByteArray old, changed;
		for (qint64 i = 0; i < 60000; ++i)
		{
			old += QByteArray::number(i * 7919 % 100003) + " some words that can be compared with others\n";
			changed += QByteArray::number(i * 104729 % 100019) + " some words that could be compared to others\n";
		}
		openPair(old, changed);
		bool shown = false;
		auto* watch = new QTimer(this);
		connect(watch, &QTimer::timeout, this, [this, watch, &shown]()
		{
			QWidget* modal = QApplication::activeModalWidget();
			if (!modal || !modal->findChild<QProgressBar*>())
				return;
			shown = true;
			picture(QStringLiteral("progress"), modal);
			QTest::keyClick(modal, Qt::Key_Escape);
			watch->stop();
		});
		watch->start(10);
		trigger("Compare");
		watch->deleteLater();
		QVERIFY(shown);
		QCOMPARE(marks(_main), QString());
		QCOMPARE(asked(), QStringList());
		QVERIFY(!action(QStringLiteral("Next Diff Block"))->isEnabled());
	}

	void settings()
	{
		openPair(oldText, newText);
		_answer = [this](QDialog* dialog)
		{
			picture(QStringLiteral("settings"), dialog);
			QVERIFY(control<QAbstractButton>(dialog, IDC_FIRST_NEW)->isChecked());
			click(dialog, IDC_OLD_IN_SUB);
			click(dialog, IDC_HIDE_MARGIN);
			auto* spin = control<QSpinBox>(dialog, IDC_CHANGE_RES_EDIT);
			spin->setValue(22);
			spin->stepUp();
			QCOMPARE(spin->value(), 25);
			spin->setValue(22);
			spin->stepDown();
			QCOMPARE(spin->value(), 20);
			click(dialog, IDC_ENABLE_TOOLBAR);
			QVERIFY(!control<QWidget>(dialog, IDC_COMPARE_OPTIONS_TB)->isEnabled());
			click(dialog, IDC_ENABLE_TOOLBAR);
			click(dialog, IDOK);
		};
		trigger("Settings...");
		QVERIFY(!_answer);
		trigger("Compare");
		QCOMPARE(text(_sub), QByteArray(oldText));
		QCOMPARE(sci(_sub, SCI_GETMARGINWIDTHN, symbolMargin), 0);
		_answer = [](QDialog* dialog)
		{
			QVERIFY(control<QAbstractButton>(dialog, IDC_OLD_IN_SUB)->isChecked());
			click(dialog, IDDEFAULT);
			QVERIFY(control<QAbstractButton>(dialog, IDC_NEW_IN_SUB)->isChecked());
			QVERIFY(!control<QAbstractButton>(dialog, IDC_HIDE_MARGIN)->isChecked());
			click(dialog, IDOK);
		};
		trigger("Settings...");
		QTest::qWait(100);
	}

	void about()
	{
		QStringList texts;
		_answer = [this, &texts](QDialog* dialog)
		{
			picture(QStringLiteral("about"), dialog);
			for (const QLabel* label : dialog->findChildren<QLabel*>())
				texts.append(label->text());
			click(dialog, IDC_CLOSE);
		};
		trigger("Help / About...");
		const QString all = texts.join(u' ');
		QVERIFY2(all.contains(QStringLiteral("3.1.0")) && all.contains(QStringLiteral("Pavel Nedev")) && all.contains(QStringLiteral("SQLite3")), qPrintable(all));
	}

	// Closing one of the two, and a set first file
	void closeAndSetFirst()
	{
		openPair(oldText, newText);
		trigger("Set as First to Compare");
		QVERIFY(tabText(static_cast<int>(send(NPPM_GETCURRENTVIEW))).endsWith(QStringLiteral(" ** New to Compare")));
		QVERIFY(action(QStringLiteral("Clear Active Compare"))->isEnabled());
		trigger("Clear Active Compare");
		QCOMPARE(tabText(static_cast<int>(send(NPPM_GETCURRENTVIEW))), QStringLiteral("closeAndSetFirst-new.txt"));
		trigger("Compare");
		QCOMPARE(marks(_main) + marks(_sub), QStringLiteral("2~ 8-2~ 6+ 7+"));
		_reply = QMessageBox::No;
		command(IDM_FILE_CLOSE);
		QTRY_VERIFY(!action(QStringLiteral("Next Diff Block"))->isEnabled());
		QCOMPARE(marks(editor()), QString());
	}

	// Notepad++ in another language takes the plugin along, whose menu keeps the keys, and back
	void translation()
	{
		const int compare = action(QStringLiteral("Compare"))->data().toInt();
		const auto choose = [this](const QString& language)
		{
			command(IDM_SETTING_PREFERENCE);
			auto* languages = control<QComboBox>(mainWindow(), IDC_COMBO_LOCALIZATION);
			QVERIFY(languages);
			const int index = languages->findText(language);
			QVERIFY(index >= 0);
			languages->setCurrentIndex(index);
			Q_EMIT languages->activated(index);
			languages->window()->hide();
			QTest::qWait(100);
		};
		const auto item = [this, compare]() -> QAction*
		{
			for (const QAction* top : mainWindow()->menuBar()->actions())
				for (const QAction* plugin : top->menu() ? top->menu()->actions() : QList<QAction*>())
					for (QAction* entry : plugin->menu() ? plugin->menu()->actions() : QList<QAction*>())
						if (entry->data().toInt() == compare)
							return entry;
			return nullptr;
		};
		choose(QStringLiteral("Français"));
		QVERIFY(item());
		QCOMPARE(item()->text().section(u'\t', 0, 0), QStringLiteral("Comparer"));
		QCOMPARE(item()->shortcut(), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_C));
		choose(QStringLiteral("English"));
		QCOMPARE(item()->text().section(u'\t', 0, 0), QStringLiteral("Compare"));
	}

	// Last, as Notepad++ is gone after it
	void settingsAreSaved()
	{
		mainWindow()->close();
		QTest::qWait(100);
		const QByteArray ini = readFile(_root + QStringLiteral("/home/.config/notepad++/plugins/Config/ComparePlus.ini"));
		QVERIFY2(ini.contains("ignore_regex") || ini.contains("[main"), ini.constData());
		_npp.release(); // the test ends with the window closed
	}
};

QTEST_MAIN(ComparePlusTest)
#include "comparePlusTest.moc"
