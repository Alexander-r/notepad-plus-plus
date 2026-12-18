// A running language server: its process, the JSON-RPC conversation with it and what it says it can do.

#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>

#include <functional>

#include "Protocol.h"
#include "Settings.h"

namespace lsp
{
	struct SemanticLegend
	{
		QStringList types;
		QStringList modifiers;
	};

	class LanguageServer : public QObject
	{
		Q_OBJECT

	public:
		// The error is empty when the request went well
		using ResponseHandler = std::function<void(const QJsonValue& result, const QString& error)>;

		LanguageServer(const ServerConfig& config, const QString& root, QObject* parent);
		~LanguageServer() override;

		const ServerConfig& config() const { return _config; }
		const QString& root() const { return _root; }
		QString name() const { return _config.name; }

		void start();
		bool isReady() const { return _isReady; }
		// Asks the server to end, as the protocol wants it, and leaves it at that. finishStopping() waits for it.
		void beginStopping();
		void finishStopping(int milliseconds);

		// Gives the ID of the request, or 0 if the server is not ready. The handler is called unless its context is gone.
		int request(const QString& method, const QJsonObject& params, QObject* context, const ResponseHandler& handler);
		void cancel(int id);
		void notify(const QString& method, const QJsonObject& params);
		void respond(const QJsonValue& id, const QJsonValue& result);
		// Handles what the server sends until it has answered, for the few places that cannot go on without
		bool waitForResponse(int id, int milliseconds);

		bool can(QStringView provider) const; // such as u"hoverProvider"
		QJsonValue capability(QStringView provider) const { return _capabilities[provider]; }
		PositionEncoding encoding() const { return _encoding; }
		const SemanticLegend& legend() const { return _legend; }
		int syncKind() const { return _syncKind; } // 0 for none, 1 for the whole text, 2 for changes
		bool savesWithText() const { return _savesWithText; }
		bool watches(const QString& path) const;
		// What the server says it is doing, such as "Loading packages 40%", or nothing
		QString progress() const;

	signals:
		void ready();
		void stopped(const QString& reason); // not after beginStopping()
		void notified(const QString& method, const QJsonValue& params);
		// For all but the requests that the server itself answers
		void requested(const QJsonValue& id, const QString& method, const QJsonValue& params);
		void progressed();
		void logged(const QString& text);

	private:
		struct Pending
		{
			QPointer<QObject> context;
			ResponseHandler handler;
		};

		void initialize();
		void finishInitialization(const QJsonObject& result);
		void readMessages();
		void handle(const QJsonObject& message);
		void handleRequest(const QJsonValue& id, const QString& method, const QJsonValue& params);
		void handleProgress(const QJsonValue& params);
		void send(QJsonObject message);
		void fail(const QString& reason);

		const ServerConfig _config;
		const QString _root;
		QProcess _process;
		MessageReader _reader;
		bool _isReady = false;
		bool _isStopping = false;
		bool _hasFailed = false;
		QHash<int, Pending> _pending;

		QJsonObject _capabilities;
		PositionEncoding _encoding = PositionEncoding::utf16;
		SemanticLegend _legend;
		int _syncKind = 0;
		bool _savesWithText = false;
		QHash<QString, QList<QRegularExpression>> _watchers; // by registration
		struct Progress
		{
			QString title;
			QString message;
			int percentage = -1;
		};
		QList<std::pair<QString, Progress>> _progress; // by token, in their order
		QByteArray _errorOutput;
	};
}
