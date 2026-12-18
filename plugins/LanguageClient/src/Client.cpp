#include "Client.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QToolButton>
#include <QUrl>

#include <algorithm>

namespace lsp
{

namespace
{
	constexpr int maxCrashes = 5; // in crashPeriod, after which a server is left alone
	constexpr qint64 crashPeriod = 3 * 60 * 1000;
	constexpr LRESULT maxLength = 8 * 1024 * 1024; // of a document for a server, as its text is compared while typing

	QString keyOf(const QString& name, const QString& root)
	{
		return name + u'\n' + root;
	}
}

Client::Client(int projectCommand, int outlineCommand, int resultsCommand, const CommandIds& commandIds)
	: _projectCommand(projectCommand), _outlineCommand(outlineCommand), _resultsCommand(resultsCommand), _commandIds(commandIds),
	_projects(this), _completion(*this)
{
	_settings.load(settingsPath());

	const auto setUp = [this](QTimer& timer, int milliseconds, auto&& action)
	{
		timer.setSingleShot(true);
		timer.setInterval(milliseconds);
		connect(&timer, &QTimer::timeout, this, action);
	};
	setUp(_syncTimer, 250, [this]() { syncVisible(); });
	setUp(_highlightTimer, 250, [this]() { highlightSymbol(); });
	setUp(_signatureTimer, 60, [this]() { requestSignature(true, QString()); });
	setUp(_hoverHideTimer, 300, [this]() { hideHover(); });
	setUp(_unusedTimer, 30 * 1000, [this]() { retireUnused(); });
	setUp(_rescanTimer, 0, [this]()
	{
		_lastRescan.start();
		_projects.rescan(); // for what other programs have changed, such as Git
	});
	setUp(_statusTimer, 100, [this]() { updateStatus(); });

	connect(&_completion, &CompletionController::callInserted, this, [this]()
	{
		if (_settings.showsSignatures)
			requestSignature(false, QString());
	});
	connect(&_projects, &Projects::scanned, this, &Client::startForProject);
	connect(&_projects, &Projects::filesChanged, this, [this](const QString&, const QStringList& created, const QStringList& changed, const QStringList& deleted)
	{
		tellFilesChanged(created, changed, deleted);
	});
	for (InfoPopup* popup : { &_hover, &_signature })
	{
		connect(popup, &InfoPopup::linkActivated, this, [this](const QUrl& url)
		{
			if (url.scheme() == u"http" || url.scheme() == u"https")
				QDesktopServices::openUrl(url);
			else if (url.isLocalFile())
			{
				// Such as file:///usr/include/stdio.h#L12
				const int line = url.fragment().startsWith(u'L') ? url.fragment().mid(1).section(u',', 0, 0).toInt() : 0;
				const Position position{ std::max(0, line - 1), 0 };
				goTo({ url.toLocalFile(), { position, position } }, nullptr);
			}
			hideHover();
		});
	}
}

Client::~Client() = default;

QString Client::settingsPath() const
{
	return npp::pluginsConfigDir() + QStringLiteral("/LanguageClient.json");
}

void Client::saveSettings()
{
	_settings.projects = _projects.roots();
	QDir().mkpath(npp::pluginsConfigDir());
	if (!_settings.save(settingsPath()))
		log(tr("The settings cannot be saved in %1").arg(settingsPath()));
}

void Client::start()
{
	if (_isStarted)
		return;
	_isStarted = true;

	setUpDecorations();
	const QList<HWND> editors = npp::editors();
	for (HWND editor : editors)
	{
		editor->installEventFilter(this);
		npp::viewportOf(editor)->installEventFilter(this);
	}
	npp::window()->installEventFilter(this);
	_hover.installEventFilter(this);

	if (auto* statusBar = npp::window()->findChild<QStatusBar*>())
	{
		_status = new QToolButton(statusBar);
		_status->setObjectName(QStringLiteral("lspStatus"));
		_status->setAutoRaise(true);
		_status->setFocusPolicy(Qt::NoFocus);
		_status->hide();
		statusBar->insertPermanentWidget(1, _status); // after the document's type, which takes the free space
		connect(_status, &QToolButton::clicked, this, [this]()
		{
			resultsPanel()->setShown(true);
			resultsPanel()->showTab(ResultsPanel::logTab);
		});
	}

	connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state)
	{
		if (state != Qt::ApplicationActive)
		{
			_completion.close();
			_signature.hide();
			hideHover();
		}
		else
		{
			// Not more often than every two seconds, however quickly the user goes to and fro
			constexpr qint64 pause = 2000;
			const qint64 elapsed = _lastRescan.isValid() ? _lastRescan.elapsed() : pause;
			_rescanTimer.start(static_cast<int>(std::max<qint64>(0, pause - elapsed)));
			_syncTimer.start(); // for what Notepad++ reloads
		}
	});

	const QStringList folders = _settings.projects;
	for (const QString& folder : folders)
	{
		_projects.open(folder);
		if (_projectPanel && _projects.roots().contains(folder))
			_projectPanel->addProject(folder);
	}
	activateVisible();
}

void Client::shutdown()
{
	if (!_isStarted)
		return;
	_isStarted = false;
	qGuiApp->disconnect(this);
	for (HWND editor : npp::editors())
	{
		editor->removeEventFilter(this);
		npp::viewportOf(editor)->removeEventFilter(this);
	}
	npp::window()->removeEventFilter(this);
	for (QTimer* timer : { &_syncTimer, &_highlightTimer, &_signatureTimer, &_hoverHideTimer, &_unusedTimer, &_rescanTimer, &_statusTimer })
		timer->stop();
	_completion.close();
	_hover.hide();
	_signature.hide();
	for (QWidget* widget : { static_cast<QWidget*>(_status), static_cast<QWidget*>(_locator) })
		delete widget;

	// All at once, so that they share the time they get
	for (LanguageServer* server : std::as_const(_servers))
	{
		server->disconnect(this);
		server->beginStopping();
	}
	QElapsedTimer timer;
	timer.start();
	for (LanguageServer* server : _servers + _retired)
		server->finishStopping(2000 - static_cast<int>(timer.elapsed()));
	qDeleteAll(_servers + _retired);
	_servers.clear();
	_retired.clear();
	_documents.clear();
}

void Client::log(const QString& text)
{
	if (_resultsPanel)
		_resultsPanel->appendLog(text);
	else
	{
		_log.append(text);
		if (_log.size() > 500)
			_log.removeFirst();
	}
}

void Client::tell(const QString& text)
{
	HWND editor = npp::currentEditor();
	_hoverAnchor = npp::caretRect(editor, npp::caretOf(editor));
	_hover.showMarkdown(editor, escapeMarkdown(text), _hoverAnchor, InfoPopup::Side::above);
}

// ---- Servers ----

LanguageServer* Client::serverFor(const QString& path, const QString& languageId)
{
	const auto config = std::find_if(_settings.servers.cbegin(), _settings.servers.cend(), [&](const ServerConfig& server)
	{
		return server.isEnabled && server.matches(path, languageId);
	});
	if (config == _settings.servers.cend())
		return nullptr;

	const auto running = [this, &config](const QString& root) -> LanguageServer*
	{
		for (LanguageServer* server : std::as_const(_servers))
		{
			if (server->name() == config->name && (root.isEmpty() || server->root() == root))
				return server;
		}
		return nullptr;
	};

	QString root = _projects.rootOf(path);
	if (root.isEmpty())
	{
		// A header of the system or a library's source belongs to the server that led there
		if (LanguageServer* origin = _origins.value(path); origin && origin->name() == config->name && _servers.contains(origin))
			return origin;

		QDir folder = QFileInfo(path).dir();
		do
		{
			if (std::any_of(config->rootMarkers.cbegin(), config->rootMarkers.cend(), [&folder](const QString& marker) { return folder.exists(marker); }))
				root = folder.absolutePath();
		}
		while (root.isEmpty() && folder.cdUp());
		if (root.isEmpty())
		{
			if (LanguageServer* any = running(QString()))
				return any;
			root = QFileInfo(path).absolutePath();
		}
	}
	if (LanguageServer* server = running(root))
		return server;
	return _failed.contains(keyOf(config->name, root)) ? nullptr : startServer(*config, root);
}

// For the positions that it gave of a file, which may not be open. Servers with the same settings count alike.
LanguageServer* Client::knownServer(const QString& path)
{
	const Document* document = documentOf(npp::bufferOfPath(path));
	if (document && document->server)
		return document->server;
	if (LanguageServer* origin = _origins.value(path))
		return origin;
	LanguageServer* found = nullptr;
	for (LanguageServer* server : std::as_const(_servers))
	{
		if (server->config().matchesName(path) && (!found || path.startsWith(server->root() + u'/')))
			found = server;
	}
	return found ? found : document ? nullptr : _servers.value(0);
}

LanguageServer* Client::startServer(const ServerConfig& config, const QString& root)
{
	auto* server = new LanguageServer(_settings.withFeatures(config), root, this);
	_servers.append(server);
	connect(server, &LanguageServer::logged, this, [this, server](const QString& text) { log(u'[' + server->name() + QStringLiteral("] ") + text); });
	connect(server, &LanguageServer::progressed, this, [this]()
	{
		if (!_statusTimer.isActive())
			_statusTimer.start();
	});
	connect(server, &LanguageServer::ready, this, [this]() { activateVisible(); });
	connect(server, &LanguageServer::stopped, this, [this, server](const QString& reason) { handleServerStopped(server, reason); });
	connect(server, &LanguageServer::notified, this, [this, server](const QString& method, const QJsonValue& params)
	{
		handleServerNotification(server, method, params);
	});
	connect(server, &LanguageServer::requested, this, [this, server](const QJsonValue& id, const QString& method, const QJsonValue& params)
	{
		handleServerRequest(server, id, method, params);
	});
	server->start();
	_statusTimer.start();
	return _servers.contains(server) ? server : nullptr; // it can have failed at once
}

void Client::handleServerStopped(LanguageServer* server, const QString& reason)
{
	log(u'[' + server->name() + QStringLiteral("] ") + reason);
	const QString key = keyOf(server->name(), server->root());
	const bool hasWorked = !server->capability(u"textDocumentSync").isUndefined();
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	QList<qint64>& crashes = _crashes[key];
	crashes.removeIf([now](qint64 time) { return now - time > crashPeriod; });
	crashes.append(now);
	const bool isTriedAgain = hasWorked && crashes.size() < maxCrashes;
	if (!isTriedAgain)
	{
		_failed.append(key);
		log(tr("%1 is not started again. Plugins > Language Client > Restart Language Servers tries it again.").arg(server->name()));
	}
	retire(server);
	if (isTriedAgain)
	{
		QTimer::singleShot(500, this, [this]()
		{
			assignServers();
			for (const QString& root : _projects.roots())
				startForProject(root);
		});
	}
}

void Client::retire(LanguageServer* server)
{
	_servers.removeOne(server);
	_retired.append(server);
	server->disconnect(this);
	server->beginStopping();
	QTimer::singleShot(3000, server, [this, server]()
	{
		_retired.removeOne(server);
		delete server; // which kills it if it still runs
	});

	for (const auto& [buffer, document] : _documents)
	{
		if (document->server != server)
			continue;
		document->server = nullptr;
		document->isOpen = false;
		if (HWND editor = npp::editorShowing(buffer))
			clearDecorations(editor);
	}
	const QStringList paths = _diagnostics.keys();
	for (const QString& path : paths)
	{
		if (_diagnostics[path].server != server)
			continue;
		_diagnostics.remove(path);
		if (_resultsPanel)
			_resultsPanel->setProblems(path, {});
	}
	_statusTimer.start();
}

// Those that no project and no open document needs
void Client::retireUnused()
{
	const QList<LanguageServer*> servers = _servers;
	for (LanguageServer* server : servers)
	{
		const bool isUsed = _projects.roots().contains(server->root())
			|| std::any_of(_documents.cbegin(), _documents.cend(), [server](const auto& entry) { return entry.second->server == server; });
		if (!isUsed)
			retire(server);
	}
}

void Client::startForProject(const QString& root)
{
	const QHash<QString, qint64>& files = _projects.files(root);
	for (const ServerConfig& config : std::as_const(_settings.servers))
	{
		if (!config.isEnabled || !config.startsWithProject || _failed.contains(keyOf(config.name, root)))
			continue;
		if (std::any_of(_servers.cbegin(), _servers.cend(), [&](const LanguageServer* server) { return server->name() == config.name && server->root() == root; }))
			continue;
		QList<QRegularExpression> patterns;
		for (const QString& pattern : config.patterns)
			patterns.append(QRegularExpression(globToRegularExpression(pattern)));
		for (auto file = files.cbegin(); file != files.cend(); ++file)
		{
			if (std::any_of(patterns.cbegin(), patterns.cend(), [&file](const QRegularExpression& pattern) { return pattern.match(file.key()).hasMatch(); }))
			{
				startServer(config, root);
				break;
			}
		}
	}
}

void Client::handleServerNotification(LanguageServer* server, const QString& method, const QJsonValue& params)
{
	if (method == u"textDocument/publishDiagnostics")
		setDiagnostics(server, params);
	else if (method == u"window/logMessage" || method == u"window/showMessage")
		log(u'[' + server->name() + QStringLiteral("] ") + params[u"message"].toString());
}

void Client::handleServerRequest(LanguageServer* server, const QJsonValue& id, const QString& method, const QJsonValue& params)
{
	if (method == u"workspace/applyEdit")
	{
		QString error;
		const bool isApplied = applyWorkspaceEdit(server, params[u"edit"], true, &error);
		QJsonObject answer{ { QStringLiteral("applied"), isApplied } };
		if (!isApplied)
			answer[u"failureReason"] = error;
		server->respond(id, answer);
	}
	else if (method == u"workspace/semanticTokens/refresh")
	{
		server->respond(id, QJsonValue());
		for (const auto& [buffer, document] : _documents)
		{
			document->tokensVersion = -1;
			if (document->server == server && npp::editorShowing(buffer))
				requestTokens(*document);
		}
	}
	else if (method == u"workspace/inlayHint/refresh")
	{
		server->respond(id, QJsonValue());
		for (const auto& [buffer, document] : _documents)
		{
			document->hintsVersion = -1;
			if (document->server == server && npp::editorShowing(buffer))
				requestHints(*document);
		}
	}
	else if (method == u"window/showDocument")
	{
		const QUrl url(params[u"uri"].toString());
		bool isShown = false;
		if (url.isLocalFile())
		{
			if (params[u"external"].toBool())
				isShown = QDesktopServices::openUrl(url);
			else
			{
				goTo({ url.toLocalFile(), rangeFrom(params[u"selection"]) }, server);
				isShown = true;
			}
		}
		else if (url.scheme() == u"http" || url.scheme() == u"https")
			isShown = QDesktopServices::openUrl(url);
		server->respond(id, QJsonObject{ { QStringLiteral("success"), isShown } });
	}
	else // window/showMessageRequest
	{
		auto* box = new QMessageBox(QMessageBox::Information, server->name(), params[u"message"].toString(), QMessageBox::NoButton, npp::window());
		box->setAttribute(Qt::WA_DeleteOnClose);
		box->setTextFormat(Qt::PlainText);
		const QJsonArray actions = params[u"actions"].toArray();
		for (const QJsonValue& action : actions)
			box->addButton(action[u"title"].toString(), QMessageBox::ActionRole)->setProperty("lspAction", action);
		box->addButton(QMessageBox::Close);
		connect(box, &QMessageBox::finished, server, [server, id, box]()
		{
			const QVariant action = box->clickedButton() ? box->clickedButton()->property("lspAction") : QVariant();
			server->respond(id, action.isValid() ? action.toJsonValue() : QJsonValue());
		});
		box->open();
	}
}

void Client::tellFilesChanged(const QStringList& created, const QStringList& changed, const QStringList& deleted)
{
	for (LanguageServer* server : std::as_const(_servers))
	{
		QJsonArray changes;
		const auto add = [server, &changes](const QStringList& paths, int type)
		{
			for (const QString& path : paths)
			{
				if (server->watches(path))
					changes.append(QJsonObject{ { QStringLiteral("uri"), uriFromPath(path) }, { QStringLiteral("type"), type } });
			}
		};
		add(created, 1);
		add(changed, 2);
		add(deleted, 3);
		if (!changes.isEmpty())
			server->notify(QStringLiteral("workspace/didChangeWatchedFiles"), { { QStringLiteral("changes"), changes } });
	}
}

void Client::assignServers()
{
	for (const auto& [buffer, document] : _documents)
	{
		LanguageServer* server = (isFilePath(document->path) && !document->isTooLarge) ? serverFor(document->path, document->languageId) : nullptr;
		if (server == document->server)
			continue;
		closeAtServer(*document);
		document->server = server;
		document->tokensVersion = -1;
		document->symbolsVersion = -1;
		document->hintsVersion = -1;
	}
	activateVisible();
	_unusedTimer.start();
}

void Client::restartServers()
{
	_failed.clear();
	_crashes.clear();
	const QList<LanguageServer*> servers = _servers;
	for (LanguageServer* server : servers)
		retire(server);
	assignServers();
	for (const QString& root : _projects.roots())
	{
		if (_projects.isScanned(root))
			startForProject(root);
	}
}

// ---- Projects ----

void Client::openProject(const QString& folder)
{
	ProjectPanel* panel = projectPanel(); // which begins with the projects that are open
	const qsizetype count = _projects.roots().size();
	_projects.open(folder);
	if (_projects.roots().size() > count)
	{
		const QString root = _projects.roots().last();
		panel->addProject(root);
		saveSettings();
		assignServers();
	}
	panel->setShown(true);
}

void Client::closeProject()
{
	const QStringList roots = _projects.roots();
	if (roots.isEmpty())
	{
		tell(tr("No project is open."));
		return;
	}
	// That of the document, or else the last one
	const QString root = _projects.rootOf(npp::pathOf(npp::currentBuffer()));
	closeProject(root.isEmpty() ? roots.last() : root);
}

void Client::closeProject(const QString& root)
{
	_projects.close(root);
	if (_projectPanel)
		_projectPanel->removeProject(root);
	saveSettings();
	assignServers();
}

// ---- Documents ----

Document* Client::documentOf(npp::BufferId buffer)
{
	const auto found = _documents.find(buffer);
	return (found == _documents.end()) ? nullptr : found->second.get();
}

void Client::activateVisible()
{
	for (HWND editor : npp::editors())
	{
		if (const npp::BufferId buffer = npp::bufferOf(editor))
			activate(buffer);
	}
}

Document* Client::activate(npp::BufferId buffer)
{
	if (!_isStarted || !buffer)
		return nullptr;

	std::unique_ptr<Document>& document = _documents[buffer];
	const QString path = npp::pathOf(buffer);
	const QString languageId = languageIdOf(path, npp::langTypeOf(buffer));
	if (!document || document->path != path || document->languageId != languageId)
	{
		if (document)
			closeAtServer(*document);
		document = std::make_unique<Document>();
		document->buffer = buffer;
		document->path = path;
		document->languageId = languageId;
	}
	if (!document->server && !document->isTooLarge && isFilePath(path))
		document->server = serverFor(path, languageId);

	// Starting a server can go wrong at once, and then the document is as it was
	HWND editor = npp::editorShowing(buffer);
	if (editor && sync(*document))
	{
		if (document->hasNewTokens)
			showTokens(editor, *document);
		if (document->hasNewDiagnostics || _diagnostics.contains(path))
			showDiagnostics(editor, *document);
		showHints(*document);
		if (document->tokensVersion != document->version || document->symbolsVersion != document->version || document->hintsVersion != document->version)
			refresh(*document);
	}
	showOutline();
	_statusTimer.start();
	return document.get();
}

bool Client::sync(Document& document)
{
	if (!document.server || !document.server->isReady())
		return false;
	HWND editor = npp::editorShowing(document.buffer);
	if (!editor)
		return document.isOpen;

	if (!document.isOpen && npp::sci(editor, SCI_GETLENGTH) > maxLength)
	{
		log(tr("%1 is too large for a language server.").arg(document.path));
		document.server = nullptr;
		document.isTooLarge = true;
		return false;
	}
	LanguageServer* server = document.server;
	const DocumentText text = npp::textOf(editor);
	const QString uri = uriFromPath(document.path);
	if (!document.isOpen)
	{
		document.text = text;
		document.version = 1;
		document.isOpen = true;
		server->notify(QStringLiteral("textDocument/didOpen"), { { QStringLiteral("textDocument"), QJsonObject{ { QStringLiteral("uri"), uri },
			{ QStringLiteral("languageId"), document.languageId }, { QStringLiteral("version"), document.version }, { QStringLiteral("text"), text.text() } } } });
		return true;
	}

	// Found by comparing, which also sees what Notepad++ changed without telling, such as a reload or Replace All
	const std::optional<OffsetEdit> change = document.text.changeTo(text);
	if (!change)
		return true;
	QJsonObject content;
	if (server->syncKind() == 2)
	{
		const Range range{ document.text.position(change->start, server->encoding()), document.text.position(change->end, server->encoding()) };
		content = { { QStringLiteral("range"), toJson(range) }, { QStringLiteral("text"), text.text(change->start, change->start + change->text.size()) } };
	}
	else
		content = { { QStringLiteral("text"), text.text() } };
	document.text = text;
	++document.version;
	if (server->syncKind() != 0)
	{
		server->notify(QStringLiteral("textDocument/didChange"), { { QStringLiteral("textDocument"), QJsonObject{ { QStringLiteral("uri"), uri },
			{ QStringLiteral("version"), document.version } } }, { QStringLiteral("contentChanges"), QJsonArray{ content } } });
	}
	_syncTimer.start(); // for what follows the change of text, wherever it was found
	return true;
}

void Client::closeAtServer(Document& document)
{
	if (document.isOpen && document.server)
		document.server->notify(QStringLiteral("textDocument/didClose"), { { QStringLiteral("textDocument"), QJsonObject{ { QStringLiteral("uri"), uriFromPath(document.path) } } } });
	document.isOpen = false;
	document.version = 0;
}

void Client::syncVisible()
{
	for (HWND editor : npp::editors())
	{
		Document* document = documentOf(npp::bufferOf(editor));
		if (document && sync(*document) && (document->tokensVersion != document->version || document->symbolsVersion != document->version || document->hintsVersion != document->version))
			refresh(*document);
	}
	_syncTimer.stop(); // which sync() has started for this
}

void Client::refresh(Document& document)
{
	if (_settings.highlightsSemantics)
		requestTokens(document);
	requestHints(document);
	if (_outlinePanel && _outlinePanel->isShown())
		requestSymbols(document);
}

bool Client::hasServer(const QString& path)
{
	const Document* document = documentOf(npp::bufferOfPath(path));
	return document && document->server && document->server->isReady();
}

Document* Client::syncedDocument(HWND editor)
{
	Document* document = documentOf(npp::bufferOf(editor));
	return (document && sync(*document)) ? document : nullptr;
}

int Client::request(Document& document, const QString& method, QJsonObject params, Freshness freshness, const DocumentHandler& handler)
{
	if (!sync(document))
		return 0;
	params[u"textDocument"] = QJsonObject{ { QStringLiteral("uri"), uriFromPath(document.path) } };
	return document.server->request(method, params, this,
		[this, buffer = document.buffer, server = document.server, version = document.version, freshness, handler](const QJsonValue& result, const QString& error)
	{
		Document* current = documentOf(buffer);
		if (!current || current->server != server)
			return;
		if (freshness == Freshness::sameText && (!sync(*current) || current->version != version))
			return;
		handler(*current, result, error);
	});
}

QJsonObject Client::positionParams(const Document& document, qsizetype offset) const
{
	return { { QStringLiteral("position"), toJson(document.text.position(offset, document.server->encoding())) } };
}

void Client::updateStatus()
{
	if (!_status)
		return;
	const Document* document = documentOf(npp::currentBuffer());
	LanguageServer* server = document ? document->server.data() : nullptr;
	QString text;
	if (server)
	{
		const QString progress = server->progress();
		text = server->isReady() ? (progress.isEmpty() ? server->name() : server->name() + QStringLiteral(": ") + progress) : tr("%1: starting").arg(server->name());
		_status->setToolTip(server->root());
	}
	_status->setText(text);
	_status->setVisible(!text.isEmpty());
}

}
