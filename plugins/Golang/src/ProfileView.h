// A profile as a flame graph and as a list of functions.

#pragma once

#include <QAbstractScrollArea>
#include <QTreeWidget>
#include <QWidget>

#include <memory>
#include <vector>

#include "GoOutput.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QTabWidget;
class QToolButton;

namespace golang
{
	// Each function over those that it calls, as wide as what they cost. A click shows one alone, a double click opens it.
	class FlameGraph : public QAbstractScrollArea
	{
		Q_OBJECT

	public:
		explicit FlameGraph(QWidget* parent = nullptr);
		void setProfile(const Profile& profile, int type, const QString& module);
		void setFilter(const QString& text);

		struct Node
		{
			QString function;
			QString file;
			int line = 0;
			qint64 value = 0;
			qint64 self = 0;
			Node* parent = nullptr;
			std::vector<std::unique_ptr<Node>> children;
		};
		const Node* root() const { return _root.get(); }
		QRectF rectOf(const Node* node) const; // in the viewport, or empty if it is not shown

	signals:
		void placeClicked(const golang::Place& place);

	protected:
		bool viewportEvent(QEvent* event) override;
		void paintEvent(QPaintEvent* event) override;
		void resizeEvent(QResizeEvent* event) override;
		void mousePressEvent(QMouseEvent* event) override;
		void mouseDoubleClickEvent(QMouseEvent* event) override;

	private:
		struct Box
		{
			const Node* node;
			QRectF rect; // before scrolling
		};
		void layoutBoxes();
		const Node* nodeAt(const QPointF& point) const;
		int groupOf(const Node* node) const; // the project's code, other packages, or Go's own

		std::unique_ptr<Node> _root;
		const Node* _zoomed = nullptr;
		std::vector<Box> _boxes;
		QString _type;
		QString _module;
		QString _filter;
	};

	class ProfileView : public QWidget
	{
		Q_OBJECT

	public:
		explicit ProfileView(QWidget* parent = nullptr);
		void setProfile(const QString& title, const QString& file, const Profile& profile, const QString& module);
		void setMessage(const QString& message);
		QTreeWidget* functions() const { return _functions; }
		FlameGraph* graph() const { return _graph; }

	signals:
		void placeClicked(const golang::Place& place);
		void browserRequested(const QString& file); // with go tool pprof's own pages
		void openRequested(); // of a file or a running program

	private:
		void showType();
		void updateFilter();

		Profile _profile;
		QString _module;
		QString _title;
		QString _file;
		QLabel* _status = nullptr;
		QComboBox* _types = nullptr;
		QLineEdit* _filter = nullptr;
		QToolButton* _browser = nullptr;
		QTabWidget* _tabs = nullptr;
		FlameGraph* _graph = nullptr;
		QTreeWidget* _functions = nullptr;
	};
}
