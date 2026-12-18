// The docked panels: the tree of the projects, the outline of the document, and the results with the problems,
// references, hierarchies and the servers' log.

#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonArray>
#include <QPointer>
#include <QWidget>

#include <functional>

#include "Protocol.h"

class QLineEdit;
class QPlainTextEdit;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace lsp
{
	class LanguageServer;

	// A panel in a dock of Notepad++, which owns it from then on and brings it back at the next start by running the
	// command that shows it
	class Panel : public QWidget
	{
		Q_OBJECT

	public:
		// The command is the index of the menu item that shows and hides the panel, with the ID that Notepad++ gave it
		void dock(const QString& title, int commandIndex, int commandId, unsigned int side);
		void setShown(bool isShown);
		bool isShown() const { return _isShown; }

	signals:
		void shownChanged(bool isShown);

	protected:
		bool event(QEvent* event) override;

	private:
		int _commandId = 0;
		bool _isShown = false;
		std::wstring _title;
		std::wstring _moduleName;
	};

	class ProjectPanel : public Panel
	{
		Q_OBJECT

	public:
		ProjectPanel();

		void addProject(const QString& root);
		void removeProject(const QString& root);
		void showFile(const QString& root, const QString& path); // selects it, opening the folders on its way

	signals:
		void fileActivated(const QString& path);
		void openProjectRequested();
		void closeProjectRequested(const QString& root);
		void findInFilesRequested(const QString& folder);

	private:
		void fill(QTreeWidgetItem* folder);
		void refresh(const QString& path);
		void showContextMenu(const QPoint& position);
		static QString pathOf(const QTreeWidgetItem* item);

		QTreeWidget* _tree = nullptr;
		QFileSystemWatcher _watcher;
		QHash<QString, QTreeWidgetItem*> _folders; // the filled ones, by path
	};

	class OutlinePanel : public Panel
	{
		Q_OBJECT

	public:
		OutlinePanel();

		void setSymbols(const QJsonArray& symbols); // DocumentSymbol or SymbolInformation
		void showPosition(const Position& position); // selects the symbol there

	signals:
		void symbolActivated(const lsp::Range& range);

	private:
		void filter();

		QLineEdit* _filter = nullptr;
		QTreeWidget* _tree = nullptr;
		QJsonArray _symbols;
	};

	struct HierarchyDirection
	{
		QString title;
		QString method; // "callHierarchy/incomingCalls"
		QString itemKey; // "from" of an incoming call; none where the answer has the items themselves
	};

	class ResultsPanel : public Panel
	{
		Q_OBJECT

	public:
		enum Tab { problemsTab, referencesTab, callsTab, typesTab, logTab };

		ResultsPanel();

		void showTab(Tab tab);
		void setProblems(const QString& path, const QJsonArray& diagnostics);
		// Each location with the text of its line
		void setReferences(const QString& title, const QList<std::pair<Location, QString>>& references);
		void setHierarchy(Tab tab, LanguageServer* server, const QJsonArray& roots, const QList<HierarchyDirection>& directions);
		void appendLog(const QString& line);

	signals:
		void locationActivated(const lsp::Location& location);

	private:
		QTreeWidget* addTree(const QString& name, const QString& title);
		void activate(QTreeWidgetItem* item);
		void expandHierarchy(Tab tab, QTreeWidgetItem* item);
		static QTreeWidgetItem* hierarchyItem(const QJsonObject& json, const Location& location);

		QTabWidget* _tabs = nullptr;
		QTreeWidget* _trees[4]{};
		QPlainTextEdit* _log = nullptr;
		QHash<QString, QTreeWidgetItem*> _problemFiles;
		int _problemCount = 0;

		struct Hierarchy
		{
			QPointer<LanguageServer> server;
			QList<HierarchyDirection> directions;
		};
		QHash<int, Hierarchy> _hierarchies; // by tab
	};

	// "Error", "Warning"... and an icon, of a DiagnosticSeverity
	QString severityName(int severity);
	QColor severityColor(int severity, bool isDark);
}
