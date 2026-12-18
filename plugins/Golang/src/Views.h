// The panel's pages for output, problems, tests and coverage.

#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QPlainTextEdit>
#include <QTreeWidget>
#include <QWidget>

#include "GoOutput.h"

class QLabel;
class QLineEdit;
class QToolButton;
class QSplitter;

namespace golang
{
	// Output as in a terminal, in colours, where a click on a place in a file opens it
	class OutputText : public QPlainTextEdit
	{
		Q_OBJECT

	public:
		explicit OutputText(QWidget* parent = nullptr);
		enum class Kind { output, error, message };
		void add(const QString& text, Kind kind = Kind::output);
		void clearAll();
		void setFolders(const QStringList& folders) { _folders = folders; } // where relative paths may start

	signals:
		void placeClicked(const golang::Place& place);

	protected:
		void mouseMoveEvent(QMouseEvent* event) override;
		void mouseReleaseEvent(QMouseEvent* event) override;
		void leaveEvent(QEvent* event) override;
		void contextMenuEvent(QContextMenuEvent* event) override;

	private:
		Place placeAt(const QPoint& point, QTextCursor* text = nullptr) const;
		void addParts(const QList<StyledText>& parts, Kind kind);
		QStringList _folders;
		AnsiText _ansi[2];
	};

	// A program's output and a line for its input
	class ConsoleView : public QWidget
	{
		Q_OBJECT

	public:
		explicit ConsoleView(QWidget* parent = nullptr);
		OutputText* text() const { return _text; }
		void setRunning(bool isRunning);

	signals:
		void entered(const QString& line);
		void endOfInput();

	protected:
		bool eventFilter(QObject* watched, QEvent* event) override;

	private:
		OutputText* _text = nullptr;
		QLineEdit* _input = nullptr;
		QStringList _history;
		qsizetype _historyIndex = 0;
	};

	class ProblemsView : public QWidget
	{
		Q_OBJECT

	public:
		explicit ProblemsView(QWidget* parent = nullptr);
		void setProblems(const QString& title, const QList<Problem>& problems, const QStringList& folders);
		int count() const;
		QString title() const { return _title; }

	signals:
		void placeClicked(const golang::Place& place);
		void inspectRequested(const QString& tool);

	private:
		QTreeWidget* _tree = nullptr;
		QLabel* _status = nullptr;
		QString _title;
	};

	class TestsView : public QWidget
	{
		Q_OBJECT

	public:
		explicit TestsView(QWidget* parent = nullptr);
		void start(const QString& title);
		void add(const TestEvent& event);
		void addText(const QString& text, bool isError); // what is not of a test
		void finish(const QString& how);
		void setPackageFolders(const QHash<QString, QString>& folders) { _folders = folders; }
		struct Test { QString package; QString name; };
		QList<Test> failed() const;
		int count(TestEvent::Action action) const { return _counts.value(action); }
		QTreeWidget* tree() const { return _tree; }
		OutputText* text() const { return _text; }

	signals:
		void runRequested(const QList<golang::TestsView::Test>& tests, bool isDebug);
		void rerunRequested();
		void placeClicked(const golang::Place& place);
		void finishedAll();

	private:
		struct Item
		{
			QTreeWidgetItem* row = nullptr;
			TestEvent::Action state = TestEvent::Action::run;
			QList<std::pair<QString, bool>> output; // and if it is an error's
			qsizetype size = 0;
		};
		Item& itemOf(const QString& package, const QString& test);
		void setState(Item& item, TestEvent::Action state);
		void showOutput();
		void updateStatus();
		void updateFilter();
		void goTo(QTreeWidgetItem* row);
		void contextMenu(const QPoint& point);
		std::pair<QString, QString> keyOf(const QTreeWidgetItem* row) const;

		QTreeWidget* _tree = nullptr;
		OutputText* _text = nullptr;
		QLabel* _status = nullptr;
		QToolButton* _rerunFailed = nullptr;
		QToolButton* _hidesPassed = nullptr;
		QHash<std::pair<QString, QString>, Item> _items;
		QHash<QString, QString> _folders;
		QHash<TestEvent::Action, int> _counts;
		QElapsedTimer _clock;
		QString _title;
		bool _isRunning = false;
	};

	class CoverageView : public QWidget
	{
		Q_OBJECT

	public:
		explicit CoverageView(QWidget* parent = nullptr);
		void setCoverage(const Coverage& coverage); // by path
		QTreeWidget* tree() const { return _tree; }

	signals:
		void placeClicked(const golang::Place& place);
		void cleared();

	private:
		QTreeWidget* _tree = nullptr;
		QLabel* _status = nullptr;
	};

	// Where a test of a package is written
	Place placeOfTest(const QString& folder, const QString& test);
}
