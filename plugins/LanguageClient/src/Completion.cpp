#include "Completion.h"

#include <QJsonArray>
#include <QKeyEvent>

#include <algorithm>

#include "Client.h"

namespace lsp
{

namespace
{
	QString documentationOf(const QJsonObject& json)
	{
		QString markdown;
		const QString detail = json[u"detail"].toString();
		if (!detail.isEmpty())
			markdown = QStringLiteral("```\n%1\n```\n\n").arg(detail);
		const QJsonValue documentation = json[u"documentation"];
		return markdown + (documentation.isString() ? escapeMarkdown(documentation.toString()) : markdownFrom(documentation));
	}

	bool startsWithWord(const QString& text)
	{
		return !text.isEmpty() && (text[0].isLetterOrNumber() || text[0] == u'_');
	}
}

CompletionController::CompletionController(Client& client) : _client(client)
{
	_documentationTimer.setSingleShot(true);
	_documentationTimer.setInterval(150);
	connect(&_documentationTimer, &QTimer::timeout, this, &CompletionController::showDocumentation);
	connect(&_popup, &CompletionPopup::currentChanged, this, [this]() { _documentationTimer.start(); });
	connect(&_popup, &CompletionPopup::accepted, this, &CompletionController::accept);
}

void CompletionController::close()
{
	_popup.hide();
	_documentation.hide();
	_documentationTimer.stop();
	_items.clear();
	if (_request)
	{
		if (_requestServer)
			_requestServer->cancel(_request);
		_request = 0;
	}
}

void CompletionController::request(HWND editor, Trigger trigger, const QString& text)
{
	Document* document = _client.syncedDocument(editor);
	if (!document || !document->server->can(u"completionProvider") || npp::sci(editor, SCI_GETSELECTIONS) > 1 || npp::sci(editor, SCI_GETREADONLY))
		return;
	if (_request && _requestServer)
		_requestServer->cancel(_request);
	_requestServer = document->server;

	const npp::BufferId buffer = document->buffer;
	const qsizetype caret = npp::caretOf(editor);
	QJsonObject context{ { QStringLiteral("triggerKind"), (trigger == typed) ? static_cast<int>(invoked) : static_cast<int>(trigger) } };
	if (trigger == character)
		context[u"triggerCharacter"] = text;
	QJsonObject params = _client.positionParams(*document, caret);
	params[u"context"] = context;

	_request = _client.request(*document, QStringLiteral("textDocument/completion"), params, Client::Freshness::any,
		[this, editor, buffer, caret, trigger, asked = document->text](Document&, const QJsonValue& result, const QString& error)
	{
		_request = 0;
		if (npp::bufferOf(editor) != buffer)
			return;
		_editor = editor;
		_buffer = buffer;
		_caret = caret;
		_trigger = trigger;
		_text = asked;
		// The text before the caret is as it was, or the list is closed by filter()
		_wordStart = npp::wordStart(editor, caret);
		setItems(result);
		if (_items.isEmpty() && trigger == invoked)
			_client.tell(error.isEmpty() ? tr("No completions.") : error);
		filter();
	});
}

void CompletionController::setItems(const QJsonValue& result)
{
	_items.clear();
	_isIncomplete = result[u"isIncomplete"].toBool();
	const QJsonValue defaultRange = result[u"itemDefaults"][u"editRange"];
	const QJsonValue defaultFormat = result[u"itemDefaults"][u"insertTextFormat"];
	const QJsonArray array = result.isArray() ? result.toArray() : result[u"items"].toArray();
	_items.reserve(array.size());
	for (const QJsonValue& value : array)
	{
		CompletionItem item;
		item.json = value.toObject();
		if (!defaultRange.isUndefined() && !item.json.contains(u"textEdit"))
		{
			const QString text = item.json.contains(u"textEditText") ? item.json[u"textEditText"].toString() : item.json[u"label"].toString();
			QJsonObject edit{ { QStringLiteral("newText"), text } };
			if (defaultRange.toObject().contains(u"insert"))
			{
				edit[u"insert"] = defaultRange[u"insert"];
				edit[u"replace"] = defaultRange[u"replace"];
			}
			else
				edit[u"range"] = defaultRange;
			item.json[u"textEdit"] = edit;
		}
		if (!defaultFormat.isUndefined() && !item.json.contains(u"insertTextFormat"))
			item.json[u"insertTextFormat"] = defaultFormat;

		const QString label = item.json[u"label"].toString();
		const QJsonValue labelDetails = item.json[u"labelDetails"];
		item.label = (label + labelDetails[u"detail"].toString()).trimmed();
		item.detail = labelDetails[u"description"].toString();
		if (item.detail.isEmpty())
			item.detail = item.json[u"detail"].toString().section(u'\n', 0, 0);
		item.filterText = item.json.contains(u"filterText") ? item.json[u"filterText"].toString() : label.trimmed();
		item.sortText = item.json.contains(u"sortText") ? item.json[u"sortText"].toString() : label;
		item.kind = item.json[u"kind"].toInt();
		item.isDeprecated = item.json[u"deprecated"].toBool() || item.json[u"tags"].toArray().contains(1);
		_items.append(item);
	}
}

void CompletionController::filter()
{
	if (_items.isEmpty() || !_editor)
	{
		close();
		return;
	}
	const qsizetype caret = npp::caretOf(_editor);
	const DocumentText text = npp::textOf(_editor);
	if (npp::bufferOf(_editor) != _buffer || caret < _wordStart || npp::wordEnd(_editor, _wordStart) < caret
		|| QByteArrayView(text.bytes()).first(std::min(_wordStart, text.bytes().size())) != QByteArrayView(_text.bytes()).first(std::min(_wordStart, _text.bytes().size())))
	{
		close();
		return;
	}

	const PositionEncoding encoding = [this]()
	{
		const Document* document = _client.documentOf(_buffer);
		return (document && document->server) ? document->server->encoding() : PositionEncoding::utf16;
	}();
	const QString word = text.text(_wordStart, caret);
	QList<CompletionItem> fitting;
	for (const CompletionItem& item : std::as_const(_items))
	{
		int score = fuzzyScore(word, item.filterText);
		if (score < 0 || !startsWithWord(item.filterText))
		{
			// Such as an #include, whose name starts before the word
			const QJsonValue edit = item.json[u"textEdit"];
			const QJsonValue range = edit[edit.toObject().contains(u"insert") ? u"insert" : u"range"];
			const qsizetype start = range.isObject() ? _text.offset(rangeFrom(range).start, encoding) : _wordStart;
			if (start < _wordStart)
				score = std::max(score, fuzzyScore(text.text(start, caret), item.filterText));
		}
		if (score < 0)
			continue;
		fitting.append(item);
		fitting.last().score = (score >= 1000) ? 1 : 0; // names that begin with it come first, else the server knows better
	}
	// What is there to the last letter needs no list, unless it was asked for
	if (fitting.isEmpty() || (fitting.size() == 1 && _trigger != invoked && fitting[0].filterText == word && !fitting[0].label.contains(u'(')))
	{
		_popup.hide();
		_documentation.hide();
		return;
	}
	std::stable_sort(fitting.begin(), fitting.end(), [](const CompletionItem& a, const CompletionItem& b)
	{
		return (a.score != b.score) ? a.score > b.score : a.sortText < b.sortText;
	});
	_popup.showItems(_editor, fitting, npp::caretRect(_editor, _wordStart));
	_documentationTimer.start();
}

void CompletionController::handleCharacter(HWND editor, const QString& text)
{
	const Document* document = _client.documentOf(npp::bufferOf(editor));
	if (!document || !document->server || text.isEmpty())
		return;

	const bool isWordCharacter = text[0].isLetterOrNumber() || text[0] == u'_';
	if (!isWordCharacter)
	{
		close();
		if (document->server->capability(u"completionProvider")[u"triggerCharacters"].toArray().contains(text))
			request(editor, character, text);
		return;
	}

	if (_popup.isVisible() || !_items.isEmpty())
	{
		filter();
		if (_isIncomplete && !_items.isEmpty())
			request(editor, incomplete);
		if (!_items.isEmpty())
			return;
	}
	const qsizetype caret = npp::caretOf(editor);
	const qsizetype start = npp::wordStart(editor, caret);
	const bool isNumber = npp::sci(editor, SCI_GETCHARAT, static_cast<WPARAM>(start)) >= '0' && npp::sci(editor, SCI_GETCHARAT, static_cast<WPARAM>(start)) <= '9';
	if (!_request && !isNumber && npp::textOf(editor).text(start, caret).size() >= _client.settings().completionLength)
		request(editor, typed);
}

void CompletionController::handleCaret(HWND editor)
{
	if (_popup.isVisible() && editor == _editor)
		filter();
	if (!_stops.isEmpty() && editor == _snippetEditor)
	{
		const qsizetype caret = npp::caretOf(editor);
		const auto [first, last] = std::minmax_element(_stops.cbegin(), _stops.cend(), [](const Stop& a, const Stop& b) { return a.start < b.start; });
		if (caret < first->start || caret > std::max(last->end, first->end) || npp::bufferOf(editor) != _snippetBuffer)
			endSnippet();
	}
}

void CompletionController::showDocumentation()
{
	const CompletionItem* item = _popup.isVisible() ? _popup.current() : nullptr;
	if (!item)
	{
		_documentation.hide();
		return;
	}

	Document* document = _client.documentOf(_buffer);
	if (document && document->server && !item->json.contains(u"documentation") && !item->json.contains(u"isResolved")
		&& document->server->capability(u"completionProvider")[u"resolveProvider"].toBool())
	{
		const QString label = item->label;
		const int row = _popup.currentRow();
		document->server->request(QStringLiteral("completionItem/resolve"), item->json, this, [this, row, label](const QJsonValue& result, const QString&)
		{
			const QList<CompletionItem>& items = _popup.model()->items();
			if (!_popup.isVisible() || row >= items.size() || items[row].label != label)
				return;
			QJsonObject json = items[row].json;
			for (const QString& key : { QStringLiteral("documentation"), QStringLiteral("detail"), QStringLiteral("additionalTextEdits") })
			{
				if (result.toObject().contains(key))
					json[key] = result[key];
			}
			json[u"isResolved"] = true;
			_popup.model()->setJson(row, json);
			if (_popup.currentRow() == row)
				showDocumentation();
		});
		return;
	}

	const QString markdown = documentationOf(item->json);
	if (markdown.trimmed().isEmpty())
		_documentation.hide();
	else
		_documentation.showBeside(_editor, markdown, _popup.geometry());
}

void CompletionController::accept()
{
	const CompletionItem* current = _popup.isVisible() ? _popup.current() : nullptr;
	if (!current)
		return;
	const CompletionItem item = *current;
	_popup.hide();
	insert(item);
	close();
}

void CompletionController::insert(const CompletionItem& item)
{
	const Document* document = _client.documentOf(_buffer);
	if (!document || !document->server || npp::bufferOf(_editor) != _buffer)
		return;
	const PositionEncoding encoding = document->server->encoding();
	const qsizetype caret = npp::caretOf(_editor);

	qsizetype start = _wordStart;
	qsizetype end = caret;
	qsizetype askedEnd = _caret; // before what was typed since
	QString text = item.json.contains(u"insertText") ? item.json[u"insertText"].toString() : item.json[u"label"].toString();
	const QJsonValue edit = item.json[u"textEdit"];
	if (edit.isObject())
	{
		const Range range = rangeFrom(edit[edit.toObject().contains(u"insert") ? u"insert" : u"range"]);
		text = edit[u"newText"].toString();
		start = _text.offset(range.start, encoding);
		askedEnd = std::max(_text.offset(range.end, encoding), start);
		end = std::max(start, askedEnd + caret - _caret);
	}

	const DocumentText now = npp::textOf(_editor);
	const bool isSnippet = item.json[u"insertTextFormat"].toInt() == 2;
	if (isSnippet && text.contains(u'\n'))
	{
		// The lines after the first are written as if the first was not indented
		const LRESULT line = npp::sci(_editor, SCI_LINEFROMPOSITION, static_cast<WPARAM>(start));
		const QString before = now.line(static_cast<int>(line));
		qsizetype indented = 0;
		while (indented < before.size() && before[indented].isSpace())
			++indented;
		if (!npp::sci(_editor, SCI_GETUSETABS))
			text.replace(u'\t', QString(static_cast<qsizetype>(npp::sci(_editor, SCI_GETTABWIDTH)), u' '));
		text.replace(u'\n', u'\n' + before.left(indented));
	}
	Snippet snippet = isSnippet ? parseSnippet(text) : Snippet{ text, {} };

	// No second argument list before the one that is there
	const qsizetype parenthesis = snippet.text.indexOf(u'(');
	if (parenthesis > 0 && snippet.text.endsWith(u')') && npp::sci(_editor, SCI_GETCHARAT, static_cast<WPARAM>(end)) == '(')
	{
		snippet.text.truncate(parenthesis);
		snippet.stops.clear();
	}

	const QByteArray bytes = now.encoded(snippet.text);
	QList<Stop> stops;
	for (const SnippetStop& stop : std::as_const(snippet.stops))
	{
		const qsizetype at = start + now.encoded(snippet.text.left(stop.start)).size();
		stops.append({ at, at + now.encoded(snippet.text.mid(stop.start, stop.length)).size() });
	}
	const bool hasEnd = !snippet.stops.isEmpty() && snippet.stops.last().number == 0;
	if (!hasEnd)
		stops.append({ start + bytes.size(), start + bytes.size() });

	npp::sci(_editor, SCI_BEGINUNDOACTION);
	endSnippet();
	npp::sci(_editor, SCI_SETTARGETRANGE, static_cast<WPARAM>(start), end);
	npp::sci(_editor, SCI_REPLACETARGET, static_cast<WPARAM>(bytes.size()), reinterpret_cast<LPARAM>(bytes.constData()));
	npp::sci(_editor, SCI_SETSEL, static_cast<WPARAM>(stops.first().start), stops.first().end);

	_snippetEditor = _editor;
	_snippetBuffer = _buffer;
	_stops = stops;
	_stop = 0;

	// Such as the #include or import that the name needs
	const QList<OffsetEdit> additional = _text.offsetEdits(textEditsFrom(item.json[u"additionalTextEdits"]), encoding);
	const qsizetype shift = static_cast<qsizetype>(npp::sci(_editor, SCI_GETLENGTH)) - _text.bytes().size();
	for (qsizetype i = additional.size() - 1; i >= 0; --i)
	{
		const qsizetype moved = (additional[i].start >= askedEnd && additional[i].start > start) ? shift : 0;
		npp::sci(_editor, SCI_SETTARGETRANGE, static_cast<WPARAM>(additional[i].start + moved), additional[i].end + moved);
		npp::sci(_editor, SCI_REPLACETARGET, static_cast<WPARAM>(additional[i].text.size()), reinterpret_cast<LPARAM>(additional[i].text.constData()));
	}
	npp::sci(_editor, SCI_ENDUNDOACTION);
	npp::sci(_editor, SCI_SCROLLCARET);

	if (_stops.size() < 2)
		endSnippet();
	if (snippet.text.contains(u'(') && !snippet.stops.isEmpty())
		emit callInserted();
}

void CompletionController::handleModification(HWND editor, qsizetype position, qsizetype inserted, qsizetype deleted)
{
	if (editor != _snippetEditor)
		return;
	for (qsizetype i = 0; i < _stops.size(); ++i)
	{
		Stop& stop = _stops[i];
		if (inserted)
		{
			if (position < stop.start || (position == stop.start && i != _stop))
			{
				stop.start += inserted;
				stop.end += inserted;
			}
			else if (position < stop.end || (position == stop.end && i == _stop))
				stop.end += inserted;
		}
		if (deleted)
		{
			const auto moved = [position, deleted](qsizetype at) { return (at <= position) ? at : std::max(position, at - deleted); };
			stop.start = moved(stop.start);
			stop.end = moved(stop.end);
		}
	}
}

bool CompletionController::goToStop(int step)
{
	const int next = _stop + step;
	if (_stops.isEmpty() || next < 0)
		return false;
	_stop = next;
	const Stop stop = _stops[next];
	if (next == _stops.size() - 1)
		endSnippet();
	npp::sci(_snippetEditor, SCI_SETSEL, static_cast<WPARAM>(stop.start), stop.end);
	return true;
}

bool CompletionController::handleKey(HWND editor, const QKeyEvent* event, bool isPress)
{
	const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
	if (_popup.isVisible() && editor == _editor && modifiers == Qt::NoModifier)
	{
		switch (event->key())
		{
			case Qt::Key_Up:
			case Qt::Key_Down:
				if (isPress)
					_popup.move(event->key() == Qt::Key_Up ? -1 : 1, false);
				return true;
			case Qt::Key_PageUp:
			case Qt::Key_PageDown:
				if (isPress)
					_popup.move(event->key() == Qt::Key_PageUp ? -1 : 1, true);
				return true;
			case Qt::Key_Return:
			case Qt::Key_Enter:
			case Qt::Key_Tab:
				if (isPress)
					accept();
				return true;
			case Qt::Key_Escape:
				if (isPress)
					close();
				return true;
			default:
				break;
		}
	}
	if (!_stops.isEmpty() && editor == _snippetEditor)
	{
		if (event->key() == Qt::Key_Tab && modifiers == Qt::NoModifier)
			return isPress ? goToStop(1) : true;
		if (event->key() == Qt::Key_Backtab || (event->key() == Qt::Key_Tab && modifiers == Qt::ShiftModifier))
			return (isPress && _stop > 0) ? goToStop(-1) : _stop > 0;
		if (event->key() == Qt::Key_Escape && modifiers == Qt::NoModifier)
		{
			if (isPress)
				endSnippet();
			return true;
		}
	}
	return false;
}

}
