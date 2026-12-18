// The panel's page for debugging: goroutines, their frames, variables, watches, breakpoints and the program's output.

#pragma once

#include <QHash>
#include <QSet>
#include <QWidget>

#include "Debugger.h"

class QAction;
class QComboBox;
class QLabel;
class QLineEdit;
class QTabWidget;
class QToolBar;
class QTreeWidget;
class QTreeWidgetItem;

namespace golang
{
	class ConsoleView;

	class DebugView : public QWidget
	{
		Q_OBJECT

	public:
		DebugView(Debugger* debugger, QWidget* parent);
		ConsoleView* console() const { return _console; }
		void setWatches(const QStringList& watches);
		void setBreakpoints(const QList<Breakpoint>& breakpoints, const QString& folder);
		void start();
		void evaluate(const QString& expression); // in the line for expressions
		void addWatch(const QString& expression);
		QTreeWidget* variablesTree() const { return _variables; }
		QTreeWidget* framesTree() const { return _frames; }

	signals:
		void placeClicked(const golang::Place& place);
		void watchesChanged(const QStringList& watches);
		void breakpointToggled(const golang::Place& place, bool isEnabled);
		void breakpointEdited(const golang::Place& place);
		void breakpointRemoved(const golang::Place& place);
		void runToCaretRequested();
		void stopRequested();
		void restartRequested();
		void localsChanged(const QList<golang::Variable>& locals); // for the editor

	private:
		void updateState();
		void clear();
		void showFrames();
		void showGoroutines();
		void reload(); // the variables and watches
		void fill(QTreeWidgetItem* parent, const QList<Variable>& variables);
		void show(QTreeWidgetItem* row, const Variable& variable, const QString& path);
		void expand(QTreeWidgetItem* row);
		void edited(QTreeWidgetItem* row);
		void variablesMenu(const QPoint& point);
		void breakpointsMenu(const QPoint& point);
		void runExpression();
		Variable variableOf(const QTreeWidgetItem* row) const;
		QStringList watches() const;

		Debugger* _debugger;
		QToolBar* _tools = nullptr;
		QAction* _resume = nullptr;
		QAction* _pause = nullptr;
		QAction* _stop = nullptr;
		QList<QAction*> _steps;
		QLabel* _status = nullptr;
		QComboBox* _goroutines = nullptr;
		QTreeWidget* _frames = nullptr;
		QTreeWidget* _variables = nullptr;
		QTreeWidgetItem* _locals = nullptr;
		QTreeWidgetItem* _watches = nullptr;
		QTreeWidget* _breakpoints = nullptr;
		QTabWidget* _tabs = nullptr;
		ConsoleView* _console = nullptr;
		QLineEdit* _expression = nullptr;
		QString _why;
		QTimer _clearTimer;
		QSet<QString> _expanded; // paths that stay open from stop to stop
		QHash<QString, QString> _values; // of the last stop, to see what has changed
		QHash<QString, QString> _newValues;
		QString _function; // that they are of
		bool _isFilling = false;
	};
}
