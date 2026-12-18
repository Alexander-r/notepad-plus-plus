// The parts of the Language Server Protocol that the whole plugin uses: framing, positions, locations and edits.
// https://microsoft.github.io/language-server-protocol/specifications/lsp/3.17/specification/

#pragma once

#include <QByteArray>
#include <QIcon>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>

#include <compare>
#include <optional>

namespace lsp
{
	// What a character of a position counts, as the server chose when it started
	enum class PositionEncoding { utf8, utf16, utf32 };

	struct Position
	{
		int line = 0;
		int character = 0;
		auto operator<=>(const Position&) const = default;
	};

	struct Range
	{
		Position start;
		Position end;
		bool operator==(const Range&) const = default;
		// The end counts as inside, as the caret after a word is still on the word
		bool touches(const Position& position) const { return start <= position && position <= end; }
		bool overlaps(const Range& other) const { return start <= other.end && other.start <= end; }
	};

	struct TextEdit
	{
		Range range;
		QString newText;
	};

	struct Location
	{
		QString path;
		Range range;
	};

	Position positionFrom(const QJsonValue& value);
	Range rangeFrom(const QJsonValue& value);
	QJsonObject toJson(const Position& position);
	QJsonObject toJson(const Range& range);

	// Paths have slashes and a capital drive letter in the whole plugin, on Windows too, where Notepad++ has backslashes
	// and servers write drives as they like
	QString pathFromSystem(const QString& path);
	bool isFilePath(const QString& path); // rather than the name of a document without a file
	QString uriFromPath(const QString& path);
	QString pathFromUri(const QString& uri); // empty for anything but a local file

	QList<TextEdit> textEditsFrom(const QJsonValue& value);
	// Of a Location, a LocationLink, or an array of them
	QList<Location> locationsFrom(const QJsonValue& value);
	// Of a MarkupContent, a MarkedString or an array of them. Plain text is escaped.
	QString markdownFrom(const QJsonValue& contents);
	QString escapeMarkdown(const QString& text);

	// "Class", "Function"... of a SymbolKind, and an icon for it
	QString symbolKindName(int kind);
	QIcon symbolKindIcon(int kind);
	// The symbol kind that stands for a CompletionItemKind, for its icon
	int symbolKindOfCompletion(int completionKind);
	bool isTypeKind(int symbolKind);
	bool isFunctionKind(int symbolKind);

	QByteArray framed(const QJsonObject& message);

	// Takes the messages out of a server's output
	class MessageReader
	{
	public:
		void append(const QByteArray& bytes) { _buffer += bytes; }
		std::optional<QJsonObject> next();
		void clear() { _buffer.clear(); }

	private:
		QByteArray _buffer;
	};

	// A glob of the protocol's file watchers and of the settings, as a whole path or the end of it: *, **, ?, {a,b} and [a-z]
	QString globToRegularExpression(const QString& glob);

	// How well the letters of a pattern fit a name in their order, higher being better, or -1
	int fuzzyScore(QStringView pattern, QStringView name);
}
