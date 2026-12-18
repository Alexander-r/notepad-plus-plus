#include "LanguageServer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>

#include <algorithm>

namespace lsp
{

namespace
{
	// No two servers have the same, so that an ID cannot cancel another server's request
	int nextId()
	{
		static int lastId = 0;
		return ++lastId;
	}

	QJsonArray numbers(int from, int to)
	{
		QJsonArray array;
		for (int i = from; i <= to; ++i)
			array.append(i);
		return array;
	}

	// What the plugin can do with what a server offers. Servers hold features back that are not here.
	QJsonObject clientCapabilities()
	{
		static const char* const json = R"({
			"general": { "positionEncodings": ["utf-8", "utf-16", "utf-32"] },
			"window": { "workDoneProgress": true, "showDocument": { "support": true }, "showMessage": {} },
			"workspace": {
				"applyEdit": true,
				"workspaceEdit": { "documentChanges": true, "resourceOperations": ["create", "rename"] },
				"workspaceFolders": true,
				"configuration": true,
				"didChangeConfiguration": { "dynamicRegistration": true },
				"didChangeWatchedFiles": { "dynamicRegistration": true, "relativePatternSupport": true },
				"executeCommand": {},
				"semanticTokens": { "refreshSupport": true },
				"inlayHint": { "refreshSupport": true },
				"symbol": { "resolveSupport": { "properties": ["location.range"] } }
			},
			"textDocument": {
				"synchronization": { "didSave": true },
				"completion": {
					"completionItem": {
						"snippetSupport": true,
						"documentationFormat": ["markdown", "plaintext"],
						"deprecatedSupport": true,
						"tagSupport": { "valueSet": [1] },
						"insertReplaceSupport": true,
						"labelDetailsSupport": true,
						"resolveSupport": { "properties": ["documentation", "detail", "additionalTextEdits"] }
					},
					"completionList": { "itemDefaults": ["editRange", "insertTextFormat"] },
					"contextSupport": true
				},
				"hover": { "contentFormat": ["markdown", "plaintext"] },
				"signatureHelp": {
					"signatureInformation": {
						"documentationFormat": ["markdown", "plaintext"],
						"parameterInformation": { "labelOffsetSupport": true },
						"activeParameterSupport": true
					},
					"contextSupport": true
				},
				"declaration": { "linkSupport": true },
				"definition": { "linkSupport": true },
				"typeDefinition": { "linkSupport": true },
				"implementation": { "linkSupport": true },
				"references": {},
				"documentHighlight": {},
				"documentSymbol": { "hierarchicalDocumentSymbolSupport": true },
				"codeAction": {
					"codeActionLiteralSupport": { "codeActionKind": { "valueSet": ["", "quickfix", "refactor", "refactor.extract",
						"refactor.inline", "refactor.rewrite", "source", "source.organizeImports", "source.fixAll"] } },
					"isPreferredSupport": true,
					"disabledSupport": true,
					"dataSupport": true,
					"resolveSupport": { "properties": ["edit"] }
				},
				"formatting": {},
				"rangeFormatting": {},
				"rename": { "prepareSupport": true },
				"publishDiagnostics": { "relatedInformation": true, "versionSupport": true, "tagSupport": { "valueSet": [1, 2] } },
				"callHierarchy": {},
				"inlayHint": {},
				"typeHierarchy": {},
				"semanticTokens": {
					"requests": { "full": true },
					"formats": ["relative"],
					"tokenTypes": ["namespace", "type", "class", "enum", "interface", "struct", "typeParameter", "parameter", "variable",
						"property", "enumMember", "event", "function", "method", "macro", "keyword", "modifier", "comment", "string",
						"number", "regexp", "operator", "decorator"],
					"tokenModifiers": ["declaration", "definition", "readonly", "static", "deprecated", "abstract", "async",
						"modification", "documentation", "defaultLibrary"],
					"augmentsSyntaxTokens": true
				}
			}
		})";
		QJsonObject capabilities = QJsonDocument::fromJson(json).object();

		const auto setIn = [](QJsonObject& object, const QString& key, const QString& inner, const QJsonValue& value)
		{
			QJsonObject child = object[key].toObject();
			child[inner] = value;
			object[key] = child;
		};
		const QJsonObject allSymbols{ { QStringLiteral("valueSet"), numbers(1, 26) } };
		QJsonObject textDocument = capabilities[u"textDocument"].toObject();
		setIn(textDocument, QStringLiteral("documentSymbol"), QStringLiteral("symbolKind"), allSymbols);
		setIn(textDocument, QStringLiteral("completion"), QStringLiteral("completionItemKind"), QJsonObject{ { QStringLiteral("valueSet"), numbers(1, 25) } });
		capabilities[u"textDocument"] = textDocument;
		QJsonObject workspace = capabilities[u"workspace"].toObject();
		setIn(workspace, QStringLiteral("symbol"), QStringLiteral("symbolKind"), allSymbols);
		capabilities[u"workspace"] = workspace;
		return capabilities;
	}

	// A section such as "gopls" or "python.analysis" of the server's settings
	QJsonValue sectionOf(const QJsonObject& settings, const QString& section)
	{
		if (section.isEmpty())
			return settings;
		if (settings.contains(section))
			return settings[section];
		QJsonValue value = settings;
		const QStringList names = section.split(u'.');
		for (const QString& name : names)
			value = value.toObject()[name];
		return value.isUndefined() ? QJsonValue() : value;
	}
}

LanguageServer::LanguageServer(const ServerConfig& config, const QString& root, QObject* parent)
	: QObject(parent), _config(config), _root(root)
{
	_process.setWorkingDirectory(root);
	connect(&_process, &QProcess::readyReadStandardOutput, this, &LanguageServer::readMessages);
	connect(&_process, &QProcess::readyReadStandardError, this, [this]()
	{
		_errorOutput += _process.readAllStandardError();
		for (qsizetype end = _errorOutput.indexOf('\n'); end >= 0; end = _errorOutput.indexOf('\n'))
		{
			emit logged(QString::fromLocal8Bit(_errorOutput.left(end)));
			_errorOutput.remove(0, end + 1);
		}
	});
	connect(&_process, &QProcess::started, this, &LanguageServer::initialize);
	connect(&_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error)
	{
		if (error == QProcess::FailedToStart)
			fail(tr("%1 cannot be started: %2").arg(_config.command, _process.errorString()));
	});
	connect(&_process, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus status)
	{
		fail((status == QProcess::CrashExit) ? tr("%1 crashed").arg(name()) : tr("%1 ended with exit code %2").arg(name()).arg(exitCode));
	});
}

LanguageServer::~LanguageServer()
{
	_process.disconnect(this);
	if (_process.state() != QProcess::NotRunning)
	{
		_process.kill();
		_process.waitForFinished(1000);
	}
}

void LanguageServer::start()
{
	const QStringList arguments = QProcess::splitCommand(_config.arguments);
	emit logged(tr("Starting %1 %2 in %3").arg(_config.command, _config.arguments, _root));
	_process.start(_config.command, arguments);
}

void LanguageServer::fail(const QString& reason)
{
	if (_hasFailed)
		return;
	_hasFailed = true;
	_isReady = false;
	_progress.clear();

	// What waits for an answer hears that none comes
	const QHash<int, Pending> pending = std::exchange(_pending, {});
	const QPointer<LanguageServer> self = this;
	for (const Pending& request : pending)
	{
		if (request.context && request.handler)
			request.handler(QJsonValue(), reason);
	}
	if (self && !_isStopping)
		emit stopped(reason);
}

void LanguageServer::initialize()
{
	const QJsonArray folders{ QJsonObject{ { QStringLiteral("uri"), uriFromPath(_root) }, { QStringLiteral("name"), QFileInfo(_root).fileName() } } };
	QJsonObject params{
		{ QStringLiteral("processId"), QCoreApplication::applicationPid() },
		{ QStringLiteral("clientInfo"), QJsonObject{ { QStringLiteral("name"), QStringLiteral("Notepad++") } } },
		{ QStringLiteral("rootPath"), _root },
		{ QStringLiteral("rootUri"), uriFromPath(_root) },
		{ QStringLiteral("workspaceFolders"), folders },
		{ QStringLiteral("capabilities"), clientCapabilities() } };
	if (!_config.initializationOptions.isEmpty())
		params[u"initializationOptions"] = _config.initializationOptions;

	const int id = nextId();
	_pending.insert(id, { this, [this](const QJsonValue& result, const QString& error)
	{
		if (!error.isEmpty())
		{
			if (!_hasFailed)
			{
				fail(tr("%1 cannot be used: %2").arg(name(), error));
				_process.kill();
			}
			return;
		}
		finishInitialization(result.toObject());
	} });
	send({ { QStringLiteral("id"), id }, { QStringLiteral("method"), QStringLiteral("initialize") }, { QStringLiteral("params"), params } });
}

void LanguageServer::finishInitialization(const QJsonObject& result)
{
	_capabilities = result[u"capabilities"].toObject();
	const QString encoding = _capabilities[u"positionEncoding"].toString();
	_encoding = (encoding == u"utf-8") ? PositionEncoding::utf8 : (encoding == u"utf-32") ? PositionEncoding::utf32 : PositionEncoding::utf16;

	const QJsonValue legend = _capabilities[u"semanticTokensProvider"][u"legend"];
	const auto names = [](const QJsonValue& value)
	{
		QStringList list;
		const QJsonArray array = value.toArray();
		for (const QJsonValue& name : array)
			list.append(name.toString());
		return list;
	};
	_legend = { names(legend[u"tokenTypes"]), names(legend[u"tokenModifiers"]) };

	const QJsonValue sync = _capabilities[u"textDocumentSync"];
	_syncKind = sync.isObject() ? sync[u"change"].toInt() : sync.toInt();
	_savesWithText = sync[u"save"][u"includeText"].toBool();

	_isReady = true;
	notify(QStringLiteral("initialized"), {});
	if (!_config.settings.isEmpty())
		notify(QStringLiteral("workspace/didChangeConfiguration"), { { QStringLiteral("settings"), _config.settings } });
	emit logged(tr("%1 is ready: %2").arg(name(), result[u"serverInfo"][u"version"].toString().left(60).section(u'\n', 0, 0)));
	emit ready();
}

void LanguageServer::beginStopping()
{
	_isStopping = true;
	if (_process.state() != QProcess::Running)
		return;
	if (_isReady)
	{
		_isReady = false;
		send({ { QStringLiteral("id"), nextId() }, { QStringLiteral("method"), QStringLiteral("shutdown") } });
		send({ { QStringLiteral("method"), QStringLiteral("exit") } });
		_process.closeWriteChannel();
	}
	else
		_process.terminate();
}

void LanguageServer::finishStopping(int milliseconds)
{
	if (_process.state() != QProcess::NotRunning && !_process.waitForFinished(std::max(milliseconds, 0)))
	{
		_process.kill();
		_process.waitForFinished(1000);
	}
}

int LanguageServer::request(const QString& method, const QJsonObject& params, QObject* context, const ResponseHandler& handler)
{
	if (!_isReady)
		return 0;
	const int id = nextId();
	_pending.insert(id, { context, handler });
	send({ { QStringLiteral("id"), id }, { QStringLiteral("method"), method }, { QStringLiteral("params"), params } });
	return id;
}

void LanguageServer::cancel(int id)
{
	if (_pending.remove(id))
		notify(QStringLiteral("$/cancelRequest"), { { QStringLiteral("id"), id } });
}

void LanguageServer::notify(const QString& method, const QJsonObject& params)
{
	if (_isReady)
		send({ { QStringLiteral("method"), method }, { QStringLiteral("params"), params } });
}

void LanguageServer::respond(const QJsonValue& id, const QJsonValue& result)
{
	send({ { QStringLiteral("id"), id }, { QStringLiteral("result"), result } });
}

void LanguageServer::send(QJsonObject message)
{
	if (_process.state() != QProcess::Running)
		return;
	message[u"jsonrpc"] = QStringLiteral("2.0");
	_process.write(framed(message));
}

bool LanguageServer::waitForResponse(int id, int milliseconds)
{
	const QPointer<LanguageServer> self = this;
	QElapsedTimer timer;
	timer.start();
	while (self && _pending.contains(id))
	{
		const qint64 left = milliseconds - timer.elapsed();
		if (left <= 0 || !_process.waitForReadyRead(static_cast<int>(left)))
			break;
		if (self)
			readMessages(); // QProcess does not signal when it is already doing so further up
	}
	return self && !_pending.contains(id);
}

void LanguageServer::readMessages()
{
	_reader.append(_process.readAllStandardOutput());
	const QPointer<LanguageServer> self = this;
	while (self)
	{
		const std::optional<QJsonObject> message = _reader.next();
		if (!message)
			break;
		handle(*message);
	}
}

void LanguageServer::handle(const QJsonObject& message)
{
	const QJsonValue id = message[u"id"];
	const QString method = message[u"method"].toString();
	if (!method.isEmpty())
	{
		if (message.contains(u"id"))
			handleRequest(id, method, message[u"params"]);
		else if (method == u"$/progress")
			handleProgress(message[u"params"]);
		else
			emit notified(method, message[u"params"]);
		return;
	}

	const Pending pending = _pending.take(id.toInt());
	if (!pending.context || !pending.handler)
		return;
	if (message.contains(u"error"))
	{
		const QString error = message[u"error"][u"message"].toString();
		pending.handler(QJsonValue(), error.isEmpty() ? tr("The server gave an error.") : error);
	}
	else
		pending.handler(message[u"result"], QString());
}

void LanguageServer::handleRequest(const QJsonValue& id, const QString& method, const QJsonValue& params)
{
	if (method == u"workspace/configuration")
	{
		QJsonArray answers;
		const QJsonArray items = params[u"items"].toArray();
		for (const QJsonValue& item : items)
			answers.append(sectionOf(_config.settings, item[u"section"].toString()));
		respond(id, answers);
	}
	else if (method == u"workspace/workspaceFolders")
	{
		respond(id, QJsonArray{ QJsonObject{ { QStringLiteral("uri"), uriFromPath(_root) }, { QStringLiteral("name"), QFileInfo(_root).fileName() } } });
	}
	else if (method == u"client/registerCapability")
	{
		const QJsonArray registrations = params[u"registrations"].toArray();
		for (const QJsonValue& registration : registrations)
		{
			if (registration[u"method"].toString() != u"workspace/didChangeWatchedFiles")
				continue;
			QList<QRegularExpression>& patterns = _watchers[registration[u"id"].toString()];
			const QJsonArray watchers = registration[u"registerOptions"][u"watchers"].toArray();
			for (const QJsonValue& watcher : watchers)
			{
				const QJsonValue glob = watcher[u"globPattern"];
				if (glob.isString())
				{
					patterns.append(QRegularExpression(globToRegularExpression(glob.toString())));
					continue;
				}
				const QJsonValue base = glob[u"baseUri"];
				const QString folder = pathFromUri(base.isString() ? base.toString() : base[u"uri"].toString());
				const QString relative = globToRegularExpression(glob[u"pattern"].toString()).mid(QStringLiteral("(?:^|/)").size());
				patterns.append(QRegularExpression(u'^' + QRegularExpression::escape(QDir::cleanPath(folder)) + u'/' + relative));
			}
		}
		respond(id, QJsonValue());
	}
	else if (method == u"client/unregisterCapability")
	{
		const QJsonArray registrations = params[u"unregisterations"].toArray(); // as the protocol spells it
		for (const QJsonValue& registration : registrations)
			_watchers.remove(registration[u"id"].toString());
		respond(id, QJsonValue());
	}
	else if (method == u"window/workDoneProgress/create")
		respond(id, QJsonValue());
	else if (method == u"workspace/applyEdit" || method == u"window/showMessageRequest" || method == u"window/showDocument"
		|| method == u"workspace/semanticTokens/refresh" || method == u"workspace/inlayHint/refresh")
		emit requested(id, method, params);
	else
	{
		send({ { QStringLiteral("id"), id }, { QStringLiteral("error"), QJsonObject{
			{ QStringLiteral("code"), -32601 }, { QStringLiteral("message"), QStringLiteral("Method not found") } } } });
	}
}

void LanguageServer::handleProgress(const QJsonValue& params)
{
	const QString token = params[u"token"].toVariant().toString();
	const QJsonValue value = params[u"value"];
	const QString kind = value[u"kind"].toString();
	const auto found = std::find_if(_progress.begin(), _progress.end(), [&token](const auto& entry) { return entry.first == token; });
	if (kind == u"end")
	{
		if (found != _progress.end())
			_progress.erase(found);
	}
	else
	{
		Progress progress = (found != _progress.end()) ? found->second : Progress();
		if (kind == u"begin")
			progress.title = value[u"title"].toString();
		if (value.toObject().contains(u"message"))
			progress.message = value[u"message"].toString();
		if (value.toObject().contains(u"percentage"))
			progress.percentage = value[u"percentage"].toInt();
		if (found != _progress.end())
			found->second = progress;
		else if (kind == u"begin")
			_progress.append({ token, progress });
	}
	emit progressed();
}

QString LanguageServer::progress() const
{
	if (_progress.isEmpty())
		return QString();
	const Progress& progress = _progress.last().second;
	QString text = progress.title;
	if (!progress.message.isEmpty())
		text += u' ' + progress.message.section(u'\n', 0, 0).left(60);
	if (progress.percentage >= 0)
		text += QStringLiteral(" %1%").arg(progress.percentage);
	return text.trimmed();
}

bool LanguageServer::can(QStringView provider) const
{
	const QJsonValue value = _capabilities[provider];
	return _isReady && (value.isObject() || value.toBool());
}

bool LanguageServer::watches(const QString& path) const
{
	for (const QList<QRegularExpression>& patterns : _watchers)
	{
		for (const QRegularExpression& pattern : patterns)
		{
			if (pattern.match(path).hasMatch())
				return true;
		}
	}
	return false;
}

}
