// The text of a document as the editor has it, in bytes, with the line and character positions of the protocol.

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <optional>

#include "Protocol.h"

namespace lsp
{
	// An edit with byte offsets in place of positions
	struct OffsetEdit
	{
		qsizetype start = 0;
		qsizetype end = 0;
		QByteArray text;
	};

	class DocumentText
	{
	public:
		DocumentText() : DocumentText(QByteArray()) {}
		// The editor's text is UTF-8, except for that of a document in an ANSI encoding, whose bytes are taken as Latin-1
		explicit DocumentText(const QByteArray& bytes, bool isUtf8 = true);

		const QByteArray& bytes() const { return _bytes; }
		bool isUtf8() const { return _isUtf8; }
		int lineCount() const { return static_cast<int>(_lineStarts.size()); }
		// The line without its end
		QString line(int line) const;

		// Both stay inside the document and the line whatever they are given
		Position position(qsizetype offset, PositionEncoding encoding) const;
		qsizetype offset(const Position& position, PositionEncoding encoding) const;

		QString text() const { return text(0, _bytes.size()); }
		QString text(qsizetype start, qsizetype end) const;
		// Text as this document would store it, with its own line ends
		QByteArray encoded(const QString& text) const;

		// In the order of the document, those at one place in the order given. Line ends become the document's, and what
		// an edit leaves as it is at its edges is not part of it, so that the caret and marks there stay.
		QList<OffsetEdit> offsetEdits(const QList<TextEdit>& edits, PositionEncoding encoding) const;
		QByteArray withEdits(const QList<OffsetEdit>& edits) const;

		// The one edit that makes the newer text out of this one, or nothing for the same text
		std::optional<OffsetEdit> changeTo(const DocumentText& newer) const;

	private:
		int lineOf(qsizetype offset) const;
		qsizetype lineEnd(int line) const;

		QByteArray _bytes;
		bool _isUtf8 = true;
		QList<qsizetype> _lineStarts;
		QByteArray _lineEnd; // the first one of the document
	};
}
