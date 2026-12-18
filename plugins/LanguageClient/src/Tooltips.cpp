#include "Client.h"

#include <QCursor>

#include <algorithm>

namespace lsp
{

namespace
{
	// The diagnostics as a tooltip has them, above what the symbol is
	QString markdownOf(const QJsonArray& diagnostics)
	{
		QStringList parts;
		for (const QJsonValue& diagnostic : diagnostics)
		{
			QString text = QStringLiteral("**%1:** %2").arg(severityName(diagnostic[u"severity"].toInt(1)), escapeMarkdown(diagnostic[u"message"].toString()));
			QStringList origin;
			if (const QString source = diagnostic[u"source"].toString(); !source.isEmpty())
				origin.append(source);
			if (const QString code = diagnostic[u"code"].toVariant().toString(); !code.isEmpty())
				origin.append(code);
			if (!origin.isEmpty())
				text += QStringLiteral(" *\\(%1\\)*").arg(escapeMarkdown(origin.join(u' ')));
			const QJsonArray related = diagnostic[u"relatedInformation"].toArray();
			for (const QJsonValue& information : related)
			{
				const QList<Location> location = locationsFrom(information[u"location"]);
				if (!location.isEmpty())
				{
					text += QStringLiteral("  \n%1 \\([%2:%3](%4#L%3)\\)").arg(escapeMarkdown(information[u"message"].toString()),
						escapeMarkdown(location.first().path.section(u'/', -1))).arg(location.first().range.start.line + 1).arg(uriFromPath(location.first().path));
				}
			}
			parts.append(text);
		}
		return parts.join(QStringLiteral("\n\n"));
	}
}

// ---- Tooltips ----

void Client::hideHover()
{
	_hoverHideTimer.stop();
	_hover.hide();
}

bool Client::isOverHover(const QPoint& global) const
{
	// With the way between the word and the tooltip
	return _hover.geometry().contains(global) || _hoverAnchor.united(QRect(_hover.x(), _hoverAnchor.y(), 1, 1)).adjusted(-4, -6, 4, 6).contains(global);
}

void Client::showHoverAtCaret()
{
	HWND editor = npp::currentEditor();
	if (!syncedDocument(editor))
		tell(tr("No language server knows this document."));
	else
		showHover(editor, npp::caretOf(editor), false);
}

void Client::showHover(HWND editor, qsizetype offset, bool isMouse)
{
	Document* document = syncedDocument(editor);
	if (!document)
		return;

	const Position position = document->text.position(offset, document->server->encoding());
	QJsonArray diagnostics;
	if (_settings.showsTooltips || !isMouse)
		diagnostics = diagnosticsAt(*document, { position, position });
	const QString problems = markdownOf(diagnostics);

	// Over the word, or over the character of a problem that is not at one
	const qsizetype start = npp::wordStart(editor, offset);
	const qsizetype end = std::max(npp::wordEnd(editor, offset), start + 1);
	const QRect first = npp::caretRect(editor, start);
	QRect anchor = first;
	if (const QRect last = npp::caretRect(editor, end); last.top() == first.top())
		anchor.setRight(std::max(last.left(), first.right()));

	const auto show = [this, editor, anchor](const QString& markdown)
	{
		_hoverAnchor = anchor;
		_hoverHideTimer.stop();
		_signature.hide(); // they would cover each other
		_hover.showMarkdown(editor, markdown, anchor, InfoPopup::Side::above);
	};
	if (!problems.isEmpty())
		show(problems);

	if (!document->server->can(u"hoverProvider"))
		return;
	if (_hoverRequest)
		document->server->cancel(_hoverRequest);
	_hoverRequest = request(*document, QStringLiteral("textDocument/hover"), positionParams(*document, offset), Freshness::sameText,
		[this, editor, problems, show, anchor, isMouse](Document& answered, const QJsonValue& result, const QString&)
	{
		_hoverRequest = 0;
		if (npp::bufferOf(editor) != answered.buffer)
			return;
		const QString symbol = markdownFrom(result[u"contents"]).trimmed();
		if (symbol.isEmpty())
		{
			if (problems.isEmpty() && !isMouse)
				tell(tr("Nothing is known about this."));
			return;
		}
		// The mouse may have gone on
		if (isMouse && !anchor.adjusted(-4, -4, 4, 4).contains(QCursor::pos()) && !(_hover.isVisible() && isOverHover(QCursor::pos())))
			return;
		show(problems.isEmpty() ? symbol : problems + QStringLiteral("\n\n---\n\n") + symbol);
	});
}

// ---- Function hints ----

void Client::showSignature()
{
	requestSignature(false, QString());
}

void Client::requestSignature(bool isRetrigger, const QString& character)
{
	HWND editor = npp::currentEditor();
	Document* document = syncedDocument(editor);
	if (!document || !document->server->can(u"signatureHelpProvider"))
		return;
	if (_signatureRequest)
		document->server->cancel(_signatureRequest);

	QJsonObject context{ { QStringLiteral("triggerKind"), !character.isEmpty() ? 2 : isRetrigger ? 3 : 1 }, { QStringLiteral("isRetrigger"), isRetrigger } };
	if (!character.isEmpty())
		context[u"triggerCharacter"] = character;
	if (isRetrigger && _signatureHelp.isObject())
		context[u"activeSignatureHelp"] = _signatureHelp;
	const qsizetype caret = npp::caretOf(editor);
	QJsonObject params = positionParams(*document, caret);
	params[u"context"] = context;
	_signatureRequest = request(*document, QStringLiteral("textDocument/signatureHelp"), params, Freshness::any,
		[this, editor, caret, isRetrigger](Document& answered, const QJsonValue& result, const QString&)
	{
		_signatureRequest = 0;
		if (npp::currentEditor() != editor || npp::currentBuffer() != answered.buffer || result[u"signatures"].toArray().isEmpty())
		{
			_signature.hide();
			_signatureHelp = QJsonValue();
			return;
		}
		// It stays where it came up while the arguments are typed
		const QRect place = npp::caretRect(editor, caret);
		if (!isRetrigger || !_signature.isVisible() || place.top() != _signatureAnchor.top())
			_signatureAnchor = place;
		const bool isSameCall = isRetrigger && _signature.isVisible() && _signatureHelp[u"signatures"] == result[u"signatures"];
		if (!isSameCall)
			_signatureIndex = result[u"activeSignature"].toInt();
		_signatureHelp = result;
		showSignatures(result);
	});
}

void Client::showSignatures(const QJsonValue& help)
{
	const QJsonArray signatures = help[u"signatures"].toArray();
	_signatureIndex = static_cast<int>(std::clamp<qsizetype>(_signatureIndex, 0, signatures.size() - 1));
	const QJsonValue signature = signatures[_signatureIndex];
	const QString label = signature[u"label"].toString();
	const QJsonArray parameters = signature[u"parameters"].toArray();
	int active = signature.toObject().contains(u"activeParameter") ? signature[u"activeParameter"].toInt(-1) : help[u"activeParameter"].toInt();
	if (active >= parameters.size() && !parameters.isEmpty() && label.contains(QStringLiteral("...")))
		active = static_cast<int>(parameters.size()) - 1; // more arguments for the last one

	qsizetype start = -1;
	qsizetype end = -1;
	QString documentation;
	if (active >= 0 && active < parameters.size())
	{
		const QJsonValue parameter = parameters[active];
		if (parameter[u"label"].isArray()) // in UTF-16 units, whatever the positions count
		{
			start = std::clamp<qsizetype>(parameter[u"label"][0].toInt(), 0, label.size());
			end = std::clamp<qsizetype>(parameter[u"label"][1].toInt(), start, label.size());
		}
		else
		{
			const QString name = parameter[u"label"].toString();
			start = label.indexOf(name);
			end = start + name.size();
		}
		documentation = parameter[u"documentation"].isString() ? parameter[u"documentation"].toString() : parameter[u"documentation"][u"value"].toString();
	}

	const auto html = [](const QString& text) { return text.toHtmlEscaped().replace(u'\n', QStringLiteral("<br>")); };
	QString text;
	if (signatures.size() > 1)
		text += tr("%1 of %2").arg(_signatureIndex + 1).arg(signatures.size()) + QStringLiteral(" \u2191\u2193 &nbsp;");
	text += QStringLiteral("<tt>") + ((start >= 0 && end > start) ? html(label.left(start)) + QStringLiteral("<b><u>") + html(label.mid(start, end - start))
		+ QStringLiteral("</u></b>") + html(label.mid(end)) : html(label)) + QStringLiteral("</tt>");
	if (documentation.trimmed().isEmpty())
	{
		const QJsonValue own = signature[u"documentation"];
		documentation = (own.isString() ? own.toString() : own[u"value"].toString()).section(QStringLiteral("\n\n"), 0, 0);
	}
	if (!documentation.trimmed().isEmpty())
		text += QStringLiteral("<br>") + html(documentation.trimmed());
	_signature.showHtml(npp::currentEditor(), text, _signatureAnchor, InfoPopup::Side::above);
}

}
