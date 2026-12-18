#include "Panels.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

#include "Docking.h"
#include "dockingResource.h"

#include "LanguageServer.h"
#include "Npp.h"

namespace lsp
{

namespace
{
	constexpr int pathRole = Qt::UserRole;
	constexpr int rangeRole = Qt::UserRole + 1;
	constexpr int jsonRole = Qt::UserRole + 2;
	constexpr int directionRole = Qt::UserRole + 3; // of a hierarchy's item, the index of the direction its children are in
	constexpr int isFilledRole = Qt::UserRole + 4;

	QTreeWidget* makeTree(QWidget* parent, const QString& name)
	{
		auto* tree = new QTreeWidget(parent);
		tree->setObjectName(name);
		tree->setHeaderHidden(true);
		tree->setUniformRowHeights(true);
		tree->setFrameShape(QFrame::NoFrame);
		tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
		return tree;
	}

	QIcon severityIcon(int severity)
	{
		static QHash<int, QIcon> icons;
		QIcon& icon = icons[severity];
		if (icon.isNull())
		{
			for (const int size : { 16, 32, 48 })
			{
				QPixmap pixmap(size, size);
				pixmap.fill(Qt::transparent);
				QPainter painter(&pixmap);
				painter.setRenderHint(QPainter::Antialiasing);
				painter.setPen(Qt::NoPen);
				painter.setBrush(severityColor(severity, false));
				const qreal margin = size / 5.0;
				painter.drawEllipse(QRectF(margin, margin, size - 2 * margin, size - 2 * margin));
				painter.end();
				icon.addPixmap(pixmap);
			}
		}
		return icon;
	}

	void setLocation(QTreeWidgetItem* item, const Location& location)
	{
		item->setData(0, pathRole, location.path);
		item->setData(0, rangeRole, QVariant::fromValue(location.range));
	}
}

QString severityName(int severity)
{
	switch (severity)
	{
		case 2: return Panel::tr("Warning");
		case 3: return Panel::tr("Information");
		case 4: return Panel::tr("Hint");
		default: return Panel::tr("Error"); // also without any
	}
}

QColor severityColor(int severity, bool isDark)
{
	switch (severity)
	{
		case 2: return isDark ? QColor(0xe5, 0xc0, 0x40) : QColor(0xc8, 0x8a, 0x00);
		case 3: return isDark ? QColor(0x5c, 0xa8, 0xf0) : QColor(0x1f, 0x6f, 0xc4);
		case 4: return QColor(0x8c, 0x8c, 0x8c);
		default: return isDark ? QColor(0xf4, 0x5b, 0x5b) : QColor(0xd6, 0x1f, 0x1f);
	}
}

// ---- Panel ----

void Panel::dock(const QString& title, int commandIndex, int commandId, unsigned int side)
{
	_commandId = commandId;
	_title = title.toStdWString();
	_moduleName = L"LanguageClient.so";
	setWindowTitle(title);

	DockedWidgetData data;
	data.hClient = this;
	data.pszName = _title.c_str();
	data.dlgID = commandIndex;
	data.uMask = side;
	data.pszModuleName = _moduleName.c_str();
	npp::send(NPPM_DMMREGASDCKDLG, 0, reinterpret_cast<LPARAM>(&data));
}

void Panel::setShown(bool isShown)
{
	npp::send(isShown ? NPPM_DMMSHOW : NPPM_DMMHIDE, 0, reinterpret_cast<LPARAM>(static_cast<HWND>(this)));
	npp::setMenuItemCheck(_commandId, isShown);
	_isShown = isShown;
	emit shownChanged(isShown);
}

bool Panel::event(QEvent* event)
{
	if (event->type() == NppMessageEvent::eventType)
	{
		const auto* message = static_cast<NppMessageEvent*>(event);
		if (message->message == WM_NOTIFY && LOWORD(reinterpret_cast<const NMHDR*>(message->lParam)->code) == DMN_CLOSE)
		{
			npp::setMenuItemCheck(_commandId, false);
			_isShown = false;
			emit shownChanged(false);
		}
		return true;
	}
	return QWidget::event(event);
}

// ---- ProjectPanel ----

ProjectPanel::ProjectPanel()
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	_tree = makeTree(this, QStringLiteral("lspProjectTree"));
	_tree->setContextMenuPolicy(Qt::CustomContextMenu);
	layout->addWidget(_tree);

	connect(_tree, &QTreeWidget::itemExpanded, this, &ProjectPanel::fill);
	connect(_tree, &QTreeWidget::itemActivated, this, [this](const QTreeWidgetItem* item)
	{
		const QString path = pathOf(item);
		if (QFileInfo(path).isFile())
			emit fileActivated(path);
	});
	connect(_tree, &QWidget::customContextMenuRequested, this, &ProjectPanel::showContextMenu);
	connect(&_watcher, &QFileSystemWatcher::directoryChanged, this, &ProjectPanel::refresh);
}

QString ProjectPanel::pathOf(const QTreeWidgetItem* item)
{
	return item ? item->data(0, pathRole).toString() : QString();
}

void ProjectPanel::addProject(const QString& root)
{
	const QString name = QFileInfo(root).fileName();
	auto* item = new QTreeWidgetItem(_tree, { name.isEmpty() ? root : name });
	item->setToolTip(0, root);
	item->setData(0, pathRole, root);
	item->setIcon(0, QFileIconProvider().icon(QFileIconProvider::Folder));
	item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
	QFont font = item->font(0);
	font.setBold(true);
	item->setFont(0, font);
	item->setExpanded(true);
}

void ProjectPanel::removeProject(const QString& root)
{
	for (int i = _tree->topLevelItemCount() - 1; i >= 0; --i)
	{
		if (pathOf(_tree->topLevelItem(i)) == root)
			delete _tree->takeTopLevelItem(i);
	}
	// A folder may still be in another project that holds it
	_folders.removeIf([this](const auto& entry)
	{
		for (QTreeWidgetItemIterator it(_tree); *it; ++it)
		{
			if (*it == entry.value())
				return false;
		}
		_watcher.removePath(entry.key());
		return true;
	});
}

void ProjectPanel::fill(QTreeWidgetItem* folder)
{
	const QString path = pathOf(folder);
	if (folder->data(0, isFilledRole).toBool())
		return;
	folder->setData(0, isFilledRole, true);
	_folders.insert(path, folder);
	_watcher.addPath(path);
	refresh(path);
}

// Keeps the folders that are open, as the items of what is still there stay
void ProjectPanel::refresh(const QString& path)
{
	QTreeWidgetItem* folder = _folders.value(path);
	if (!folder)
		return;

	const QFileIconProvider icons;
	const QFileInfoList entries = QDir(path).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDir::DirsFirst | QDir::Name | QDir::IgnoreCase);
	QHash<QString, QTreeWidgetItem*> old;
	for (int i = 0; i < folder->childCount(); ++i)
		old.insert(pathOf(folder->child(i)), folder->child(i));

	int row = 0;
	for (const QFileInfo& entry : entries)
	{
		if (entry.fileName() == u".git")
			continue;
		const QString child = path + (path.endsWith(u'/') ? QString() : QStringLiteral("/")) + entry.fileName();
		QTreeWidgetItem* item = old.take(child);
		const bool isFolderItem = item && item->childIndicatorPolicy() == QTreeWidgetItem::ShowIndicator;
		if (item && isFolderItem != entry.isDir()) // replaced by the other kind
		{
			old.insert(child, item);
			item = nullptr;
		}
		if (!item)
		{
			item = new QTreeWidgetItem({ entry.fileName() });
			item->setData(0, pathRole, child);
			item->setIcon(0, icons.icon(entry.isDir() ? QFileIconProvider::Folder : QFileIconProvider::File));
			if (entry.isDir())
				item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
			folder->insertChild(row, item);
		}
		++row;
	}
	for (QTreeWidgetItem* gone : std::as_const(old))
	{
		const QString gonePath = pathOf(gone);
		_folders.removeIf([this, &gonePath](const auto& entry)
		{
			if (entry.key() != gonePath && !entry.key().startsWith(gonePath + u'/'))
				return false;
			_watcher.removePath(entry.key());
			return true;
		});
		delete gone;
	}
}

void ProjectPanel::showFile(const QString& root, const QString& path)
{
	QTreeWidgetItem* item = nullptr;
	for (int i = 0; i < _tree->topLevelItemCount(); ++i)
	{
		if (pathOf(_tree->topLevelItem(i)) == root)
			item = _tree->topLevelItem(i);
	}
	const QStringList names = path.mid(root.size()).split(u'/', Qt::SkipEmptyParts);
	for (const QString& name : names)
	{
		if (!item)
			return;
		item->setExpanded(true);
		fill(item);
		QTreeWidgetItem* next = nullptr;
		for (int i = 0; i < item->childCount(); ++i)
		{
			if (item->child(i)->text(0) == name)
				next = item->child(i);
		}
		item = next;
	}
	if (item)
	{
		_tree->setCurrentItem(item);
		_tree->scrollToItem(item);
	}
}

void ProjectPanel::showContextMenu(const QPoint& position)
{
	auto* menu = new QMenu(this);
	menu->setAttribute(Qt::WA_DeleteOnClose);
	QTreeWidgetItem* item = _tree->itemAt(position);
	if (item)
	{
		const QString path = pathOf(item);
		const bool isFile = QFileInfo(path).isFile();
		const QString folder = isFile ? QFileInfo(path).path() : path;
		if (isFile)
			menu->addAction(tr("Open"), this, [this, path]() { emit fileActivated(path); });
		menu->addAction(tr("Find in Files..."), this, [this, folder]() { emit findInFilesRequested(folder); });
		menu->addAction(tr("Open Containing Folder in File Manager"), this, [folder]() { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); });
		menu->addAction(tr("Copy Full Path"), this, [path]() { QApplication::clipboard()->setText(path); });
		menu->addSeparator();
		while (item->parent())
			item = item->parent();
		const QString root = pathOf(item);
		menu->addAction(tr("Close Project \"%1\"").arg(item->text(0)), this, [this, root]() { emit closeProjectRequested(root); });
	}
	menu->addAction(tr("Open Folder as Project..."), this, &ProjectPanel::openProjectRequested);
	menu->popup(_tree->viewport()->mapToGlobal(position));
}

// ---- OutlinePanel ----

OutlinePanel::OutlinePanel()
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	_filter = new QLineEdit(this);
	_filter->setPlaceholderText(tr("Filter"));
	_filter->setClearButtonEnabled(true);
	_tree = makeTree(this, QStringLiteral("lspOutlineTree"));
	_tree->setColumnCount(2);
	_tree->header()->setStretchLastSection(true);
	_tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	layout->addWidget(_filter);
	layout->addWidget(_tree);

	connect(_filter, &QLineEdit::textChanged, this, &OutlinePanel::filter);
	const auto activate = [this](const QTreeWidgetItem* item) { emit symbolActivated(item->data(0, rangeRole).value<Range>()); };
	connect(_tree, &QTreeWidget::itemActivated, this, activate);
	connect(_tree, &QTreeWidget::itemClicked, this, activate);
}

namespace
{
	constexpr int fullRangeRole = Qt::UserRole + 5;

	void addSymbols(QTreeWidget* tree, QTreeWidgetItem* parent, const QJsonArray& symbols)
	{
		for (const QJsonValue& symbol : symbols)
		{
			auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
			const int kind = symbol[u"kind"].toInt();
			const bool isFlat = symbol.toObject().contains(u"location"); // SymbolInformation
			const Range full = rangeFrom(isFlat ? symbol[u"location"][u"range"] : symbol[u"range"]);
			item->setText(0, symbol[u"name"].toString());
			item->setText(1, isFlat ? symbol[u"containerName"].toString() : symbol[u"detail"].toString());
			item->setForeground(1, tree->palette().brush(QPalette::Disabled, QPalette::Text));
			item->setIcon(0, symbolKindIcon(kind));
			item->setToolTip(0, symbolKindName(kind) + u' ' + item->text(0) + (item->text(1).isEmpty() ? QString() : QStringLiteral(": ") + item->text(1)));
			item->setData(0, rangeRole, QVariant::fromValue(isFlat ? full : rangeFrom(symbol[u"selectionRange"])));
			item->setData(0, fullRangeRole, QVariant::fromValue(full));
			addSymbols(tree, item, symbol[u"children"].toArray());
		}
	}
}

void OutlinePanel::setSymbols(const QJsonArray& symbols)
{
	if (symbols == _symbols)
		return;
	_symbols = symbols;
	_tree->clear();
	addSymbols(_tree, nullptr, symbols);
	_tree->expandAll();
	filter();
}

void OutlinePanel::filter()
{
	const QString text = _filter->text();
	// An item stays with what is below it when its name fits, and so do those above it
	const auto apply = [&text](const auto& self, QTreeWidgetItem* item, bool isParentMatched) -> bool
	{
		const bool isMatched = isParentMatched || text.isEmpty() || item->text(0).contains(text, Qt::CaseInsensitive);
		bool isShown = isMatched;
		for (int i = 0; i < item->childCount(); ++i)
			isShown |= self(self, item->child(i), isMatched);
		item->setHidden(!isShown);
		return isShown;
	};
	for (int i = 0; i < _tree->topLevelItemCount(); ++i)
		apply(apply, _tree->topLevelItem(i), false);
}

void OutlinePanel::showPosition(const Position& position)
{
	QTreeWidgetItem* found = nullptr;
	for (QTreeWidgetItemIterator it(_tree); *it; ++it)
	{
		if ((*it)->data(0, fullRangeRole).value<Range>().touches(position)) // the innermost comes last
			found = *it;
	}
	_tree->setCurrentItem(found);
	if (found)
		_tree->scrollToItem(found);
}

// ---- ResultsPanel ----

ResultsPanel::ResultsPanel()
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	_tabs = new QTabWidget(this);
	_tabs->setObjectName(QStringLiteral("lspResults"));
	_tabs->setDocumentMode(true);
	layout->addWidget(_tabs);

	_trees[problemsTab] = addTree(QStringLiteral("lspProblems"), tr("Problems"));
	_trees[referencesTab] = addTree(QStringLiteral("lspReferences"), tr("References"));
	_trees[callsTab] = addTree(QStringLiteral("lspCalls"), tr("Call Hierarchy"));
	_trees[typesTab] = addTree(QStringLiteral("lspTypes"), tr("Type Hierarchy"));
	for (const Tab tab : { callsTab, typesTab })
	{
		connect(_trees[tab], &QTreeWidget::itemExpanded, this, [this, tab](QTreeWidgetItem* item) { expandHierarchy(tab, item); });
		_trees[tab]->setColumnCount(2);
		_trees[tab]->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	}

	_log = new QPlainTextEdit(this);
	_log->setObjectName(QStringLiteral("lspLog"));
	_log->setReadOnly(true);
	_log->setFrameShape(QFrame::NoFrame);
	_log->setMaximumBlockCount(2000);
	_log->setLineWrapMode(QPlainTextEdit::NoWrap);
	_tabs->addTab(_log, tr("Server Log"));
}

QTreeWidget* ResultsPanel::addTree(const QString& name, const QString& title)
{
	QTreeWidget* tree = makeTree(this, name);
	tree->setExpandsOnDoubleClick(false); // a double click goes there
	connect(tree, &QTreeWidget::itemActivated, this, &ResultsPanel::activate);
	_tabs->addTab(tree, title);
	return tree;
}

void ResultsPanel::showTab(Tab tab)
{
	_tabs->setCurrentIndex(tab);
}

void ResultsPanel::activate(QTreeWidgetItem* item)
{
	const QVariant range = item->data(0, rangeRole);
	if (range.isValid())
		emit locationActivated({ item->data(0, pathRole).toString(), range.value<Range>() });
	else
		item->setExpanded(!item->isExpanded());
}

void ResultsPanel::setProblems(const QString& path, const QJsonArray& diagnostics)
{
	QTreeWidgetItem* file = _problemFiles.take(path);
	if (file)
	{
		_problemCount -= file->childCount();
		delete file;
	}
	if (!diagnostics.isEmpty())
	{
		// The files by name, and the problems of each by line
		int row = 0;
		while (row < _trees[problemsTab]->topLevelItemCount()
			&& _trees[problemsTab]->topLevelItem(row)->text(0).localeAwareCompare(QFileInfo(path).fileName()) < 0)
			++row;
		file = new QTreeWidgetItem;
		_trees[problemsTab]->insertTopLevelItem(row, file);
		file->setText(0, QStringLiteral("%1 (%2)").arg(QFileInfo(path).fileName()).arg(diagnostics.size()));
		file->setToolTip(0, path);
		_problemFiles.insert(path, file);
		QList<QJsonValue> sorted(diagnostics.cbegin(), diagnostics.cend());
		std::stable_sort(sorted.begin(), sorted.end(), [](const QJsonValue& a, const QJsonValue& b)
		{
			return positionFrom(a[u"range"][u"start"]) < positionFrom(b[u"range"][u"start"]);
		});
		for (const QJsonValue& diagnostic : std::as_const(sorted))
		{
			auto* item = new QTreeWidgetItem(file);
			const Location location{ path, rangeFrom(diagnostic[u"range"]) };
			const int severity = diagnostic[u"severity"].toInt(1);
			const QString message = diagnostic[u"message"].toString();
			item->setText(0, tr("Line %1: %2").arg(location.range.start.line + 1).arg(message.simplified()));
			item->setToolTip(0, severityName(severity) + QStringLiteral(": ") + message);
			item->setIcon(0, severityIcon(severity));
			setLocation(item, location);
		}
		file->setExpanded(true);
		_problemCount += static_cast<int>(diagnostics.size());
	}
	_tabs->setTabText(problemsTab, _problemCount ? tr("Problems (%1)").arg(_problemCount) : tr("Problems"));
}

void ResultsPanel::setReferences(const QString& title, const QList<std::pair<Location, QString>>& references)
{
	QTreeWidget* tree = _trees[referencesTab];
	tree->clear();
	auto* top = new QTreeWidgetItem(tree, { title });
	QHash<QString, QTreeWidgetItem*> files;
	for (const auto& [location, line] : references)
	{
		QTreeWidgetItem*& file = files[location.path];
		if (!file)
		{
			file = new QTreeWidgetItem(top, { QFileInfo(location.path).fileName() });
			file->setToolTip(0, location.path);
		}
		auto* item = new QTreeWidgetItem(file, { QStringLiteral("%1: %2").arg(location.range.start.line + 1).arg(line.trimmed()) });
		setLocation(item, location);
	}
	for (QTreeWidgetItem* file : std::as_const(files))
		file->setText(0, QStringLiteral("%1 (%2)").arg(file->text(0)).arg(file->childCount()));
	tree->expandAll();
}

QTreeWidgetItem* ResultsPanel::hierarchyItem(const QJsonObject& json, const Location& location)
{
	const int kind = json[u"kind"].toInt();
	auto* item = new QTreeWidgetItem({ json[u"name"].toString(), json[u"detail"].toString() });
	if (item->text(1).isEmpty())
		item->setText(1, QFileInfo(location.path).fileName());
	item->setIcon(0, symbolKindIcon(kind));
	item->setToolTip(0, QStringLiteral("%1 %2\n%3:%4").arg(symbolKindName(kind), item->text(0), location.path).arg(location.range.start.line + 1));
	item->setData(0, jsonRole, json);
	setLocation(item, location);
	return item;
}

void ResultsPanel::setHierarchy(Tab tab, LanguageServer* server, const QJsonArray& roots, const QList<HierarchyDirection>& directions)
{
	QTreeWidget* tree = _trees[tab];
	tree->clear();
	_hierarchies.insert(tab, { server, directions });
	for (const QJsonValue& root : roots)
	{
		const QJsonObject json = root.toObject();
		QTreeWidgetItem* item = hierarchyItem(json, { pathFromUri(json[u"uri"].toString()), rangeFrom(json[u"selectionRange"]) });
		tree->addTopLevelItem(item);
		for (int i = 0; i < directions.size(); ++i)
		{
			auto* group = new QTreeWidgetItem(item, { directions[i].title });
			group->setData(0, jsonRole, json);
			group->setData(0, directionRole, i);
			group->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
			group->setExpanded(true);
		}
		item->setExpanded(true);
	}
}

void ResultsPanel::expandHierarchy(Tab tab, QTreeWidgetItem* item)
{
	const Hierarchy hierarchy = _hierarchies.value(tab);
	const QVariant direction = item->data(0, directionRole);
	if (!direction.isValid() || item->data(0, isFilledRole).toBool() || !hierarchy.server)
		return;
	item->setData(0, isFilledRole, true);

	// The item may be gone by the time the answer comes, so it is looked up again by a number of its own
	static int lastNumber = 0;
	const int number = ++lastNumber;
	constexpr int numberRole = Qt::UserRole + 6;
	item->setData(0, numberRole, number);

	const HierarchyDirection asked = hierarchy.directions[direction.toInt()];
	hierarchy.server->request(asked.method, { { QStringLiteral("item"), item->data(0, jsonRole).toJsonObject() } }, this,
		[this, tab, number, asked, direction](const QJsonValue& result, const QString&)
	{
		QTreeWidgetItem* parent = nullptr;
		for (QTreeWidgetItemIterator it(_trees[tab]); *it && !parent; ++it)
		{
			if ((*it)->data(0, numberRole).toInt() == number)
				parent = *it;
		}
		if (!parent)
			return;
		const QJsonArray answers = result.toArray();
		for (const QJsonValue& answer : answers)
		{
			const QJsonObject json = asked.itemKey.isEmpty() ? answer.toObject() : answer[asked.itemKey].toObject();
			Location location{ pathFromUri(json[u"uri"].toString()), rangeFrom(json[u"selectionRange"]) };
			if (asked.itemKey == u"from") // a caller is shown where it calls
			{
				const QJsonArray ranges = answer[u"fromRanges"].toArray();
				if (!ranges.isEmpty())
					location.range = rangeFrom(ranges.first());
			}
			QTreeWidgetItem* child = hierarchyItem(json, location);
			child->setData(0, directionRole, direction);
			child->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
			parent->addChild(child);
		}
		if (answers.isEmpty())
			parent->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicator);
	});
}

void ResultsPanel::appendLog(const QString& line)
{
	_log->appendPlainText(line);
}

}
