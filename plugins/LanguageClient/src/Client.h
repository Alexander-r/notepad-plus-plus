// The heart of the plugin: which server each document has, what both know of the text, and the features between them.

#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <map>
#include <memory>

#include "Completion.h"
#include "DocumentText.h"
#include "LanguageServer.h"
#include "Locator.h"
#include "Npp.h"
#include "Panels.h"
#include "Popups.h"
#include "Projects.h"
#include "Settings.h"

class QMenu;
class QToolButton;

namespace lsp
{
	struct TokenSpan
	{
		Position start;
		int length = 0;
		QRgb color = 0;
	};

	struct InlineHint
	{
		Position position;
		QByteArray text;
		bool isType = false; // of what is before it, and else the name of a parameter or such for what follows
	};

	// A document that was shown since the start
	struct Document
	{
		npp::BufferId buffer = 0;
		QString path;
		QString languageId;
		QPointer<LanguageServer> server;
		bool isOpen = false; // at the server
		bool isTooLarge = false;
		DocumentText text; // as the server has it
		int version = 0;

		QJsonArray symbols;
		int symbolsVersion = -1;
		int symbolsRequest = 0;
		QList<TokenSpan> tokens;
		int tokensVersion = -1;
		int tokensRequest = 0;
		QList<InlineHint> hints;
		int hintsVersion = -1;
		int hintsRequest = 0;
		// What the editor does not show yet, as it did not show the document when it came
		bool hasNewTokens = false;
		bool hasNewDiagnostics = false;
	};

	class Client : public QObject
	{
		Q_OBJECT

	public:
		using CommandIds = std::function<int(int index)>;

		// The indexes of the menu commands that show the panels, which Notepad++ runs to bring them back
		Client(int projectCommand, int outlineCommand, int resultsCommand, const CommandIds& commandIds);
		~Client() override;

		void start(); // once Notepad++ is ready
		void shutdown();
		void handleNotification(const SCNotification& notification);

		// ---- The commands of the menu ----
		void openProject();
		void openProject(const QString& folder);
		void closeProject(); // that of the document, or else the last one
		void closeProject(const QString& root);
		void locate(const QString& prefix);
		void goToDefinition() { goTo(QStringLiteral("definition"), tr("definition")); }
		void goToDeclaration() { goTo(QStringLiteral("declaration"), tr("declaration")); }
		void goToTypeDefinition() { goTo(QStringLiteral("typeDefinition"), tr("type definition")); }
		void goToImplementation() { goTo(QStringLiteral("implementation"), tr("implementation")); }
		void goBack() { goInHistory(_back, _forward); }
		void goForward() { goInHistory(_forward, _back); }
		void complete();
		void showSignature();
		void showHoverAtCaret();
		void findReferences();
		void renameSymbol();
		void showCodeActions();
		void formatDocument();
		void formatSelection();
		void showCallHierarchy();
		void showTypeHierarchy();
		void toggleProjectPanel() { togglePanel(projectPanel()); }
		void toggleOutlinePanel() { togglePanel(outlinePanel()); }
		void toggleResultsPanel() { togglePanel(resultsPanel()); }
		void restartServers();
		void editSettings();

		// ---- For the parts of the plugin ----
		const Settings& settings() const { return _settings; }
		// The document that an editor shows, with the server's text brought up to date, or null without a ready server
		Document* syncedDocument(HWND editor);
		Document* documentOf(npp::BufferId buffer);
		// Asks about the document. The handler only gets an answer about the text as it still is, if it must be so.
		enum class Freshness { any, sameText };
		using DocumentHandler = std::function<void(Document& document, const QJsonValue& result, const QString& error)>;
		int request(Document& document, const QString& method, QJsonObject params, Freshness freshness, const DocumentHandler& handler);
		QJsonObject positionParams(const Document& document, qsizetype offset) const;
		bool hasServer(const QString& path); // for other plugins
		// Says something short at the caret
		void tell(const QString& text);

	protected:
		bool eventFilter(QObject* watched, QEvent* event) override;

	private:
		struct Place
		{
			QString path;
			qsizetype offset = 0;
		};

		struct FileEdits
		{
			QString path;
			QList<TextEdit> edits;
			std::optional<int> version;
		};

		// ---- Servers and documents (Client.cpp) ----
		LanguageServer* serverFor(const QString& path, const QString& languageId);
		LanguageServer* knownServer(const QString& path);
		LanguageServer* startServer(const ServerConfig& config, const QString& root);
		void handleServerStopped(LanguageServer* server, const QString& reason);
		void retire(LanguageServer* server);
		void retireUnused();
		void startForProject(const QString& root);
		void handleServerNotification(LanguageServer* server, const QString& method, const QJsonValue& params);
		void handleServerRequest(LanguageServer* server, const QJsonValue& id, const QString& method, const QJsonValue& params);
		void tellFilesChanged(const QStringList& created, const QStringList& changed, const QStringList& deleted);
		void assignServers(); // again, after the projects or settings have changed
		Document* activate(npp::BufferId buffer); // the document has come into view
		void activateVisible();
		bool sync(Document& document);
		void closeAtServer(Document& document);
		void syncVisible();
		void refresh(Document& document); // what depends on its text
		void updateStatus();
		void log(const QString& text);
		void saveSettings();
		QString settingsPath() const;

		// ---- What the editors show (Decorations.cpp) ----
		void setUpDecorations();
		void requestTokens(Document& document);
		void requestSymbols(Document& document);
		void requestHints(Document& document);
		void showHints(const Document& document); // in each editor that shows it
		void highlightSymbol();
		void setDiagnostics(LanguageServer* server, const QJsonValue& params);
		void showTokens(HWND editor, Document& document);
		void showDiagnostics(HWND editor, Document& document);
		void showOutline();
		void clearDecorations(HWND editor);
		// In both, as they tell Notepad++ of every mark otherwise
		void withoutNotifications(const std::function<void()>& mark);
		QJsonArray diagnosticsAt(const Document& document, const Range& range) const;

		// ---- Navigation, search and changes (Features.cpp) ----
		void goTo(const QString& kind, const QString& name);
		void goTo(const Location& location, LanguageServer* server);
		void goInHistory(QList<Place>& from, QList<Place>& to);
		Place currentPlace() const;
		QList<std::pair<Location, QString>> withLines(const QList<Location>& locations) const;
		void showReferences(const QString& title, const QList<Location>& locations);
		void showHierarchy(ResultsPanel::Tab tab, const QString& prepare, const QList<HierarchyDirection>& directions, const QString& nothing);
		void search(Locator::Mode mode, const QString& text);
		void choose(const LocatorEntry& entry);
		void rename(npp::BufferId buffer, qsizetype offset, const QString& oldName);
		void runCodeAction(LanguageServer* server, const QJsonObject& action);
		void format(bool isSelection);
		void formatBeforeSave(npp::BufferId buffer);
		QJsonObject formattingOptions(HWND editor) const;
		bool applyWorkspaceEdit(LanguageServer* server, const QJsonValue& edit, bool asksFirst, QString* error = nullptr);
		bool applyToOpenDocument(LanguageServer* server, npp::BufferId buffer, const FileEdits& change, QString* error);
		bool applyToFile(LanguageServer* server, const FileEdits& change, QString* error);

		// ---- Tooltips and hints (Tooltips.cpp) ----
		void showHover(HWND editor, qsizetype offset, bool isMouse);
		void requestSignature(bool isRetrigger, const QString& character);
		void showSignatures(const QJsonValue& help);
		void hideHover();
		bool isOverHover(const QPoint& global) const;

		// ---- Events (Events.cpp) ----
		void handleCharacter(HWND editor, int character);
		void handleSelection(HWND editor);
		bool handleKey(HWND editor, QKeyEvent* event);
		void extendContextMenu(QMenu* menu);
		void togglePanel(Panel* panel) { panel->setShown(!panel->isShown()); }
		ProjectPanel* projectPanel();
		OutlinePanel* outlinePanel();
		ResultsPanel* resultsPanel();

		const int _projectCommand;
		const int _outlineCommand;
		const int _resultsCommand;
		const CommandIds _commandIds;
		bool _isStarted = false;

		Settings _settings;
		Projects _projects;
		QList<LanguageServer*> _servers;
		QList<LanguageServer*> _retired;
		QHash<QString, QList<qint64>> _crashes; // the times of them, by server and root
		QStringList _failed; // servers and roots that are not tried again by themselves
		QHash<QString, QPointer<LanguageServer>> _origins; // of files outside of any project: the server that led there
		std::map<npp::BufferId, std::unique_ptr<Document>> _documents;
		struct Diagnostics
		{
			QPointer<LanguageServer> server;
			QJsonArray items;
		};
		QHash<QString, Diagnostics> _diagnostics; // by path

		// The panels belong to Notepad++ and outlive this
		QPointer<ProjectPanel> _projectPanel;
		QPointer<OutlinePanel> _outlinePanel;
		QPointer<ResultsPanel> _resultsPanel;
		QPointer<Locator> _locator;
		QPointer<QToolButton> _status;
		QStringList _log; // until the panel is there

		CompletionController _completion;
		InfoPopup _hover{ QStringLiteral("lspHover") };
		InfoPopup _signature{ QStringLiteral("lspSignature") };
		QRect _hoverAnchor;
		QTimer _hoverHideTimer;
		int _hoverRequest = 0;
		int _signatureRequest = 0;
		QJsonValue _signatureHelp;
		int _signatureIndex = 0;
		QRect _signatureAnchor;

		int _firstIndicator = -1;
		QTimer _syncTimer;
		QTimer _highlightTimer;
		QTimer _signatureTimer;
		QTimer _unusedTimer;
		QTimer _statusTimer;
		QTimer _rescanTimer;
		QElapsedTimer _lastRescan;
		int _highlightRequest = 0;
		QList<std::pair<QPointer<LanguageServer>, int>> _symbolSearches;
		QList<LocatorEntry> _symbolsFound;
		bool _isTextModified = false; // since the last update of the editor
		bool _isContextMenuExpected = false;

		QList<Place> _back;
		QList<Place> _forward;
	};
}
