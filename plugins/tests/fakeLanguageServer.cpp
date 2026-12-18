// A language server for languageClientTest, which says things that real ones rarely do, and checks the plugin: it
// writes every message it gets to fake.log, and each document as it has it to mirror-NAME, in the folder it is given.
// Its positions count UTF-16 units, worked out apart from the plugin's code.

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>

#include <cstdio>
#include <cstdlib>

namespace
{
	QString folder;
	QHash<QString, QString> documents; // by URI
	int lastId = 1000;

	void note(const QJsonObject& message)
	{
		QFile file(folder + QStringLiteral("/fake.log"));
		if (file.open(QIODevice::Append))
			file.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
	}

	void note(const QString& method, const QJsonValue& params)
	{
		note(QJsonObject{ { QStringLiteral("method"), method }, { QStringLiteral("params"), params } });
	}

	void send(QJsonObject message)
	{
		message[u"jsonrpc"] = QStringLiteral("2.0");
		const QByteArray content = QJsonDocument(message).toJson(QJsonDocument::Compact);
		// In pieces, with a header that the plugin does not need
		const QByteArray framed = "Content-Type: application/vscode-jsonrpc; charset=utf-8\r\nContent-Length: " + QByteArray::number(content.size()) + "\r\n\r\n" + content;
		std::fwrite(framed.constData(), 1, static_cast<size_t>(framed.size() / 2), stdout);
		std::fflush(stdout);
		std::fwrite(framed.constData() + framed.size() / 2, 1, static_cast<size_t>(framed.size() - framed.size() / 2), stdout);
		std::fflush(stdout);
	}

	void answer(const QJsonValue& id, const QJsonValue& result)
	{
		send({ { QStringLiteral("id"), id }, { QStringLiteral("result"), result } });
	}

	int ask(const QString& method, const QJsonValue& params)
	{
		send({ { QStringLiteral("id"), ++lastId }, { QStringLiteral("method"), method }, { QStringLiteral("params"), params } });
		return lastId;
	}

	qsizetype offsetOf(const QString& text, const QJsonValue& position)
	{
		qsizetype at = 0;
		for (int line = position[u"line"].toInt(); line > 0; --line)
		{
			while (at < text.size() && text[at] != u'\r' && text[at] != u'\n')
				++at;
			if (at >= text.size())
				return -1; // there is no such line
			at += (text[at] == u'\r' && at + 1 < text.size() && text[at + 1] == u'\n') ? 2 : 1;
		}
		return at + position[u"character"].toInt();
	}

	QJsonObject positionOf(const QString& text, qsizetype offset)
	{
		int line = 0;
		qsizetype start = 0;
		for (qsizetype i = 0; i < offset; ++i)
		{
			if (text[i] == u'\n' || (text[i] == u'\r' && (i + 1 >= text.size() || text[i + 1] != u'\n')))
			{
				++line;
				start = i + 1;
			}
		}
		return { { QStringLiteral("line"), line }, { QStringLiteral("character"), static_cast<int>(offset - start) } };
	}

	QJsonObject rangeOf(const QString& text, qsizetype start, qsizetype end)
	{
		return { { QStringLiteral("start"), positionOf(text, start) }, { QStringLiteral("end"), positionOf(text, end) } };
	}

	QJsonObject edit(const QJsonObject& range, const QString& newText)
	{
		return { { QStringLiteral("range"), range }, { QStringLiteral("newText"), newText } };
	}

	void writeMirror(const QString& uri)
	{
		QFile file(folder + QStringLiteral("/mirror-") + QFileInfo(QUrl(uri).path()).fileName());
		if (file.open(QIODevice::WriteOnly))
			file.write(documents[uri].toUtf8());
	}

	QString wordAt(const QString& text, qsizetype at)
	{
		qsizetype start = at;
		while (start > 0 && text[start - 1].isLetterOrNumber())
			--start;
		qsizetype end = at;
		while (end < text.size() && text[end].isLetterOrNumber())
			++end;
		return text.mid(start, end - start);
	}

	void handle(const QJsonObject& message)
	{
		note(message);
		const QJsonValue id = message[u"id"];
		const QString method = message[u"method"].toString();
		const QJsonValue params = message[u"params"];
		const QString uri = params[u"textDocument"][u"uri"].toString();
		const QString text = documents.value(uri);
		const qsizetype at = offsetOf(text, params[u"position"]);

		static int configurationRequest = 0;
		static int editRequest = 0;
		if (method.isEmpty()) // an answer
		{
			if (id.toInt() == configurationRequest)
				note(QStringLiteral("fake/configuration"), message[u"result"]);
			else if (id.toInt() == editRequest)
				note(QStringLiteral("fake/applied"), message[u"result"]);
		}
		else if (method == u"initialize")
		{
			const QByteArray capabilities = R"({ "textDocumentSync": { "openClose": true, "change": 2, "save": true }, "hoverProvider": true,
				"completionProvider": { "triggerCharacters": ["."], "resolveProvider": true }, "documentFormattingProvider": true,
				"definitionProvider": true, "renameProvider": true, "documentHighlightProvider": true, "inlayHintProvider": true, "signatureHelpProvider": { "triggerCharacters": ["("] }, "codeActionProvider": { "resolveProvider": true }, "executeCommandProvider": { "commands": ["fake.command"] } })";
			answer(id, QJsonObject{ { QStringLiteral("capabilities"), QJsonDocument::fromJson(capabilities).object() } });
		}
		else if (method == u"initialized")
		{
			configurationRequest = ask(QStringLiteral("workspace/configuration"), QJsonObject{ { QStringLiteral("items"), QJsonArray{
				QJsonObject{ { QStringLiteral("section"), QStringLiteral("fake") } }, QJsonObject{ { QStringLiteral("section"), QStringLiteral("fake.depth") } },
				QJsonObject{ { QStringLiteral("section"), QStringLiteral("other.thing") } } } } });
			ask(QStringLiteral("client/registerCapability"), QJsonDocument::fromJson(R"({ "registrations": [ { "id": "w", "method": "workspace/didChangeWatchedFiles",
				"registerOptions": { "watchers": [ { "globPattern": "**/*.{fake,other}" } ] } } ] })").object());
			ask(QStringLiteral("fake/unknownRequest"), QJsonObject());
		}
		else if (method == u"textDocument/didOpen")
		{
			documents[uri] = params[u"textDocument"][u"text"].toString();
			writeMirror(uri);
		}
		else if (method == u"textDocument/didChange")
		{
			const QJsonArray changes = params[u"contentChanges"].toArray();
			for (const QJsonValue& change : changes)
			{
				QString& document = documents[uri];
				const qsizetype start = offsetOf(document, change[u"range"][u"start"]);
				const qsizetype end = offsetOf(document, change[u"range"][u"end"]);
				if (start < 0 || end < start || end > document.size())
					std::abort();
				document.replace(start, end - start, change[u"text"].toString());
			}
			writeMirror(uri);
		}
		else if (method == u"textDocument/didClose")
			documents.remove(uri);
		else if (method == u"textDocument/hover")
		{
			if (at >= 0 && wordAt(text, std::min(at, text.size())) == u"crash")
				std::abort();
			answer(id, QJsonObject{ { QStringLiteral("contents"), QStringLiteral("hover") } });
		}
		else if (method == u"textDocument/definition")
		{
			// The first place of the word, as a link
			const QString word = wordAt(text, at);
			const qsizetype found = text.indexOf(word);
			answer(id, QJsonArray{ QJsonObject{ { QStringLiteral("targetUri"), uri }, { QStringLiteral("targetRange"), rangeOf(text, 0, text.size()) },
				{ QStringLiteral("targetSelectionRange"), rangeOf(text, found, found + word.size()) } } });
		}
		else if (method == u"textDocument/inlayHint")
		{
			// The name of the parameter in each "call(", and the type behind each "var x"
			QJsonArray hints;
			for (qsizetype i = text.indexOf(u"call("); i >= 0; i = text.indexOf(u"call(", i + 1))
				hints.append(QJsonObject{ { QStringLiteral("position"), positionOf(text, i + 5) }, { QStringLiteral("label"), QStringLiteral("count:") }, { QStringLiteral("kind"), 2 } });
			for (qsizetype i = text.indexOf(u"var x"); i >= 0; i = text.indexOf(u"var x", i + 1))
				hints.append(QJsonObject{ { QStringLiteral("position"), positionOf(text, i + 5) }, { QStringLiteral("label"), QJsonArray{ QJsonObject{ { QStringLiteral("value"), QStringLiteral(": ") } },
					QJsonObject{ { QStringLiteral("value"), QStringLiteral("int") } } } }, { QStringLiteral("kind"), 1 } });
			answer(id, hints);
		}
		else if (method == u"textDocument/documentHighlight")
		{
			QJsonArray highlights;
			const QString word = wordAt(text, at);
			for (qsizetype found = word.isEmpty() ? -1 : text.indexOf(word); found >= 0; found = text.indexOf(word, found + 1))
				highlights.append(QJsonObject{ { QStringLiteral("range"), rangeOf(text, found, found + word.size()) } });
			answer(id, highlights);
		}
		else if (method == u"textDocument/signatureHelp")
		{
			const bool isInCall = text.left(at).lastIndexOf(u'(') > text.left(at).lastIndexOf(u')');
			answer(id, isInCall ? QJsonDocument::fromJson(R"json({ "signatures": [ { "label": "call(one, two)", "parameters": [ { "label": "one" }, { "label": [10, 13] } ] } ],
				"activeSignature": 0, "activeParameter": 1 })json").object() : QJsonValue());
		}
		else if (method == u"textDocument/completion")
		{
			qsizetype start = at;
			while (start > 0 && text[start - 1].isLetterOrNumber())
				--start;
			const QJsonObject range = rangeOf(text, start, at);
			const QJsonObject value{ { QStringLiteral("label"), QStringLiteral("value") }, { QStringLiteral("kind"), 3 }, { QStringLiteral("sortText"), QStringLiteral("2") },
				{ QStringLiteral("labelDetails"), QJsonObject{ { QStringLiteral("detail"), QStringLiteral("(int a, int b)") } } }, { QStringLiteral("insertTextFormat"), 2 },
				{ QStringLiteral("textEdit"), edit(range, QStringLiteral("value(${1:a}, ${2:b}) {\n\t$0\n}")) },
				{ QStringLiteral("additionalTextEdits"), QJsonArray{ edit(rangeOf(text, 0, 0), QStringLiteral("use value;\n")) } } };
			const QJsonObject valid{ { QStringLiteral("label"), QStringLiteral("valid") }, { QStringLiteral("sortText"), QStringLiteral("3") } };
			const QJsonObject interval{ { QStringLiteral("label"), QStringLiteral("interval") }, { QStringLiteral("sortText"), QStringLiteral("1") } };
			const QJsonObject other{ { QStringLiteral("label"), QStringLiteral("other") }, { QStringLiteral("sortText"), QStringLiteral("0") } };
			answer(id, QJsonObject{ { QStringLiteral("isIncomplete"), false }, { QStringLiteral("items"), QJsonArray{ interval, value, valid, other } } });
		}
		else if (method == u"completionItem/resolve")
		{
			QJsonObject item = params.toObject();
			item[u"documentation"] = QJsonObject{ { QStringLiteral("kind"), QStringLiteral("markdown") },
				{ QStringLiteral("value"), QStringLiteral("The *documentation* of ") + item[u"label"].toString() } };
			answer(id, item);
		}
		else if (method == u"textDocument/formatting")
		{
			QJsonArray edits{ edit(rangeOf(text, 0, 0), QStringLiteral("// formatted\n")), edit(rangeOf(text, 0, 0), QStringLiteral("// twice\n")) };
			static const QRegularExpression spaces(QStringLiteral("  "));
			for (auto it = spaces.globalMatch(text); it.hasNext();)
			{
				const QRegularExpressionMatch match = it.next();
				edits.prepend(edit(rangeOf(text, match.capturedStart(), match.capturedEnd()), QStringLiteral(" "))); // in no order
			}
			answer(id, edits);
		}
		else if (method == u"textDocument/rename")
		{
			// In the document and in the file beside it, which is read from disk
			QJsonObject changes;
			const QString otherUri = uri.section(u'/', 0, -2) + QStringLiteral("/other.fake");
			QFile other(QUrl(otherUri).toLocalFile());
			const QString otherText = other.open(QIODevice::ReadOnly) ? QString::fromUtf8(other.readAll()) : QString();
			const QString word = wordAt(text, at);
			for (const auto& [changed, content] : { std::pair(uri, text), std::pair(otherUri, otherText) })
			{
				QJsonArray edits;
				for (qsizetype found = content.indexOf(word); found >= 0; found = content.indexOf(word, found + 1))
					edits.append(edit(rangeOf(content, found, found + word.size()), params[u"newName"].toString()));
				changes[changed] = edits;
			}
			answer(id, QJsonObject{ { QStringLiteral("changes"), changes } });
		}
		else if (method == u"textDocument/codeAction")
		{
			answer(id, QJsonDocument::fromJson(R"([ { "title": "Not now", "kind": "refactor", "disabled": { "reason": "because" } },
				{ "title": "Refactor", "kind": "refactor" }, { "title": "Preferred fix", "kind": "quickfix", "isPreferred": true, "data": 7 } ])").array());
		}
		else if (method == u"codeAction/resolve")
		{
			QJsonObject action = params.toObject();
			const QString changed = documents.keys().value(0);
			action[u"edit"] = QJsonObject{ { QStringLiteral("changes"), QJsonObject{ { changed, QJsonArray{ edit(rangeOf(documents[changed], 0, 0), QStringLiteral("resolved ")) } } } } };
			action[u"command"] = QJsonObject{ { QStringLiteral("title"), QStringLiteral("x") }, { QStringLiteral("command"), QStringLiteral("fake.command") },
				{ QStringLiteral("arguments"), QJsonArray{ changed } } };
			answer(id, action);
		}
		else if (method == u"workspace/executeCommand")
		{
			const QString changed = params[u"arguments"][0].toString();
			editRequest = ask(QStringLiteral("workspace/applyEdit"), QJsonObject{ { QStringLiteral("edit"), QJsonObject{ { QStringLiteral("changes"),
				QJsonObject{ { changed, QJsonArray{ edit(rangeOf(documents[changed], 0, 0), QStringLiteral("commanded ")) } } } } } } });
			answer(id, QJsonValue());
		}
		else if (method == u"shutdown")
			answer(id, QJsonValue());
		else if (method == u"exit")
			std::exit(0);
		else if (message.contains(u"id"))
			send({ { QStringLiteral("id"), id }, { QStringLiteral("error"), QJsonObject{ { QStringLiteral("code"), -32601 }, { QStringLiteral("message"), QStringLiteral("no such method") } } } });
	}
}

int main(int argc, char* argv[])
{
	QCoreApplication app(argc, argv);
	folder = app.arguments().value(1);
	std::fputs("a line that is no message\n", stdout);

	for (;;)
	{
		qsizetype length = 0;
		char line[4096];
		while (std::fgets(line, sizeof(line), stdin) && line[0] != '\r')
		{
			const QByteArray header(line);
			if (header.startsWith("Content-Length: "))
				length = header.mid(16).trimmed().toLongLong();
		}
		if (std::feof(stdin))
			return 0;
		QByteArray content(length, '\0');
		if (std::fread(content.data(), 1, static_cast<size_t>(length), stdin) != static_cast<size_t>(length))
			return 1;
		handle(QJsonDocument::fromJson(content).object());
	}
}
