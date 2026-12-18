#include "DocumentText.h"

#include <algorithm>
#include <cstring>

namespace lsp
{

namespace
{
	bool isContinuation(char byte)
	{
		return (static_cast<unsigned char>(byte) & 0xC0) == 0x80;
	}

	// How much the character that starts with this byte counts
	int unitsOf(unsigned char lead, bool isUtf8, PositionEncoding encoding)
	{
		if (!isUtf8)
			return (encoding == PositionEncoding::utf8 && lead >= 0x80) ? 2 : 1;
		switch (encoding)
		{
			case PositionEncoding::utf8:
				return (lead >= 0xF0) ? 4 : (lead >= 0xE0) ? 3 : (lead >= 0xC0) ? 2 : 1;
			case PositionEncoding::utf16:
				return (lead >= 0xF0) ? 2 : 1;
			default:
				return 1;
		}
	}
}

DocumentText::DocumentText(const QByteArray& bytes, bool isUtf8) : _bytes(bytes), _isUtf8(isUtf8)
{
	_lineStarts.append(0);
	const char* data = _bytes.constData();
	const qsizetype size = _bytes.size();
	for (qsizetype i = 0; i < size; ++i)
	{
		if (data[i] != '\n' && data[i] != '\r')
			continue;
		const qsizetype start = i;
		if (data[i] == '\r' && i + 1 < size && data[i + 1] == '\n')
			++i;
		if (_lineEnd.isEmpty())
			_lineEnd = _bytes.mid(start, i + 1 - start);
		_lineStarts.append(i + 1);
	}
}

int DocumentText::lineOf(qsizetype offset) const
{
	const auto after = std::upper_bound(_lineStarts.cbegin(), _lineStarts.cend(), offset);
	return static_cast<int>(after - _lineStarts.cbegin()) - 1;
}

qsizetype DocumentText::lineEnd(int line) const
{
	if (line + 1 >= lineCount())
		return _bytes.size();
	qsizetype end = _lineStarts[line + 1] - 1;
	if (end > _lineStarts[line] && _bytes[end] == '\n' && _bytes[end - 1] == '\r')
		--end;
	return end;
}

QString DocumentText::line(int line) const
{
	return (line >= 0 && line < lineCount()) ? text(_lineStarts[line], lineEnd(line)) : QString();
}

Position DocumentText::position(qsizetype offset, PositionEncoding encoding) const
{
	offset = std::clamp<qsizetype>(offset, 0, _bytes.size());
	const int line = lineOf(offset);
	const qsizetype start = _lineStarts[line];
	const qsizetype end = std::min(offset, lineEnd(line));
	if (_isUtf8 && encoding == PositionEncoding::utf8)
		return { line, static_cast<int>(end - start) };

	int character = 0;
	for (qsizetype i = start; i < end; ++i)
	{
		if (!_isUtf8 || !isContinuation(_bytes[i]))
			character += unitsOf(static_cast<unsigned char>(_bytes[i]), _isUtf8, encoding);
	}
	return { line, character };
}

qsizetype DocumentText::offset(const Position& position, PositionEncoding encoding) const
{
	if (position.line < 0)
		return 0;
	if (position.line >= lineCount())
		return _bytes.size();

	const qsizetype end = lineEnd(position.line);
	qsizetype at = _lineStarts[position.line];
	int character = 0;
	while (at < end && character < position.character)
	{
		character += unitsOf(static_cast<unsigned char>(_bytes[at]), _isUtf8, encoding);
		++at;
		while (_isUtf8 && at < end && isContinuation(_bytes[at]))
			++at;
	}
	return at;
}

QString DocumentText::text(qsizetype start, qsizetype end) const
{
	start = std::clamp<qsizetype>(start, 0, _bytes.size());
	end = std::clamp(end, start, _bytes.size());
	const QByteArrayView part = QByteArrayView(_bytes).sliced(start, end - start);
	return _isUtf8 ? QString::fromUtf8(part) : QString::fromLatin1(part);
}

QByteArray DocumentText::encoded(const QString& text) const
{
	QString normalized = text;
	if (!_lineEnd.isEmpty())
	{
		normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
		if (_lineEnd != "\n")
			normalized.replace(u'\n', QString::fromLatin1(_lineEnd));
	}
	return _isUtf8 ? normalized.toUtf8() : normalized.toLatin1();
}

QList<OffsetEdit> DocumentText::offsetEdits(const QList<TextEdit>& edits, PositionEncoding encoding) const
{
	QList<OffsetEdit> result;
	result.reserve(edits.size());
	for (const TextEdit& edit : edits)
	{
		OffsetEdit converted{ offset(edit.range.start, encoding), offset(edit.range.end, encoding), encoded(edit.newText) };
		converted.end = std::max(converted.start, converted.end);
		result.append(converted);
	}
	std::stable_sort(result.begin(), result.end(), [](const OffsetEdit& a, const OffsetEdit& b) { return a.start < b.start; });

	for (OffsetEdit& edit : result)
	{
		const DocumentText before(_bytes.mid(edit.start, edit.end - edit.start), _isUtf8);
		const std::optional<OffsetEdit> change = before.changeTo(DocumentText(edit.text, _isUtf8));
		if (!change)
		{
			edit.end = edit.start;
			edit.text.clear();
			continue;
		}
		edit.end = edit.start + change->end;
		edit.start += change->start;
		edit.text = change->text;
	}
	result.removeIf([](const OffsetEdit& edit) { return edit.start == edit.end && edit.text.isEmpty(); });
	return result;
}

QByteArray DocumentText::withEdits(const QList<OffsetEdit>& edits) const
{
	QByteArray result;
	qsizetype at = 0;
	for (const OffsetEdit& edit : edits)
	{
		if (edit.start < at) // overlaps the one before, which the protocol does not allow
			continue;
		result += QByteArrayView(_bytes).sliced(at, edit.start - at);
		result += edit.text;
		at = edit.end;
	}
	result += QByteArrayView(_bytes).sliced(at);
	return result;
}

std::optional<OffsetEdit> DocumentText::changeTo(const DocumentText& newer) const
{
	const QByteArray& from = _bytes;
	const QByteArray& to = newer._bytes;
	const qsizetype shorter = std::min(from.size(), to.size());
	if (from.size() == to.size() && std::memcmp(from.constData(), to.constData(), static_cast<size_t>(shorter)) == 0)
		return std::nullopt;

	const char* a = from.constData();
	const char* b = to.constData();
	qsizetype prefix = static_cast<qsizetype>(std::mismatch(a, a + shorter, b).first - a);
	qsizetype suffix = 0;
	while (suffix < shorter - prefix && a[from.size() - 1 - suffix] == b[to.size() - 1 - suffix])
		++suffix;

	// Neither edge may be inside a character or between CR and LF, where there is no position
	const auto isInside = [](const QByteArray& text, bool isUtf8, qsizetype at)
	{
		if (at <= 0 || at >= text.size())
			return false;
		return (isUtf8 && isContinuation(text[at])) || (text[at - 1] == '\r' && text[at] == '\n');
	};
	while (prefix > 0 && (isInside(from, _isUtf8, prefix) || isInside(to, newer._isUtf8, prefix)))
		--prefix;
	while (suffix > 0 && (isInside(from, _isUtf8, from.size() - suffix) || isInside(to, newer._isUtf8, to.size() - suffix)))
		--suffix;
	return OffsetEdit{ prefix, from.size() - suffix, to.mid(prefix, to.size() - suffix - prefix) };
}

}
