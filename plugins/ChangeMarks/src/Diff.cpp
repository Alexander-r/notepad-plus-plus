#include "Diff.h"

#include <QHash>

#include <algorithm>
#include <cstring>
#include <vector>

namespace changes
{

namespace
{
	constexpr int maximumEdits = 1500; // up to which the shortest way is looked for, which takes the square of it

	using Numbers = std::vector<int>; // a line as a number, the same for the same text

	struct Range
	{
		qsizetype oldStart;
		qsizetype oldEnd;
		qsizetype start;
		qsizetype end;
	};

	class Comparison
	{
	public:
		Comparison(const Numbers& oldLines, const Numbers& newLines) : _old(oldLines), _new(newLines) {}

		QList<Hunk> run()
		{
			compare({ 0, static_cast<qsizetype>(_old.size()), 0, static_cast<qsizetype>(_new.size()) });
			return _hunks;
		}

	private:
		void add(const Range& range)
		{
			if (range.oldStart == range.oldEnd && range.start == range.end)
				return;
			if (!_hunks.isEmpty() && _hunks.last().start + _hunks.last().count == range.start && _hunks.last().oldStart + _hunks.last().oldCount == range.oldStart)
			{
				_hunks.last().count += range.end - range.start;
				_hunks.last().oldCount += range.oldEnd - range.oldStart;
			}
			else
				_hunks.append({ range.start, range.end - range.start, range.oldStart, range.oldEnd - range.oldStart });
		}

		void compare(Range range)
		{
			while (range.oldStart < range.oldEnd && range.start < range.end && _old[range.oldStart] == _new[range.start])
			{
				++range.oldStart;
				++range.start;
			}
			while (range.oldStart < range.oldEnd && range.start < range.end && _old[range.oldEnd - 1] == _new[range.end - 1])
			{
				--range.oldEnd;
				--range.end;
			}
			if (range.oldStart == range.oldEnd || range.start == range.end)
				add(range);
			else if (!compareShortest(range) && !compareAtUniqueLines(range))
				add(range);
		}

		// Myers' algorithm, "An O(ND) Difference Algorithm and Its Variations"
		bool compareShortest(const Range& range)
		{
			const auto oldCount = static_cast<int>(range.oldEnd - range.oldStart);
			const auto newCount = static_cast<int>(range.end - range.start);
			const int limit = std::min<int>(maximumEdits, oldCount + newCount);
			std::vector<int> furthest(2 * static_cast<size_t>(limit) + 3, 0); // by diagonal, which is x - y
			const int middle = limit + 1;
			std::vector<std::vector<int>> history;
			int edits = 0;
			for (bool isFound = false; !isFound; ++edits)
			{
				if (edits > limit)
					return false;
				history.emplace_back(furthest.begin() + middle - edits, furthest.begin() + middle + edits + 1);
				for (int diagonal = -edits; diagonal <= edits; diagonal += 2)
				{
					const bool isDown = diagonal == -edits || (diagonal != edits && furthest[middle + diagonal - 1] < furthest[middle + diagonal + 1]);
					int x = isDown ? furthest[middle + diagonal + 1] : furthest[middle + diagonal - 1] + 1;
					if (edits == 0)
						x = 0;
					while (x < oldCount && x - diagonal < newCount && _old[range.oldStart + x] == _new[range.start + x - diagonal])
						++x;
					furthest[middle + diagonal] = x;
					if (x >= oldCount && x - diagonal >= newCount)
					{
						isFound = true;
						break;
					}
				}
			}

			// Back the way that it came, from the end
			std::vector<Range> steps;
			int x = oldCount;
			int y = newCount;
			for (int step = edits - 1; step > 0; --step)
			{
				const std::vector<int>& before = history[step]; // what was reached with one less, for the diagonals -step to step
				const auto reached = [&before, step](int diagonal) { return before[diagonal + step]; };
				const int diagonal = x - y;
				const bool isDown = diagonal == -step || (diagonal != step && reached(diagonal - 1) < reached(diagonal + 1));
				const int previousX = isDown ? reached(diagonal + 1) : reached(diagonal - 1);
				const int previousY = previousX - (isDown ? diagonal + 1 : diagonal - 1);
				steps.push_back({ range.oldStart + previousX, range.oldStart + previousX + (isDown ? 0 : 1), range.start + previousY, range.start + previousY + (isDown ? 1 : 0) });
				x = previousX;
				y = previousY;
			}
			for (auto step = steps.rbegin(); step != steps.rend(); ++step)
				add(*step);
			return true;
		}

		// For texts that differ much: the lines that both have just once, in the order of both, divide them into parts
		bool compareAtUniqueLines(const Range& range)
		{
			struct Place { int oldCount = 0; int newCount = 0; qsizetype oldLine = 0; qsizetype line = 0; };
			QHash<int, Place> places;
			for (qsizetype i = range.oldStart; i < range.oldEnd; ++i)
			{
				Place& place = places[_old[i]];
				++place.oldCount;
				place.oldLine = i;
			}
			for (qsizetype i = range.start; i < range.end; ++i)
			{
				Place& place = places[_new[i]];
				++place.newCount;
				place.line = i;
			}
			std::vector<std::pair<qsizetype, qsizetype>> common; // new and old line
			for (const Place& place : std::as_const(places))
			{
				if (place.oldCount == 1 && place.newCount == 1)
					common.emplace_back(place.line, place.oldLine);
			}
			if (common.empty())
				return false;
			std::sort(common.begin(), common.end());

			// The longest series of them in which the old lines rise too
			std::vector<size_t> ends; // of the series of each length, the one with the smallest old line
			std::vector<qsizetype> previous(common.size(), -1);
			for (size_t i = 0; i < common.size(); ++i)
			{
				const auto at = std::lower_bound(ends.begin(), ends.end(), common[i].second, [&common](size_t end, qsizetype line) { return common[end].second < line; });
				if (at != ends.begin())
					previous[i] = static_cast<qsizetype>(*(at - 1));
				if (at == ends.end())
					ends.push_back(i);
				else
					*at = i;
			}
			std::vector<std::pair<qsizetype, qsizetype>> series;
			for (auto i = static_cast<qsizetype>(ends.back()); i >= 0; i = previous[static_cast<size_t>(i)])
				series.push_back(common[static_cast<size_t>(i)]);

			Range part = range;
			for (auto line = series.rbegin(); line != series.rend(); ++line)
			{
				part.end = line->first;
				part.oldEnd = line->second;
				compare(part);
				part.start = line->first + 1;
				part.oldStart = line->second + 1;
			}
			part.end = range.end;
			part.oldEnd = range.oldEnd;
			compare(part);
			return true;
		}

		const Numbers& _old;
		const Numbers& _new;
		QList<Hunk> _hunks;
	};
}

QList<QByteArrayView> linesOf(const QByteArray& text)
{
	QList<QByteArrayView> lines;
	const char* const end = text.constData() + text.size();
	const char* start = text.constData();
	for (const char* at = start; at < end; ++at)
	{
		if (*at != '\n' && *at != '\r')
			continue;
		lines.append(QByteArrayView(start, at - start));
		if (*at == '\r' && at + 1 < end && at[1] == '\n')
			++at;
		start = at + 1;
	}
	lines.append(QByteArrayView(start, end - start));
	return lines;
}

QList<Hunk> differences(const QList<QByteArrayView>& oldLines, const QList<QByteArrayView>& newLines)
{
	QHash<QByteArrayView, int> known;
	known.reserve(oldLines.size());
	const auto numbersOf = [&known](const QList<QByteArrayView>& lines)
	{
		Numbers numbers;
		numbers.reserve(static_cast<size_t>(lines.size()));
		for (const QByteArrayView line : lines)
		{
			const auto next = static_cast<int>(known.size());
			const auto at = known.constFind(line);
			numbers.push_back(at != known.cend() ? *at : *known.insert(line, next));
		}
		return numbers;
	};
	const Numbers oldNumbers = numbersOf(oldLines);
	const Numbers newNumbers = numbersOf(newLines);
	return Comparison(oldNumbers, newNumbers).run();
}

}
