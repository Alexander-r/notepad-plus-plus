// What the plugin shows in the editors: a margin with breakpoints, what can be run and coverage, and while debugging the
// line where the program is, with the values of its variables beside the code.

#pragma once

#include <QHash>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QTimer>

#include "Debugger.h"
#include "GoOutput.h"
#include "Settings.h"

struct SCNotification;

namespace golang
{
	class EditorMarks : public QObject
	{
		Q_OBJECT

	public:
		explicit EditorMarks(QObject* parent = nullptr);

		struct ShownBreakpoint
		{
			int line = 0;
			enum class Look { plain, conditional, inactive } look = Look::plain;
		};
		void setBreakpoints(const QHash<QString, QList<ShownBreakpoint>>& breakpoints);
		void setExecution(const Place& place, bool isInnermost); // an invalid place for none
		void setValues(const QList<Variable>& variables); // of the function at the place of setExecution()
		void setCoverage(const QHash<QString, QMap<int, FileCoverage::Line>>& coverage);

		// Underlined in the text, by their files
		void setProblems(const QHash<QString, QList<Problem>>& problems);
		std::optional<Problem> problemAt(HWND editor, qsizetype position) const;

		void refresh(); // both editors, at the next moment
		void applyTheme();
		void handleNotification(const SCNotification& notification);
		static constexpr int margin = 4; // which Notepad++ leaves free

	signals:
		void breakpointClicked(const QString& path, int line);
		void runnableClicked(const QString& path, const golang::Runnable& runnable);
		void menuRequested(const QString& path, int line);
		void linesChanged(const QString& path, int line, int added, bool isAtLineStart); // counted from 1

	private:
		void refreshNow();
		void apply(HWND editor, const QString& path);
		QMap<int, QString> valuesBeside(HWND editor) const;
		bool allocate();
		void underline(HWND editor, const QString& path);

		enum Marker { coveredMarker, uncoveredMarker, partialMarker, runMarker, breakpointMarker, conditionalMarker, inactiveMarker, lineMarker, hereMarker, markerCount };
		int _firstMarker = -1;
		int _indicator = -1;
		QHash<QString, QList<Problem>> _problems;
		QSet<QString> _changedProblems; // the files where the text does not show them yet
		QHash<QString, QList<ShownBreakpoint>> _breakpoints;
		QHash<QString, QMap<int, FileCoverage::Line>> _coverage;
		QHash<QString, QList<Runnable>> _runnables;
		Place _execution;
		bool _isInnermost = true;
		QList<Variable> _values;
		QTimer _refreshTimer;
		QTimer _runnablesTimer; // after typing
	};
}
