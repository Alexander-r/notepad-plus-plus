// The plugins that work on the text of a document in Notepad++: Auto Detect Indention, JSON Viewer and XML Tools.
//
// Set NPP_TEST_PLUGINS_DIR=dir for pictures, and NPP_TEST_DARK_MODE=1 to have them in dark mode.

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <QWheelEvent>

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

std::chrono::steady_clock::time_point g_nppStartTimePoint{};

namespace
{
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

class TextPluginsTest : public QObject
{
	Q_OBJECT

private:
	QTemporaryDir _own;
	QString _root;
	std::unique_ptr<Notepad_plus_Window> _npp;
	CmdLineParams _params;
	HWND _main = nullptr;
	HWND _sub = nullptr;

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

	QByteArray selection() const
	{
		return text().mid(sci(SCI_GETSELECTIONSTART), sci(SCI_GETSELECTIONEND) - sci(SCI_GETSELECTIONSTART));
	}

	int caretLine() const { return static_cast<int>(sci(SCI_LINEFROMPOSITION, static_cast<WPARAM>(sci(SCI_GETCURRENTPOS)))) + 1; }

	LangType language() const
	{
		LangType type = L_EXTERNAL;
		send(NPPM_GETCURRENTLANGTYPE, 0, reinterpret_cast<LPARAM>(&type));
		return type;
	}

	// A file of its own with this content, opened
	void open(const QString& name, const QByteArray& content) const
	{
		const QString path = _root + u'/' + name;
		QVERIFY(writeFile(path, content));
		QVERIFY(send(NPPM_DOOPEN, 0, reinterpret_cast<LPARAM>(path.toStdWString().c_str())));
		QCoreApplication::processEvents();
	}

	void newDocument(const QByteArray& content) const
	{
		command(IDM_FILE_NEW);
		sci(SCI_SETTEXT, 0, reinterpret_cast<LPARAM>(content.constData()));
		QCoreApplication::processEvents();
	}

	QMenu* pluginMenu(const QString& plugin) const
	{
		for (const QAction* menu : mainWindow()->menuBar()->actions())
		{
			if (!menu->menu() || menu->text().remove(u'&') != u"Plugins")
				continue;
			for (const QAction* item : menu->menu()->actions())
			{
				if (item->menu() && item->text().remove(u'&') == plugin)
					return item->menu();
			}
		}
		return nullptr;
	}

	QAction* action(const QString& plugin, const QString& name) const
	{
		const QMenu* menu = pluginMenu(plugin);
		for (QAction* item : menu ? menu->actions() : QList<QAction*>())
		{
			if (item->text().section(u'\t', 0, 0).remove(u'&') == name)
				return item;
		}
		return nullptr;
	}

	void trigger(const QString& plugin, const QString& name) const
	{
		QAction* item = action(plugin, name);
		QVERIFY2(item, qPrintable(name));
		item->trigger();
		QCoreApplication::processEvents();
	}

	// What happens in the first dialog or menu that run() opens. Without one the test fails, and one that stays is closed.
	void whileOpen(const std::function<void()>& run, const std::function<void(QWidget*)>& inside) const
	{
		bool isDone = false;
		QTimer timer;
		connect(&timer, &QTimer::timeout, this, [&]()
		{
			QWidget* shown = QApplication::activePopupWidget() ? QApplication::activePopupWidget() : QApplication::activeModalWidget();
			if (!shown)
				return;
			if (isDone)
			{
				shown->close();
				return;
			}
			isDone = true;
			inside(shown);
		});
		timer.start(10);
		run();
		QCoreApplication::processEvents();
		QVERIFY(isDone);
	}

	// The message that comes up, which is confirmed
	QString messageOf(const std::function<void()>& run) const
	{
		QString message;
		whileOpen(run, [&message](QWidget* shown)
		{
			if (const auto* box = qobject_cast<QMessageBox*>(shown))
				message = box->text();
			shown->close();
		});
		return message;
	}

	void picture(const QString& name, QWidget* of = nullptr) const
	{
		const QString dir = qEnvironmentVariable("NPP_TEST_PLUGINS_DIR");
		if (dir.isEmpty())
			return;
		if (!of)
			QTest::qWait(100);
		(of ? of : mainWindow())->grab().save(dir + QStringLiteral("/text-") + name + QStringLiteral(".png"));
	}

	template <typename Control>
	static Control* control(QWidget* parent, int id)
	{
		return qobject_cast<Control*>(nppFindControl(parent, id));
	}

	// ---- JSON Viewer, whose controls have the IDs of its resource.h ----

	QTreeWidget* jsonTree() const { return control<QTreeWidget>(mainWindow(), 1001); }

	static QStringList linesOf(const QTreeWidgetItem* item, const QString& indent = QString())
	{
		QStringList lines{ indent + item->text(0) };
		for (int i = 0; i < item->childCount(); ++i)
			lines += linesOf(item->child(i), indent + u' ');
		return lines;
	}

	QString jsonLines() const { return linesOf(jsonTree()->topLevelItem(0)).join(u'\n'); }

	void click(QTreeWidgetItem* item, Qt::MouseButton button = Qt::LeftButton) const
	{
		QTreeWidget* tree = item->treeWidget();
		tree->scrollToItem(item);
		QTest::mouseClick(tree->viewport(), button, Qt::NoModifier, tree->visualItemRect(item).center());
		QCoreApplication::processEvents();
	}

	QStringList jsonMenu(QTreeWidgetItem* item, const QString& choice) const
	{
		QStringList enabled;
		whileOpen([this, item]()
		{
			const QPoint pos = jsonTree()->visualItemRect(item).center();
			QContextMenuEvent event(QContextMenuEvent::Mouse, pos, jsonTree()->viewport()->mapToGlobal(pos));
			QCoreApplication::sendEvent(jsonTree()->viewport(), &event);
		}, [&enabled, &choice](QWidget* shown)
		{
			auto* menu = qobject_cast<QMenu*>(shown);
			for (QAction* entry : menu ? menu->actions() : QList<QAction*>())
			{
				if (entry->isEnabled() && !entry->isSeparator())
					enabled += entry->text();
				if (entry->text() == choice)
					menu->setActiveAction(entry);
			}
			QTest::keyClick(shown, choice.isEmpty() ? Qt::Key_Escape : Qt::Key_Return);
		});
		return enabled;
	}

	// With the settings dialog, which is accepted
	void jsonSettings(const std::function<void(QWidget*)>& change) const
	{
		whileOpen([this]() { trigger(QStringLiteral("JSON Viewer"), QStringLiteral("Settings")); }, [&change](QWidget* dialog)
		{
			change(dialog);
			qobject_cast<QDialog*>(dialog)->accept();
		});
	}

	void json(const QString& name) const { trigger(QStringLiteral("JSON Viewer"), name); }

	void showJson(bool isShown) const
	{
		QAction* show = action(QStringLiteral("JSON Viewer"), QStringLiteral("Show JSON Viewer"));
		if (show->isChecked() != isShown)
			show->trigger();
		QTRY_COMPARE(show->isChecked(), isShown);
		if (isShown)
			QTRY_VERIFY(jsonTree()->isVisible() && !jsonTree()->visibleRegion().isEmpty());
	}

	// ---- XML Tools, whose controls have the IDs of its resource.h ----

	void xml(const QString& name) const { trigger(QStringLiteral("XML Tools"), name); }

	QByteArray annotation(int line) const // counted from 1
	{
		QByteArray result(sci(SCI_ANNOTATIONGETTEXT, line - 1), '\0');
		if (!result.isEmpty())
			sci(SCI_ANNOTATIONGETTEXT, line - 1, reinterpret_cast<LPARAM>(result.data()));
		return result;
	}

	QList<int> annotatedLines() const
	{
		QList<int> lines;
		for (int line = 1; line <= sci(SCI_GETLINECOUNT); ++line)
		{
			if (!annotation(line).isEmpty())
				lines += line;
		}
		return lines;
	}

	void replaceText(const QByteArray& content) const
	{
		sci(SCI_SETTEXT, 0, reinterpret_cast<LPARAM>(content.constData()));
		QCoreApplication::processEvents();
	}

	void setLanguage(LangType type) const
	{
		send(NPPM_SETCURRENTLANGTYPE, 0, type);
		QCoreApplication::processEvents();
	}

	bool statusBarHas(const QString& part) const
	{
		for (const QLabel* label : mainWindow()->statusBar()->findChildren<QLabel*>())
		{
			if (label->text().contains(part))
				return true;
		}
		return false;
	}

	// A dialog of XML Tools that stays open next to the editor
	QDialog* xmlDialog(const QString& title) const
	{
		for (QWidget* window : QApplication::topLevelWidgets())
		{
			if (window->isVisible() && window->windowTitle() == title)
				return qobject_cast<QDialog*>(window);
		}
		return nullptr;
	}

	static void press(QWidget* dialog, int id) { control<QAbstractButton>(dialog, id)->click(); }

	static QStringList rowsOf(const QTreeWidget* tree)
	{
		QStringList rows;
		for (int i = 0; i < tree->topLevelItemCount(); ++i)
			rows += tree->topLevelItem(i)->text(0) + u'|' + tree->topLevelItem(i)->text(1) + u'|' + tree->topLevelItem(i)->text(2);
		return rows;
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
		QVERIFY(writeFile(home + QStringLiteral("/.config/notepad++/plugins/Config/LanguageClient.json"), "{ \"servers\": [] }"));

		// XML Tools with its icons in the tool bar, which is only read at the start
		QVERIFY(writeFile(home + QStringLiteral("/.config/notepad++/plugins/Config/XMLTools.ini"), "[XML Tools]\ntbEnabled=1\n"));

		QCoreApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
		QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
		NppParameters::getInstance().load();
		NppParameters::getInstance().setSystemPluginRootDir(std::wstring());
		NppDarkMode::initDarkMode();
		_npp = std::make_unique<Notepad_plus_Window>();
		_npp->init(nullptr, nullptr, L"", &_params);
		mainWindow()->resize(1000, 700);
		mainWindow()->activateWindow();
		QVERIFY(QTest::qWaitForWindowActive(mainWindow()));
		if (qEnvironmentVariableIsSet("NPP_TEST_DARK_MODE"))
		{
			command(IDM_SETTING_PREFERENCE);
			QWidget* dark = nppFindControl(mainWindow(), IDC_RADIO_DARKMODE_DARKMODE);
			QVERIFY(dark);
			qobject_cast<QAbstractButton*>(dark)->click();
			dark->window()->hide();
			mainWindow()->activateWindow();
			QVERIFY(QTest::qWaitForWindowActive(mainWindow()));
		}
		const QList<ScintillaEditBase*> editors = mainWindow()->centralWidget()->findChildren<ScintillaEditBase*>();
		QCOMPARE(editors.size(), 2);
		_main = editors[0]->isVisible() ? editors[0] : editors[1];
		_sub = (_main == editors[0]) ? editors[1] : editors[0];
		QVERIFY(pluginMenu(QStringLiteral("JSON Viewer")));
	}

	void cleanup()
	{
		if (QTest::currentTestFailed())
			qInfo().noquote() << "Text:\n" + text().left(1000);
		// Nothing to be asked about when the next file is opened or the program ends
		sci(SCI_SETSAVEPOINT);
	}

	// ---- Auto Detect Indention ----

	void indentionOfFiles_data()
	{
		QTest::addColumn<QString>("name");
		QTest::addColumn<QByteArray>("content");
		QTest::addColumn<bool>("usesTabs");
		QTest::addColumn<int>("width"); // 0: not looked at

		QTest::newRow("two spaces") << "two.txt" << QByteArray("a\n  b\n    c\n  d\n") << false << 2;
		QTest::newRow("four spaces") << "four.txt" << QByteArray("a\n    b\n        c\n    d\n") << false << 4;
		QTest::newRow("three spaces") << "three.txt" << QByteArray("a\n   b\n      c\n   d\n   e") << false << 3;
		QTest::newRow("tabs") << "tabs.txt" << QByteArray("a\n\tb\n\t\tc\n\td\n") << true << 0;
		// A comment's " *" is no indention of one space
		QTest::newRow("comment") << "comment.cpp" << QByteArray("/*\n * a\n * b\n * c\n * d\n * e\n * f\n */\nint f()\n{\n\treturn 1;\n}\n") << true << 0;
	}

	void indentionOfFiles()
	{
		QFETCH(QString, name);
		QFETCH(QByteArray, content);
		QFETCH(bool, usesTabs);
		QFETCH(int, width);
		sci(SCI_SETUSETABS, !usesTabs);
		open(name, content);
		QTRY_COMPARE(sci(SCI_GETUSETABS) != 0, usesTabs);
		if (width)
			QTRY_COMPARE(sci(SCI_GETINDENT), width);
	}

	void indentionTurnedOff()
	{
		const QString plugin = QStringLiteral("Auto Detect Indention");
		QVERIFY2(pluginMenu(plugin), qPrintable(plugin));
		newDocument("no indention");
		const LRESULT usesTabs = sci(SCI_GETUSETABS);
		const LRESULT width = sci(SCI_GETINDENT);
		open(QStringLiteral("off.txt"), "a\n  b\n    c\n  d\n");
		QTRY_COMPARE(sci(SCI_GETINDENT), 2);
		QCOMPARE(sci(SCI_GETUSETABS), 0);

		trigger(plugin, QStringLiteral("Disable plugin"));
		QVERIFY(action(plugin, QStringLiteral("Disable plugin"))->isChecked());
		QTRY_COMPARE(sci(SCI_GETUSETABS), usesTabs);
		QTRY_COMPARE(sci(SCI_GETINDENT), width);
		trigger(plugin, QStringLiteral("Disable plugin"));
		QVERIFY(!action(plugin, QStringLiteral("Disable plugin"))->isChecked());
		QTRY_COMPARE(sci(SCI_GETINDENT), 2);
	}

	// ---- JSON Viewer ----

	void jsonFormat()
	{
		newDocument("{\"b\":[1,2.50,true],\"a\":{\"x\":null,/* c */\"y\":\"\xC3\xA9\"},}");
		sci(SCI_SETEOLMODE, SC_EOL_LF);
		sci(SCI_SETUSETABS, 1);
		json(QStringLiteral("Format JSON"));
		QCOMPARE(text(), QByteArray("{\n\t\"b\": [\n\t\t1,\n\t\t2.50,\n\t\ttrue\n\t],\n\t\"a\": {\n\t\t\"x\": null,\n\t\t\"y\": \"\xC3\xA9\"\n\t}\n}"));
		QCOMPARE(language(), L_JSON);

		json(QStringLiteral("Compress JSON"));
		QCOMPARE(text(), QByteArray("{\"b\":[1,2.50,true],\"a\":{\"x\":null,\"y\":\"\xC3\xA9\"}}"));

		sci(SCI_SETUSETABS, 0);
		sci(SCI_SETTABWIDTH, 2);
		json(QStringLiteral("Sort by key (ascending)"));
		QCOMPARE(text(), QByteArray("{\n  \"a\": {\n    \"x\": null,\n    \"y\": \"\xC3\xA9\"\n  },\n  \"b\": [\n    1,\n    2.50,\n    true\n  ]\n}"));

		// Only what is selected
		sci(SCI_SETTEXT, 0, reinterpret_cast<LPARAM>("x = {\"a\": 1};"));
		sci(SCI_SETSEL, 4, 12);
		json(QStringLiteral("Compress JSON"));
		QCOMPARE(text(), QByteArray("x = {\"a\":1};"));

		sci(SCI_SETTEXT, 0, reinterpret_cast<LPARAM>("{\"a\":1}\n{\"b\":[2]}\n"));
		json(QStringLiteral("Format JSON Lines"));
		QCOMPARE(text(), QByteArray("{\n  \"a\": 1\n}\n{\n  \"b\": [\n    2\n  ]\n}\n"));
	}

	// The keys belong to JSON Viewer, whose menu comes first, and not to nobody
	void sharedShortcut()
	{
		newDocument("{\"a\" : 1 }");
		editor()->setFocus();
		QTest::keyClick(QApplication::focusWidget(), Qt::Key_C, Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier);
		QTRY_COMPARE(text(), QByteArray("{\"a\":1}"));
	}

	void jsonErrors()
	{
		newDocument("{\"a\": 1, \"b\" 2}");
		const QString message = messageOf([this]() { json(QStringLiteral("Format JSON")); });
		QVERIFY2(message.contains(QStringLiteral("Missing a colon after a name of object member")), qPrintable(message));
		QCOMPARE(selection(), QByteArray("2}")); // from the error on
		QCOMPARE(text(), QByteArray("{\"a\": 1, \"b\" 2}"));

		sci(SCI_CLEARALL);
		QVERIFY(messageOf([this]() { json(QStringLiteral("Format JSON")); }).startsWith(QStringLiteral("Unable to parse JSON")));
	}

	void jsonPanel()
	{
		open(QStringLiteral("panel with a long name.json"), "{\n  \"list\": [\n    1,\n    {\"k\": \"v\"}\n  ],\n  \"\": {\"in empty\": 1},\n  \"last\": \"\xF0\x9F\x98\x80 end\"\n}\n");
		showJson(true);
		QCOMPARE(jsonLines(), QString::fromUtf8("JSON\n list [2]\n  [0] : 1\n  [1] {1}\n   k : \"v\"\n  {1}\n  in empty : 1\n last : \"\xF0\x9F\x98\x80 end\""));
		const auto isDock = [](const QWidget* widget) { return widget->inherits("QDockWidget"); };
		const QWidget* dock = jsonTree();
		while (dock && !isDock(dock))
			dock = dock->parentWidget();
		QVERIFY(dock);
		QCOMPARE(dock->windowTitle(), QStringLiteral("JSON Viewer - panel with a..."));
		picture(QStringLiteral("json"));

		// To the line of what is chosen
		auto* path = control<QLineEdit>(mainWindow(), 1009);
		QTreeWidgetItem* root = jsonTree()->topLevelItem(0);
		QTreeWidgetItem* list = root->child(0);
		jsonTree()->expandAll();
		click(list->child(1)->child(0));
		QCOMPARE(path->text(), QStringLiteral("JSON.list[1].k"));
		QCOMPARE(caretLine(), 4);
		QTest::keyClick(jsonTree(), Qt::Key_Down);
		QTest::keyClick(jsonTree(), Qt::Key_Down);
		QTest::keyClick(jsonTree(), Qt::Key_Down);
		QCOMPARE(path->text(), QStringLiteral("JSON.last"));
		QCOMPARE(caretLine(), 7);
		click(list); // a double click starts with a click
		QTest::mouseDClick(jsonTree()->viewport(), Qt::LeftButton, Qt::NoModifier, jsonTree()->visualItemRect(list).center());
		QCOMPARE(selection(), QByteArray("list"));

		// The context menu, which does not move the caret
		jsonTree()->expandAll();
		const int line = caretLine();
		if (QGuiApplication::platformName() != u"wayland") // which closes a menu at once that no real input has asked for
		{
			QCOMPARE(jsonMenu(root, QString()), QStringList({ QStringLiteral("Copy"), QStringLiteral("Collapse all") }));
			QCOMPARE(jsonMenu(root->child(2), QStringLiteral("Copy value")).size(), 4);
			QCOMPARE(QApplication::clipboard()->text(), QString::fromUtf8("\"\xF0\x9F\x98\x80 end\""));
			jsonMenu(root->child(2), QStringLiteral("Copy name"));
			QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("last"));
			jsonMenu(list->child(1)->child(0), QStringLiteral("Copy path"));
			QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("JSON.list[1].k"));
			jsonMenu(list, QStringLiteral("Collapse all"));
			QVERIFY(!list->isExpanded() && !list->child(1)->isExpanded() && root->child(1)->isExpanded());
			jsonMenu(list, QStringLiteral("Expand all"));
			QVERIFY(list->isExpanded() && list->child(1)->isExpanded());
		}
		QCOMPARE(caretLine(), line);

		// Search, which comes to the end and starts again
		auto* search = control<QLineEdit>(mainWindow(), 1010);
		auto* find = control<QAbstractButton>(mainWindow(), 1011);
		search->setText(QStringLiteral("E"));
		QStringList found;
		for (int i = 0; i < 4; ++i)
		{
			find->click();
			found += path->text();
		}
		QCOMPARE(found, QStringList({ QStringLiteral("JSON.in empty"), QStringLiteral("JSON.last"), QStringLiteral("No more found: E"), QStringLiteral("JSON.in empty") }));
		sci(SCI_CLEARSELECTIONS); // the refresh is of what is selected
		control<QAbstractButton>(mainWindow(), 1007)->click(); // drawn anew, so its nodes are others
		find->click();
		QCOMPARE(path->text(), QStringLiteral("JSON.in empty"));
		search->setText(QStringLiteral("nowhere"));
		QTest::keyClick(search, Qt::Key_Return);
		QCOMPARE(path->text(), QStringLiteral("Not found: nowhere"));

		QCOMPARE(messageOf([this]() { control<QAbstractButton>(mainWindow(), 1013)->click(); }), QStringLiteral("The JSON appears valid. No errors were found during validation."));
		showJson(false);
		QVERIFY(!jsonTree()->isVisible());
	}

	void jsonZoom()
	{
		newDocument("{}");
		showJson(true);
		auto* zoom = control<QSlider>(mainWindow(), 1034);
		auto* percent = control<QLabel>(mainWindow(), 1035);
		const qreal size = jsonTree()->font().pointSizeF();
		const QPointF pos(20, 20);
		QWheelEvent wheel(pos, jsonTree()->viewport()->mapToGlobal(pos), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
		QCoreApplication::sendEvent(jsonTree()->viewport(), &wheel);
		QCOMPARE(zoom->value(), 110);
		QCOMPARE(percent->text(), QStringLiteral("110%"));
		QCOMPARE(qRound(jsonTree()->font().pointSizeF() * 10), qRound(size * 11));
		QTest::mouseDClick(percent, Qt::LeftButton);
		QCOMPARE(zoom->value(), 100);
		showJson(false);
	}

	void jsonSettingsDialog()
	{
		newDocument("{\"a\":[1,2],\"b\":undefined}");
		// As it is, undefined is an error
		QVERIFY(messageOf([this]() { json(QStringLiteral("Format JSON")); }).contains(QStringLiteral("Invalid value")));
		QCOMPARE(selection(), QByteArray("undefined}"));
		sci(SCI_CLEARSELECTIONS); // or only that would be formatted

		jsonSettings([this](QWidget* dialog)
		{
			QVERIFY(!control<QSpinBox>(dialog, 1023)->isVisible());
			control<QRadioButton>(dialog, 1022)->click(); // spaces
			QVERIFY(control<QSpinBox>(dialog, 1023)->isVisible());
			control<QSpinBox>(dialog, 1023)->setValue(3);
			control<QRadioButton>(dialog, 1018)->click(); // LF
			control<QRadioButton>(dialog, 1026)->click(); // arrays on a line
			control<QCheckBox>(dialog, 1033)->setChecked(true); // undefined
			control<QCheckBox>(dialog, 1028)->setChecked(true); // follow the tab
			picture(QStringLiteral("json-settings"), dialog);
		});
		const QByteArray saved = readFile(_root + QStringLiteral("/home/.config/notepad++/plugins/Config/JSONViewer.ini"));
		QVERIFY2(saved.contains("INDENTATION_COUNT=3") && saved.contains("REPLACE_VALUE_UNDEFINED=1"), saved.constData());

		json(QStringLiteral("Format JSON"));
		QCOMPARE(text(), QByteArray("{\n   \"a\": [1, 2],\n   \"b\": null\n}"));

		// The tree with an undefined value, each node once
		sci(SCI_SETTEXT, 0, reinterpret_cast<LPARAM>("{\"a\":1,\"b\":undefined}"));
		showJson(true);
		QCOMPARE(jsonLines(), QStringLiteral("JSON\n a : 1\n b : null"));
		QCOMPARE(text(), QByteArray("{\"a\":1,\"b\":null}"));

		// The tree of another tab
		open(QStringLiteral("follow.json"), "{\"other\": true}");
		QTRY_COMPARE(jsonLines(), QStringLiteral("JSON\n other : true"));
		showJson(false);
		jsonSettings([](QWidget* dialog)
		{
			for (int id : { 1016, 1020, 1025 })
				control<QRadioButton>(dialog, id)->click();
			for (int id : { 1028, 1033 })
				control<QCheckBox>(dialog, id)->setChecked(false);
		});
		whileOpen([this]() { json(QStringLiteral("About")); }, [this](QWidget* dialog)
		{
			picture(QStringLiteral("json-about"), dialog);
			dialog->close();
		});
	}

	void jsonLarge()
	{
		QByteArray content = "[";
		for (int i = 0; i < 100000; ++i)
			content += "{\"name\":\"item " + QByteArray::number(i) + "\",\"value\":" + QByteArray::number(i) + "},\n";
		newDocument(content + "0]");
		QElapsedTimer timer;
		timer.start();
		showJson(true);
		QCOMPARE(jsonTree()->topLevelItem(0)->childCount(), 100001);
		qInfo() << "300,000 nodes in" << timer.elapsed() << "ms";
		QVERIFY(timer.elapsed() < 20000);
		showJson(false);
	}

	// ---- XML Tools ----

	void xmlFormat()
	{
		const QByteArray flat = "<a><b x=\"1\" y=\"2\">text</b><c/><!-- note --><d></d></a>";
		newDocument(flat);
		sci(SCI_SETUSETABS, 1);
		sci(SCI_SETEOLMODE, SC_EOL_LF);
		xml(QStringLiteral("Pretty print"));
		const QByteArray pretty = "<a>\n\t<b x=\"1\" y=\"2\">text</b>\n\t<c/>\n\t<!-- note -->\n\t<d/>\n</a>";
		QVERIFY2(text() == pretty || text() == QByteArray(pretty).replace("<d/>", "<d></d>"), text().constData());
		const QByteArray printed = text();
		xml(QStringLiteral("Linearize"));
		QVERIFY2(!text().contains('\n') && text().contains("<!-- note -->"), text().constData());
		sci(SCI_UNDO);
		QCOMPARE(text(), printed);
		sci(SCI_UNDO);
		QCOMPARE(text(), flat);

		xml(QStringLiteral("Pretty print - indent attributes"));
		QVERIFY2(text().contains("<b x=\"1\"\n"), text().constData());

		replaceText("<a>\n<b>\n<c/>\n\n</b> </a>");
		xml(QStringLiteral("Pretty print - indent only"));
		QVERIFY2(text().startsWith("<a>\n\t<b>\n\t\t<c/>\n\n\t</b>"), text().constData());

		// Windows' line ends and spaces, as the document has them
		sci(SCI_SETEOLMODE, SC_EOL_CRLF);
		sci(SCI_SETUSETABS, 0);
		sci(SCI_SETTABWIDTH, 2);
		sci(SCI_SETINDENT, 2);
		replaceText("<a><b>\xC3\xA4</b></a>");
		xml(QStringLiteral("Pretty print"));
		QCOMPARE(text(), QByteArray("<a>\r\n  <b>\xC3\xA4</b>\r\n</a>"));

		// Not XML at all
		replaceText("no xml < at & all");
		xml(QStringLiteral("Linearize"));
		QVERIFY(!text().isEmpty());
	}

	void xmlFormatAll()
	{
		for (int left = 200; left > 0 && send(NPPM_GETNBOPENFILES, 0, ALL_OPEN_FILES) > 1; --left)
		{
			sci(SCI_SETSAVEPOINT);
			command(IDM_FILE_CLOSE);
		}
		open(QStringLiteral("first.xml"), "<a><b/></a>");
		open(QStringLiteral("second.xml"), "<c><d/></c>");
		sci(SCI_SETUSETABS, 1);
		xml(QStringLiteral("Apply to all open files"));
		QVERIFY(action(QStringLiteral("XML Tools"), QStringLiteral("Apply to all open files"))->isChecked());
		xml(QStringLiteral("Pretty print"));
		QVERIFY2(text().startsWith("<c>") && text().contains("\n"), text().constData()); // the same document is shown
		sci(SCI_SETSAVEPOINT);
		send(NPPM_SWITCHTOFILE, 0, reinterpret_cast<LPARAM>((_root + QStringLiteral("/first.xml")).toStdWString().c_str()));
		QCoreApplication::processEvents();
		QVERIFY2(text().startsWith("<a>") && text().contains("\n"), text().constData());
		xml(QStringLiteral("Apply to all open files"));
	}

	void xmlSelection()
	{
		newDocument("x <b>\"1\" & '2'</b> y");
		sci(SCI_SETSEL, 2, 18);
		xml(QStringLiteral("Escape characters in selection (<> \u2192 lt;gt;)"));
		QCOMPARE(text(), QByteArray("x &lt;b&gt;&quot;1&quot; &amp; &apos;2&apos;&lt;/b&gt; y"));
		QCOMPARE(selection().size(), text().size() - 4);
		xml(QStringLiteral("Unescape characters in selection (lt;gt; \u2192 <>)"));
		QCOMPARE(text(), QByteArray("x <b>\"1\" & '2'</b> y"));
		sci(SCI_SETEMPTYSELECTION, 0);
		QVERIFY(messageOf([this]() { xml(QStringLiteral("Escape characters in selection (<> \u2192 lt;gt;)")); }).contains(u"select text"));

		// A comment in a comment
		replaceText("<a><!--c--><b/></a>");
		sci(SCI_SETSEL, 3, 15);
		xml(QStringLiteral("Comment selection"));
		const QByteArray commented = text();
		QVERIFY2(commented.startsWith("<a><!--") && commented.endsWith("--></a>") && commented.count("<!--") == 1, commented.constData());
		xml(QStringLiteral("Uncomment selection"));
		QCOMPARE(text(), QByteArray("<a><!--c--><b/></a>"));
	}

	void xmlPath()
	{
		const QByteArray content = "<n:list xmlns:n=\"urn:n\"><item id=\"one 100%d\"/><item id=\"two\"><name>x</name></item></n:list>";
		newDocument(content);
		sci(SCI_GOTOPOS, content.indexOf(">x<") + 1);
		QString message = messageOf([this]() { xml(QStringLiteral("Current XML Path")); });
		QVERIFY2(message.startsWith(u"/list/item/name"), qPrintable(message));
		QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("/list/item/name"));
		message = messageOf([this]() { xml(QStringLiteral("Current XML Path with predicates")); });
		QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("/n:list/item[two]/name"));

		// On the status bar, for XML only
		setLanguage(L_XML);
		sci(SCI_GOTOPOS, content.indexOf("two"));
		QTRY_VERIFY(statusBarHas(QStringLiteral("/n:list/item")));
		sci(SCI_GOTOPOS, content.indexOf(">x<") + 1);
		QTRY_VERIFY(statusBarHas(QStringLiteral("item[two]/name")));

		// Each half of a document that is being typed
		for (int length = 0; length < content.size(); ++length)
		{
			replaceText(content.left(length));
			sci(SCI_GOTOPOS, length);
			QCoreApplication::processEvents();
		}
	}

	void xmlSyntax()
	{
		newDocument("<a>\n\t<b>text</c>\n</a>");
		xml(QStringLiteral("Check XML syntax now"));
		QVERIFY2(annotatedLines().contains(2), text().constData());
		QVERIFY2(annotation(2).contains("mismatch"), annotation(2).constData());
		QCOMPARE(caretLine(), 2);
		QCOMPARE(sci(SCI_GETXOFFSET), 0);
		QCOMPARE(sci(SCI_GETFIRSTVISIBLELINE), 0);
		picture(QStringLiteral("xml-errors"));

		// Far to the right and down, the error is in view
		replaceText("<z>" + QByteArray(200, '\n') + "<a x='" + QByteArray(400, 'x') + "'><b></c></a>" + QByteArray(200, '\n') + "</z>");
		xml(QStringLiteral("Check XML syntax now"));
		QCOMPARE(caretLine(), 201);
		const LRESULT x = sci(SCI_POINTXFROMPOSITION, 0, sci(SCI_GETCURRENTPOS));
		const LRESULT y = sci(SCI_POINTYFROMPOSITION, 0, sci(SCI_GETCURRENTPOS));
		const auto* view = static_cast<QWidget*>(editor());
		QVERIFY2(x > 60 && x < view->width() && y > view->height() / 4 && y < view->height() * 3 / 4, qPrintable(QStringLiteral("%1,%2").arg(x).arg(y)));
		picture(QStringLiteral("xml-errors-far"));
		replaceText("<a>\n\t<b>text</c>\n</a>");
		xml(QStringLiteral("Check XML syntax now"));

		// Typing takes them away, and so does Escape
		sci(SCI_ADDTEXT, 1, reinterpret_cast<LPARAM>(" "));
		QTRY_VERIFY(annotatedLines().isEmpty());
		xml(QStringLiteral("Check XML syntax now"));
		QVERIFY(!annotatedLines().isEmpty());
		QTest::keyClick(editor(), Qt::Key_Escape);
		QTRY_VERIFY(annotatedLines().isEmpty());

		replaceText("<a>\n<b/></a>");
		QCOMPARE(messageOf([this]() { xml(QStringLiteral("Check XML syntax now")); }), QStringLiteral("No error detected."));

		// On saving, without a message when it is right
		open(QStringLiteral("check.xml"), "<a><b/></a>");
		QVERIFY(action(QStringLiteral("XML Tools"), QStringLiteral("Enable XML syntax auto-check"))->isChecked()); // as at first
		sci(SCI_APPENDTEXT, 1, reinterpret_cast<LPARAM>("\n"));
		command(IDM_FILE_SAVE);
		QVERIFY(annotatedLines().isEmpty());
		sci(SCI_APPENDTEXT, 4, reinterpret_cast<LPARAM>("<b/>"));
		command(IDM_FILE_SAVE);
		QCOMPARE(annotatedLines(), QList<int>{ 2 });
		QCOMPARE(readFile(_root + QStringLiteral("/check.xml")), QByteArray("<a><b/></a>\n<b/>"));
		xml(QStringLiteral("Enable XML syntax auto-check"));
		sci(SCI_APPENDTEXT, 1, reinterpret_cast<LPARAM>(" "));
		QTRY_VERIFY(annotatedLines().isEmpty());
		command(IDM_FILE_SAVE);
		QVERIFY(annotatedLines().isEmpty());
		xml(QStringLiteral("Enable XML syntax auto-check"));
	}

	void xmlValidation()
	{
		QVERIFY(writeFile(_root + QStringLiteral("/schemas/list.xsd"), "<xs:schema xmlns:xs='http://www.w3.org/2001/XMLSchema' targetNamespace='urn:l' elementFormDefault='qualified'><xs:element name='list'><xs:complexType><xs:sequence>"
			"<xs:element name='n' type='xs:int' maxOccurs='unbounded'/></xs:sequence></xs:complexType></xs:element></xs:schema>"));

		// Named by the document, from its folder
		open(QStringLiteral("schemas/list.xml"), "<list xmlns='urn:l' xmlns:xsi='http://www.w3.org/2001/XMLSchema-instance' xsi:schemaLocation='urn:l list.xsd'>\n<n>1</n>\n<n>one</n>\n<n>\n2</n>\n<n>3.5</n>\n</list>");
		xml(QStringLiteral("Validate now"));
		QCOMPARE(annotatedLines(), (QList<int>{ 3, 6 }));
		QVERIFY2(annotation(3).contains("'one' is not a valid value"), annotation(3).constData());
		QCOMPARE(caretLine(), 3);
		xml(QStringLiteral("Last error"));
		QCOMPARE(caretLine(), 6);
		xml(QStringLiteral("First error"));
		QCOMPARE(caretLine(), 3);
		xml(QStringLiteral("Next error"));
		QCOMPARE(caretLine(), 6);
		xml(QStringLiteral("Previous error"));
		QCOMPARE(caretLine(), 3);

		// Asked for, with a new document
		newDocument("<list xmlns='urn:l'>\n<n>1</n></list>");
		QString sample;
		const auto choose = [this, &sample](const QString& schema)
		{
			whileOpen([this]() { xml(QStringLiteral("Validate now")); }, [this, &sample, &schema](QWidget* dialog)
			{
				auto* file = control<QLineEdit>(dialog, 2007);
				file->clear();
				QTest::keyClicks(file, schema);
				sample = control<QPlainTextEdit>(dialog, 2009)->toPlainText();
				picture(QStringLiteral("xml-schema"), dialog);
				qobject_cast<QDialog*>(dialog)->accept();
			});
		};
		choose(_root + QStringLiteral("/schemas/list.xsd"));
		QVERIFY(annotatedLines().isEmpty());
		QVERIFY2(sample.startsWith(u"<list\n") && sample.contains(u"xsi:schemaLocation=\"urn:l file:///"), qPrintable(sample));
		replaceText("<list xmlns='urn:l'>\n<m>1</m></list>");
		choose(_root + QStringLiteral("/schemas/list.xsd"));
		QCOMPARE(annotatedLines(), QList<int>{ 2 });

		// The DTD, and wrong syntax
		replaceText("<!DOCTYPE a [<!ELEMENT a EMPTY>]>\n<a>x</a>");
		xml(QStringLiteral("Validate now"));
		QCOMPARE(annotatedLines(), QList<int>{ 2 });
		replaceText("<a>");
		QCOMPARE(messageOf([this]() { xml(QStringLiteral("Validate now")); }), QStringLiteral("Please fix xml syntax first."));
		QVERIFY(!annotatedLines().isEmpty());
	}

	void xmlXPath()
	{
		newDocument("<a xmlns:q='urn:q'><b>1</b><b>2</b><q:c d='\xC3\xA4'/></a>");
		xml(QStringLiteral("Evaluate XPath expression..."));
		QDialog* dialog = xmlDialog(QStringLiteral("XPath Expression Evaluation"));
		QVERIFY(dialog);
		const auto evaluate = [dialog](const QString& expression, const QString& namespaces = QString())
		{
			control<QLineEdit>(dialog, 2002)->setText(expression);
			control<QLineEdit>(dialog, 2031)->setText(namespaces);
			press(dialog, 2004);
			return rowsOf(control<QTreeWidget>(dialog, 2005));
		};
		QCOMPARE(evaluate(QStringLiteral("//b")), (QStringList{ QStringLiteral("element|b|1"), QStringLiteral("element|b|2") }));
		picture(QStringLiteral("xml-xpath"), dialog);
		QCOMPARE(messageOf([dialog]() { press(dialog, 2006); }), QStringLiteral("Result has been copied into clipboard."));
		QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("element\tb\t1\nelement\tb\t2\n"));
		QCOMPARE(evaluate(QStringLiteral("//x:c/@d"), QStringLiteral("xmlns:x='urn:q'")), QStringList{ QStringLiteral("attribute|d|\u00E4") });
		QCOMPARE(evaluate(QStringLiteral("sum(//b)")), QStringList{ QStringLiteral("number||3") });
		QCOMPARE(evaluate(QStringLiteral("//nothing")), QStringList{ QStringLiteral("|No result|") });
		QVERIFY(messageOf([&evaluate]() { evaluate(QStringLiteral("//x:c")); }).contains(u"missing namespace definition"));
		QVERIFY(messageOf([&evaluate]() { evaluate(QString()); }).contains(u"Empty expression"));
		press(dialog, 2008);
		QCOMPARE(control<QTreeWidget>(dialog, 2005)->topLevelItemCount(), 0);
		dialog->close();
	}

	void xmlTransform_data()
	{
		QTest::addColumn<QByteArray>("encoding");
		QTest::addColumn<int>("codePage"); // of the new document: -1 for none
		QTest::addColumn<int>("bufferEncoding");
		QTest::newRow("UTF-8") << QByteArray("UTF-8") << -1 << int(uniUTF8_NoBOM);
		QTest::newRow("ISO-8859-2") << QByteArray("ISO-8859-2") << 28592 << -1;
		QTest::newRow("windows-1252") << QByteArray("windows-1252") << 1252 << -1;
		QTest::newRow("UTF-16") << QByteArray("UTF-16") << -1 << int(uni16LE);
	}

	void xmlTransform()
	{
		QFETCH(const QByteArray, encoding);
		QFETCH(const int, codePage);
		QFETCH(const int, bufferEncoding);

		QVERIFY(writeFile(_root + QStringLiteral("/my list.xsl"), "<xsl:stylesheet version='1.0' xmlns:xsl='http://www.w3.org/1999/XSL/Transform'><xsl:output encoding='" + encoding + "'/><xsl:param name='p'/>"
			"<xsl:template match='/'><o p='{$p}'><xsl:value-of select='.'/></o></xsl:template></xsl:stylesheet>"));
		newDocument("<a>\xC3\xA4</a>");
		sci(SCI_SETSAVEPOINT);
		xml(QStringLiteral("XSL Transformation..."));
		QDialog* dialog = xmlDialog(QStringLiteral("XSL Transformation settings"));
		QVERIFY(dialog);
		control<QLineEdit>(dialog, 2011)->clear();
		QVERIFY(messageOf([dialog]() { press(dialog, 2014); }).contains(u"Please select a file"));
		control<QLineEdit>(dialog, 2011)->setText(_root + QStringLiteral("/my list.xsl"));
		control<QPlainTextEdit>(dialog, 2013)->setPlainText(QStringLiteral("p='1 & 2'"));
		press(dialog, 2014);
		QCoreApplication::processEvents();
		picture(QStringLiteral("xml-transform"), dialog);
		const QByteArray first = "<?xml version=\"1.0\"" + (encoding.isEmpty() ? QByteArray() : " encoding=\"" + encoding + "\"") + "?>\n";
		QCOMPARE(text(), first + "<o p=\"1 &amp; 2\">\xC3\xA4</o>\n");
		const LRESULT buffer = send(NPPM_GETCURRENTBUFFERID);
		if (bufferEncoding >= 0)
			QCOMPARE(int(send(NPPM_GETBUFFERENCODING, buffer)), bufferEncoding);

		// Saved in the encoding that its first line names
		const QString saved = _root + u'/' + QString::fromLatin1(encoding) + QStringLiteral(".xml");
		QVERIFY(send(NPPM_SAVECURRENTFILEAS, 0, reinterpret_cast<LPARAM>(saved.toStdWString().c_str())));
		const QByteArray bytes = readFile(saved);
		if (codePage > 0)
			QVERIFY2(bytes.contains("\">\xE4</o>"), bytes.constData());
		else if (encoding == "UTF-8")
			QVERIFY2(bytes.contains("\">\xC3\xA4</o>"), bytes.constData());
		else
			QVERIFY(bytes.startsWith("\xFF\xFE<"));
		dialog->close();
	}

	void xmlTyping()
	{
		newDocument("");
		xml(QStringLiteral("Tag auto-close"));
		if (!action(QStringLiteral("XML Tools"), QStringLiteral("Tag auto-close"))->isChecked())
			xml(QStringLiteral("Tag auto-close"));
		if (!action(QStringLiteral("XML Tools"), QStringLiteral("Set XML type automatically"))->isChecked())
			xml(QStringLiteral("Set XML type automatically"));
		QTest::keyClicks(static_cast<ScintillaEditBase*>(static_cast<QWidget*>(editor())), QStringLiteral("<?xml version=\"1.0\"?>"));
		QTRY_COMPARE(int(language()), int(L_XML));
		sci(SCI_SETTEXT, 0, reinterpret_cast<LPARAM>("<?xml version=\"1.0\"?>\n"));
		sci(SCI_GOTOPOS, sci(SCI_GETLENGTH));
		QTest::keyClicks(static_cast<QWidget*>(editor()), QStringLiteral("<a b=\"1\">"));
		QTRY_VERIFY2(text().endsWith("<a b=\"1\"></a>"), text().constData());
		QTest::keyClicks(static_cast<QWidget*>(editor()), QStringLiteral("<c/>"));
		QTRY_VERIFY2(text().endsWith("<c/></a>"), text().constData());
		xml(QStringLiteral("Tag auto-close"));

		// The type of a file whose name does not tell it
		open(QStringLiteral("feed.data"), "<?xml version=\"1.0\"?>\n<a/>");
		QTRY_COMPARE(int(language()), int(L_XML));
	}

	void xmlOptions()
	{
		newDocument("<a>\n</a>");
		xml(QStringLiteral("Options..."));
		QDialog* dialog = xmlDialog(QStringLiteral("Options"));
		QVERIFY(dialog);
		xml(QStringLiteral("Options..."));
		QCOMPARE(xmlDialog(QStringLiteral("Options")), dialog);
		picture(QStringLiteral("xml-options"), dialog);

		QTest::keyClick(control<QPushButton>(dialog, 2039), Qt::Key_Return); // the button with the focus, and not OK
		QCoreApplication::processEvents();
		QCOMPARE(xmlDialog(QStringLiteral("Options")), dialog);
		QVERIFY(!annotatedLines().isEmpty());
		QVERIFY(annotation(1).contains("Example of annotation style #63"));
		// They are drawn, for which the editor needs all these styles
		const auto isDrawn = [this]()
		{
			auto* view = static_cast<QAbstractScrollArea*>(static_cast<QWidget*>(editor()))->viewport();
			const QImage shown = view->grab(QRect(100, view->height() / 2, 200, 100)).toImage();
			for (int y = 0; y < shown.height(); ++y)
			{
				for (int x = 0; x < shown.width(); ++x)
				{
					if (shown.pixelColor(x, y) != shown.pixelColor(0, 0))
						return true;
				}
			}
			return false;
		};
		QTRY_VERIFY(isDrawn());
		QCOMPARE(sci(SCI_GETXOFFSET), 0);
		picture(QStringLiteral("xml-annotations"));

		dialog->findChild<QComboBox*>(QStringLiteral("Error display mode"))->setCurrentText(QStringLiteral("Dialog"));
		dialog->accept();
		QTRY_VERIFY(!xmlDialog(QStringLiteral("Options")));
		QVERIFY(annotatedLines().isEmpty());
		const QByteArray saved = readFile(_root + QStringLiteral("/home/.config/notepad++/plugins/Config/XMLTools.ini"));
		QVERIFY2(saved.contains("errorDisplayMode=Dialog") && saved.contains("tbEnabled=1"), saved.constData());

		// The errors in a window
		replaceText("<a><b></a>");
		xml(QStringLiteral("Check XML syntax now"));
		QDialog* report = xmlDialog(QStringLiteral("Information"));
		QVERIFY(report);
		QVERIFY(control<QPlainTextEdit>(report, 2010)->toPlainText().contains(u"mismatch"));
		QVERIFY(annotatedLines().isEmpty());
		picture(QStringLiteral("xml-report"), report);
		report->close();

		xml(QStringLiteral("Options..."));
		dialog = xmlDialog(QStringLiteral("Options"));
		QVERIFY(dialog);
		dialog->findChild<QComboBox*>(QStringLiteral("Error display mode"))->setCurrentText(QStringLiteral("Annotation"));
		dialog->accept();
	}

	void xmlOther()
	{
		whileOpen([this]() { xml(QStringLiteral("About XML Tools / Donate...")); }, [this](QWidget* dialog)
		{
			picture(QStringLiteral("xml-about"), dialog);
			dialog->close();
		});
		xml(QStringLiteral("Debug window..."));
		QDialog* debug = xmlDialog(QStringLiteral("Debug"));
		QVERIFY(debug);
		QSignalSpy cleared(control<QPushButton>(debug, 2053), &QPushButton::clicked);
		QTest::keyClick(control<QPlainTextEdit>(debug, 2029), Qt::Key_Return);
		QCOMPARE(cleared.count(), 0); // Enter in the text must not lose it
		picture(QStringLiteral("xml-toolbar"));

		// The icons in the tool bar
		int icons = 0;
		for (const QAction* item : mainWindow()->findChild<QToolBar*>(QStringLiteral("mainToolBar"))->actions())
			icons += !item->icon().isNull();
		QVERIFY2(icons > 45, qPrintable(QString::number(icons))); // about 35 without the 19 of XML Tools
		mainWindow()->resize(1500, 700);
		picture(QStringLiteral("xml-toolbar"));
		mainWindow()->resize(1000, 700);
	}

	// The status bar's path in a big document must not hold up the caret
	void xmlLarge()
	{
		QByteArray content = "<list>\n";
		for (int i = 0; i < 200000; ++i)
			content += "<item id=\"" + QByteArray::number(i) + "\"><name>name</name></item>\n";
		content += "</list>";
		newDocument(content);
		setLanguage(L_XML);
		QElapsedTimer timer;
		timer.start();
		for (int i = 0; i < 20; ++i)
		{
			sci(SCI_GOTOPOS, content.size() - 100 - i);
			QCoreApplication::processEvents();
		}
		qInfo() << content.size() / 1000000 << "MB:" << timer.elapsed() / 20 << "ms for a move of the caret";
		timer.start();
		xml(QStringLiteral("Pretty print"));
		qInfo() << "Pretty print in" << timer.elapsed() << "ms";
		QVERIFY(timer.elapsed() < 30000);
	}
};

int main(int argc, char* argv[])
{
	QApplication app(argc, argv);
	TextPluginsTest test;
	return QTest::qExec(&test, argc, argv);
}

#include "textPluginsTest.moc"
