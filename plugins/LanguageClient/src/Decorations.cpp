#include "Client.h"

#include <QPointer>
#include <QtEndian>

#include <algorithm>

namespace lsp
{

namespace
{
	// From the first of the indicators that Notepad++ gives the plugin
	enum Indicator { tokenIndicator, symbolIndicator, errorIndicator, warningIndicator, informationIndicator, indicatorCount };

	LPARAM scintillaColor(const QColor& color)
	{
		return color.red() | (color.green() << 8) | (color.blue() << 16);
	}

	int indicatorOf(int severity)
	{
		return (severity == 2) ? warningIndicator : (severity == 3 || severity == 4) ? informationIndicator : errorIndicator;
	}
}

void Client::setUpDecorations()
{
	if (_firstIndicator < 0)
	{
		int first = -1;
		if (!npp::send(NPPM_ALLOCATEINDICATOR, indicatorCount, reinterpret_cast<LPARAM>(&first)))
		{
			log(tr("Notepad++ has no indicators left, so problems and symbols are not marked in the text."));
			return;
		}
		_firstIndicator = first;
	}

	const bool isDark = npp::isEditorDark();
	for (HWND editor : npp::editors())
	{
		const auto set = [this, editor](int indicator, int style, const QColor& color)
		{
			const auto number = static_cast<WPARAM>(_firstIndicator + indicator);
			npp::sci(editor, SCI_INDICSETSTYLE, number, style);
			npp::sci(editor, SCI_INDICSETFORE, number, scintillaColor(color));
		};
		set(tokenIndicator, INDIC_TEXTFORE, Qt::gray);
		npp::sci(editor, SCI_INDICSETFLAGS, static_cast<WPARAM>(_firstIndicator + tokenIndicator), SC_INDICFLAG_VALUEFORE);
		// The other boxes leave out the top row of pixels of the line
		set(symbolIndicator, INDIC_FULLBOX, isDark ? QColor(0x9a, 0xa7, 0xb8) : QColor(0x60, 0x80, 0xa0));
		npp::sci(editor, SCI_INDICSETALPHA, static_cast<WPARAM>(_firstIndicator + symbolIndicator), 60);
		npp::sci(editor, SCI_INDICSETOUTLINEALPHA, static_cast<WPARAM>(_firstIndicator + symbolIndicator), 110);
		npp::sci(editor, SCI_INDICSETUNDER, static_cast<WPARAM>(_firstIndicator + symbolIndicator), true);
		set(errorIndicator, INDIC_SQUIGGLE, severityColor(1, isDark));
		set(warningIndicator, INDIC_SQUIGGLE, severityColor(2, isDark));
		set(informationIndicator, INDIC_DOTS, severityColor(3, isDark));
	}
}

void Client::withoutNotifications(const std::function<void()>& mark)
{
	const QList<HWND> editors = npp::editors();
	QList<LRESULT> masks;
	for (HWND editor : editors)
	{
		masks.append(npp::sci(editor, SCI_GETMODEVENTMASK));
		npp::sci(editor, SCI_SETMODEVENTMASK, static_cast<WPARAM>(masks.last() & ~SC_MOD_CHANGEINDICATOR));
	}
	mark();
	for (qsizetype i = 0; i < editors.size(); ++i)
		npp::sci(editors[i], SCI_SETMODEVENTMASK, static_cast<WPARAM>(masks[i]));
}

void Client::clearDecorations(HWND editor)
{
	if (_firstIndicator < 0)
		return;
	npp::sci(editor, SCI_SETINLINEHINTS, 0, 0);
	withoutNotifications([this, editor]()
	{
		for (int i = 0; i < indicatorCount; ++i)
		{
			npp::sci(editor, SCI_SETINDICATORCURRENT, static_cast<WPARAM>(_firstIndicator + i));
			npp::sci(editor, SCI_INDICATORCLEARRANGE, 0, npp::sci(editor, SCI_GETLENGTH));
		}
	});
}

// ---- Semantic highlighting ----

void Client::requestTokens(Document& document)
{
	if (!_settings.highlightsSemantics || !document.server || !document.server->can(u"semanticTokensProvider") || document.tokensVersion == document.version)
		return;
	const QJsonValue full = document.server->capability(u"semanticTokensProvider")[u"full"];
	if (!full.isObject() && !full.toBool())
		return;
	if (document.tokensRequest)
		document.server->cancel(document.tokensRequest);

	document.tokensRequest = request(document, QStringLiteral("textDocument/semanticTokens/full"), {}, Freshness::any,
		[this, version = document.version](Document& answered, const QJsonValue& result, const QString& error)
	{
		answered.tokensRequest = 0;
		if (!error.isEmpty() || !sync(answered) || answered.version != version) // asked again when the text has settled
			return;

		const SemanticLegend& legend = answered.server->legend();
		const bool isDark = npp::isEditorDark();
		QList<QColor> colors;
		for (const QString& type : legend.types)
			colors.append(_settings.tokenColor(type, isDark));

		// Five numbers for each: lines and characters from the one before, length, type and modifiers
		const QJsonArray data = result[u"data"].toArray();
		QList<TokenSpan> tokens;
		Position position;
		for (qsizetype i = 0; i + 4 < data.size(); i += 5)
		{
			const int lines = data[i].toInt();
			position.line += lines;
			position.character = (lines ? 0 : position.character) + data[i + 1].toInt();
			const int type = data[i + 3].toInt();
			if (type >= 0 && type < colors.size() && colors[type].isValid())
				tokens.append({ position, data[i + 2].toInt(), colors[type].rgb() });
		}
		answered.tokens = tokens;
		answered.tokensVersion = version;
		answered.hasNewTokens = true;
		if (HWND editor = npp::editorShowing(answered.buffer))
			showTokens(editor, answered);
	});
}

void Client::showTokens(HWND editor, Document& document)
{
	if (_firstIndicator < 0)
		return;
	document.hasNewTokens = false;
	withoutNotifications([&]()
	{
		const DocumentText& text = document.text;
		const PositionEncoding encoding = document.server ? document.server->encoding() : PositionEncoding::utf16;
		npp::sci(editor, SCI_SETINDICATORCURRENT, static_cast<WPARAM>(_firstIndicator + tokenIndicator));
		npp::sci(editor, SCI_INDICATORCLEARRANGE, 0, npp::sci(editor, SCI_GETLENGTH));
		const QRgb comment = _settings.tokenColor(QStringLiteral("comment"), npp::isEditorDark()).rgb();
		for (const TokenSpan& token : std::as_const(document.tokens))
		{
			const qsizetype start = text.offset(token.start, encoding);
			const qsizetype end = text.offset({ token.start.line, token.start.character + token.length }, encoding);
			if (end <= start)
				continue;
			if (token.color == comment)
			{
				// A real comment has the lexer's colour, while clangd gives this type to inactive code
				const QByteArray beginning = text.bytes().mid(start, end - start).trimmed().left(2);
				if (beginning == "//" || beginning == "/*" || beginning == "* " || beginning == "*/")
					continue;
			}
			npp::sci(editor, SCI_SETINDICATORVALUE, static_cast<WPARAM>(scintillaColor(QColor(token.color)) | SC_INDICVALUEBIT));
			npp::sci(editor, SCI_INDICATORFILLRANGE, static_cast<WPARAM>(start), end - start);
		}
	});
}

// ---- Hints within the text ----

void Client::requestHints(Document& document)
{
	if (!_settings.showsInlineHints || !document.server || !document.server->can(u"inlayHintProvider") || document.hintsVersion == document.version)
		return;
	if (document.hintsRequest)
		document.server->cancel(document.hintsRequest);
	const Range all{ {}, document.text.position(document.text.bytes().size(), document.server->encoding()) };
	document.hintsRequest = request(document, QStringLiteral("textDocument/inlayHint"), { { QStringLiteral("range"), toJson(all) } }, Freshness::any,
		[this, version = document.version](Document& answered, const QJsonValue& result, const QString& error)
	{
		answered.hintsRequest = 0;
		if (!error.isEmpty() || !sync(answered) || answered.version != version) // asked again when the text has settled
			return;
		answered.hints.clear();
		const QJsonArray hints = result.toArray();
		for (const QJsonValue& hint : hints)
		{
			const QJsonObject position = hint[u"position"].toObject();
			QString text = hint[u"label"].toString();
			const QJsonArray parts = hint[u"label"].toArray();
			for (const QJsonValue& part : parts)
				text += part[u"value"].toString();
			text = text.simplified();
			if (text.size() > 40)
				text = text.left(39) + u'\u2026';
			if (!text.isEmpty())
				answered.hints.append({ { position[u"line"].toInt(), position[u"character"].toInt() }, text.toUtf8(), hint[u"kind"].toInt() == 1 });
		}
		answered.hintsVersion = version;
		showHints(answered);
	});
}

void Client::showHints(const Document& document)
{
	if (document.hintsVersion != document.version || !document.server)
		return; // those that are shown go with the text until there are new ones
	constexpr int hintStyle = 239; // which no lexer uses, as 240 that the Golang plugin has
	std::vector<Sci_InlineHint> hints;
	for (const InlineHint& hint : document.hints)
		hints.push_back({ static_cast<Sci_Position>(document.text.offset(hint.position, document.server->encoding())), hint.text.constData(), hint.isType });
	for (HWND editor : npp::editors())
	{
		if (npp::bufferOf(editor) != document.buffer)
			continue;
		// Another lexer or theme takes the style away
		const auto colorOf = [editor](UINT message) { return QColor::fromRgb(static_cast<QRgb>(qFromBigEndian(static_cast<quint32>(npp::sci(editor, message, STYLE_DEFAULT))) >> 8)); };
		const QColor text = colorOf(SCI_STYLEGETFORE);
		const QColor back = colorOf(SCI_STYLEGETBACK);
		const auto mix = [&](double part) { return QColor::fromRgbF(static_cast<float>(text.redF() * part + back.redF() * (1 - part)), static_cast<float>(text.greenF() * part + back.greenF() * (1 - part)), static_cast<float>(text.blueF() * part + back.blueF() * (1 - part))); };
		const LPARAM fore = scintillaColor(mix(0.58));
		const LPARAM ground = scintillaColor(mix(0.09));
		const LRESULT size = qMax<LRESULT>(4 * SC_FONT_SIZE_MULTIPLIER, npp::sci(editor, SCI_STYLEGETSIZEFRACTIONAL, STYLE_DEFAULT) * 9 / 10);
		if (npp::sci(editor, SCI_STYLEGETFORE, hintStyle) != fore || npp::sci(editor, SCI_STYLEGETBACK, hintStyle) != ground || npp::sci(editor, SCI_STYLEGETSIZEFRACTIONAL, hintStyle) != size)
		{
			npp::sci(editor, SCI_STYLESETFORE, hintStyle, fore);
			npp::sci(editor, SCI_STYLESETBACK, hintStyle, ground);
			npp::sci(editor, SCI_STYLESETSIZEFRACTIONAL, hintStyle, size);
			npp::sci(editor, SCI_SETINLINEHINTSTYLE, hintStyle);
		}
		npp::sci(editor, SCI_SETINLINEHINTS, hints.size(), reinterpret_cast<LPARAM>(hints.data()));
	}
}

// ---- The symbol under the caret ----

void Client::highlightSymbol()
{
	HWND editor = npp::currentEditor();
	if (_firstIndicator < 0 || !_settings.highlightsSymbol)
		return;
	Document* document = syncedDocument(editor);
	if (!document || !document->server->can(u"documentHighlightProvider"))
		return;
	if (_highlightRequest)
		document->server->cancel(_highlightRequest);

	const qsizetype caret = npp::caretOf(editor);
	const qsizetype caretAnchor = static_cast<qsizetype>(npp::sci(editor, SCI_GETANCHOR));
	_highlightRequest = request(*document, QStringLiteral("textDocument/documentHighlight"), positionParams(*document, caret), Freshness::sameText,
		[this, editor, caret, caretAnchor](Document& answered, const QJsonValue& result, const QString&)
	{
		_highlightRequest = 0;
		if (npp::bufferOf(editor) != answered.buffer || npp::caretOf(editor) != caret || npp::sci(editor, SCI_GETANCHOR) != caretAnchor)
			return;
		withoutNotifications([&]()
		{
			npp::sci(editor, SCI_SETINDICATORCURRENT, static_cast<WPARAM>(_firstIndicator + symbolIndicator));
			npp::sci(editor, SCI_INDICATORCLEARRANGE, 0, npp::sci(editor, SCI_GETLENGTH));
			npp::sci(editor, SCI_SETINDICATORVALUE, 1);
			const QJsonArray highlights = result.toArray();
			for (const QJsonValue& highlight : highlights)
			{
				const Range range = rangeFrom(highlight[u"range"]);
				const qsizetype start = answered.text.offset(range.start, answered.server->encoding());
				const qsizetype end = answered.text.offset(range.end, answered.server->encoding());
				npp::sci(editor, SCI_INDICATORFILLRANGE, static_cast<WPARAM>(start), end - start);
			}
		});
	});
}

// ---- Diagnostics ----

void Client::setDiagnostics(LanguageServer* server, const QJsonValue& params)
{
	QString path = pathFromUri(params[u"uri"].toString());
	if (path.isEmpty())
		return;
	// The server may know the file by another name than Notepad++
	const npp::BufferId buffer = npp::bufferOfPath(path);
	Document* document = buffer ? documentOf(buffer) : nullptr;
	if (document)
		path = document->path;

	const QJsonArray items = params[u"diagnostics"].toArray();
	// Those for an older text are soon followed by others, and would be in the wrong place
	if (document && document->isOpen && params.toObject().contains(u"version") && params[u"version"].toInt() < document->version)
		return;

	if (items.isEmpty())
		_diagnostics.remove(path);
	else
		_diagnostics.insert(path, { server, items });
	if (_resultsPanel)
		_resultsPanel->setProblems(path, items);
	if (document)
	{
		document->hasNewDiagnostics = true;
		if (HWND editor = npp::editorShowing(buffer))
			showDiagnostics(editor, *document);
	}
}

void Client::showDiagnostics(HWND editor, Document& document)
{
	if (_firstIndicator < 0 || !document.server)
		return;
	document.hasNewDiagnostics = false;
	const QJsonArray items = _diagnostics.value(document.path).items;
	withoutNotifications([&]()
	{
		const qsizetype length = static_cast<qsizetype>(npp::sci(editor, SCI_GETLENGTH));
		for (const int indicator : { errorIndicator, warningIndicator, informationIndicator })
		{
			npp::sci(editor, SCI_SETINDICATORCURRENT, static_cast<WPARAM>(_firstIndicator + indicator));
			npp::sci(editor, SCI_INDICATORCLEARRANGE, 0, length);
		}
		for (const QJsonValue& item : items)
		{
			const Range range = rangeFrom(item[u"range"]);
			qsizetype start = document.text.offset(range.start, document.server->encoding());
			qsizetype end = document.text.offset(range.end, document.server->encoding());
			if (end <= start) // one place, as that of a missing semicolon, is made a character wide to be seen
			{
				if (document.text.offset({ range.start.line, range.start.character + 1 }, document.server->encoding()) > start)
					end = static_cast<qsizetype>(npp::sci(editor, SCI_POSITIONAFTER, static_cast<WPARAM>(start)));
				else
				{
					end = start;
					start = static_cast<qsizetype>(npp::sci(editor, SCI_POSITIONBEFORE, static_cast<WPARAM>(start)));
				}
			}
			npp::sci(editor, SCI_SETINDICATORCURRENT, static_cast<WPARAM>(_firstIndicator + indicatorOf(item[u"severity"].toInt(1))));
			npp::sci(editor, SCI_SETINDICATORVALUE, 1);
			npp::sci(editor, SCI_INDICATORFILLRANGE, static_cast<WPARAM>(start), end - start);
		}
	});
}

QJsonArray Client::diagnosticsAt(const Document& document, const Range& range) const
{
	QJsonArray found;
	const QJsonArray items = _diagnostics.value(document.path).items;
	for (const QJsonValue& item : items)
	{
		if (rangeFrom(item[u"range"]).overlaps(range))
			found.append(item);
	}
	return found;
}

// ---- Outline ----

void Client::requestSymbols(Document& document)
{
	if (!document.server || !document.server->can(u"documentSymbolProvider") || document.symbolsVersion == document.version)
		return;
	if (document.symbolsRequest)
		document.server->cancel(document.symbolsRequest);
	document.symbolsRequest = request(document, QStringLiteral("textDocument/documentSymbol"), {}, Freshness::any,
		[this, version = document.version](Document& answered, const QJsonValue& result, const QString& error)
	{
		answered.symbolsRequest = 0;
		if (!error.isEmpty())
			return;
		answered.symbols = result.toArray();
		answered.symbolsVersion = version;
		if (answered.buffer != npp::currentBuffer())
			return;
		showOutline();
		if (_locator && _locator->isVisible())
			_locator->refresh();
	});
}

void Client::showOutline()
{
	if (!_outlinePanel || !_outlinePanel->isShown())
		return;
	Document* document = documentOf(npp::currentBuffer());
	_outlinePanel->setSymbols((document && document->server) ? document->symbols : QJsonArray());
	if (!document || !document->server || !document->server->isReady())
		return;
	requestSymbols(*document);
	_outlinePanel->showPosition(document->text.position(npp::caretOf(npp::currentEditor()), document->server->encoding()));
}

}
