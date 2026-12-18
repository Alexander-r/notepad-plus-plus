#include "Snippet.h"

#include <algorithm>

namespace lsp
{

namespace
{
	class Parser
	{
	public:
		explicit Parser(const QString& source) : _source(source) {}

		Snippet parse()
		{
			parseUntil(QString());
			// Mirrors of a stop stay as text: the caret goes to the first place of each number
			QList<SnippetStop> stops;
			for (const SnippetStop& stop : std::as_const(_result.stops))
			{
				if (std::none_of(stops.cbegin(), stops.cend(), [&stop](const SnippetStop& other) { return other.number == stop.number; }))
					stops.append(stop);
			}
			std::stable_sort(stops.begin(), stops.end(), [](const SnippetStop& a, const SnippetStop& b)
			{
				return (a.number ? a.number : INT_MAX) < (b.number ? b.number : INT_MAX);
			});
			_result.stops = stops;
			return _result;
		}

	private:
		bool atEnd() const { return _at >= _source.size(); }
		QChar current() const { return atEnd() ? QChar() : _source[_at]; }

		// Up to one of the characters, which is left to the caller
		void parseUntil(const QString& ends)
		{
			while (!atEnd() && !ends.contains(current()))
			{
				if (current() == u'\\' && _at + 1 < _source.size() && QStringView(u"\\$},|").contains(_source[_at + 1]))
				{
					_result.text += _source[_at + 1];
					_at += 2;
				}
				else if (current() == u'$')
					parseDollar();
				else
					_result.text += _source[_at++];
			}
		}

		QString takeWhile(bool (*isWanted)(QChar))
		{
			const qsizetype start = _at;
			while (!atEnd() && isWanted(current()))
				++_at;
			return _source.mid(start, _at - start);
		}

		static bool isDigit(QChar c) { return c >= u'0' && c <= u'9'; }
		static bool isNameCharacter(QChar c) { return c.isLetterOrNumber() || c == u'_'; }

		void parseDollar()
		{
			++_at;
			const bool isBraced = current() == u'{';
			if (isBraced)
				++_at;

			const QString number = takeWhile(isDigit);
			const QString name = number.isEmpty() ? takeWhile(isNameCharacter) : QString();
			if (number.isEmpty() && name.isEmpty())
			{
				_result.text += isBraced ? QStringLiteral("${") : QStringLiteral("$"); // not a stop after all
				return;
			}

			const qsizetype start = _result.text.size();
			const qsizetype index = _result.stops.size();
			if (!number.isEmpty())
				_result.stops.append({ number.toInt(), start, 0 });

			if (isBraced)
			{
				if (current() == u':')
				{
					++_at;
					parseUntil(QStringLiteral("}"));
				}
				else if (current() == u'|') // a choice, of which the first is taken
				{
					++_at;
					parseUntil(QStringLiteral(",|"));
					while (!atEnd() && current() != u'|')
						_at += (current() == u'\\') ? 2 : 1;
					++_at;
				}
				while (!atEnd() && current() != u'}') // a transformation of a variable
					_at += (current() == u'\\') ? 2 : 1;
				++_at;
			}
			if (!number.isEmpty())
				_result.stops[index].length = _result.text.size() - start;
		}

		const QString _source;
		qsizetype _at = 0;
		Snippet _result;
	};
}

Snippet parseSnippet(const QString& source)
{
	return Parser(source).parse();
}

}
