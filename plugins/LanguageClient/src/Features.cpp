#include "Client.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QSaveFile>

#include <algorithm>

namespace lsp
{

namespace
{
	constexpr qsizetype maxHistory = 100;

	std::optional<QByteArray> readFile(const QString& path)
	{
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly))
			return std::nullopt;
		return file.readAll();
	}

	QString counted(qsizetype count, const QString& one, const QString& many)
	{
		return QStringLiteral("%1 %2").arg(count).arg(count == 1 ? one : many);
	}
}

// ---- Going somewhere ----

Client::Place Client::currentPlace() const
{
	return { npp::pathOf(npp::currentBuffer()), npp::caretOf(npp::currentEditor()) };
}

void Client::goTo(const Location& location, LanguageServer* server)
{
	const Place from = currentPlace();
	const QPointer<LanguageServer> origin = server;
	if (origin && _projects.rootOf(location.path).isEmpty())
		_origins.insert(location.path, origin);
	if (!npp::open(location.path))
	{
		tell(tr("%1 cannot be opened.").arg(location.path));
		return;
	}
	_back.append(from);
	if (_back.size() > maxHistory)
		_back.removeFirst();
	_forward.clear();

	HWND editor = npp::currentEditor();
	const qsizetype offset = npp::textOf(editor).offset(location.range.start, origin ? origin->encoding() : PositionEncoding::utf8);
	npp::select(editor, offset, offset);
	editor->setFocus();
}

void Client::goInHistory(QList<Place>& from, QList<Place>& to)
{
	while (!from.isEmpty())
	{
		const Place place = from.takeLast();
		const Place current = currentPlace();
		if (place.path == current.path && place.offset == current.offset)
			continue;
		const bool isShown = isFilePath(place.path) ? npp::open(place.path) : npp::switchTo(place.path);
		if (!isShown) // gone since
			continue;
		to.append(current);
		HWND editor = npp::currentEditor();
		npp::select(editor, place.offset, place.offset);
		editor->setFocus();
		return;
	}
}

void Client::goTo(const QString& kind, const QString& name)
{
	HWND editor = npp::currentEditor();
	Document* document = syncedDocument(editor);
	if (!document || !document->server->can(QString(kind + QStringLiteral("Provider"))))
	{
		tell(tr("No language server can find the %1 here.").arg(name));
		return;
	}
	request(*document, QStringLiteral("textDocument/") + kind, positionParams(*document, npp::caretOf(editor)), Freshness::sameText,
		[this, name](Document& answered, const QJsonValue& result, const QString& error)
	{
		const QList<Location> locations = locationsFrom(result);
		if (locations.isEmpty())
			tell(error.isEmpty() ? tr("No %1 found.").arg(name) : error);
		else if (locations.size() == 1)
			goTo(locations.first(), answered.server);
		else
		{
			showReferences(tr("%1 places for the %2").arg(locations.size()).arg(name), locations);
			goTo(locations.first(), answered.server);
		}
	});
}

// ---- References and hierarchies ----

QList<std::pair<Location, QString>> Client::withLines(const QList<Location>& locations) const
{
	QHash<QString, DocumentText> texts;
	QList<std::pair<Location, QString>> result;
	for (const Location& location : locations)
	{
		auto text = texts.find(location.path);
		if (text == texts.end())
		{
			const auto document = std::find_if(_documents.cbegin(), _documents.cend(), [&location](const auto& entry)
			{
				return entry.second->isOpen && entry.second->path == location.path;
			});
			text = texts.insert(location.path, (document != _documents.cend()) ? document->second->text : DocumentText(readFile(location.path).value_or(QByteArray())));
		}
		result.append({ location, text->line(location.range.start.line) });
	}
	return result;
}

void Client::showReferences(const QString& title, const QList<Location>& locations)
{
	ResultsPanel* panel = resultsPanel();
	panel->setReferences(title, withLines(locations));
	panel->setShown(true);
	panel->showTab(ResultsPanel::referencesTab);
}

void Client::findReferences()
{
	HWND editor = npp::currentEditor();
	Document* document = syncedDocument(editor);
	if (!document || !document->server->can(u"referencesProvider"))
	{
		tell(tr("No language server can find references here."));
		return;
	}
	const qsizetype caret = npp::caretOf(editor);
	const QString word = document->text.text(npp::wordStart(editor, caret), npp::wordEnd(editor, caret));
	QJsonObject params = positionParams(*document, caret);
	params[u"context"] = QJsonObject{ { QStringLiteral("includeDeclaration"), true } };
	request(*document, QStringLiteral("textDocument/references"), params, Freshness::any, [this, word](Document&, const QJsonValue& result, const QString& error)
	{
		const QList<Location> locations = locationsFrom(result);
		if (locations.isEmpty())
			tell(error.isEmpty() ? tr("No references found.") : error);
		else
			showReferences(QStringLiteral("%1: %2").arg(word, counted(locations.size(), tr("reference"), tr("references"))), locations);
	});
}

void Client::showHierarchy(ResultsPanel::Tab tab, const QString& prepare, const QList<HierarchyDirection>& directions, const QString& nothing)
{
	HWND editor = npp::currentEditor();
	Document* document = syncedDocument(editor);
	const QString provider = (tab == ResultsPanel::callsTab) ? QStringLiteral("callHierarchyProvider") : QStringLiteral("typeHierarchyProvider");
	if (!document || !document->server->can(provider))
	{
		tell(tr("No language server can show this here."));
		return;
	}
	request(*document, QStringLiteral("textDocument/") + prepare, positionParams(*document, npp::caretOf(editor)), Freshness::any,
		[this, tab, directions, nothing](Document& answered, const QJsonValue& result, const QString& error)
	{
		if (result.toArray().isEmpty())
		{
			tell(error.isEmpty() ? nothing : error);
			return;
		}
		ResultsPanel* panel = resultsPanel();
		panel->setHierarchy(tab, answered.server, result.toArray(), directions);
		panel->setShown(true);
		panel->showTab(tab);
	});
}

void Client::showCallHierarchy()
{
	showHierarchy(ResultsPanel::callsTab, QStringLiteral("prepareCallHierarchy"),
		{ { tr("Callers"), QStringLiteral("callHierarchy/incomingCalls"), QStringLiteral("from") },
			{ tr("Callees"), QStringLiteral("callHierarchy/outgoingCalls"), QStringLiteral("to") } },
		tr("There is no function here."));
}

void Client::showTypeHierarchy()
{
	showHierarchy(ResultsPanel::typesTab, QStringLiteral("prepareTypeHierarchy"),
		{ { tr("Base types"), QStringLiteral("typeHierarchy/supertypes"), QString() },
			{ tr("Derived types"), QStringLiteral("typeHierarchy/subtypes"), QString() } },
		tr("There is no type here."));
}

// ---- The locator ----

void Client::locate(const QString& prefix)
{
	if (!_locator)
	{
		_locator = new Locator(npp::window());
		connect(_locator, &Locator::searched, this, &Client::search);
		connect(_locator, &Locator::chosen, this, &Client::choose);
	}
	_completion.close();
	_locator->open(prefix);
}

void Client::search(Locator::Mode mode, const QString& text)
{
	for (const auto& [server, id] : std::as_const(_symbolSearches))
	{
		if (server)
			server->cancel(id);
	}
	_symbolSearches.clear();
	_symbolsFound.clear();

	QList<std::pair<int, LocatorEntry>> scored;
	const auto showScored = [this, &scored]()
	{
		const auto middle = scored.begin() + std::min<qsizetype>(scored.size(), Locator::maxEntries);
		std::partial_sort(scored.begin(), middle, scored.end(), [](const auto& a, const auto& b)
		{
			return (a.first != b.first) ? a.first > b.first : a.second.detail.size() < b.second.detail.size();
		});
		QList<LocatorEntry> entries;
		for (auto it = scored.begin(); it != middle; ++it)
			entries.append(it->second);
		_locator->setEntries(entries);
	};

	switch (mode)
	{
		case Locator::Mode::line:
		{
			const int line = text.toInt();
			QList<LocatorEntry> entries;
			if (line > 0)
			{
				const Position position{ line - 1, 0 };
				entries.append({ tr("Line %1").arg(line), QString(), 20, { npp::pathOf(npp::currentBuffer()), { position, position } }, true });
			}
			_locator->setEntries(entries);
			break;
		}

		case Locator::Mode::files:
		{
			// With a line as in "main.cpp:12"
			const QString name = text.section(u':', 0, 0);
			const int line = text.section(u':', 1, 1).toInt();
			const auto add = [&](const QString& path, const QString& relative, int bonus)
			{
				const QString fileName = relative.section(u'/', -1);
				int score = fuzzyScore(name, fileName);
				if (score >= 0)
					score += 100;
				else
					score = fuzzyScore(name, relative); // the folders too, as in "src/main"
				if (score < 0)
					return;
				const Position position{ std::max(0, line - 1), 0 };
				scored.append({ score + bonus, { fileName, (relative == fileName) ? QString() : relative, 1, { path, { position, position } }, line > 0 } });
			};
			QStringList open;
			const QList<npp::BufferId> buffers = npp::openBuffers();
			for (const npp::BufferId buffer : buffers)
			{
				const QString path = npp::pathOf(buffer);
				const QString root = _projects.rootOf(path);
				add(path, root.isEmpty() ? path : path.mid(root.size() + 1), 50);
				open.append(path);
			}
			const QStringList roots = _projects.roots();
			for (const QString& root : roots)
			{
				const QHash<QString, qint64>& files = _projects.files(root);
				for (auto file = files.cbegin(); file != files.cend(); ++file)
				{
					const QString path = root + u'/' + file.key();
					if (!open.contains(path))
						add(path, file.key(), 0);
				}
			}
			showScored();
			break;
		}

		case Locator::Mode::documentSymbols:
		{
			Document* document = syncedDocument(npp::currentEditor());
			if (!document)
			{
				_locator->setEntries({});
				break;
			}
			requestSymbols(*document); // and looks again when they come, if they are not those of the text now
			const auto add = [&](const auto& self, const QJsonArray& symbols, const QString& container) -> void
			{
				for (const QJsonValue& symbol : symbols)
				{
					const QString name = symbol[u"name"].toString();
					const bool isFlat = symbol.toObject().contains(u"location");
					const Range range = rangeFrom(isFlat ? symbol[u"location"][u"range"] : symbol[u"selectionRange"]);
					const int score = fuzzyScore(text, name);
					if (score >= 0)
						scored.append({ score, { name, isFlat ? symbol[u"containerName"].toString() : container, symbol[u"kind"].toInt(), { document->path, range }, true } });
					self(self, symbol[u"children"].toArray(), container.isEmpty() ? name : container + QStringLiteral(" \u203a ") + name);
				}
			};
			add(add, document->symbols, QString());
			if (text.isEmpty()) // in the order of the document
			{
				QList<LocatorEntry> entries;
				for (const auto& [score, entry] : std::as_const(scored))
					entries.append(entry);
				_locator->setEntries(entries);
			}
			else
				showScored();
			break;
		}

		default: // symbols of the projects
		{
			_locator->setEntries({});
			for (LanguageServer* server : std::as_const(_servers))
			{
				if (!server->can(u"workspaceSymbolProvider"))
					continue;
				const int id = server->request(QStringLiteral("workspace/symbol"), { { QStringLiteral("query"), text } }, this,
					[this, mode](const QJsonValue& result, const QString&)
				{
					const QJsonArray symbols = result.toArray();
					for (const QJsonValue& symbol : symbols)
					{
						const int kind = symbol[u"kind"].toInt();
						if ((mode == Locator::Mode::types && !isTypeKind(kind)) || (mode == Locator::Mode::functions && !isFunctionKind(kind)))
							continue;
						const QList<Location> locations = locationsFrom(symbol[u"location"]);
						if (locations.isEmpty())
							continue;
						QString detail = symbol[u"containerName"].toString();
						const QString file = QFileInfo(locations.first().path).fileName();
						detail = detail.isEmpty() ? file : detail + QStringLiteral(", ") + file;
						_symbolsFound.append({ symbol[u"name"].toString(), detail, kind, locations.first(), true });
					}
					_locator->setEntries(_symbolsFound);
				});
				_symbolSearches.append({ server, id });
			}
			break;
		}
	}
}

void Client::choose(const LocatorEntry& entry)
{
	if (entry.hasRange)
	{
		goTo(entry.location, knownServer(entry.location.path));
		return;
	}
	const Place from = currentPlace();
	if (!npp::open(entry.location.path) && !npp::switchTo(entry.location.path))
		return;
	_back.append(from);
	_forward.clear();
	npp::currentEditor()->setFocus();
}

// ---- Rename ----

void Client::renameSymbol()
{
	HWND editor = npp::currentEditor();
	Document* document = syncedDocument(editor);
	if (!document || !document->server->can(u"renameProvider"))
	{
		tell(tr("No language server can rename here."));
		return;
	}
	const qsizetype caret = npp::caretOf(editor);
	const npp::BufferId buffer = document->buffer;
	const QString word = document->text.text(npp::wordStart(editor, caret), npp::wordEnd(editor, caret));
	if (!document->server->capability(u"renameProvider")[u"prepareProvider"].toBool())
	{
		rename(buffer, caret, word);
		return;
	}
	request(*document, QStringLiteral("textDocument/prepareRename"), positionParams(*document, caret), Freshness::sameText,
		[this, buffer, caret, word](Document& answered, const QJsonValue& result, const QString& error)
	{
		if (!result.isObject())
		{
			tell(error.isEmpty() ? tr("This cannot be renamed.") : error);
			return;
		}
		QString name = result[u"placeholder"].toString();
		if (name.isEmpty())
		{
			const Range range = rangeFrom(result.toObject().contains(u"range") ? result[u"range"] : result);
			const PositionEncoding encoding = answered.server->encoding();
			name = answered.text.text(answered.text.offset(range.start, encoding), answered.text.offset(range.end, encoding));
		}
		// A dialog's own loop must not run inside the answer of a server
		QTimer::singleShot(0, this, [this, buffer, caret, name = name.isEmpty() ? word : name]() { rename(buffer, caret, name); });
	});
}

void Client::rename(npp::BufferId buffer, qsizetype offset, const QString& oldName)
{
	bool isAccepted = false;
	const QString name = QInputDialog::getText(npp::window(), tr("Rename Symbol"), tr("New name for %1:").arg(oldName), QLineEdit::Normal, oldName, &isAccepted).trimmed();
	Document* document = documentOf(buffer);
	if (!isAccepted || name.isEmpty() || name == oldName || !document || !sync(*document))
		return;
	QJsonObject params = positionParams(*document, offset);
	params[u"newName"] = name;
	request(*document, QStringLiteral("textDocument/rename"), params, Freshness::sameText, [this](Document& answered, const QJsonValue& result, const QString& error)
	{
		if (!error.isEmpty() || !result.isObject())
		{
			tell(error.isEmpty() ? tr("There is nothing to rename.") : error);
			return;
		}
		QTimer::singleShot(0, this, [this, server = answered.server, result]()
		{
			QString failure;
			if (server && !applyWorkspaceEdit(server, result, true, &failure) && !failure.isEmpty())
				tell(failure);
		});
	});
}

// ---- Code actions ----

void Client::showCodeActions()
{
	HWND editor = npp::currentEditor();
	Document* document = syncedDocument(editor);
	if (!document || !document->server->can(u"codeActionProvider"))
	{
		tell(tr("No language server has code actions here."));
		return;
	}
	const PositionEncoding encoding = document->server->encoding();
	const Range range{ document->text.position(static_cast<qsizetype>(npp::sci(editor, SCI_GETSELECTIONSTART)), encoding),
		document->text.position(static_cast<qsizetype>(npp::sci(editor, SCI_GETSELECTIONEND)), encoding) };
	const QJsonObject params{ { QStringLiteral("range"), toJson(range) },
		{ QStringLiteral("context"), QJsonObject{ { QStringLiteral("diagnostics"), diagnosticsAt(*document, range) }, { QStringLiteral("triggerKind"), 1 } } } };
	request(*document, QStringLiteral("textDocument/codeAction"), params, Freshness::sameText,
		[this, editor](Document& answered, const QJsonValue& result, const QString& error)
	{
		QList<QJsonObject> actions;
		const QJsonArray array = result.toArray();
		for (const QJsonValue& action : array)
			actions.append(action.toObject());
		if (actions.isEmpty())
		{
			tell(error.isEmpty() ? tr("No code actions here.") : error);
			return;
		}
		// Fixes first, and those that the server prefers before the others
		const auto rank = [](const QJsonObject& action)
		{
			return (action[u"isPreferred"].toBool() ? 0 : 1) + (action[u"kind"].toString().startsWith(u"quickfix") ? 0 : 2) + (action.contains(u"disabled") ? 4 : 0);
		};
		std::stable_sort(actions.begin(), actions.end(), [&rank](const QJsonObject& a, const QJsonObject& b) { return rank(a) < rank(b); });

		auto* menu = new QMenu(npp::window());
		menu->setObjectName(QStringLiteral("lspCodeActions"));
		menu->setAttribute(Qt::WA_DeleteOnClose);
		menu->setToolTipsVisible(true);
		for (const QJsonObject& action : std::as_const(actions))
		{
			QAction* item = menu->addAction(action[u"title"].toString().replace(u'&', QStringLiteral("&&")));
			item->setEnabled(!action.contains(u"disabled"));
			item->setToolTip(action[u"disabled"][u"reason"].toString());
			connect(item, &QAction::triggered, this, [this, server = answered.server, action]()
			{
				if (server)
					runCodeAction(server, action);
			});
		}
		const QRect caret = npp::caretRect(editor, npp::caretOf(editor));
		menu->popup(caret.bottomLeft());
	});
}

void Client::runCodeAction(LanguageServer* server, const QJsonObject& action)
{
	const bool isCommand = action[u"command"].isString(); // a Command, and not a CodeAction with one
	if (!isCommand && !action.contains(u"edit") && !action.contains(u"isResolved") && server->capability(u"codeActionProvider")[u"resolveProvider"].toBool())
	{
		const QPointer<LanguageServer> asked = server;
		server->request(QStringLiteral("codeAction/resolve"), action, this, [this, asked, action](const QJsonValue& result, const QString& error)
		{
			if (!error.isEmpty() || !asked)
			{
				tell(error);
				return;
			}
			QJsonObject resolved = result.isObject() ? result.toObject() : action;
			resolved[u"isResolved"] = true;
			runCodeAction(asked, resolved);
		});
		return;
	}

	if (action.contains(u"edit"))
	{
		QString error;
		if (!applyWorkspaceEdit(server, action[u"edit"], true, &error))
		{
			if (!error.isEmpty())
				tell(error);
			return;
		}
	}
	const QJsonObject command = isCommand ? action : action[u"command"].toObject();
	if (command.isEmpty())
		return;
	syncVisible(); // the server changes the text as the edit has left it
	QJsonObject params{ { QStringLiteral("command"), command[u"command"] } };
	if (command.contains(u"arguments"))
		params[u"arguments"] = command[u"arguments"];
	server->request(QStringLiteral("workspace/executeCommand"), params, this, [this](const QJsonValue&, const QString& error)
	{
		if (!error.isEmpty())
			tell(error);
	});
}

// ---- Formatting ----

QJsonObject Client::formattingOptions(HWND editor) const
{
	return { { QStringLiteral("options"), QJsonObject{ { QStringLiteral("tabSize"), static_cast<int>(npp::sci(editor, SCI_GETTABWIDTH)) },
		{ QStringLiteral("insertSpaces"), npp::sci(editor, SCI_GETUSETABS) == 0 } } } };
}

void Client::formatDocument()
{
	format(false);
}

void Client::formatSelection()
{
	format(true);
}

void Client::format(bool isSelection)
{
	HWND editor = npp::currentEditor();
	Document* document = syncedDocument(editor);
	if (!document || !document->server->can(isSelection ? u"documentRangeFormattingProvider" : u"documentFormattingProvider"))
	{
		tell(isSelection ? tr("No language server can format a selection here.") : tr("No language server can format this document."));
		return;
	}
	QJsonObject params = formattingOptions(editor);
	if (isSelection)
	{
		const PositionEncoding encoding = document->server->encoding();
		params[u"range"] = toJson(Range{ document->text.position(static_cast<qsizetype>(npp::sci(editor, SCI_GETSELECTIONSTART)), encoding),
			document->text.position(static_cast<qsizetype>(npp::sci(editor, SCI_GETSELECTIONEND)), encoding) });
	}
	request(*document, isSelection ? QStringLiteral("textDocument/rangeFormatting") : QStringLiteral("textDocument/formatting"), params, Freshness::sameText,
		[this](Document& answered, const QJsonValue& result, const QString& error)
	{
		HWND shown = npp::editorShowing(answered.buffer);
		if (!error.isEmpty())
			tell(error);
		else if (shown && !npp::sci(shown, SCI_GETREADONLY))
			npp::applyEdits(shown, answered.text.offsetEdits(textEditsFrom(result), answered.server->encoding()));
	});
}

void Client::formatBeforeSave(npp::BufferId buffer)
{
	HWND editor = npp::editorShowing(buffer);
	Document* document = editor ? syncedDocument(editor) : nullptr;
	if (!document || !document->server->can(u"documentFormattingProvider") || npp::sci(editor, SCI_GETREADONLY))
		return;
	// Saving goes on as soon as this returns, so it waits for the answer, though not for long
	const QPointer<LanguageServer> server = document->server;
	const int id = request(*document, QStringLiteral("textDocument/formatting"), formattingOptions(editor), Freshness::sameText,
		[editor](Document& answered, const QJsonValue& result, const QString& error)
	{
		if (error.isEmpty())
			npp::applyEdits(editor, answered.text.offsetEdits(textEditsFrom(result), answered.server->encoding()));
	});
	if (id && !server->waitForResponse(id, 2000) && server)
	{
		server->cancel(id); // a late answer would leave the saved document changed
		log(tr("[%1] The document was saved as it was, as formatting took too long.").arg(server->name()));
	}
}

// ---- Changes that a server gives ----

bool Client::applyWorkspaceEdit(LanguageServer* server, const QJsonValue& edit, bool asksFirst, QString* error)
{
	const QPointer<LanguageServer> origin = server;
	struct Step
	{
		QString kind; // "create", "rename", or nothing for edits
		FileEdits edits;
		QString newPath;
		bool overwrites = false;
		bool ignores = false; // what is there already
	};
	QList<Step> steps;
	const auto fail = [error](const QString& text)
	{
		if (error)
			*error = text;
		return false;
	};

	if (edit.toObject().contains(u"documentChanges"))
	{
		const QJsonArray changes = edit[u"documentChanges"].toArray();
		for (const QJsonValue& change : changes)
		{
			Step step;
			step.kind = change[u"kind"].toString();
			if (step.kind.isEmpty())
			{
				step.edits.path = pathFromUri(change[u"textDocument"][u"uri"].toString());
				step.edits.edits = textEditsFrom(change[u"edits"]);
				if (change[u"textDocument"][u"version"].isDouble())
					step.edits.version = change[u"textDocument"][u"version"].toInt();
			}
			else if (step.kind == u"create" || step.kind == u"rename")
			{
				step.edits.path = pathFromUri(change[step.kind == u"create" ? u"uri" : u"oldUri"].toString());
				step.newPath = pathFromUri(change[u"newUri"].toString());
				step.overwrites = change[u"options"][u"overwrite"].toBool();
				step.ignores = change[u"options"][u"ignoreIfExists"].toBool();
			}
			else
				return fail(tr("The server wants to %1 a file, which is not supported.").arg(step.kind));
			if (step.edits.path.isEmpty() || (step.kind == u"rename" && step.newPath.isEmpty()))
				return fail(tr("The server wants to change something that is not a file."));
			steps.append(step);
		}
	}
	else
	{
		const QJsonObject changes = edit[u"changes"].toObject();
		for (auto change = changes.begin(); change != changes.end(); ++change)
		{
			const QString path = pathFromUri(change.key());
			if (path.isEmpty())
				return fail(tr("The server wants to change something that is not a file."));
			steps.append({ QString(), { path, textEditsFrom(change.value()), std::nullopt }, QString() });
		}
	}

	// What is open can be undone, so only changes on disk are asked about
	QStringList onDisk;
	qsizetype count = 0;
	for (const Step& step : std::as_const(steps))
	{
		count += step.edits.edits.size();
		if (step.kind == u"create")
			onDisk.append(tr("Create %1").arg(step.edits.path));
		else if (step.kind == u"rename")
			onDisk.append(tr("Rename %1 to %2").arg(step.edits.path, step.newPath));
		else if (!step.edits.edits.isEmpty() && !npp::bufferOfPath(step.edits.path))
			onDisk.append(tr("Change %1 (%2)").arg(step.edits.path).arg(step.edits.edits.size()));
	}
	if (asksFirst && !onDisk.isEmpty())
	{
		QMessageBox box(QMessageBox::Question, tr("Language Client"),
			tr("This makes %1 in %2, and some of these files are not open. They are changed on disk, which cannot be undone in Notepad++.")
				.arg(counted(count, tr("change"), tr("changes")), counted(steps.size(), tr("file"), tr("files"))),
			QMessageBox::Ok | QMessageBox::Cancel, npp::window());
		box.setInformativeText(onDisk.mid(0, 10).join(u'\n') + (onDisk.size() > 10 ? tr("\nand %1 more").arg(onDisk.size() - 10) : QString()));
		box.setDetailedText(onDisk.size() > 10 ? onDisk.join(u'\n') : QString());
		if (box.exec() != QMessageBox::Ok || !origin)
			return fail(QString());
	}

	const Place place = currentPlace();
	bool isDone = true;
	for (const Step& step : std::as_const(steps))
	{
		const QString path = step.edits.path;
		if (step.kind == u"create")
		{
			if (QFileInfo::exists(path))
			{
				if (step.ignores)
					continue;
				if (!step.overwrites)
				{
					isDone = fail(tr("%1 exists already.").arg(path));
					break;
				}
			}
			QDir().mkpath(QFileInfo(path).path());
			QFile file(path);
			if (!file.open(QIODevice::WriteOnly))
			{
				isDone = fail(tr("%1 cannot be created: %2").arg(path, file.errorString()));
				break;
			}
			file.close();
			tellFilesChanged({ path }, {}, {});
		}
		else if (step.kind == u"rename")
		{
			if (npp::bufferOfPath(path))
			{
				isDone = fail(tr("%1 is open and has to be renamed in Notepad++.").arg(path));
				break;
			}
			if (QFileInfo::exists(step.newPath) && !step.overwrites)
			{
				isDone = step.ignores || fail(tr("%1 exists already.").arg(step.newPath));
				if (!isDone)
					break;
				continue;
			}
			if (QFileInfo::exists(step.newPath))
				QFile::remove(step.newPath);
			QDir().mkpath(QFileInfo(step.newPath).path());
			if (!QDir().rename(path, step.newPath))
			{
				isDone = fail(tr("%1 cannot be renamed.").arg(path));
				break;
			}
			tellFilesChanged({ step.newPath }, {}, { path });
		}
		else if (!step.edits.edits.isEmpty())
		{
			const npp::BufferId buffer = npp::bufferOfPath(path);
			isDone = buffer ? applyToOpenDocument(origin, buffer, step.edits, error) : applyToFile(origin, step.edits, error);
			if (!isDone)
				break;
		}
	}
	if (npp::pathOf(npp::currentBuffer()) != place.path)
		npp::switchTo(place.path);
	syncVisible();
	return isDone;
}

bool Client::applyToOpenDocument(LanguageServer* server, npp::BufferId buffer, const FileEdits& change, QString* error)
{
	const QString path = npp::pathOf(buffer);
	const Document* known = documentOf(buffer);
	const bool isKnown = known && known->isOpen;
	if (!npp::editorShowing(buffer))
		npp::switchTo(path); // which gives the document to the server if it did not have it

	HWND editor = npp::editorShowing(buffer);
	const DocumentText text = editor ? npp::textOf(editor) : DocumentText();
	const Document* document = documentOf(buffer);
	// The server counted in the text that it had: the document's, or the file's if it did not know the document
	const bool isSameText = editor && (isKnown ? document->text.bytes() == text.bytes() && (!change.version || *change.version == document->version)
		: readFile(path).value_or(QByteArray()) == text.bytes());
	if (!isSameText || npp::sci(editor, SCI_GETREADONLY))
	{
		if (error)
			*error = isSameText ? tr("%1 is read-only.").arg(path) : tr("%1 has changed in the meantime, so it is left as it is.").arg(path);
		return false;
	}
	npp::applyEdits(editor, text.offsetEdits(change.edits, server->encoding()));
	return true;
}

bool Client::applyToFile(LanguageServer* server, const FileEdits& change, QString* error)
{
	const auto fail = [&](const QString& reason)
	{
		if (error)
			*error = tr("%1 cannot be changed: %2").arg(change.path, reason);
		return false;
	};
	const std::optional<QByteArray> content = readFile(change.path);
	if (!content)
		return fail(tr("it cannot be read"));
	if (!QUtf8StringView(*content).isValidUtf8())
		return fail(tr("it is not UTF-8"));
	const DocumentText text(*content);
	QSaveFile file(change.path);
	if (!file.open(QIODevice::WriteOnly) || file.write(text.withEdits(text.offsetEdits(change.edits, server->encoding()))) < 0 || !file.commit())
		return fail(file.errorString());
	_projects.noteSaved(change.path);
	tellFilesChanged({}, { change.path }, {});
	return true;
}

}
