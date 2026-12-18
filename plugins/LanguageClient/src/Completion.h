// Completion at the caret: the list, putting an item in, and the caret's way through a snippet's stops.

#pragma once

#include <QObject>
#include <QPointer>
#include <QTimer>

#include "LanguageServer.h"
#include "Npp.h"
#include "Popups.h"
#include "Snippet.h"

class QKeyEvent;

namespace lsp
{
	class Client;

	class CompletionController : public QObject
	{
		Q_OBJECT

	public:
		explicit CompletionController(Client& client);

		// By the letters of a name, by the user's command, by a character such as ".", and by more letters for a list that was cut off
		enum Trigger { typed, invoked, character, incomplete };
		void request(HWND editor, Trigger trigger, const QString& text = QString());
		void handleCharacter(HWND editor, const QString& text);
		void handleCaret(HWND editor); // it has moved, or the text has changed
		void handleModification(HWND editor, qsizetype position, qsizetype inserted, qsizetype deleted);
		bool handleKey(HWND editor, const QKeyEvent* event, bool isPress); // true when the key is for the list or the snippet
		bool isShown() const { return _popup.isVisible(); }
		void close();

	signals:
		void callInserted(); // something with an argument list to fill in

	private:
		void setItems(const QJsonValue& result);
		void filter();
		void accept();
		void insert(const CompletionItem& item);
		void showDocumentation();
		bool goToStop(int step);
		void endSnippet() { _stops.clear(); }

		Client& _client;
		CompletionPopup _popup;
		InfoPopup _documentation{ QStringLiteral("lspCompletionDocumentation") };
		QTimer _documentationTimer;

		HWND _editor = nullptr;
		npp::BufferId _buffer = 0;
		int _request = 0;
		QPointer<LanguageServer> _requestServer;
		Trigger _trigger = invoked;
		qsizetype _caret = 0; // where the list was asked for
		qsizetype _wordStart = 0;
		DocumentText _text; // at that time
		QList<CompletionItem> _items;
		bool _isIncomplete = false;

		struct Stop
		{
			qsizetype start = 0;
			qsizetype end = 0;
		};
		QList<Stop> _stops;
		int _stop = 0;
		HWND _snippetEditor = nullptr;
		npp::BufferId _snippetBuffer = 0;
	};
}
