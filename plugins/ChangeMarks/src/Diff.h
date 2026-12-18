// The lines in which two texts differ. Nothing here needs Notepad++.

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QList>

namespace changes
{
	// Lines of the new text that stand in place of lines of the old one. Either may be none. Counted from 0.
	struct Hunk
	{
		qsizetype start = 0;
		qsizetype count = 0;
		qsizetype oldStart = 0;
		qsizetype oldCount = 0;
		bool operator==(const Hunk&) const = default;
	};

	// Without their ends, so that a file with other line ends is not all changed. The text has to outlive them.
	QList<QByteArrayView> linesOf(const QByteArray& text);
	QList<Hunk> differences(const QList<QByteArrayView>& oldLines, const QList<QByteArrayView>& newLines);
}
