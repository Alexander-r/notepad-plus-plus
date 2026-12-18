#include "Client.h"

#include <QDir>
#include <QCursor>
#include <QFileDialog>
#include <QFileInfo>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>

#include <utility>

#include "Docking.h"
#include "SettingsDialog.h"

namespace lsp
{

void Client::handleNotification(const SCNotification& notification)
{
	if (!_isStarted)
		return;

	const auto buffer = static_cast<npp::BufferId>(notification.nmhdr.idFrom);
	switch (notification.nmhdr.code)
	{
		case SCN_MODIFIED:
		{
			if (!npp::isEditor(notification.nmhdr.hwndFrom) || !(notification.modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)))
				return;
			const bool isInsertion = notification.modificationType & SC_MOD_INSERTTEXT;
			_completion.handleModification(static_cast<HWND>(notification.nmhdr.hwndFrom), notification.position,
				isInsertion ? notification.length : 0, isInsertion ? 0 : notification.length);
			_isTextModified = true;
			_syncTimer.start();
			break;
		}

		case SCN_CHARADDED:
		{
			if (!npp::isEditor(notification.nmhdr.hwndFrom))
				return;
			// After Notepad++ has done its part, such as the closing parenthesis and its own completion
			QTimer::singleShot(0, this, [this, editor = QPointer<QWidget>(static_cast<HWND>(notification.nmhdr.hwndFrom)), character = notification.ch]()
			{
				if (_isStarted && editor)
					handleCharacter(editor, character);
			});
			break;
		}

		case SCN_UPDATEUI:
		{
			if (!npp::isEditor(notification.nmhdr.hwndFrom))
				return;
			if (notification.updated & (SC_UPDATE_V_SCROLL | SC_UPDATE_H_SCROLL))
				hideHover();
			if (notification.updated & SC_UPDATE_CONTENT)
				_syncTimer.start();
			// The marks of this plugin are an update of the content too, so that is told apart from new text
			if ((notification.updated & SC_UPDATE_SELECTION) || std::exchange(_isTextModified, false))
				handleSelection(static_cast<HWND>(notification.nmhdr.hwndFrom));
			break;
		}

		case SCN_ZOOM:
			_completion.close();
			_signature.hide();
			hideHover();
			break;

		case NPPN_BUFFERACTIVATED:
			_completion.close();
			_signature.hide();
			hideHover();
			activate(buffer);
			break;

		case NPPN_LANGCHANGED:
		case NPPN_FILERENAMED:
			if (npp::editorShowing(buffer))
				activate(buffer);
			break;

		case NPPN_FILEBEFORESAVE:
			if (_settings.formatsOnSave)
				formatBeforeSave(buffer);
			break;

		case NPPN_FILESAVED:
		{
			const QString path = npp::pathOf(buffer);
			const bool isShown = npp::editorShowing(buffer) != nullptr;
			Document* document = isShown ? activate(buffer) : documentOf(buffer); // it may have a name only now
			if (document && sync(*document))
			{
				const QJsonValue save = document->server->capability(u"textDocumentSync")[u"save"];
				if (save.isObject() || save.toBool())
				{
					QJsonObject params{ { QStringLiteral("textDocument"), QJsonObject{ { QStringLiteral("uri"), uriFromPath(path) } } } };
					if (document->server->savesWithText())
						params[u"text"] = document->text.text();
					document->server->notify(QStringLiteral("textDocument/didSave"), params);
				}
			}
			_projects.noteSaved(path);
			tellFilesChanged({}, { path }, {});
			break;
		}

		case NPPN_FILECLOSED:
			// It also comes for a document that the other view still has
			if (Document* document = documentOf(buffer); document && !npp::openBuffers().contains(buffer))
			{
				closeAtServer(*document);
				_documents.erase(buffer);
				_unusedTimer.start();
			}
			break;

		case NPPN_GLOBALMODIFIED:
			_syncTimer.start();
			break;

		case NPPN_WORDSTYLESUPDATED:
		case NPPN_DARKMODECHANGED:
			setUpDecorations();
			for (const auto& [id, document] : _documents)
				document->tokensVersion = -1; // their colours go by the theme
			syncVisible();
			for (const auto& [id, document] : _documents)
				showHints(*document);
			break;

		default:
			break;
	}
}

void Client::handleCharacter(HWND editor, int character)
{
	const Document* document = documentOf(npp::bufferOf(editor));
	if (!document || !document->server || !document->server->isReady())
		return;

	const bool isCompleted = document->server->can(u"completionProvider");
	const bool hasSignatures = document->server->can(u"signatureHelpProvider");
	if (_settings.replacesOwnCompletion)
	{
		if (isCompleted && _settings.completesWhileTyping && npp::sci(editor, SCI_AUTOCACTIVE))
			npp::sci(editor, SCI_AUTOCCANCEL);
		if (hasSignatures && _settings.showsSignatures && npp::sci(editor, SCI_CALLTIPACTIVE))
			npp::sci(editor, SCI_CALLTIPCANCEL);
	}

	const QString text = QString::fromUcs4(reinterpret_cast<const char32_t*>(&character), 1);
	if (_settings.completesWhileTyping && isCompleted)
		_completion.handleCharacter(editor, text);
	if (_settings.showsSignatures && hasSignatures)
	{
		const QJsonValue provider = document->server->capability(u"signatureHelpProvider");
		if (provider[u"triggerCharacters"].toArray().contains(text))
			requestSignature(_signature.isVisible(), text);
		else if (_signature.isVisible())
			_signatureTimer.start();
	}
}

void Client::handleSelection(HWND editor)
{
	_completion.handleCaret(editor);
	if (_signature.isVisible())
		_signatureTimer.start();
	if (editor != npp::currentEditor())
		return;

	// The marks stay while the caret moves inside one of them
	if (_firstIndicator >= 0 && _settings.highlightsSymbol)
		_highlightTimer.start();
	if (_outlinePanel && _outlinePanel->isShown())
	{
		const Document* document = documentOf(npp::currentBuffer());
		if (document && document->isOpen && document->server && document->symbolsVersion == document->version)
			_outlinePanel->showPosition(document->text.position(npp::caretOf(editor), document->server->encoding()));
	}
}

bool Client::handleKey(HWND editor, QKeyEvent* event)
{
	const bool isPress = event->type() == QEvent::KeyPress;
	const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
	// Escape closes what shows, one after the other, before it ends a snippet
	const bool isForSignature = event->key() == Qt::Key_Escape && _signature.isVisible() && !_completion.isShown();
	if (!isForSignature && _completion.handleKey(editor, event, isPress))
		return true;

	if (_signature.isVisible())
	{
		const qsizetype count = _signatureHelp[u"signatures"].toArray().size();
		if (event->key() == Qt::Key_Escape && modifiers == Qt::NoModifier)
		{
			if (isPress)
			{
				_signature.hide();
				_completion.close(); // a list that is still on its way
			}
			return true;
		}
		if ((event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) && modifiers == Qt::NoModifier && count > 1)
		{
			if (isPress)
			{
				_signatureIndex = static_cast<int>((_signatureIndex + (event->key() == Qt::Key_Up ? -1 : 1) + count) % count);
				showSignatures(_signatureHelp);
			}
			return true;
		}
	}
	if (_hover.isVisible() && event->key() == Qt::Key_Escape && modifiers == Qt::NoModifier)
	{
		if (isPress)
			hideHover();
		return true;
	}

	// The keys of Notepad++'s own completion and function hint
	if (_settings.replacesOwnCompletion && event->key() == Qt::Key_Space && (modifiers == Qt::ControlModifier || modifiers == (Qt::ControlModifier | Qt::ShiftModifier)))
	{
		const bool isHint = modifiers & Qt::ShiftModifier;
		const Document* document = documentOf(npp::bufferOf(editor));
		if (document && document->server && document->server->can(isHint ? u"signatureHelpProvider" : u"completionProvider"))
		{
			if (isPress)
				isHint ? showSignature() : complete();
			return true;
		}
	}

	if (isPress)
		hideHover();
	return false;
}

bool Client::eventFilter(QObject* watched, QEvent* event)
{
	if (watched == &_hover)
	{
		if (event->type() == QEvent::Enter)
			_hoverHideTimer.stop();
		else if (event->type() == QEvent::Leave)
			_hoverHideTimer.start();
		return false;
	}

	if (watched == npp::window())
	{
		switch (event->type())
		{
			case QEvent::ChildPolished:
				// The editor's context menu, before it is sized and shown
				if (_isContextMenuExpected)
				{
					if (auto* menu = qobject_cast<QMenu*>(static_cast<QChildEvent*>(event)->child()))
					{
						_isContextMenuExpected = false;
						extendContextMenu(menu);
					}
				}
				break;
			case QEvent::Move:
			case QEvent::Resize:
				_completion.close();
				_signature.hide();
				hideHover();
				break;
			default:
				break;
		}
		return false;
	}

	for (HWND editor : npp::editors())
	{
		if (watched == editor)
		{
			switch (event->type())
			{
				case QEvent::ShortcutOverride:
					if (handleKey(editor, static_cast<QKeyEvent*>(event)))
					{
						event->accept();
						return true;
					}
					break;
				case QEvent::KeyPress:
					return handleKey(editor, static_cast<QKeyEvent*>(event));
				case QEvent::FocusOut:
					_completion.close();
					_signature.hide();
					break;
				case QEvent::ContextMenu:
					_isContextMenuExpected = true;
					QTimer::singleShot(0, this, [this]() { _isContextMenuExpected = false; });
					break;
				default:
					break;
			}
			return false;
		}

		if (watched != npp::viewportOf(editor))
			continue;
		const auto offsetAt = [editor](const QPoint& position)
		{
			return static_cast<qsizetype>(npp::sci(editor, SCI_POSITIONFROMPOINTCLOSE, static_cast<WPARAM>(position.x()), position.y()));
		};
		switch (event->type())
		{
			case QEvent::ToolTip:
			{
				if (!_settings.showsTooltips || _completion.isShown())
					break;
				const auto* help = static_cast<QHelpEvent*>(event);
				if (_hover.isVisible() && isOverHover(help->globalPos()))
					return true;
				const qsizetype offset = offsetAt(help->pos());
				if (offset >= 0)
					showHover(editor, offset, true);
				break;
			}
			case QEvent::MouseMove:
				if (_hover.isVisible())
				{
					if (isOverHover(static_cast<QMouseEvent*>(event)->globalPosition().toPoint()))
						_hoverHideTimer.stop();
					else if (!_hoverHideTimer.isActive())
						_hoverHideTimer.start();
				}
				break;
			case QEvent::MouseButtonPress:
			case QEvent::MouseButtonRelease:
			{
				const bool isPress = event->type() == QEvent::MouseButtonPress;
				if (isPress)
				{
					_completion.close();
					hideHover();
				}
				const auto* mouse = static_cast<QMouseEvent*>(event);
				if (!_settings.followsCtrlClick || mouse->button() != Qt::LeftButton || mouse->modifiers() != Qt::ControlModifier || !syncedDocument(editor))
					break;
				const qsizetype offset = offsetAt(mouse->position().toPoint());
				if (offset < 0)
					break;
				if (isPress)
				{
					editor->setFocus();
					npp::sci(editor, SCI_SETEMPTYSELECTION, static_cast<WPARAM>(offset));
				}
				else
					goToDefinition();
				return true;
			}
			case QEvent::Wheel:
			case QEvent::Leave:
				if (_hover.isVisible() && event->type() == QEvent::Leave && isOverHover(QCursor::pos()))
					break;
				if (_hover.isVisible() && !_hoverHideTimer.isActive())
					_hoverHideTimer.start();
				break;
			default:
				break;
		}
		return false;
	}
	return QObject::eventFilter(watched, event);
}

void Client::extendContextMenu(QMenu* menu)
{
	const Document* document = documentOf(npp::currentBuffer());
	if (!document || !document->server || !document->server->isReady())
		return;

	auto* own = new QMenu(tr("Language Client"), menu);
	const LanguageServer* server = document->server;
	const auto add = [&](QStringView provider, const QString& text, void (Client::*command)())
	{
		if (server->can(provider))
			own->addAction(text, this, [this, command]() { (this->*command)(); });
	};
	add(u"definitionProvider", tr("Go to Definition"), &Client::goToDefinition);
	add(u"declarationProvider", tr("Go to Declaration"), &Client::goToDeclaration);
	add(u"typeDefinitionProvider", tr("Go to Type Definition"), &Client::goToTypeDefinition);
	add(u"implementationProvider", tr("Go to Implementation"), &Client::goToImplementation);
	own->addSeparator();
	add(u"referencesProvider", tr("Find References"), &Client::findReferences);
	add(u"callHierarchyProvider", tr("Call Hierarchy"), &Client::showCallHierarchy);
	add(u"typeHierarchyProvider", tr("Type Hierarchy"), &Client::showTypeHierarchy);
	own->addSeparator();
	add(u"renameProvider", tr("Rename Symbol..."), &Client::renameSymbol);
	add(u"codeActionProvider", tr("Code Actions..."), &Client::showCodeActions);
	if (npp::sci(npp::currentEditor(), SCI_GETSELECTIONEMPTY))
		add(u"documentFormattingProvider", tr("Format Document"), &Client::formatDocument);
	else
		add(u"documentRangeFormattingProvider", tr("Format Selection"), &Client::formatSelection);

	QAction* first = menu->actions().value(0);
	menu->insertMenu(first, own);
	menu->insertSeparator(first);
}

void Client::complete()
{
	_completion.request(npp::currentEditor(), CompletionController::invoked);
}

// ---- Panels ----

ProjectPanel* Client::projectPanel()
{
	if (!_projectPanel)
	{
		_projectPanel = new ProjectPanel;
		_projectPanel->dock(tr("Project"), _projectCommand, _commandIds(_projectCommand), DWS_DF_CONT_LEFT);
		for (const QString& root : _projects.roots())
			_projectPanel->addProject(root);
		connect(_projectPanel, &ProjectPanel::fileActivated, this, [this](const QString& path)
		{
			npp::open(path);
			npp::currentEditor()->setFocus();
		});
		connect(_projectPanel, &ProjectPanel::openProjectRequested, this, [this]() { openProject(); });
		connect(_projectPanel, &ProjectPanel::closeProjectRequested, this, [this](const QString& root) { closeProject(root); });
		connect(_projectPanel, &ProjectPanel::findInFilesRequested, this, [](const QString& folder)
		{
			npp::send(NPPM_LAUNCHFINDINFILESDLG, reinterpret_cast<WPARAM>(QDir::toNativeSeparators(folder).toStdWString().c_str()), 0);
		});
	}
	return _projectPanel;
}

OutlinePanel* Client::outlinePanel()
{
	if (!_outlinePanel)
	{
		_outlinePanel = new OutlinePanel;
		_outlinePanel->dock(tr("Outline"), _outlineCommand, _commandIds(_outlineCommand), DWS_DF_CONT_RIGHT);
		connect(_outlinePanel, &Panel::shownChanged, this, [this]() { showOutline(); });
		connect(_outlinePanel, &OutlinePanel::symbolActivated, this, [this](const Range& range)
		{
			const Document* document = documentOf(npp::currentBuffer());
			if (document)
				goTo({ document->path, range }, document->server);
		});
	}
	return _outlinePanel;
}

ResultsPanel* Client::resultsPanel()
{
	if (!_resultsPanel)
	{
		_resultsPanel = new ResultsPanel;
		_resultsPanel->dock(tr("Language Results"), _resultsCommand, _commandIds(_resultsCommand), DWS_DF_CONT_BOTTOM);
		connect(_resultsPanel, &ResultsPanel::locationActivated, this, [this](const Location& location)
		{
			goTo(location, knownServer(location.path));
		});
		for (const QString& line : std::as_const(_log))
			_resultsPanel->appendLog(line);
		_log.clear();
		for (auto it = _diagnostics.cbegin(); it != _diagnostics.cend(); ++it)
			_resultsPanel->setProblems(it.key(), it->items);
	}
	return _resultsPanel;
}

// ---- Dialogs ----

void Client::openProject()
{
	const QString current = npp::pathOf(npp::currentBuffer());
	const QString folder = QFileDialog::getExistingDirectory(npp::window(), tr("Open Folder as Project"),
		isFilePath(current) ? QFileInfo(current).path() : QString());
	if (!folder.isEmpty())
		openProject(folder);
}

void Client::editSettings()
{
	SettingsDialog dialog(_settings, npp::window());
	if (dialog.exec() != QDialog::Accepted)
		return;
	const auto serversOf = [](const Settings& settings)
	{
		QList<ServerConfig> servers;
		for (const ServerConfig& server : settings.servers)
			servers.append(settings.withFeatures(server));
		return servers;
	};
	const QList<ServerConfig> before = serversOf(_settings);
	const QStringList projects = _projects.roots();
	_settings = dialog.settings();
	_settings.projects = projects;
	saveSettings();

	for (HWND editor : npp::editors())
		clearDecorations(editor);
	for (const auto& [buffer, document] : _documents)
	{
		document->tokensVersion = -1;
		document->hintsVersion = -1;
		document->hasNewDiagnostics = true;
	}
	if (serversOf(_settings) != before)
		restartServers();
	else
		activateVisible();
}

}
