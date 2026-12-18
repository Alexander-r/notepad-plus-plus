#include "EditorMarks.h"

#include <QRegularExpression>

#include "Npp.h"
#include "Theme.h"

namespace golang
{

namespace
{
	constexpr int marginWidth = 18;
	constexpr int valueStyle = 240; // of the text beside the code, which no lexer uses

	LPARAM colorOf(const QColor& color)
	{
		return color.red() | (color.green() << 8) | (color.blue() << 16);
	}
}

EditorMarks::EditorMarks(QObject* parent) : QObject(parent)
{
	_refreshTimer.setSingleShot(true);
	_refreshTimer.setInterval(0);
	connect(&_refreshTimer, &QTimer::timeout, this, &EditorMarks::refreshNow);
	_runnablesTimer.setSingleShot(true);
	_runnablesTimer.setInterval(400);
	connect(&_runnablesTimer, &QTimer::timeout, this, &EditorMarks::refreshNow);
}

bool EditorMarks::allocate()
{
	if (_firstMarker < 0)
	{
		int first = 0;
		if (!npp::send(NPPM_ALLOCATEMARKER, markerCount, reinterpret_cast<LPARAM>(&first)))
			return false;
		_firstMarker = first;
		applyTheme();
	}
	return true;
}

void EditorMarks::applyTheme()
{
	if (_firstMarker < 0)
		return;
	const bool isDark = npp::isDark();
	const QColor red(isDark ? 0xe5534b : 0xd1242f);
	const QColor orange = theme::series(1, isDark);
	for (HWND editor : npp::editors())
	{
		const auto define = [&](Marker marker, int symbol, const QColor& back, const QColor& fore)
		{
			const auto number = static_cast<WPARAM>(_firstMarker + marker);
			npp::sci(editor, SCI_MARKERDEFINE, number, symbol);
			npp::sci(editor, SCI_MARKERSETBACK, number, colorOf(back));
			npp::sci(editor, SCI_MARKERSETFORE, number, colorOf(fore));
		};
		define(coveredMarker, SC_MARK_LEFTRECT, theme::good(isDark), theme::good(isDark));
		define(uncoveredMarker, SC_MARK_LEFTRECT, theme::bad(isDark), theme::bad(isDark));
		define(partialMarker, SC_MARK_LEFTRECT, theme::warning(isDark), theme::warning(isDark));
		define(runMarker, SC_MARK_ARROW, theme::good(isDark), theme::good(isDark));
		define(breakpointMarker, SC_MARK_CIRCLE, red, red);
		define(conditionalMarker, SC_MARK_CIRCLE, orange, orange);
		define(inactiveMarker, SC_MARK_CIRCLE, npp::editorBackground(), red);
		const QColor here(isDark ? 0xf2cc60 : 0xd4a72c);
		define(hereMarker, SC_MARK_SHORTARROW, here, QColor(isDark ? 0x3a2f10 : 0x4d3800));
		define(lineMarker, SC_MARK_BACKGROUND, here, here);
		// Over the caret line, which would hide it otherwise, and over the text, as the values beside it have a ground of
		// their own
		const auto line = static_cast<WPARAM>(_firstMarker + lineMarker);
		npp::sci(editor, SCI_MARKERSETLAYER, line, SC_LAYER_OVER_TEXT);
		npp::sci(editor, SCI_MARKERSETALPHA, line, isDark ? 80 : 75);

		if (_indicator >= 0)
		{
			npp::sci(editor, SCI_INDICSETSTYLE, static_cast<WPARAM>(_indicator), INDIC_SQUIGGLE);
			npp::sci(editor, SCI_INDICSETFORE, static_cast<WPARAM>(_indicator), colorOf(theme::warning(isDark)));
		}

		npp::sci(editor, SCI_SETMARGINTYPEN, margin, SC_MARGIN_SYMBOL);
		// With the one of the line, as Scintilla only draws markers of backgrounds that a margin has too
		npp::sci(editor, SCI_SETMARGINMASKN, margin, static_cast<LPARAM>(((1U << markerCount) - 1) << _firstMarker));
		npp::sci(editor, SCI_SETMARGINSENSITIVEN, margin, true);
		npp::sci(editor, SCI_SETMARGINCURSORN, margin, SC_CURSORARROW);
	}
	refresh();
}

void EditorMarks::setBreakpoints(const QHash<QString, QList<ShownBreakpoint>>& breakpoints)
{
	_breakpoints = breakpoints;
	refresh();
}

void EditorMarks::setExecution(const Place& place, bool isInnermost)
{
	_execution = place;
	_isInnermost = isInnermost;
	_values.clear();
	refresh();
}

void EditorMarks::setValues(const QList<Variable>& variables)
{
	_values = variables;
	refresh();
}

void EditorMarks::setCoverage(const QHash<QString, QMap<int, FileCoverage::Line>>& coverage)
{
	_coverage = coverage;
	refresh();
}

void EditorMarks::setProblems(const QHash<QString, QList<Problem>>& problems)
{
	for (const QStringList& files : { _problems.keys(), problems.keys() })
		_changedProblems.unite(QSet<QString>(files.cbegin(), files.cend()));
	_problems = problems;
	refresh();
}

// They move with the text, so they are only put there when there are others, or when the file was loaded again
void EditorMarks::underline(HWND editor, const QString& path)
{
	const QList<Problem> problems = _problems.value(path);
	const LRESULT length = npp::sci(editor, SCI_GETLENGTH);
	const auto indicator = static_cast<WPARAM>(_indicator);
	const bool isMissing = _indicator >= 0 && !problems.isEmpty() && !npp::sci(editor, SCI_GETMODIFY)
		&& !npp::sci(editor, SCI_INDICATORVALUEAT, indicator, 0) && npp::sci(editor, SCI_INDICATOREND, indicator, 0) >= length;
	if (!_changedProblems.contains(path) && !isMissing)
		return;
	if (_indicator < 0)
	{
		int first = 0;
		if (problems.isEmpty() || !npp::send(NPPM_ALLOCATEINDICATOR, 1, reinterpret_cast<LPARAM>(&first)))
			return;
		_indicator = first;
		applyTheme();
	}
	_changedProblems.remove(path);

	// Notepad++ hears of each of them otherwise
	QList<LRESULT> masks;
	for (HWND one : npp::editors())
	{
		masks.append(npp::sci(one, SCI_GETMODEVENTMASK));
		npp::sci(one, SCI_SETMODEVENTMASK, static_cast<WPARAM>(masks.last() & ~SC_MOD_CHANGEINDICATOR));
	}
	npp::sci(editor, SCI_SETINDICATORCURRENT, static_cast<WPARAM>(_indicator));
	npp::sci(editor, SCI_INDICATORCLEARRANGE, 0, length);
	for (qsizetype i = 0; i < problems.size(); ++i)
	{
		const LRESULT start = npp::sci(editor, SCI_POSITIONFROMLINE, static_cast<WPARAM>(problems[i].line - 1));
		const LRESULT lineEnd = npp::sci(editor, SCI_GETLINEENDPOSITION, static_cast<WPARAM>(problems[i].line - 1));
		if (start < 0 || problems[i].line < 1)
			continue;
		LRESULT from = qMin<LRESULT>(start + qMax(0, problems[i].column - 1), lineEnd);
		LRESULT to = npp::sci(editor, SCI_WORDENDPOSITION, static_cast<WPARAM>(from), true);
		if (problems[i].column == 0) // the whole line, without its indentation
		{
			from = npp::sci(editor, SCI_GETLINEINDENTPOSITION, static_cast<WPARAM>(problems[i].line - 1));
			to = lineEnd;
		}
		if (to <= from)
			to = qMin<LRESULT>(npp::sci(editor, SCI_POSITIONAFTER, static_cast<WPARAM>(from)), lineEnd);
		if (to <= from)
			from = npp::sci(editor, SCI_POSITIONBEFORE, static_cast<WPARAM>(to));
		npp::sci(editor, SCI_SETINDICATORVALUE, static_cast<WPARAM>(i + 1));
		npp::sci(editor, SCI_INDICATORFILLRANGE, static_cast<WPARAM>(from), to - from);
	}
	const QList<HWND> editors = npp::editors();
	for (qsizetype i = 0; i < editors.size(); ++i)
		npp::sci(editors[i], SCI_SETMODEVENTMASK, static_cast<WPARAM>(masks[i]));
}

std::optional<Problem> EditorMarks::problemAt(HWND editor, qsizetype position) const
{
	const LRESULT value = (_indicator < 0) ? 0 : npp::sci(editor, SCI_INDICATORVALUEAT, static_cast<WPARAM>(_indicator), position);
	const QList<Problem> problems = _problems.value(npp::pathIn(editor));
	return (value > 0 && value <= problems.size()) ? std::optional(problems[value - 1]) : std::nullopt;
}

void EditorMarks::refresh()
{
	_refreshTimer.start();
}

void EditorMarks::refreshNow()
{
	_refreshTimer.stop();
	if (!allocate())
		return;
	for (HWND editor : npp::editors())
	{
		const QString path = npp::pathIn(editor);
		if (path.endsWith(u".go"))
			_runnables[path] = runnablesIn(npp::textOf(editor), path.endsWith(u"_test.go"));
		apply(editor, path);
	}
}

// The last line of each variable's name up to where the program is, in the same function
QMap<int, QString> EditorMarks::valuesBeside(HWND editor) const
{
	QMap<int, QString> texts;
	const int here = _execution.line - 1;
	const QStringList lines = npp::textOf(editor).split(u'\n');
	if (_values.isEmpty() || here < 0 || here >= lines.size())
		return texts;
	int first = here;
	while (first > 0 && !lines[first].startsWith(u"func"))
		--first;
	for (const Variable& variable : _values)
	{
		// "&x" is one that has moved to the heap, and "~r0" a result without a name
		const QString name = variable.name.startsWith(u'(') ? QString() : variable.name;
		if (name.isEmpty() || name.startsWith(u'~') || variable.value.isEmpty())
			continue;
		const QRegularExpression word(QStringLiteral("(?<![\\w.\"])%1(?![\\w\"])").arg(QRegularExpression::escape(name)));
		for (int line = here; line >= first; --line)
		{
			if (!lines[line].section(QStringLiteral("//"), 0, 0).contains(word))
				continue;
			QString value = variable.value.simplified();
			if (value.size() > 60)
				value = value.left(59) + u'\u2026';
			QString& text = texts[line];
			if (text.size() < 160)
				text += (text.isEmpty() ? QString() : QStringLiteral("   ")) + name + QStringLiteral(" = ") + value;
			break;
		}
	}
	return texts;
}

void EditorMarks::apply(HWND editor, const QString& path)
{
	const bool isGo = path.endsWith(u".go");
	npp::sci(editor, SCI_SETMARGINWIDTHN, margin, isGo ? marginWidth : 0);
	if (!isGo)
		return;
	underline(editor, path);
	for (int marker = 0; marker < markerCount; ++marker)
		npp::sci(editor, SCI_MARKERDELETEALL, static_cast<WPARAM>(_firstMarker + marker));
	const auto mark = [this, editor](int line, Marker marker) // counted from 1
	{
		npp::sci(editor, SCI_MARKERADD, static_cast<WPARAM>(line - 1), _firstMarker + marker);
	};

	const QMap<int, FileCoverage::Line> coverage = _coverage.value(path);
	for (auto line = coverage.cbegin(); line != coverage.cend(); ++line)
		mark(line.key(), *line == FileCoverage::Line::covered ? coveredMarker : *line == FileCoverage::Line::uncovered ? uncoveredMarker : partialMarker);
	QSet<int> taken;
	for (const ShownBreakpoint& breakpoint : _breakpoints.value(path))
	{
		taken.insert(breakpoint.line);
		mark(breakpoint.line, breakpoint.look == ShownBreakpoint::Look::plain ? breakpointMarker : breakpoint.look == ShownBreakpoint::Look::conditional ? conditionalMarker : inactiveMarker);
	}
	for (const Runnable& runnable : _runnables.value(path))
	{
		if (!taken.contains(runnable.line + 1))
			mark(runnable.line + 1, runMarker);
	}

	npp::sci(editor, SCI_EOLANNOTATIONCLEARALL);
	if (_execution.isValid() && _execution.path == path)
	{
		mark(_execution.line, hereMarker);
		mark(_execution.line, lineMarker);
		const QMap<int, QString> values = valuesBeside(editor);
		if (!values.isEmpty())
		{
			const QColor text = npp::editorForeground();
			const QColor back = npp::editorBackground();
			npp::sci(editor, SCI_STYLESETFORE, valueStyle, colorOf(QColor((text.red() + back.red()) / 2, (text.green() + back.green()) / 2, (text.blue() + back.blue()) / 2)));
			npp::sci(editor, SCI_STYLESETBACK, valueStyle, colorOf(back));
			npp::sci(editor, SCI_STYLESETITALIC, valueStyle, true);
			npp::sci(editor, SCI_EOLANNOTATIONSETVISIBLE, EOLANNOTATION_STANDARD);
			for (auto line = values.cbegin(); line != values.cend(); ++line)
			{
				npp::sci(editor, SCI_EOLANNOTATIONSETTEXT, static_cast<WPARAM>(line.key()), reinterpret_cast<LPARAM>(line->toUtf8().constData()));
				npp::sci(editor, SCI_EOLANNOTATIONSETSTYLE, static_cast<WPARAM>(line.key()), valueStyle);
			}
		}
	}
}

void EditorMarks::handleNotification(const SCNotification& notification)
{
	if (notification.nmhdr.code == NPPN_BUFFERACTIVATED || notification.nmhdr.code == NPPN_LANGCHANGED)
	{
		refresh();
		return;
	}
	if (!npp::isEditor(notification.nmhdr.hwndFrom))
		return;
	auto editor = static_cast<HWND>(notification.nmhdr.hwndFrom);
	switch (notification.nmhdr.code)
	{
		case SCN_MODIFIED:
		{
			if (!(notification.modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)))
				break;
			const QString path = npp::pathIn(editor);
			if (!path.endsWith(u".go"))
				break;
			_runnablesTimer.start();
			// Both editors tell it when they show the same document
			if (notification.linesAdded == 0 || (editor != npp::currentEditor() && npp::pathIn(npp::currentEditor()) == path))
				break;
			const LRESULT line = npp::sci(editor, SCI_LINEFROMPOSITION, static_cast<WPARAM>(notification.position));
			emit linesChanged(path, static_cast<int>(line) + 1, static_cast<int>(notification.linesAdded),
				npp::sci(editor, SCI_POSITIONFROMLINE, static_cast<WPARAM>(line)) == notification.position);
			break;
		}
		case SCN_MARGINCLICK:
		case SCN_MARGINRIGHTCLICK:
		{
			if (notification.margin != margin)
				break;
			const QString path = npp::pathIn(editor);
			const int line = static_cast<int>(npp::sci(editor, SCI_LINEFROMPOSITION, static_cast<WPARAM>(notification.position)));
			if (notification.nmhdr.code == SCN_MARGINRIGHTCLICK)
			{
				emit menuRequested(path, line + 1);
				break;
			}
			const LRESULT markers = npp::sci(editor, SCI_MARKERGET, static_cast<WPARAM>(line));
			if (markers & (1 << (_firstMarker + runMarker)))
			{
				for (const Runnable& runnable : _runnables.value(path))
				{
					if (runnable.line == line)
					{
						emit runnableClicked(path, runnable);
						return;
					}
				}
			}
			emit breakpointClicked(path, line + 1);
			break;
		}
		default:
			break;
	}
}

}
