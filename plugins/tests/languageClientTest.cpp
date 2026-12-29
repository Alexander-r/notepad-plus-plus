// The Language Client plugin in Notepad++, as a user has it: typing, the Plugins menu, the panels and popups. The
// first part talks to fakeLanguageServer, which checks what the plugin sends and gives answers that real servers
// rarely do. The others use clangd and gopls where they are installed.
//
// Set NPP_TEST_PLUGINS_DIR=dir for pictures of the panels and popups, and NPP_TEST_PATIENCE to wait for something for
// another time than 20000 ms.

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHelpEvent>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QPushButton>
#include <QTest>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <functional>
#include <memory>

#include <ScintillaEditBase.h>

#include "Notepad_plus_Window.h"
#include "Notepad_plus_msgs.h"
#include "NppDarkMode.h"
#include "NppMessageFilter.h"
#include "Parameters.h"
#include "menuCmdID.h"

std::chrono::steady_clock::time_point g_nppStartTimePoint{};

namespace
{
	// For a real server, which may have to read a toolchain's headers first
	const int patience = qEnvironmentVariableIsSet("NPP_TEST_PATIENCE") ? qEnvironmentVariableIntValue("NPP_TEST_PATIENCE") : 20000;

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

	bool isInstalled(const char* server)
	{
		const auto has = [](const char* program) { return !QStandardPaths::findExecutable(QString::fromLatin1(program)).isEmpty(); };
		return has(server) && (qstrcmp(server, "gopls") != 0 || has("go"));
	}

	QStringList textsOf(const QTreeWidgetItem* item, int depth = 0)
	{
		QStringList texts{ QString(depth, u' ') + item->text(0) };
		for (int i = 0; i < item->childCount(); ++i)
			texts += textsOf(item->child(i), depth + 1);
		return texts;
	}

	QString textOf(const QTreeWidget* tree)
	{
		QStringList texts;
		for (int i = 0; tree && i < tree->topLevelItemCount(); ++i)
			texts += textsOf(tree->topLevelItem(i));
		return texts.join(u'\n');
	}
}

class LanguageClientTest : public QObject
{
	Q_OBJECT

private:
	// The second start of the program, which has the folders of the first
	const bool _isRestart = qEnvironmentVariableIsSet("NPP_TEST_RESTART");
	struct Folder
	{
		// A new one, or that of the first start
		explicit Folder(int index)
		{
			const QString first = qEnvironmentVariable("NPP_TEST_RESTART").section(u'|', index, index);
			if (first.isEmpty())
				_own = std::make_unique<QTemporaryDir>();
			_path = _own ? _own->path() : first;
		}
		bool isValid() const { return QFileInfo(_path).isDir(); }
		QString path() const { return _path; }

	private:
		std::unique_ptr<QTemporaryDir> _own;
		QString _path;
	};
	const Folder _home{ 0 };
	const Folder _files{ 1 };
	std::unique_ptr<Notepad_plus_Window> _npp;
	CmdLineParams _params;
	HWND _main = nullptr;
	HWND _sub = nullptr;
	bool _hasFailed = false;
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

	QByteArray text() const
	{
		return QByteArray(reinterpret_cast<const char*>(sci(SCI_GETCHARACTERPOINTER)), static_cast<qsizetype>(sci(SCI_GETLENGTH)));
	}

	QByteArray selected() const
	{
		return text().mid(sci(SCI_GETSELECTIONSTART), sci(SCI_GETSELECTIONEND) - sci(SCI_GETSELECTIONSTART));
	}

	void setText(const QByteArray& content) const
	{
		sci(SCI_SETTARGETRANGE, 0, sci(SCI_GETLENGTH));
		sci(SCI_REPLACETARGET, static_cast<WPARAM>(content.size()), reinterpret_cast<LPARAM>(content.constData()));
		QCoreApplication::processEvents();
	}

	// The caret before the n-th place of the words, or so far into it
	void caretAt(const QByteArray& words, qsizetype into = 0, int occurrence = 1) const
	{
		qsizetype at = -1;
		for (int i = 0; i < occurrence; ++i)
			at = text().indexOf(words, at + 1);
		QVERIFY2(at >= 0, words.constData());
		sci(SCI_GOTOPOS, static_cast<WPARAM>(at + into));
		QCoreApplication::processEvents();
	}

	int line() const { return static_cast<int>(sci(SCI_LINEFROMPOSITION, static_cast<WPARAM>(sci(SCI_GETCURRENTPOS)))) + 1; }

	// As a user types, with the notifications that go with it
	void type(const QString& keys) const
	{
		editor()->setFocus();
		for (const QChar key : keys)
		{
			if (key == u'\n')
				QTest::keyClick(editor(), Qt::Key_Return);
			else
				QTest::keyClicks(editor(), QString(key));
		}
		QCoreApplication::processEvents();
	}

	void press(int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) const
	{
		QTest::keyClick(editor(), static_cast<Qt::Key>(key), modifiers);
		QCoreApplication::processEvents();
	}

	QString currentPath() const
	{
		wchar_t path[MAX_PATH]{};
		send(NPPM_GETFULLCURRENTPATH, MAX_PATH, reinterpret_cast<LPARAM>(path));
		return QString::fromWCharArray(path);
	}

	QString settingsPath() const { return _home.path() + QStringLiteral("/.config/notepad++/plugins/Config/LanguageClient.json"); }

	void open(const QString& path) const
	{
		QVERIFY2(send(NPPM_DOOPEN, 0, reinterpret_cast<LPARAM>(path.toStdWString().c_str())), qPrintable(path));
		QCoreApplication::processEvents();
	}

	QMenu* pluginMenu() const
	{
		const QList<QAction*> menus = mainWindow()->menuBar()->actions();
		for (const QAction* menu : menus)
		{
			if (!menu->menu() || menu->text().remove(u'&') != QStringLiteral("Plugins"))
				continue;
			const QList<QAction*> plugins = menu->menu()->actions();
			for (const QAction* plugin : plugins)
			{
				if (plugin->menu() && plugin->text().remove(u'&') == u"Language Client")
					return plugin->menu();
			}
		}
		return nullptr;
	}

	QAction* action(const QString& name) const
	{
		const QList<QAction*> actions = pluginMenu()->actions();
		for (QAction* item : actions)
		{
			if (item->text().section(u'\t', 0, 0).remove(u'&') == name)
				return item;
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

	// Tries every now and then, for what has to be done again until it works
	static bool eventually(const std::function<bool()>& attempt)
	{
		QElapsedTimer timer;
		for (timer.start(); timer.elapsed() < patience;)
		{
			if (attempt())
				return true;
			QTest::qWait(400);
		}
		return false;
	}

	// Answers the next modal dialog once it comes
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

	// Opens a menu, and hands it over as it opens: Wayland closes a menu at once that no real input has asked for
	static bool useMenu(const std::function<void()>& open, const std::function<bool(const QMenu*)>& isWanted, const std::function<void(QMenu*)>& use)
	{
		class Filter : public QObject
		{
		public:
			Filter(const std::function<bool(const QMenu*)>& isWanted, const std::function<void(QMenu*)>& use) : _isWanted(isWanted), _use(use) {}
			bool isUsed = false;

		protected:
			bool eventFilter(QObject* watched, QEvent* event) override
			{
				auto* menu = qobject_cast<QMenu*>(watched);
				if (menu && event->type() == QEvent::Show && !isUsed && _isWanted(menu))
				{
					isUsed = true;
					_use(menu);
					QTimer::singleShot(0, menu, &QWidget::close);
				}
				return false;
			}

		private:
			const std::function<bool(const QMenu*)> _isWanted;
			const std::function<void(QMenu*)> _use;
		};
		Filter filter(isWanted, use);
		qApp->installEventFilter(&filter);
		open();
		return QTest::qWaitFor([&filter]() { return filter.isUsed; }, patience);
	}

	bool useCodeActions(const std::function<void(QMenu*)>& use) const
	{
		return useMenu([this]() { trigger(QStringLiteral("Code Actions...")); }, [](const QMenu* menu) { return menu->objectName() == u"lspCodeActions"; }, use);
	}

	bool useContextMenu(const std::function<void(QMenu*)>& use) const
	{
		return useMenu([this]()
		{
			const auto* area = qobject_cast<QAbstractScrollArea*>(editor());
			const QPoint position(60, 5);
			QContextMenuEvent event(QContextMenuEvent::Mouse, position, area->viewport()->mapToGlobal(position));
			QApplication::sendEvent(editor(), &event);
		}, [](const QMenu* menu) { return menu->objectName() != u"lspCodeActions"; }, use);
	}

	// A popup of the plugin that shows, by its name
	static QWidget* shown(const char* name)
	{
		const QList<QWidget*> widgets = QApplication::allWidgets();
		for (QWidget* widget : widgets)
		{
			if (widget->objectName() == QLatin1String(name) && widget->isVisible())
				return widget;
		}
		return nullptr;
	}

	static QString popupText(const char* name)
	{
		const QWidget* popup = shown(name);
		const auto* browser = popup ? popup->findChild<QTextBrowser*>() : nullptr;
		return browser ? browser->toPlainText() : QString();
	}

	static QStringList completions()
	{
		QStringList labels;
		const QWidget* popup = shown("lspCompletion");
		const auto* view = popup ? popup->findChild<QListView*>() : nullptr;
		for (int row = 0; view && row < view->model()->rowCount(); ++row)
			labels.append(view->model()->index(row, 0).data().toString());
		return labels;
	}

	QTreeWidget* tree(const char* name) const { return mainWindow()->findChild<QTreeWidget*>(QLatin1String(name)); }
	QString treeText(const char* name) const { return textOf(tree(name)); }

	QString log() const
	{
		const auto* view = mainWindow()->findChild<QPlainTextEdit*>(QStringLiteral("lspLog"));
		return view ? view->toPlainText() : QString();
	}

	QString status() const
	{
		const auto* button = mainWindow()->findChild<QToolButton*>(QStringLiteral("lspStatus"));
		return (button && !button->isHidden()) ? button->text() : QString();
	}

	// The first that Notepad++ gives away, after the one that ComparePlus asks for when it is there. No other plugin of this
	// test asks before the first use.
	static int firstIndicator()
	{
		static const bool hasComparePlus = QFileInfo::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/plugins/ComparePlus/ComparePlus.so"));
		return hasComparePlus ? 10 : 9;
	}

	// Of the plugin's indicators: tokens, symbol, errors, warnings and others
	QList<QByteArray> marked(int indicator) const
	{
		QList<QByteArray> parts;
		const QByteArray content = text();
		const auto number = static_cast<WPARAM>(firstIndicator() + indicator);
		for (qsizetype at = 0; at < content.size();)
		{
			const auto end = static_cast<qsizetype>(sci(SCI_INDICATOREND, number, at));
			if (sci(SCI_INDICATORVALUEAT, number, at))
				parts.append(content.mid(at, end - at));
			if (end <= at)
				break;
			at = end;
		}
		return parts;
	}

	int colorOf(const QByteArray& word) const { return static_cast<int>(sci(SCI_INDICATORVALUEAT, firstIndicator(), text().indexOf(word))); }

	void picture(const QString& name, QWidget* widget = nullptr) const
	{
		const QString dir = qEnvironmentVariable("NPP_TEST_PLUGINS_DIR");
		if (!dir.isEmpty())
			(widget ? widget : mainWindow())->grab().save(dir + QStringLiteral("/lsp-") + name + QStringLiteral(".png"));
	}

	// What the fake server got: every message as a line of JSON
	QList<QJsonObject> received(const QString& method) const
	{
		QList<QJsonObject> messages;
		const QList<QByteArray> lines = readFile(_files.path() + QStringLiteral("/fake.log")).split('\n');
		for (const QByteArray& line : lines)
		{
			const QJsonObject message = QJsonDocument::fromJson(line).object();
			if (message[u"method"].toString() == method)
				messages.append(message);
		}
		return messages;
	}

	QByteArray mirror(const QString& name) const { return readFile(_files.path() + QStringLiteral("/mirror-") + name); }

	void closeAll() const
	{
		while (currentPath().startsWith(u'/'))
		{
			sci(SCI_SETSAVEPOINT);
			command(IDM_FILE_CLOSE);
		}
	}

	void changeOption(const QString& name, bool isOn)
	{
		answerNext([this, name, isOn](QDialog* dialog)
		{
			QCOMPARE(dialog->objectName(), QStringLiteral("lspSettings"));
			picture(QStringLiteral("settings"), dialog);
			for (auto* box : dialog->findChildren<QCheckBox*>())
			{
				if (box->text().startsWith(name))
					box->setChecked(isOn);
			}
			dialog->accept();
		});
		trigger(QStringLiteral("Settings..."));
	}

	void openProject(const QString& folder)
	{
		answerNext([folder](QDialog* dialog)
		{
			auto* files = qobject_cast<QFileDialog*>(dialog);
			QVERIFY(files);
			files->setDirectory(folder);
			static_cast<QDialog*>(files)->accept();
		});
		trigger(QStringLiteral("Open Folder as Project..."));
	}

private slots:
	void initTestCase()
	{
		nppInstallMessageFilter();
		QVERIFY(_home.isValid());
		QVERIFY(_files.isValid());

		// gopls and go keep their caches where they are, so that the test does not build the standard library each time
		const QString cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
		const QString goPath = qEnvironmentVariable("GOPATH", QDir::homePath() + QStringLiteral("/go"));
		qputenv("XDG_CACHE_HOME", cache.toUtf8());
		qputenv("GOPATH", goPath.toUtf8());
		qputenv("GOFLAGS", "-mod=mod");
		qputenv("GOPROXY", "off");
		qputenv("GOTOOLCHAIN", "local");
		qputenv("HOME", _home.path().toUtf8());
		qputenv("XDG_CONFIG_HOME", (_home.path() + QStringLiteral("/.config")).toUtf8());

		const auto server = [](const QString& name, const QString& command, const QString& arguments, const QStringList& patterns, const QStringList& markers,
			const QJsonObject& options, const QJsonObject& settings)
		{
			return QJsonObject{ { QStringLiteral("name"), name }, { QStringLiteral("command"), command }, { QStringLiteral("arguments"), arguments },
				{ QStringLiteral("filePatterns"), QJsonArray::fromStringList(patterns) }, { QStringLiteral("rootMarkers"), QJsonArray::fromStringList(markers) },
				{ QStringLiteral("initializationOptions"), options }, { QStringLiteral("settings"), settings } };
		};
		const QJsonObject tokens{ { QStringLiteral("semanticTokens"), true } };
		const QJsonArray servers{
			server(QStringLiteral("fake"), QStringLiteral(NPP_FAKE_LANGUAGE_SERVER), _files.path(), { QStringLiteral("*.fake") }, { QStringLiteral("fake.root") },
				{ { QStringLiteral("greeting"), QStringLiteral("hello") } }, { { QStringLiteral("fake"), QJsonObject{ { QStringLiteral("depth"), 3 } } } }),
			server(QStringLiteral("missing"), QStringLiteral("/nonexistent/server"), QString(), { QStringLiteral("*.missing") }, {}, {}, {}),
			server(QStringLiteral("clangd"), QStringLiteral("clangd"), QStringLiteral("--background-index"), { QStringLiteral("*.{cpp,h}") }, { QStringLiteral("compile_commands.json") }, {}, {}),
			server(QStringLiteral("gopls"), QStringLiteral("gopls"), QString(), { QStringLiteral("*.go"), QStringLiteral("go.mod") }, { QStringLiteral("go.mod") }, tokens,
				{ { QStringLiteral("gopls"), tokens } }) };
		if (!_isRestart)
			QVERIFY(writeFile(settingsPath(), QJsonDocument(QJsonObject{ { QStringLiteral("servers"), servers } }).toJson()));

		QCoreApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
		QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
		NppParameters::getInstance().load();
		NppParameters::getInstance().setSystemPluginRootDir(std::wstring());
		NppDarkMode::initDarkMode();
		_npp = std::make_unique<Notepad_plus_Window>();
		_npp->init(nullptr, nullptr, L"", &_params);
		mainWindow()->resize(1200, 800);
		QCoreApplication::processEvents();

		const QList<ScintillaEditBase*> editors = mainWindow()->centralWidget()->findChildren<ScintillaEditBase*>();
		QCOMPARE(editors.size(), 2);
		_main = editors[0]->isVisible() ? editors[0] : editors[1];
		_sub = (_main == editors[0]) ? editors[1] : editors[0];
		QVERIFY(pluginMenu());
		if (!_isRestart)
			trigger(QStringLiteral("Results Panel"));

		// A dialog that nobody answers would hang the test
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

	// The tests go on from one another
	void init()
	{
		if (_hasFailed)
			QSKIP("a test before this one failed");
	}

	void cleanup()
	{
		_hasFailed |= QTest::currentTestFailed();
		if (QTest::currentTestFailed())
			qInfo().noquote() << "Server log:\n" + log().right(6000);
	}

	// No key of the plugin is one of Notepad++ or of another plugin, unless a plugin is installed that takes it
	void shortcuts()
	{
		QMultiHash<QString, QString> keys;
		const auto collect = [&keys](const auto& self, const QMenu* menu) -> void
		{
			const QList<QAction*> actions = menu->actions();
			for (const QAction* item : actions)
			{
				if (item->menu())
					self(self, item->menu());
				else if (!item->shortcut().isEmpty())
					keys.insert(item->shortcut().toString(), item->text());
			}
		};
		const QList<QAction*> menus = mainWindow()->menuBar()->actions();
		for (const QAction* menu : menus)
		{
			if (menu->menu())
				collect(collect, menu->menu());
		}
		int count = 0;
		const QList<QAction*> own = pluginMenu()->actions();
		for (const QAction* item : own)
		{
			if (item->shortcut().isEmpty())
				continue;
			++count;
			QVERIFY2(keys.count(item->shortcut().toString()) == 1, qPrintable(item->shortcut().toString() + QStringLiteral(": ") + QStringList(keys.values(item->shortcut().toString())).join(u'|')));
		}
		QCOMPARE(count, 10);
	}

	void fakeServer()
	{
		const QString path = _files.path() + QStringLiteral("/plain/one.fake");
		QVERIFY(writeFile(_files.path() + QStringLiteral("/plain/fake.root"), ""));
		QVERIFY(writeFile(path, "alpha beta\r\ngamma \xc3\xa9\xf0\x9f\x98\x80 delta\r\n"));
		open(path);
		QTRY_COMPARE_WITH_TIMEOUT(received(QStringLiteral("textDocument/didOpen")).size(), 1, patience);
		QTRY_COMPARE(status(), QStringLiteral("fake"));

		// The root is the folder with the marker, and the options and settings come as they are given
		const QJsonValue parameters = received(QStringLiteral("initialize")).value(0)[u"params"];
		QCOMPARE(parameters[u"rootPath"].toString(), _files.path() + QStringLiteral("/plain"));
		QCOMPARE(parameters[u"initializationOptions"][u"greeting"].toString(), QStringLiteral("hello"));
		QTRY_COMPARE(received(QStringLiteral("fake/configuration")).size(), 1);
		const QJsonArray configuration = received(QStringLiteral("fake/configuration")).value(0)[u"params"].toArray();
		QCOMPARE(configuration, (QJsonArray{ QJsonObject{ { QStringLiteral("depth"), 3 } }, 3, QJsonValue() }));
	}

	// Whatever happens to the text, the server has the same
	void synchronization()
	{
		QTRY_COMPARE(mirror(QStringLiteral("one.fake")), text());
		QRandomGenerator random(1);
		const QList<QByteArray> pieces{ "a", "\r\n", "\r", "\n", "\xc3\xa9", "\xf0\x9f\x98\x80", "\xf0\x9f\x98\x81", "word word", "\xe2\x82\xac", " " };
		for (int i = 0; i < 300; ++i)
		{
			const auto length = static_cast<int>(sci(SCI_GETLENGTH));
			const auto at = static_cast<WPARAM>(sci(SCI_POSITIONBEFORE, static_cast<WPARAM>(random.bounded(length + 1))));
			switch (random.bounded(4))
			{
				case 0:
					if (length)
						sci(SCI_DELETERANGE, at, sci(SCI_POSITIONRELATIVE, at, random.bounded(1, 4)) ? sci(SCI_POSITIONRELATIVE, at, 1) - static_cast<LPARAM>(at) : 0);
					break;
				case 1:
					sci(random.bounded(2) ? SCI_UNDO : SCI_REDO);
					break;
				default:
					sci(SCI_INSERTTEXT, at, reinterpret_cast<LPARAM>(pieces[random.bounded(pieces.size())].constData()));
			}
			if (random.bounded(5) == 0) // several changes at once, or one at a time
			{
				trigger(QStringLiteral("Show Symbol and Problems"));
				QTRY_COMPARE(mirror(QStringLiteral("one.fake")), text());
			}
		}
		QTRY_COMPARE(mirror(QStringLiteral("one.fake")), text());

		// Changes without any notification, as a reload of the file makes them
		QVERIFY(writeFile(currentPath(), "from disk\r\n"));
		sci(SCI_SETSAVEPOINT);
		answerNext([](QDialog* dialog) { qobject_cast<QMessageBox*>(dialog)->button(QMessageBox::Yes)->click(); }); // the file has changed on disk
		send(NPPM_RELOADFILE, FALSE, reinterpret_cast<LPARAM>(currentPath().toStdWString().c_str()));
		QCOMPARE(text(), QByteArray("from disk\r\n"));
		QTRY_COMPARE(mirror(QStringLiteral("one.fake")), QByteArray("from disk\r\n"));
	}

	// The same document in both views notifies twice, and is one to the server
	void clonedDocument()
	{
		const qsizetype opened = received(QStringLiteral("textDocument/didOpen")).size();
		command(IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
		type(QStringLiteral("xyz "));
		QTRY_COMPARE(mirror(QStringLiteral("one.fake")), text());
		command(IDM_FILE_CLOSE);
		QCOMPARE(received(QStringLiteral("textDocument/didOpen")).size(), opened);
		QCOMPARE(received(QStringLiteral("textDocument/didClose")).size(), 0);
		type(QStringLiteral("z"));
		QTRY_COMPARE(mirror(QStringLiteral("one.fake")), text());
	}

	void completionOfFakeServer()
	{
		setText("one\n\tva\n");
		caretAt("va", 2);
		type(QStringLiteral("l"));
		QTRY_VERIFY(!completions().isEmpty());
		// In the server's order, those that start with it first
		QCOMPARE(completions(), QStringList({ QStringLiteral("value(int a, int b)"), QStringLiteral("valid"), QStringLiteral("interval") }));
		QTRY_VERIFY(popupText("lspCompletionDocumentation").contains(QStringLiteral("documentation of value"))); // resolved
		picture(QStringLiteral("completion"), shown("lspCompletion"));
		type(QStringLiteral("i"));
		QTRY_COMPARE(completions(), QStringList({ QStringLiteral("valid") }));
		press(Qt::Key_Backspace);
		QTRY_COMPARE(completions().size(), 3);

		// A snippet, with the line that the item adds at the top
		press(Qt::Key_Return);
		QVERIFY(!shown("lspCompletion"));
		QCOMPARE(text(), QByteArray("use value;\none\n\tvalue(a, b) {\n\t\t\n\t}\n"));
		QCOMPARE(selected(), QByteArray("a"));
		type(QStringLiteral("first"));
		press(Qt::Key_Tab);
		QCOMPARE(selected(), QByteArray("b"));
		press(Qt::Key_Backtab);
		QCOMPARE(selected(), QByteArray("first"));
		press(Qt::Key_Tab);
		press(Qt::Key_Tab);
		type(QStringLiteral("x"));
		QCOMPARE(text(), QByteArray("use value;\none\n\tvalue(first, b) {\n\t\tx\n\t}\n"));
		press(Qt::Key_Tab); // is a tab again
		QVERIFY(text().contains("x\t"));
	}

	// By the keys of Notepad++'s own completion, which stays away while a server completes
	void completionKeys()
	{
		setText("valley\nval");
		caretAt("\nval", 4);
		press(Qt::Key_Space, Qt::ControlModifier);
		QTRY_COMPARE(completions().size(), 3);
		QVERIFY(!sci(SCI_AUTOCACTIVE));
		press(Qt::Key_Down);
		press(Qt::Key_Tab);
		QCOMPARE(text(), QByteArray("valley\nvalid"));
		press(Qt::Key_Return);
		type(QStringLiteral("val"));
		QTRY_VERIFY(!completions().isEmpty());
		QVERIFY(!sci(SCI_AUTOCACTIVE));
		press(Qt::Key_Escape);
		QVERIFY(completions().isEmpty());
		QVERIFY(text().endsWith("val"));
	}

	// The marks that the answers put in the text must not be taken for changes to ask about
	void quietWhenIdle()
	{
		setText("call(word) word\n");
		caretAt("call(word", 7);
		trigger(QStringLiteral("Show Function Hint"));
		QTRY_COMPARE(popupText("lspSignature"), QStringLiteral("call(one, two)"));
		QTRY_COMPARE(marked(1), QList<QByteArray>({ "word", "word" }));

		// The mark is as high as the line: in each row of pixels it differs from the place after the text
		const auto* area = qobject_cast<QAbstractScrollArea*>(editor());
		const QImage image = area->viewport()->grab().toImage();
		const qreal scale = image.devicePixelRatio();
		const qsizetype word = text().lastIndexOf("word");
		const auto pointX = [this](qsizetype at) { return static_cast<int>(sci(SCI_POINTXFROMPOSITION, 0, at)); };
		const int inside = static_cast<int>((pointX(word) + pointX(word + 1)) / 2 * scale);
		const int outside = static_cast<int>((pointX(word + 4) + 40) * scale);
		const int top = static_cast<int>(sci(SCI_POINTYFROMPOSITION, 0, word) * scale);
		const int bottom = top + static_cast<int>(sci(SCI_TEXTHEIGHT, 0) * scale);
		for (int y = top; y < bottom; ++y)
			QVERIFY2(image.pixel(inside, y) != image.pixel(outside, y), qPrintable(QStringLiteral("row %1 of %2").arg(y - top).arg(bottom - top)));

		QTest::qWait(400);
		const auto count = [this]() { return received(QStringLiteral("textDocument/documentHighlight")).size() + received(QStringLiteral("textDocument/signatureHelp")).size(); };
		const qsizetype before = count();
		QVERIFY(before >= 2);
		QTest::qWait(1500);
		QCOMPARE(count(), before);
		press(Qt::Key_Escape);
		QVERIFY(!shown("lspSignature"));
	}

	// Two edits at one place, in one step to undo, with the caret and line ends as they were
	void formattingOfFakeServer()
	{
		setText("x  y\r\nsecond  line\r\n");
		sci(SCI_EMPTYUNDOBUFFER);
		caretAt("line", 2);
		trigger(QStringLiteral("Format Document"));
		QTRY_COMPARE(text(), QByteArray("// formatted\r\n// twice\r\nx y\r\nsecond line\r\n"));
		QCOMPARE(text().mid(sci(SCI_GETCURRENTPOS)), QByteArray("ne\r\n"));
		sci(SCI_UNDO);
		QCOMPARE(text(), QByteArray("x  y\r\nsecond  line\r\n"));
	}

	// An open file is changed in the editor, one that is not on disk after asking
	void renameInFiles()
	{
		const QString other = _files.path() + QStringLiteral("/plain/other.fake");
		const QByteArray otherText = "\xf0\x9f\x98\x80 oldName;\r\noldName\r\n";
		QVERIFY(writeFile(other, otherText));
		setText("oldName oldName\n");
		caretAt("oldName", 3);
		for (const bool isAccepted : { false, true })
		{
			answerNext([this, isAccepted](QDialog* dialog)
			{
				auto* input = qobject_cast<QInputDialog*>(dialog);
				QVERIFY(input);
				QCOMPARE(input->textValue(), QStringLiteral("oldName"));
				answerNext([isAccepted](QDialog* question)
				{
					auto* box = qobject_cast<QMessageBox*>(question);
					QVERIFY(box);
					QVERIFY(box->informativeText().contains(QStringLiteral("other.fake (2)")));
					box->button(isAccepted ? QMessageBox::Ok : QMessageBox::Cancel)->click();
				});
				input->setTextValue(QStringLiteral("newName"));
				input->accept();
			});
			trigger(QStringLiteral("Rename Symbol..."));
			if (!isAccepted)
			{
				QTest::qWait(500);
				QCOMPARE(text(), QByteArray("oldName oldName\n"));
				QCOMPARE(readFile(other), otherText);
			}
		}
		QTRY_COMPARE(text(), QByteArray("newName newName\n"));
		QCOMPARE(readFile(other), QByteArray("\xf0\x9f\x98\x80 newName;\r\nnewName\r\n"));
		QTRY_VERIFY(!received(QStringLiteral("workspace/didChangeWatchedFiles")).isEmpty()); // as the server asked to hear
	}

	// An action whose edit comes later and whose command has the server change the text
	void codeActionOfFakeServer()
	{
		setText("action\n");
		caretAt("action");
		QVERIFY(useCodeActions([](QMenu* menu)
		{
			QStringList names;
			for (const QAction* item : menu->actions())
				names.append(item->text());
			QCOMPARE(names, QStringList({ QStringLiteral("Preferred fix"), QStringLiteral("Refactor"), QStringLiteral("Not now") }));
			QVERIFY(!menu->actions()[2]->isEnabled());
			menu->actions()[0]->trigger();
		}));
		QTRY_COMPARE(text(), QByteArray("commanded resolved action\n"));
		QTRY_COMPARE(received(QStringLiteral("fake/applied")).size(), 1);
		QCOMPARE(received(QStringLiteral("fake/applied"))[0][u"params"][u"applied"].toBool(), true);
	}

	// With what the server of the document can do, and nothing for one without a server
	void contextMenu()
	{
		setText("word  word\n");
		const auto namesOf = [](const QMenu* menu)
		{
			QStringList names;
			for (const QAction* item : menu->actions())
			{
				if (!item->isSeparator())
					names.append(item->text());
			}
			return names;
		};
		QVERIFY(useContextMenu([&namesOf](QMenu* menu)
		{
			QCOMPARE(menu->actions()[0]->text(), QStringLiteral("Language Client"));
			QVERIFY(menu->actions().size() > 5); // and Notepad++'s own
			const QMenu* own = menu->actions()[0]->menu();
			QCOMPARE(namesOf(own), QStringList({ QStringLiteral("Go to Definition"), QStringLiteral("Rename Symbol..."), QStringLiteral("Code Actions..."), QStringLiteral("Format Document") }));
			own->actions().last()->trigger();
		}));
		QTRY_COMPARE(text(), QByteArray("// formatted\n// twice\nword word\n"));

		command(IDM_FILE_NEW);
		QVERIFY(useContextMenu([&namesOf](QMenu* menu) { QVERIFY(!namesOf(menu).contains(QStringLiteral("Language Client"))); }));
		command(IDM_FILE_CLOSE);
	}

	// Ctrl and a click adds a caret in Notepad++, and goes to the definition if the user wants that
	void ctrlClick()
	{
		setText("target\nuse of target\n");
		const auto click = [this]()
		{
			const qsizetype at = text().lastIndexOf("target") + 2;
			const auto* area = qobject_cast<QAbstractScrollArea*>(editor());
			QTest::mouseClick(area->viewport(), Qt::LeftButton, Qt::ControlModifier,
				QPoint(static_cast<int>(sci(SCI_POINTXFROMPOSITION, 0, at)) + 1, static_cast<int>(sci(SCI_POINTYFROMPOSITION, 0, at)) + 5));
		};
		caretAt("of", 1);
		click();
		QTest::qWait(200);
		QCOMPARE(line(), 2);
		changeOption(QStringLiteral("Go to the definition with Ctrl"), true);
		sci(SCI_CLEARSELECTIONS);
		click();
		QTRY_COMPARE(line(), 1);
		QCOMPARE(sci(SCI_GETSELECTIONS), 1);
		trigger(QStringLiteral("Go Back"));
		QCOMPARE(text().mid(sci(SCI_GETCURRENTPOS)), QByteArray("rget\n"));
	}

	// A server's settings with a mistake keep the dialog open
	// Names of parameters and types within the text
	QString hints(HWND of = nullptr) const
	{
		HWND shown = of ? of : editor();
		std::vector<Sci_InlineHint> all(static_cast<size_t>(::SendMessage(shown, SCI_GETINLINEHINTS, 0, 0)));
		::SendMessage(shown, SCI_GETINLINEHINTS, all.size(), reinterpret_cast<LPARAM>(all.data()));
		QStringList list;
		for (const Sci_InlineHint& hint : all)
			list.append(QString::number(hint.position) + u' ' + QString::fromUtf8(hint.text));
		return list.join(QStringLiteral(", "));
	}

	void inlineHints()
	{
		const QString path = currentPath();
		setText("\xc3\xa9 call(1)\nvar x = 2\n");
		QTRY_COMPARE(hints(), QStringLiteral("8 count:, 16 : int"));
		QCOMPARE(text(), QByteArray("\xc3\xa9 call(1)\nvar x = 2\n"));
		// They go with the text until the server has answered again
		sci(SCI_INSERTTEXT, 0, reinterpret_cast<LPARAM>("call(0) "));
		QCOMPARE(hints(), QStringLiteral("16 count:, 24 : int"));
		QTRY_COMPARE(hints(), QStringLiteral("5 count:, 16 count:, 24 : int"));
		// In the colours of the theme, and gone with another document
		QVERIFY(sci(SCI_STYLEGETFORE, 239) != sci(SCI_STYLEGETFORE, STYLE_DEFAULT));
		command(IDM_FILE_NEW);
		QCOMPARE(hints(), QString());
		command(IDM_FILE_CLOSE);
		QCOMPARE(currentPath(), path);
		QTRY_COMPARE(hints(), QStringLiteral("5 count:, 16 count:, 24 : int"));
		// In both views
		command(IDM_VIEW_CLONE_TO_ANOTHER_VIEW);
		QTRY_COMPARE(hints(_main), QStringLiteral("5 count:, 16 count:, 24 : int"));
		QTRY_COMPARE(hints(_sub), hints(_main));
		command(IDM_FILE_CLOSE);
		changeOption(QStringLiteral("Show the names of parameters"), false);
		QCOMPARE(hints(), QString());
		changeOption(QStringLiteral("Show the names of parameters"), true);
		QTRY_COMPARE(hints(), QStringLiteral("5 count:, 16 count:, 24 : int"));
	}

	void settingsDialog()
	{
		answerNext([this](QDialog* dialog)
		{
			auto* options = dialog->findChild<QPlainTextEdit*>(QStringLiteral("lspInitialization"));
			auto* list = dialog->findChild<QListWidget*>(QStringLiteral("lspServerList"));
			QVERIFY(options && list);
			const QString before = options->toPlainText();
			options->setPlainText(QStringLiteral("{ \"a\": "));
			for (const bool isAccepting : { true, false })
			{
				answerNext([](QDialog* warning) { warning->accept(); });
				if (isAccepting)
					dialog->accept();
				else
					list->setCurrentRow(1);
				QVERIFY(dialog->isVisible());
				QCOMPARE(list->currentRow(), 0);
			}
			options->setPlainText(before);
			list->setCurrentRow(2);
			QCOMPARE(dialog->findChild<QLineEdit*>(QStringLiteral("lspCommand"))->text(), QStringLiteral("clangd"));

			// Enter on a button presses it, and not OK
			const int count = list->count();
			const QList<QPushButton*> buttons = dialog->findChildren<QPushButton*>();
			const auto add = std::find_if(buttons.begin(), buttons.end(), [](const QPushButton* button) { return button->text() == QStringLiteral("Add"); });
			QVERIFY(add != buttons.end());
			QTest::keyClick(*add, Qt::Key_Return);
			QVERIFY(dialog->isVisible());
			QCOMPARE(list->count(), count + 1);
			dialog->reject();
		});
		trigger(QStringLiteral("Settings..."));
	}

	void formatOnSave()
	{
		setText("save  me\n");
		changeOption(QStringLiteral("Format documents"), true);
		QCOMPARE(QJsonDocument::fromJson(readFile(settingsPath())).object()[u"formatOnSave"].toBool(), true);
		command(IDM_FILE_SAVE);
		QCOMPARE(readFile(currentPath()), QByteArray("// formatted\n// twice\nsave me\n"));
		QVERIFY(!sci(SCI_GETMODIFY));
		QTRY_COMPARE(received(QStringLiteral("textDocument/didSave")).size(), 1);
	}

	// A server that crashes is started again with the document as it is
	void crash()
	{
		setText("crash\n");
		const qsizetype opened = received(QStringLiteral("textDocument/didOpen")).size();
		caretAt("crash", 1);
		trigger(QStringLiteral("Show Symbol and Problems"));
		QTRY_COMPARE_WITH_TIMEOUT(received(QStringLiteral("textDocument/didOpen")).size(), opened + 1, patience);
		setText("again\n");
		QTRY_COMPARE(mirror(QStringLiteral("one.fake")), QByteArray("again\n"));
		QVERIFY(log().contains(QStringLiteral("crashed")));
	}

	void missingServer()
	{
		const QString path = _files.path() + QStringLiteral("/plain/x.missing");
		QVERIFY(writeFile(path, "text"));
		open(path);
		QTRY_VERIFY(log().contains(QStringLiteral("/nonexistent/server cannot be started")));
		QTRY_COMPARE(status(), QString());
		type(QStringLiteral("still works"));
		QVERIFY(text().startsWith("still works"));
		closeAll();
		QTRY_COMPARE(received(QStringLiteral("textDocument/didClose")).size(), 1);
	}

	void clangdProject()
	{
		if (!isInstalled("clangd"))
			QSKIP("clangd is not installed");
		const QString root = _files.path() + QStringLiteral("/shapes");
		QVERIFY(writeFile(root + QStringLiteral("/shapes.h"),
			"#pragma once\n"
			"struct Shape\n{\n\tvirtual ~Shape() = default;\n\t/// The area of the shape.\n\tvirtual double area() const = 0;\n};\n"
			"struct Circle : Shape\n{\n\tdouble radius = 1;\n\tdouble area() const override;\n};\n"
			"double total(const Shape& first, double factor);\n"));
		QVERIFY(writeFile(root + QStringLiteral("/shapes.cpp"),
			"#include \"shapes.h\"\n"
			"double Circle::area() const\n{\n\treturn 3.14 * radius * radius;\n}\n"
			"double total(const Shape& first, double factor)\n{\n\treturn first.area() * factor;\n}\n"));
		QVERIFY(writeFile(root + QStringLiteral("/main.cpp"),
			"#include \"shapes.h\"\n"
			"int main()\n{\n\tCircle circle;\n\tcircle.radius = 2;\n\t\n\treturn static_cast<int>(total(circle, 2.0));\n}\n"));
		QVERIFY(writeFile(root + QStringLiteral("/.clang-format"), "BasedOnStyle: LLVM\nUseTab: Always\nIndentWidth: 4\nTabWidth: 4\n"));
		QJsonArray commands;
		for (const QString& name : { QStringLiteral("main.cpp"), QStringLiteral("shapes.cpp") })
			commands.append(QJsonObject{ { QStringLiteral("directory"), root }, { QStringLiteral("file"), name }, { QStringLiteral("command"), QStringLiteral("c++ -std=c++20 -c ") + name } });
		QVERIFY(writeFile(root + QStringLiteral("/compile_commands.json"), QJsonDocument(commands).toJson()));

		openProject(root);
		QCOMPARE(treeText("lspProjectTree"), QStringLiteral("shapes\n .clang-format\n compile_commands.json\n main.cpp\n shapes.cpp\n shapes.h"));
		QCOMPARE(QJsonDocument::fromJson(readFile(settingsPath())).object()[u"projects"].toArray(), QJsonArray{ root });
		// The server comes with the project, before any file is open
		QTRY_VERIFY_WITH_TIMEOUT(log().contains(QStringLiteral("clangd is ready")), patience);

		// By the locator, with a line
		trigger(QStringLiteral("Locate File..."));
		QWidget* locator = shown("lspLocator");
		QVERIFY(locator);
		QVERIFY(eventually([locator]()
		{
			locator->findChild<QLineEdit*>()->setText(QStringLiteral("main"));
			locator->findChild<QLineEdit*>()->setText(QStringLiteral("mai:4"));
			return locator->findChild<QListWidget*>()->count() == 1;
		}));
		picture(QStringLiteral("locator"));
		QTest::keyClick(locator->findChild<QLineEdit*>(), Qt::Key_Return);
		QCOMPARE(currentPath(), root + QStringLiteral("/main.cpp"));
		QCOMPARE(line(), 4);
		QVERIFY(!locator->isVisible());
		QTRY_COMPARE_WITH_TIMEOUT(status(), QStringLiteral("clangd"), patience);
	}

	void clangdHighlighting()
	{
		if (!isInstalled("clangd"))
			QSKIP("clangd is not installed");
		QVERIFY(status().startsWith(QStringLiteral("clangd")));
		QTRY_VERIFY_WITH_TIMEOUT(!marked(0).isEmpty(), patience);
		QVERIFY(marked(0).contains("Circle"));
		QVERIFY(marked(0).contains("total"));
		QVERIFY(colorOf("Circle circle") != colorOf("total"));
		QCOMPARE(colorOf("return"), 0); // is the lexer's

		caretAt("circle.radius", 2);
		QTRY_COMPARE_WITH_TIMEOUT(marked(1), QList<QByteArray>({ "circle", "circle", "circle" }), patience);
	}

	void clangdCompletion()
	{
		if (!isInstalled("clangd"))
			QSKIP("clangd is not installed");
		QVERIFY(status().startsWith(QStringLiteral("clangd")));
		caretAt("\t\n\treturn", 1);
		type(QStringLiteral("circle."));
		QTRY_VERIFY_WITH_TIMEOUT(completions().contains(QStringLiteral("radius")), patience);
		QVERIFY(completions().contains(QStringLiteral("area() const")));
		type(QStringLiteral("rad"));
		QTRY_COMPARE(completions(), QStringList({ QStringLiteral("radius") }));
		press(Qt::Key_Return);
		QVERIFY(text().contains("\tcircle.radius\n"));

		// With the arguments to fill in, and the hint that goes with them
		type(QStringLiteral(" = tot"));
		QTRY_VERIFY_WITH_TIMEOUT(completions().value(0).startsWith(QStringLiteral("total(")), patience);
		press(Qt::Key_Tab);
		QVERIFY(text().contains("circle.radius = total(const Shape &first, double factor)"));
		QCOMPARE(selected(), QByteArray("const Shape &first"));
		QTRY_VERIFY_WITH_TIMEOUT(popupText("lspSignature").startsWith(QStringLiteral("total(const Shape &first, double factor) -> double")), patience);
		picture(QStringLiteral("signature"), shown("lspSignature"));
		type(QStringLiteral("circle"));
		press(Qt::Key_Escape);
		press(Qt::Key_Tab);
		type(QStringLiteral("3"));
		QVERIFY(text().contains("circle.radius = total(circle, 3)\n"));
	}

	void clangdProblems()
	{
		if (!isInstalled("clangd"))
			QSKIP("clangd is not installed");
		QVERIFY(status().startsWith(QStringLiteral("clangd")));
		// The line lacks its semicolon, which clangd tells at what comes next
		QTRY_VERIFY_WITH_TIMEOUT(marked(2).size() == 1, patience);
		QCOMPARE(marked(2), QList<QByteArray>({ "return" }));
		QTRY_VERIFY2(treeText("lspProblems").contains(QStringLiteral("Line 7: Expected ';' after expression")), qPrintable(treeText("lspProblems")));
		picture(QStringLiteral("problems"));

		// The tooltip under the mouse has the problem
		const qsizetype at = text().indexOf("return") + 1;
		const auto* area = qobject_cast<QAbstractScrollArea*>(editor());
		const QPoint position(static_cast<int>(sci(SCI_POINTXFROMPOSITION, 0, at)) + 3, static_cast<int>(sci(SCI_POINTYFROMPOSITION, 0, at)) + 5);
		QHelpEvent help(QEvent::ToolTip, position, area->viewport()->mapToGlobal(position));
		QCursor::setPos(help.globalPos());
		QApplication::sendEvent(area->viewport(), &help);
		if (!eventually([]() { return popupText("lspHover").startsWith(QStringLiteral("Error: Expected ';' after expression")); }))
			QFAIL(qPrintable(QStringLiteral("hover: %1, signature: %2, completion: %3").arg(popupText("lspHover"), popupText("lspSignature"), completions().join(u','))));

		// And the code action repairs it
		caretAt("return", 1);
		QVERIFY(useCodeActions([](QMenu* menu)
		{
			QVERIFY2(menu->actions()[0]->text().contains(QStringLiteral("';'")), qPrintable(menu->actions()[0]->text()));
			menu->actions()[0]->trigger();
		}));
		QTRY_VERIFY_WITH_TIMEOUT(text().contains("total(circle, 3);\n"), patience);
		QTRY_VERIFY_WITH_TIMEOUT(marked(2).isEmpty(), patience);
		QTRY_VERIFY(!treeText("lspProblems").contains(QStringLiteral("Line")));
	}

	void clangdNavigation()
	{
		if (!isInstalled("clangd"))
			QSKIP("clangd is not installed");
		QVERIFY(status().startsWith(QStringLiteral("clangd")));
		caretAt("total(circle, 2.0", 2);
		trigger(QStringLiteral("Show Symbol and Problems"));
		QTRY_VERIFY_WITH_TIMEOUT(popupText("lspHover").contains(QStringLiteral("function total")), patience);
		picture(QStringLiteral("hover"), shown("lspHover"));

		// The definition is known when the index is there
		const QString main = currentPath();
		QVERIFY(eventually([this, &main]()
		{
			if (currentPath() == main)
				trigger(QStringLiteral("Go to Definition"));
			return currentPath().endsWith(QStringLiteral("/shapes.cpp"));
		}));
		QCOMPARE(line(), 6);
		trigger(QStringLiteral("Go Back"));
		while (currentPath() != main || !text().mid(sci(SCI_GETCURRENTPOS) - 2).startsWith("total(circle, 2.0"))
		{
			const auto before = sci(SCI_GETCURRENTPOS);
			trigger(QStringLiteral("Go Back"));
			QVERIFY(currentPath() != main || sci(SCI_GETCURRENTPOS) != before);
		}
		trigger(QStringLiteral("Go Forward"));
		QVERIFY(currentPath() != main);
		open(main);

		// In the files of the project, whether they are open or not
		caretAt("total(circle, 2.0", 2);
		trigger(QStringLiteral("Find References"));
		QTRY_VERIFY_WITH_TIMEOUT(treeText("lspReferences").startsWith(QStringLiteral("total: 4 references")), patience);
		QVERIFY(treeText("lspReferences").contains(QStringLiteral("double total(const Shape& first, double factor);")));
		QVERIFY(treeText("lspReferences").contains(QStringLiteral("shapes.h (1)")));
		picture(QStringLiteral("references"));
		QTreeWidget* references = tree("lspReferences");
		QTreeWidgetItem* header = nullptr;
		for (QTreeWidgetItemIterator it(references); *it; ++it)
		{
			if ((*it)->text(0).startsWith(QStringLiteral("13: ")))
				header = *it;
		}
		QVERIFY(header);
		emit references->itemActivated(header, 0);
		QCOMPARE(currentPath(), QFileInfo(main).path() + QStringLiteral("/shapes.h"));
		QCOMPARE(line(), 13);
	}

	void clangdOutlineAndSymbols()
	{
		if (!isInstalled("clangd"))
			QSKIP("clangd is not installed");
		QVERIFY(status().startsWith(QStringLiteral("clangd")));
		trigger(QStringLiteral("Outline Panel"));
		QTRY_COMPARE_WITH_TIMEOUT(treeText("lspOutlineTree"), QStringLiteral("Shape\n ~Shape\n area\nCircle\n radius\n area\ntotal"), patience);
		QCOMPARE(tree("lspOutlineTree")->currentItem()->text(0), QStringLiteral("total"));
		picture(QStringLiteral("outline"));
		emit tree("lspOutlineTree")->itemActivated(tree("lspOutlineTree")->topLevelItem(1)->child(0), 0);
		QCOMPARE(line(), 10);
		QTRY_COMPARE(tree("lspOutlineTree")->currentItem()->text(0), QStringLiteral("radius"));

		trigger(QStringLiteral("Symbols in Document..."));
		QWidget* locator = shown("lspLocator");
		QVERIFY(locator);
		QTRY_COMPARE(locator->findChild<QListWidget*>()->count(), 7);
		QTest::keyClicks(locator->findChild<QLineEdit*>(), QStringLiteral("cir"));
		QTRY_COMPARE(locator->findChild<QListWidget*>()->count(), 1);
		QTest::keyClick(locator->findChild<QLineEdit*>(), Qt::Key_Escape);
		QVERIFY(!locator->isVisible());
		QCOMPARE(line(), 10);

		trigger(QStringLiteral("Symbols in Project..."));
		QTest::keyClicks(locator->findChild<QLineEdit*>(), QStringLiteral("main"));
		QTRY_VERIFY_WITH_TIMEOUT(locator->findChild<QListWidget*>()->count() > 0, patience);
		QTest::keyClick(locator->findChild<QLineEdit*>(), Qt::Key_Return);
		QVERIFY(currentPath().endsWith(QStringLiteral("/main.cpp")));
		QCOMPARE(line(), 2);
	}

	void clangdHierarchies()
	{
		if (!isInstalled("clangd"))
			QSKIP("clangd is not installed");
		QVERIFY(status().startsWith(QStringLiteral("clangd")));
		caretAt("total(circle, 2.0", 2);
		trigger(QStringLiteral("Call Hierarchy"));
		QTRY_VERIFY_WITH_TIMEOUT(treeText("lspCalls").contains(QStringLiteral("total\n Callers\n  main")), patience);
		QTRY_VERIFY_WITH_TIMEOUT(treeText("lspCalls").contains(QStringLiteral("Callees\n  area")), patience);
		picture(QStringLiteral("calls"));

		caretAt("Circle circle", 2);
		trigger(QStringLiteral("Type Hierarchy"));
		QTRY_VERIFY_WITH_TIMEOUT(treeText("lspTypes").contains(QStringLiteral("Circle\n Base types\n  Shape")), patience);
		open(_files.path() + QStringLiteral("/shapes/shapes.h"));
		caretAt("struct Shape", 8);
		trigger(QStringLiteral("Type Hierarchy"));
		QTRY_VERIFY_WITH_TIMEOUT(treeText("lspTypes").contains(QStringLiteral("Derived types\n  Circle")), patience);
	}

	void clangdChanges()
	{
		if (!isInstalled("clangd"))
			QSKIP("clangd is not installed");
		QVERIFY(status().startsWith(QStringLiteral("clangd")));
		open(_files.path() + QStringLiteral("/shapes/main.cpp"));
		caretAt("circle;", 2);
		answerNext([](QDialog* dialog)
		{
			auto* input = qobject_cast<QInputDialog*>(dialog);
			QVERIFY(input);
			QCOMPARE(input->textValue(), QStringLiteral("circle"));
			input->setTextValue(QStringLiteral("disc"));
			input->accept();
		});
		trigger(QStringLiteral("Rename Symbol..."));
		QTRY_VERIFY_WITH_TIMEOUT(text().contains("Circle disc;\n\tdisc.radius = 2;\n\tdisc.radius = total(disc, 3);\n\treturn static_cast<int>(total(disc, 2.0));"), patience);

		setText("#include \"shapes.h\"\nint   main( ) {\nreturn 0 ; }\n");
		trigger(QStringLiteral("Format Document"));
		QTRY_COMPARE_WITH_TIMEOUT(text(), QByteArray("#include \"shapes.h\"\nint main() { return 0; }\n"), patience);
		closeAll();
	}

	void goProject()
	{
		if (!isInstalled("gopls"))
			QSKIP("gopls is not installed");
		const QString root = _files.path() + QStringLiteral("/gopher");
		QVERIFY(writeFile(root + QStringLiteral("/go.mod"), "module example.com/gopher\n\ngo 1.21\n"));
		QVERIFY(writeFile(root + QStringLiteral("/animals/animals.go"),
			"package animals\n\n// Speaker can speak.\ntype Speaker interface {\n\tSpeak(times int, loud bool) string\n}\n\ntype Dog struct{ Name string }\n\n"
			"func (d Dog) Speak(times int, loud bool) string {\n\treturn d.Name\n}\n\n// Loud makes it loud.\nfunc Loud(s Speaker) string {\n\treturn s.Speak(2, true)\n}\n"));
		QVERIFY(writeFile(root + QStringLiteral("/main.go"),
			"package main\n\nimport \"example.com/gopher/animals\"\n\nfunc main() {\n\t// \xc3\xa9\xf0\x9f\x98\x80\n\tprintln(\"\xf0\x9f\x98\x80\", animals.Loud(animals.Dog{Name: \"Rex\"}))\n}\n"));
		openProject(root);
		open(root + QStringLiteral("/main.go"));
		QTRY_COMPARE_WITH_TIMEOUT(status(), QStringLiteral("gopls"), patience);

		// Positions after characters of two UTF-16 units, as gopls counts them
		QTRY_VERIFY_WITH_TIMEOUT(marked(0).contains("Loud"), patience);
		QVERIFY(marked(0).contains("Dog"));
		caretAt("Loud", 1);
		trigger(QStringLiteral("Show Symbol and Problems"));
		QTRY_VERIFY_WITH_TIMEOUT(popupText("lspHover").contains(QStringLiteral("Loud makes it loud.")), patience);
		picture(QStringLiteral("gohover"), shown("lspHover"));
		const auto* browser = shown("lspHover")->findChild<QTextBrowser*>();
		QCOMPARE(browser->verticalScrollBar()->maximum(), 0); // it is as large as its text
		QCOMPARE(browser->horizontalScrollBar()->maximum(), 0);
		trigger(QStringLiteral("Go to Definition"));
		QTRY_VERIFY_WITH_TIMEOUT(currentPath().endsWith(QStringLiteral("/animals/animals.go")), patience);
		QCOMPARE(line(), 15);

		caretAt("Speaker interface", 2);
		trigger(QStringLiteral("Type Hierarchy"));
		QTRY_VERIFY_WITH_TIMEOUT(treeText("lspTypes").contains(QStringLiteral("Derived types\n  Dog")), patience);
		trigger(QStringLiteral("Go to Implementation"));
		QTRY_COMPARE_WITH_TIMEOUT(line(), 8, patience);
		caretAt("Loud(s", 1);
		trigger(QStringLiteral("Call Hierarchy"));
		QTRY_VERIFY_WITH_TIMEOUT(treeText("lspCalls").contains(QStringLiteral("Callers\n  main")), patience);
		trigger(QStringLiteral("Find References"));
		QTRY_VERIFY_WITH_TIMEOUT(treeText("lspReferences").startsWith(QStringLiteral("Loud: 2 references")), patience);
	}

	void goHints()
	{
		if (!isInstalled("gopls"))
			QSKIP("gopls is not installed");
		open(_files.path() + QStringLiteral("/gopher/main.go"));
		QTRY_VERIFY2_WITH_TIMEOUT(hints().contains(QStringLiteral(" s:")), qPrintable(hints()), patience); // Loud(s Speaker)
		// What only all of staticcheck finds, without saving
		const QByteArray before = text();
		QByteArray changed = before;
		changed.replace("import \"example.com/gopher/animals\"", "import (\n\t\"example.com/gopher/animals\"\n\t\"fmt\"\n)");
		changed += "\nfunc fail() error {\n\tcount := 1\n\treturn fmt.Errorf(\"Broken %d\", count)\n}\n";
		setText(changed);
		QTRY_VERIFY2_WITH_TIMEOUT(hints().contains(QStringLiteral(" int")), qPrintable(hints()), patience);
		QTRY_VERIFY2_WITH_TIMEOUT(treeText("lspProblems").contains(QStringLiteral("ST1005")) || treeText("lspProblems").contains(QStringLiteral("error strings should not be capitalized")), qPrintable(treeText("lspProblems")), patience);
		picture(QStringLiteral("gohints"), mainWindow());
		setText(before);
	}

	void goChanges()
	{
		if (!isInstalled("gopls"))
			QSKIP("gopls is not installed");
		QVERIFY(status().startsWith(QStringLiteral("gopls")));
		open(_files.path() + QStringLiteral("/gopher/main.go"));
		// Completes a package that is not imported yet, and adds its import
		caretAt("\n}\n", 0);
		type(QStringLiteral("\nstrings.ToUpp"));
		QTRY_VERIFY_WITH_TIMEOUT(completions().value(0).startsWith(QStringLiteral("ToUpper")) || completions().value(0).contains(QStringLiteral("ToUpper")), patience);
		press(Qt::Key_Return);
		QTRY_VERIFY(text().contains("\"strings\""));
		QVERIFY2(text().contains("strings.ToUpper("), text().constData());
		QTRY_VERIFY_WITH_TIMEOUT(popupText("lspSignature").startsWith(QStringLiteral("ToUpper(s string)")), patience);
		type(QStringLiteral("\"a\""));
		press(Qt::Key_Escape);

		// Unformatted, and repaired by gofmt
		sci(SCI_INSERTTEXT, static_cast<WPARAM>(text().indexOf("println")), reinterpret_cast<LPARAM>("   "));
		trigger(QStringLiteral("Format Document"));
		QTRY_VERIFY_WITH_TIMEOUT(text().contains("\n\tprintln("), patience);

		// Over two files of which one is not open: the package's is, so it is closed first
		caretAt("Loud", 1);
		answerNext([this](QDialog* dialog)
		{
			auto* input = qobject_cast<QInputDialog*>(dialog);
			QVERIFY(input);
			input->setTextValue(QStringLiteral("Shout"));
			input->accept();
		});
		trigger(QStringLiteral("Rename Symbol..."));
		QTRY_VERIFY_WITH_TIMEOUT(text().contains("animals.Shout("), patience);
		QVERIFY(currentPath().endsWith(QStringLiteral("/main.go")));
		open(_files.path() + QStringLiteral("/gopher/animals/animals.go"));
		QVERIFY(text().contains("func Shout(s Speaker)"));
		QVERIFY(sci(SCI_GETMODIFY)); // and can be undone
	}

	// A file that another program makes, which the server asked to hear about, and the tree shows
	void filesOfOtherPrograms()
	{
		if (!isInstalled("gopls"))
			QSKIP("gopls is not installed");
		QVERIFY(status().startsWith(QStringLiteral("gopls")));
		const QString path = _files.path() + QStringLiteral("/gopher/animals/cat.go");
		QVERIFY(writeFile(path, "package animals\n\ntype Cat struct{}\n"));
		emit qGuiApp->applicationStateChanged(Qt::ApplicationActive);
		trigger(QStringLiteral("Symbols in Project..."));
		QWidget* locator = shown("lspLocator");
		QVERIFY(eventually([locator]()
		{
			const auto* list = locator->findChild<QListWidget*>();
			if (list->count() > 0 && list->item(0)->text().contains(QStringLiteral("Cat")))
				return true;
			locator->findChild<QLineEdit*>()->setText(QStringLiteral(":"));
			locator->findChild<QLineEdit*>()->setText(QStringLiteral(":animals.Cat"));
			return false;
		}));
		QTest::keyClick(locator->findChild<QLineEdit*>(), Qt::Key_Return);
		QCOMPARE(currentPath(), path);
		QCOMPARE(line(), 3);
	}

	void closeProjects()
	{
		if (tree("lspProjectTree") == nullptr)
			QSKIP("no project was opened");
		const int count = tree("lspProjectTree")->topLevelItemCount();
		closeAll();
		for (int i = 0; i < count; ++i)
			trigger(QStringLiteral("Close Project"));
		QCOMPARE(tree("lspProjectTree")->topLevelItemCount(), 0);
		QCOMPARE(QJsonDocument::fromJson(readFile(settingsPath())).object()[u"projects"].toArray(), QJsonArray());
	}

	// Run by leaveProject() in a process of its own
	void restart()
	{
		if (!_isRestart)
			QSKIP("only for the second start");
		QVERIFY(tree("lspProjectTree") && tree("lspProjectTree")->isVisible());
		QVERIFY(tree("lspProblems") && action(QStringLiteral("Results Panel"))->isChecked());
		QVERIFY(!action(QStringLiteral("Outline Panel"))->isChecked());
		QCOMPARE(treeText("lspProjectTree"), QStringLiteral("project\n a.fake"));
		QTRY_COMPARE(received(QStringLiteral("initialize")).size(), 1); // with the project, as no file is open
		// By its close button, and back by the menu
		for (auto* dock : mainWindow()->findChildren<QDockWidget*>())
		{
			if (dock->windowTitle() == u"Project")
				dock->close();
		}
		QCoreApplication::processEvents();
		QVERIFY(!action(QStringLiteral("Project Panel"))->isChecked());
		trigger(QStringLiteral("Project Panel"));
		QVERIFY(tree("lspProjectTree")->isVisible());
		QVERIFY(action(QStringLiteral("Project Panel"))->isChecked());
	}

	// The panels and the project are there again at the next start
	void leaveProject()
	{
		const QString root = _files.path() + QStringLiteral("/project");
		QVERIFY(writeFile(root + QStringLiteral("/a.fake"), "a"));
		openProject(root);
		_restartsAfter = true;
	}

	void cleanupTestCase()
	{
		closeAll();
		QElapsedTimer timer;
		timer.start();
		command(IDM_FILE_EXIT);
		QVERIFY2(timer.elapsed() < 4000, qPrintable(QString::number(timer.elapsed())));

		if (_restartsAfter)
		{
			QFile::remove(_files.path() + QStringLiteral("/fake.log"));
			QProcess second;
			QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
			environment.insert(QStringLiteral("NPP_TEST_RESTART"), _home.path() + u'|' + _files.path());
			second.setProcessEnvironment(environment);
			second.setProcessChannelMode(QProcess::MergedChannels);
			second.start(QCoreApplication::applicationFilePath(), { QStringLiteral("restart") });
			// With its events running, as on X11 the second asks this one for the clipboard
			QVERIFY(QTest::qWaitFor([&second]() { return second.state() == QProcess::NotRunning; }, 30000));
			const QByteArray output = second.readAll();
			QVERIFY2(second.exitCode() == 0 && output.contains("PASS   : LanguageClientTest::restart()"), output.constData());
		}
	}
};

QTEST_MAIN(LanguageClientTest)
#include "languageClientTest.moc"
