// The Change Marks plugin in Notepad++: files in a Git repository, others, and what other programs do to them.
//
// Set NPP_TEST_PLUGINS_DIR=dir for pictures, and NPP_TEST_DARK_MODE=1 to have them in dark mode.

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>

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

std::chrono::steady_clock::time_point g_nppStartTimePoint{};

namespace
{
	constexpr int changeMargin = 5; // the plugin's
	constexpr int ownMargin = 2; // of Notepad++'s Change History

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

class ChangeMarksTest : public QObject
{
	Q_OBJECT

private:
	QTemporaryDir _own;
	QString _root;
	QString _repository;
	std::unique_ptr<Notepad_plus_Window> _npp;
	CmdLineParams _params;
	HWND _main = nullptr;
	HWND _sub = nullptr;
	bool _hasGit = false;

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
	QByteArray text() const { return QByteArray(reinterpret_cast<const char*>(sci(SCI_GETCHARACTERPOINTER)), sci(SCI_GETLENGTH)); }

	void open(const QString& path) const
	{
		QVERIFY(send(NPPM_DOOPEN, 0, reinterpret_cast<LPARAM>(path.toStdWString().c_str())));
		QCoreApplication::processEvents();
	}

	void insert(int line, const QByteArray& added) const // counted from 1
	{
		sci(SCI_INSERTTEXT, static_cast<WPARAM>(sci(SCI_POSITIONFROMLINE, static_cast<WPARAM>(line - 1))), reinterpret_cast<LPARAM>(added.constData()));
	}

	void removeLine(int line) const
	{
		const LRESULT start = sci(SCI_POSITIONFROMLINE, static_cast<WPARAM>(line - 1));
		sci(SCI_DELETERANGE, static_cast<WPARAM>(start), sci(SCI_POSITIONFROMLINE, static_cast<WPARAM>(line)) - start);
	}

	void replaceLine(int line, const QByteArray& changed) const
	{
		sci(SCI_SETTARGETRANGE, static_cast<WPARAM>(sci(SCI_POSITIONFROMLINE, static_cast<WPARAM>(line - 1))), sci(SCI_GETLINEENDPOSITION, static_cast<WPARAM>(line - 1)));
		sci(SCI_REPLACETARGET, static_cast<WPARAM>(-1), reinterpret_cast<LPARAM>(changed.constData()));
	}

	// "2+ 4~ 7-": the lines with a mark for new, changed, or for what is gone before it (- after it: _)
	QString marks(HWND of = nullptr) const
	{
		HWND shown = of ? of : editor();
		const auto mask = static_cast<unsigned>(::SendMessage(shown, SCI_GETMARGINMASKN, changeMargin, 0));
		QStringList lines;
		for (LRESULT line = 0; mask && line < ::SendMessage(shown, SCI_GETLINECOUNT, 0, 0); ++line)
		{
			const auto set = static_cast<unsigned>(::SendMessage(shown, SCI_MARKERGET, static_cast<WPARAM>(line), 0)) & mask;
			const unsigned first = mask & ~(mask - 1);
			for (int i = 0; i < 4; ++i)
			{
				if (set & (first << i))
					lines.append(QString::number(line + 1) + QStringLiteral("+~-_")[i]);
			}
		}
		return lines.join(u' ');
	}

	QAction* action(const QString& name) const
	{
		for (const QAction* menu : mainWindow()->menuBar()->actions())
		{
			if (!menu->menu() || menu->text().remove(u'&') != QStringLiteral("Plugins"))
				continue;
			for (const QAction* plugin : menu->menu()->actions())
			{
				if (!plugin->menu() || plugin->text().remove(u'&') != u"Change Marks")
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

	int caretLine() const { return static_cast<int>(sci(SCI_LINEFROMPOSITION, static_cast<WPARAM>(sci(SCI_GETCURRENTPOS)))) + 1; }

	bool git(const QStringList& arguments) const
	{
		QProcess process;
		process.setWorkingDirectory(_repository);
		process.start(QStringLiteral("git"), QStringList{ QStringLiteral("-c"), QStringLiteral("user.name=test"), QStringLiteral("-c"), QStringLiteral("user.email=test@example.com"),
			QStringLiteral("-c"), QStringLiteral("commit.gpgsign=false") } + arguments);
		return process.waitForFinished(10000) && process.exitCode() == 0;
	}

	QFrame* popup() const
	{
		for (QWidget* widget : QApplication::topLevelWidgets())
		{
			if (widget->objectName() == u"changePopup" && widget->isVisible())
				return qobject_cast<QFrame*>(widget);
		}
		return nullptr;
	}

	void clickMark(int line) const
	{
		int x = 0;
		for (int i = 0; i < changeMargin; ++i)
			x += static_cast<int>(sci(SCI_GETMARGINWIDTHN, static_cast<WPARAM>(i)));
		const int y = static_cast<int>(sci(SCI_POINTYFROMPOSITION, 0, sci(SCI_POSITIONFROMLINE, static_cast<WPARAM>(line - 1))));
		QTest::mouseClick(qobject_cast<QAbstractScrollArea*>(editor())->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(x + 2, y + 5));
		QCoreApplication::processEvents();
	}

	void picture(const QString& name) const
	{
		const QString dir = qEnvironmentVariable("NPP_TEST_PLUGINS_DIR");
		if (dir.isEmpty())
			return;
		QTest::qWait(100);
		mainWindow()->grab().save(dir + QStringLiteral("/changes-") + name + QStringLiteral(".png"));
		if (popup())
			popup()->grab().save(dir + QStringLiteral("/changes-") + name + QStringLiteral("-popup.png"));
	}

	// The change of line 5 is shown, and the next one put back
	void usePopup() const
	{
		clickMark(5);
		QTRY_VERIFY(popup());
		QCOMPARE(popup()->findChild<QPlainTextEdit*>()->toPlainText(), QStringLiteral("four"));
		QVERIFY(popup()->findChild<QLabel*>(QStringLiteral("changeTitle"))->text().startsWith(QStringLiteral("Changed since")));
		picture(QStringLiteral("popup"));
		QTest::mouseClick(popup()->findChild<QToolButton*>(QStringLiteral("changeNext")), Qt::LeftButton);
		QTRY_VERIFY(popup() && popup()->findChild<QPlainTextEdit*>()->toPlainText() == u"six");
		QTest::mouseClick(popup()->findChild<QToolButton*>(QStringLiteral("changeRevert")), Qt::LeftButton);
	}

	// As another program does it, after which Notepad++ is asked to look again
	void changeOutside(const QString& path, const QByteArray& content) const
	{
		QVERIFY(writeFile(path, content));
		QVERIFY(send(NPPM_RELOADFILE, FALSE, reinterpret_cast<LPARAM>(path.toStdWString().c_str())));
		QCoreApplication::processEvents();
	}

	static constexpr char lines[] = "one\ntwo\nthree\nfour\nfive\nsix\nseven\n";

private slots:
	void initTestCase()
	{
		nppInstallMessageFilter();
		QVERIFY(_own.isValid());
		_root = QFileInfo(_own.path()).canonicalFilePath();
		_repository = _root + QStringLiteral("/repository");
		const QString home = _root + QStringLiteral("/home");
		QVERIFY(QDir().mkpath(home));
		qputenv("HOME", home.toUtf8());
		qputenv("XDG_CONFIG_HOME", (home + QStringLiteral("/.config")).toUtf8());
		qputenv("GIT_CONFIG_NOSYSTEM", "1");
		_hasGit = !QStandardPaths::findExecutable(QStringLiteral("git")).isEmpty();
		const QString config = home + QStringLiteral("/.config/notepad++/plugins/Config");
		QVERIFY(writeFile(config + QStringLiteral("/LanguageClient.json"), "{ \"servers\": [] }"));
		if (_hasGit)
		{
			QVERIFY(writeFile(_repository + QStringLiteral("/a.txt"), lines));
			QVERIFY(writeFile(_repository + QStringLiteral("/sub/b c.go"), "package b\n\nfunc b() {\n}\n"));
			QVERIFY(git({ QStringLiteral("init"), QStringLiteral("-q") }) && git({ QStringLiteral("add"), QStringLiteral(".") }) && git({ QStringLiteral("commit"), QStringLiteral("-qm"), QStringLiteral("first") }));
		}

		// Changes of the last session that were not saved, as Notepad++ keeps them in its backup
		if (qEnvironmentVariableIsSet("NPP_TEST_RESTORED_SESSION"))
		{
			const QString settings = home + QStringLiteral("/.config/notepad++");
			const QString path = _root + QStringLiteral("/restored.txt");
			const QString backup = settings + QStringLiteral("/backup/restored.txt@2026-12-18_120000");
			QVERIFY(writeFile(path, lines) && writeFile(backup, "one\nTWO\nthree\nfour\nfive\nsix\nseven\neight\n"));
			QVERIFY(writeFile(settings + QStringLiteral("/session.xml"), QStringLiteral("<NotepadPlus><Session activeView=\"0\"><mainView activeIndex=\"0\"><File firstVisibleLine=\"0\" xOffset=\"0\" scrollWidth=\"100\" "
				"startPos=\"0\" endPos=\"0\" selMode=\"0\" offset=\"0\" wrapCount=\"1\" lang=\"None (Normal Text)\" encoding=\"-1\" userReadOnly=\"no\" filename=\"%1\" backupFilePath=\"%2\" "
				"originalFileLastModifTimestamp=\"0\" originalFileLastModifTimestampHigh=\"0\" tabColourId=\"-1\" RTL=\"no\" tabPinned=\"no\" /></mainView><subView activeIndex=\"0\" /></Session></NotepadPlus>").arg(path, backup).toUtf8()));
		}

		QCoreApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
		QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
		NppParameters::getInstance().load();
		NppParameters::getInstance().setSystemPluginRootDir(std::wstring());
		NppDarkMode::initDarkMode();
		_npp = std::make_unique<Notepad_plus_Window>();
		_npp->init(nullptr, nullptr, L"", &_params);
		mainWindow()->resize(900, 600);
		mainWindow()->activateWindow();
		QVERIFY(QTest::qWaitForWindowActive(mainWindow()));
		if (qEnvironmentVariableIsSet("NPP_TEST_DARK_MODE"))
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
		QVERIFY(action(QStringLiteral("Next Change")));

		// Notepad++ asks whether to load a file again that another program has changed
		auto* answers = new QTimer(this);
		connect(answers, &QTimer::timeout, this, []()
		{
			QWidget* modal = QApplication::activeModalWidget();
			const auto* question = qobject_cast<QMessageBox*>(modal);
			auto* yes = question ? question->button(QMessageBox::Yes) : modal ? qobject_cast<QAbstractButton*>(nppFindControl(modal, IDYES)) : nullptr;
			if (yes)
				yes->click();
		});
		answers->start(20);
	}

	void cleanup()
	{
		if (QTest::currentTestFailed())
			qInfo().noquote() << "Marks:" << marks() << "\n" + text().left(500);
		if (popup())
			popup()->close();
	}

	// Without version control: since it was opened or saved
	void plainFile()
	{
		const QString path = _root + QStringLiteral("/plain.txt");
		QVERIFY(writeFile(path, lines));
		open(path);
		QCOMPARE(sci(SCI_GETMARGINWIDTHN, changeMargin), 4);
		QCOMPARE(sci(SCI_GETMARGINWIDTHN, ownMargin), 0); // not two columns that tell the same
		QTest::qWait(250);
		QCOMPARE(marks(), QString());
		insert(2, "new\nnewer\n");
		QTRY_COMPARE(marks(), QStringLiteral("2+ 3+"));
		replaceLine(5, "THREE");
		QTRY_COMPARE(marks(), QStringLiteral("2+ 3+ 5~"));
		removeLine(8); // six
		QTRY_COMPARE(marks(), QStringLiteral("2+ 3+ 5~ 8-"));
		picture(QStringLiteral("plain"));
		command(IDM_FILE_SAVE);
		QTRY_COMPARE(marks(), QString());
		// Undo goes back to before that, which is a change of the saved file
		sci(SCI_UNDO);
		QTRY_COMPARE(marks(), QStringLiteral("8+"));
		sci(SCI_REDO);
		QTRY_COMPARE(marks(), QString());
	}

	void endOfFile()
	{
		const LRESULT last = sci(SCI_GETLINECOUNT);
		sci(SCI_APPENDTEXT, 4, reinterpret_cast<LPARAM>("more"));
		QTRY_COMPARE(marks(), QStringLiteral("%1~").arg(last));
		sci(SCI_UNDO);
		removeLine(static_cast<int>(last) - 1);
		QTRY_COMPARE(marks(), QStringLiteral("%1-").arg(last - 1));
		sci(SCI_UNDO);
		const LRESULT end = sci(SCI_GETLENGTH);
		sci(SCI_DELETERANGE, static_cast<WPARAM>(end - 6), 6); // "seven" is the last now, without its end
		QTRY_VERIFY(!marks().isEmpty());
		sci(SCI_UNDO);
		QTRY_COMPARE(marks(), QString());
	}

	// Changes of other programs stay marked until the next save or reload
	void reload()
	{
		const QString path = _root + QStringLiteral("/log.txt");
		QVERIFY(writeFile(path, "a\nb\nc\n"));
		open(path);
		QTest::qWait(250);
		changeOutside(path, "a\nB\nc\nd\n");
		QTRY_COMPARE(marks(), QStringLiteral("2~ 4+"));
		changeOutside(path, "a\nB\nc\nd\ne\n"); // only what is new since the last time
		QTRY_COMPARE(marks(), QStringLiteral("5+"));
		insert(1, "mine\n");
		QTRY_COMPARE(marks(), QStringLiteral("1+ 6+"));
		command(IDM_FILE_SAVE);
		QTRY_COMPARE(marks(), QString());

		// While another document is shown, when it is only read again on coming back
		open(_root + QStringLiteral("/plain.txt"));
		changeOutside(path, "mine\na\nB\nc\nd\n");
		open(path);
		QTRY_COMPARE(marks(), QStringLiteral("6-"));
	}

	// Save All writes documents that are not shown
	void saveAll()
	{
		open(_root + QStringLiteral("/plain.txt"));
		insert(1, "top\n");
		QTRY_COMPARE(marks(), QStringLiteral("1+"));
		open(_root + QStringLiteral("/log.txt"));
		command(IDM_FILE_SAVEALL);
		open(_root + QStringLiteral("/plain.txt"));
		QTest::qWait(250);
		QCOMPARE(marks(), QString());
	}

	void newDocument()
	{
		command(IDM_FILE_NEW);
		insert(1, "text\nof a new document\n");
		QTest::qWait(300);
		QCOMPARE(marks(), QString());
		sci(SCI_CLEARALL);
		sci(SCI_SETSAVEPOINT);
		command(IDM_FILE_CLOSE);
	}

	void repository()
	{
		if (!_hasGit)
			QSKIP("Git is not installed");
		const QString path = _repository + QStringLiteral("/a.txt");
		open(path);
		QTest::qWait(300);
		QCOMPARE(marks(), QString());
		replaceLine(2, "TWO");
		insert(5, "new\n");
		QTRY_COMPARE(marks(), QStringLiteral("2~ 5+"));
		command(IDM_FILE_SAVE); // which is not a commit
		QTest::qWait(300);
		QCOMPARE(marks(), QStringLiteral("2~ 5+"));
		// A commit elsewhere is noticed by itself
		QVERIFY(git({ QStringLiteral("commit"), QStringLiteral("-qam"), QStringLiteral("second") }));
		QTRY_COMPARE(marks(), QString());
		changeOutside(path, "one\nTWO\nthree\nfour\nnew\nfive\nseven\n");
		QTRY_COMPARE(marks(), QStringLiteral("7-"));
		trigger(QStringLiteral("Clear Marks of a File without Git"));
		QCOMPARE(marks(), QStringLiteral("7-"));
		// And when it is taken back
		QVERIFY(git({ QStringLiteral("reset"), QStringLiteral("-q"), QStringLiteral("--soft"), QStringLiteral("HEAD~1") }));
		QTRY_COMPARE(marks(), QStringLiteral("2~ 5+ 7-"));
		QVERIFY(git({ QStringLiteral("commit"), QStringLiteral("-qm"), QStringLiteral("second again") }));
		QTRY_COMPARE(marks(), QStringLiteral("7-"));
	}

	// Changes from before it was opened, in a folder below, and other line ends than in the commit
	void changedBefore()
	{
		if (!_hasGit)
			QSKIP("Git is not installed");
		const QString path = _repository + QStringLiteral("/sub/b c.go");
		QVERIFY(writeFile(path, "package b\r\n\r\n// new\r\nfunc b() {\r\n}\r\n"));
		open(path);
		QTRY_COMPARE(marks(), QStringLiteral("3+"));
		// Beside the margin of the Golang plugin
		QTRY_VERIFY(sci(SCI_GETMARGINWIDTHN, 4) > 0);
		// Through a link
		QVERIFY(QFile::link(path, _root + QStringLiteral("/link.go")));
		open(_root + QStringLiteral("/link.go"));
		QTRY_COMPARE(marks(), QStringLiteral("3+"));
		command(IDM_FILE_CLOSE);
	}

	// Git does not know it, so it is as without Git, until it is added
	void untracked()
	{
		if (!_hasGit)
			QSKIP("Git is not installed");
		const QString path = _repository + QStringLiteral("/new.txt");
		QVERIFY(writeFile(path, "a\nb\n"));
		open(path);
		QTest::qWait(300);
		QCOMPARE(marks(), QString());
		insert(2, "x\n");
		QTRY_COMPARE(marks(), QStringLiteral("2+"));
		command(IDM_FILE_SAVE);
		QTRY_COMPARE(marks(), QString());
		QVERIFY(git({ QStringLiteral("add"), QStringLiteral("new.txt") }));
		insert(1, "y\n");
		command(IDM_FILE_SAVE);
		QTRY_COMPARE(marks(), QStringLiteral("1+")); // not in the last commit, so compared with what was added
	}

	// Opening a file runs nothing that the repository's own settings name
	void harmless()
	{
		if (!_hasGit)
			QSKIP("Git is not installed");
		const QString ran = _root + QStringLiteral("/ran");
		const QString script = _root + QStringLiteral("/script.sh");
		QVERIFY(writeFile(script, "#!/bin/sh\ntouch '" + ran.toUtf8() + "'\ncat\n"));
		QVERIFY(QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
		QVERIFY(writeFile(_repository + QStringLiteral("/unsafe.txt"), "a\n"));
		QVERIFY(git({ QStringLiteral("add"), QStringLiteral("unsafe.txt") }) && git({ QStringLiteral("commit"), QStringLiteral("-qm"), QStringLiteral("unsafe") }));
		QVERIFY(writeFile(_repository + QStringLiteral("/.git/info/attributes"), "unsafe.txt filter=bad diff=bad\n"));
		for (const char* name : { "filter.bad.smudge", "filter.bad.clean", "diff.bad.textconv", "diff.external", "core.fsmonitor", "core.pager", "core.sshCommand" })
			QVERIFY(git({ QStringLiteral("config"), QString::fromLatin1(name), script }));
		QFile::remove(ran);
		QVERIFY(writeFile(_repository + QStringLiteral("/unsafe.txt"), "a\nb\n"));
		open(_repository + QStringLiteral("/unsafe.txt"));
		QTRY_COMPARE(marks(), QStringLiteral("2+"));
		QVERIFY(!QFileInfo::exists(ran));
		for (const char* name : { "filter.bad.smudge", "filter.bad.clean", "diff.bad.textconv", "diff.external", "core.fsmonitor", "core.pager", "core.sshCommand" })
			QVERIFY(git({ QStringLiteral("config"), QStringLiteral("--unset"), QString::fromLatin1(name) }));
	}

	void navigation()
	{
		const QString path = _root + QStringLiteral("/plain.txt");
		open(path);
		changeOutside(path, lines);
		QTRY_VERIFY(!marks().isEmpty()); // which stay, as there is nothing to save
		trigger(QStringLiteral("Clear Marks of a File without Git"));
		QCOMPARE(marks(), QString());
		sci(SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>("zero\n"));
		replaceLine(5, "FOUR");
		removeLine(7);
		QTRY_COMPARE(marks(), QStringLiteral("1+ 5~ 7-"));
		sci(SCI_GOTOLINE, 0);
		QList<int> stops;
		for (int i = 0; i < 3; ++i)
		{
			trigger(QStringLiteral("Next Change"));
			stops.append(caretLine());
		}
		QCOMPARE(stops, QList({ 5, 7, 1 })); // and from the start again
		trigger(QStringLiteral("Previous Change"));
		QCOMPARE(caretLine(), 7);
		trigger(QStringLiteral("Previous Change"));
		QCOMPARE(caretLine(), 5);
	}

	void popupAndRevert()
	{
		if (QGuiApplication::platformName() == u"wayland") // which opens no popup without real input
		{
			sci(SCI_GOTOLINE, 6);
			trigger(QStringLiteral("Revert Change"));
		}
		else
			usePopup();
		QTRY_COMPARE(marks(), QStringLiteral("1+ 5~"));
		QVERIFY(!popup());
		sci(SCI_GOTOLINE, 4);
		trigger(QStringLiteral("Revert Change"));
		QCOMPARE(marks(), QStringLiteral("1+"));
		sci(SCI_GOTOLINE, 0);
		trigger(QStringLiteral("Revert Change"));
		QCOMPARE(text(), QByteArray(lines));
		QCOMPARE(marks(), QString());
		sci(SCI_UNDO); // each in one step
		QTRY_COMPARE(marks(), QStringLiteral("1+"));
		sci(SCI_REDO);

		// The end of the file, with and without its last line end
		for (const QByteArray& changed : { QByteArray("one\ntwo\nthree"), QByteArray("one"), QByteArray("x"), QByteArray(""), QByteArray("one\ntwo\nthree\nfour\nfive\nsix\nseven\neight") })
		{
			sci(SCI_SETTEXT, 0, reinterpret_cast<LPARAM>(changed.constData()));
			QTRY_VERIFY(!marks().isEmpty());
			for (int i = 0; i < 5 && text() != lines; ++i)
			{
				trigger(QStringLiteral("Next Change"));
				trigger(QStringLiteral("Revert Change"));
			}
			QCOMPARE(text(), QByteArray(lines));
		}
	}

	void bothViews()
	{
		command(IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
		QVERIFY(_main->isVisible() && _sub->isVisible());
		insert(3, "in both\n");
		QTRY_COMPARE(marks(_main), QStringLiteral("3+"));
		QCOMPARE(marks(_sub), QStringLiteral("3+"));
		QCOMPARE(::SendMessage(_sub, SCI_GETMARGINWIDTHN, changeMargin, 0), 4);
		sci(SCI_UNDO);
		QTRY_COMPARE(marks(_main), QString());
		command(IDM_FILE_CLOSE);
	}

	// The marks have their colours and places
	void looks()
	{
		open(_root + QStringLiteral("/plain.txt"));
		insert(2, "new\n");
		replaceLine(4, "THREE");
		removeLine(6);
		QTRY_COMPARE(marks(), QStringLiteral("2+ 4~ 6-"));
		sci(SCI_GOTOLINE, 7);
		sci(SCI_SETFIRSTVISIBLELINE, 0);
		QTest::qWait(50);
		const QWidget* viewport = qobject_cast<QAbstractScrollArea*>(editor())->viewport();
		const QImage image = const_cast<QWidget*>(viewport)->grab().toImage();
		int x = 0;
		for (int i = 0; i < changeMargin; ++i)
			x += static_cast<int>(sci(SCI_GETMARGINWIDTHN, static_cast<WPARAM>(i)));
		const int height = static_cast<int>(sci(SCI_TEXTHEIGHT, 0));
		const auto colorAt = [&](int line, int y) { return image.pixelColor(QPoint(x + 1, (line - 1) * height + y) * image.devicePixelRatio()); };
		QVERIFY2(colorAt(2, height / 2).green() > colorAt(2, height / 2).red() + 40, qPrintable(colorAt(2, height / 2).name()));
		QVERIFY2(colorAt(4, height / 2).blue() > colorAt(4, height / 2).red() + 40, qPrintable(colorAt(4, height / 2).name()));
		QVERIFY2(colorAt(6, 1).red() > colorAt(6, 1).green() + 40, qPrintable(colorAt(6, 1).name()));
		QCOMPARE(colorAt(6, height - 2), colorAt(1, height / 2));
		// Notepad++'s own marks of the same lines are hidden, and do not colour the lines in place of their margin
		QVERIFY(sci(SCI_MARKERGET, 1) & (1 << SC_MARKNUM_HISTORY_MODIFIED));
		for (int line = 1; line <= 6; ++line)
			QCOMPARE(image.pixelColor(QPoint(image.deviceIndependentSize().toSize().width() / 2, (line - 1) * height + height / 2) * image.devicePixelRatio()).name(),
				image.pixelColor(QPoint(image.deviceIndependentSize().toSize().width() / 2, 9 * height) * image.devicePixelRatio()).name());
		// The highlight of the caret's line begins where the mark ends
		sci(SCI_GOTOLINE, 3);
		QTest::qWait(50);
		const QImage active = const_cast<QWidget*>(viewport)->grab().toImage();
		const int y = qRound((3 * height + height - 2) * active.devicePixelRatio());
		const QColor highlight = active.pixelColor(active.width() / 2, y);
		int at = qRound((x + 1) * active.devicePixelRatio());
		const QColor bar = active.pixelColor(at, y);
		QVERIFY(bar != highlight && highlight != active.pixelColor(active.width() / 2, qRound(9.5 * height * active.devicePixelRatio())));
		while (active.pixelColor(at, y) == bar)
			++at;
		QCOMPARE(active.pixelColor(at, y).name(), highlight.name());
		command(IDM_VIEW_ZOOMIN);
		QCOMPARE(marks(), QStringLiteral("2+ 4~ 6-"));
		command(IDM_VIEW_ZOOMRESTORE);
		sci(SCI_UNDO);
		sci(SCI_UNDO);
		sci(SCI_UNDO);
	}

	void options()
	{
		open(_root + QStringLiteral("/plain.txt"));
		insert(1, "x\n");
		QTRY_COMPARE(marks(), QStringLiteral("1+"));
		QVERIFY(action(QStringLiteral("Show Changes in the Margin"))->isChecked());
		trigger(QStringLiteral("Show Changes in the Margin"));
		QCOMPARE(marks(), QString());
		QCOMPARE(sci(SCI_GETMARGINWIDTHN, changeMargin), 0);
		QVERIFY(sci(SCI_GETMARGINWIDTHN, ownMargin) > 0); // it is back
		QCOMPARE(sci(SCI_MARKERSYMBOLDEFINED, SC_MARKNUM_HISTORY_MODIFIED), SC_MARK_BAR);
		insert(1, "y\n"); // followed meanwhile
		trigger(QStringLiteral("Show Changes in the Margin"));
		QCOMPARE(marks(), QStringLiteral("1+ 2+"));
		trigger(QStringLiteral("Hide the Margin of Change History"));
		QVERIFY(sci(SCI_GETMARGINWIDTHN, ownMargin) > 0);
		trigger(QStringLiteral("Hide the Margin of Change History"));
		QCOMPARE(sci(SCI_GETMARGINWIDTHN, ownMargin), 0);
		command(IDM_FILE_SAVE);
		if (_hasGit)
		{
			open(_repository + QStringLiteral("/a.txt"));
			QTRY_COMPARE(marks(), QStringLiteral("7-"));
			trigger(QStringLiteral("Compare with the Last Git Commit"));
			QTRY_COMPARE(marks(), QStringLiteral("7-")); // it was reloaded without that line
			command(IDM_FILE_RELOAD);
			trigger(QStringLiteral("Compare with the Last Git Commit"));
			QTRY_COMPARE(marks(), QStringLiteral("7-"));
		}
		const QJsonObject json = QJsonDocument::fromJson(readFile(_root + QStringLiteral("/home/.config/notepad++/plugins/Config/ChangeMarks.json"))).object();
		QVERIFY(json[u"show"].toBool() && json[u"compareWithGit"].toBool() && json[u"hideChangeHistoryMargin"].toBool());
	}

	void restored()
	{
		if (!qEnvironmentVariableIsSet("NPP_TEST_RESTORED_SESSION"))
			QSKIP("this needs a session from before the start");
		QVERIFY(text().contains("eight"));
		QTRY_COMPARE(marks(), QStringLiteral("2~ 8+"));
		insert(1, "zero\n");
		QTRY_COMPARE(marks(), QStringLiteral("1+ 3~ 9+"));
		command(IDM_FILE_SAVE);
		QTRY_COMPARE(marks(), QString());
		QVERIFY(readFile(_root + QStringLiteral("/restored.txt")).startsWith("zero\none\nTWO"));
	}

	void cleanupTestCase()
	{
		for (int i = 0; i < 30 && send(NPPM_GETFULLPATHFROMBUFFERID, static_cast<WPARAM>(send(NPPM_GETCURRENTBUFFERID)), 0) > 10; ++i)
		{
			sci(SCI_SETSAVEPOINT);
			command(IDM_FILE_CLOSE);
		}
		command(IDM_FILE_EXIT);
	}
};

QTEST_MAIN(ChangeMarksTest)
#include "changeMarksTest.moc"
