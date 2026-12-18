#include "ProfileView.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHelpEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTabWidget>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

#include "Theme.h"

namespace golang
{

namespace
{
	enum Role { valueRole = Qt::UserRole, pathRole, lineRole };

	// Sorted by the numbers behind the text
	class CostRow : public QTreeWidgetItem
	{
	public:
		using QTreeWidgetItem::QTreeWidgetItem;
		bool operator<(const QTreeWidgetItem& other) const override
		{
			const int column = treeWidget() ? treeWidget()->sortColumn() : 0;
			const QVariant value = data(column, valueRole);
			return value.isValid() ? value.toLongLong() < other.data(column, valueRole).toLongLong() : text(column) < other.text(column);
		}
	};

	QString share(qint64 value, qint64 total)
	{
		return total ? QStringLiteral("%1 %").arg(100.0 * static_cast<double>(value) / static_cast<double>(total), 0, 'f', 1) : QString();
	}

	// Without the path of the package, "calc.(*Server).Run"
	QString shortName(const QString& function)
	{
		const qsizetype bracket = function.indexOf(u'[');
		const qsizetype slash = function.lastIndexOf(u'/', bracket < 0 ? -1 : bracket);
		return function.mid(slash + 1);
	}
}

// ---- The flame graph ----

FlameGraph::FlameGraph(QWidget* parent) : QAbstractScrollArea(parent)
{
	setObjectName(QStringLiteral("goFlameGraph"));
	setFrameShape(QFrame::NoFrame);
	setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	viewport()->setMouseTracking(true);
}

void FlameGraph::setProfile(const Profile& profile, int type, const QString& module)
{
	_type = profile.types.value(type);
	_module = module;
	_zoomed = nullptr;
	_root = std::make_unique<Node>();
	_root->function = tr("all");
	for (const ProfileSample& sample : profile.samples)
	{
		const qint64 value = sample.values.value(type);
		if (value <= 0)
			continue;
		Node* node = _root.get();
		node->value += value;
		for (qsizetype i = sample.frames.size() - 1; i >= 0; --i)
		{
			const ProfileFrame& frame = profile.frames[sample.frames[i]];
			const auto known = std::find_if(node->children.begin(), node->children.end(), [&frame](const auto& child) { return child->function == frame.function; });
			if (known != node->children.end())
				node = known->get();
			else
			{
				auto child = std::make_unique<Node>();
				child->function = frame.function;
				child->file = frame.file;
				child->line = frame.line;
				child->parent = node;
				node->children.push_back(std::move(child));
				node = node->children.back().get();
			}
			node->value += value;
		}
		node->self += value;
	}
	const std::function<void(Node&)> sort = [&sort](Node& node)
	{
		std::stable_sort(node.children.begin(), node.children.end(), [](const auto& a, const auto& b) { return a->value > b->value; });
		for (const auto& child : node.children)
			sort(*child);
	};
	sort(*_root);
	layoutBoxes();
}

void FlameGraph::setFilter(const QString& text)
{
	_filter = text;
	viewport()->update();
}

void FlameGraph::layoutBoxes()
{
	_boxes.clear();
	const int height = fontMetrics().height() + 6;
	int depth = 0;
	if (_root && _root->value > 0)
	{
		const double width = viewport()->width() - 8;
		const Node* top = _zoomed ? _zoomed : _root.get();
		// What has called the one that is shown alone stays above it
		QList<const Node*> callers;
		for (const Node* node = top->parent; node; node = node->parent)
			callers.prepend(node);
		for (const Node* node : std::as_const(callers))
			_boxes.push_back({ node, QRectF(4, 4 + depth++ * height, width, height) });
		const std::function<void(const Node&, double, double, int)> add = [&](const Node& node, double x, double nodeWidth, int level)
		{
			if (nodeWidth < 1)
				return;
			depth = qMax(depth, level + 1);
			_boxes.push_back({ &node, QRectF(x, 4 + level * height, nodeWidth, height) });
			for (const auto& child : node.children)
			{
				const double childWidth = nodeWidth * static_cast<double>(child->value) / static_cast<double>(node.value);
				add(*child, x, childWidth, level + 1);
				x += childWidth;
			}
		};
		add(*top, 4, width, depth);
	}
	const int all = depth * height + 8;
	verticalScrollBar()->setRange(0, qMax(0, all - viewport()->height()));
	verticalScrollBar()->setPageStep(viewport()->height());
	verticalScrollBar()->setSingleStep(height);
	viewport()->update();
}

int FlameGraph::groupOf(const Node* node) const
{
	const QString& name = node->function;
	if (name.startsWith(u"main.") || (!_module.isEmpty() && name.startsWith(_module) && QStringView(u"./_").contains(name.size() > _module.size() ? name[_module.size()] : u'.')))
		return 0;
	// Go's own packages have no dot in the first part of their path
	const QString first = name.section(u'/', 0, 0);
	return (name.contains(u'/') && first.contains(u'.')) ? 1 : 2;
}

QRectF FlameGraph::rectOf(const Node* node) const
{
	const auto box = std::find_if(_boxes.cbegin(), _boxes.cend(), [node](const Box& one) { return one.node == node; });
	return (box == _boxes.cend()) ? QRectF() : box->rect.translated(0, -verticalScrollBar()->value());
}

const FlameGraph::Node* FlameGraph::nodeAt(const QPointF& point) const
{
	const QPointF at = point + QPointF(0, verticalScrollBar()->value());
	const auto box = std::find_if(_boxes.cbegin(), _boxes.cend(), [&at](const Box& one) { return one.rect.contains(at); });
	return (box == _boxes.cend()) ? nullptr : box->node;
}

void FlameGraph::paintEvent(QPaintEvent* event)
{
	QPainter painter(viewport());
	const QColor surface = palette().color(QPalette::Base);
	const bool isDark = surface.lightness() < 128;
	painter.fillRect(event->rect(), surface);
	const int scrolled = verticalScrollBar()->value();
	for (const Box& box : _boxes)
	{
		const QRectF rect = box.rect.translated(0, -scrolled);
		if (!rect.intersects(event->rect()))
			continue;
		// The colour tells whose code it is. The text needs a quiet ground, so it is mixed with the surface.
		const bool isRoot = !box.node->parent;
		const bool isFound = _filter.isEmpty() || box.node->function.contains(_filter, Qt::CaseInsensitive);
		const QColor series = isRoot ? palette().color(QPalette::Mid) : theme::series(groupOf(box.node), isDark);
		const double part = isFound ? (isDark ? 0.5 : 0.38) : 0.1;
		const auto mix = [&](int from, int to) { return static_cast<int>(from * part + to * (1 - part)); };
		painter.fillRect(rect.adjusted(0.5, 0.5, rect.width() > 4 ? -0.5 : 0, -0.5), QColor(mix(series.red(), surface.red()), mix(series.green(), surface.green()), mix(series.blue(), surface.blue())));
		if (rect.width() > 30)
		{
			QColor text = palette().color(QPalette::Text);
			if (!isFound)
				text.setAlphaF(0.5F);
			painter.setPen(text);
			painter.drawText(rect.adjusted(4, 0, -2, 0), Qt::AlignLeft | Qt::AlignVCenter, fontMetrics().elidedText(shortName(box.node->function), Qt::ElideRight, static_cast<int>(rect.width()) - 6));
		}
	}
}

void FlameGraph::resizeEvent(QResizeEvent* event)
{
	QAbstractScrollArea::resizeEvent(event);
	layoutBoxes();
}

bool FlameGraph::viewportEvent(QEvent* event)
{
	if (event->type() == QEvent::ToolTip)
	{
		const auto* help = static_cast<QHelpEvent*>(event);
		const Node* node = nodeAt(help->pos());
		if (node)
		{
			QToolTip::showText(help->globalPos(), tr("<b>%1</b><br>%2 in all (%3)<br>%4 in itself (%5)").arg(node->function.toHtmlEscaped(),
				formatValue(static_cast<double>(node->value), _type), share(node->value, _root->value),
				formatValue(static_cast<double>(node->self), _type), share(node->self, _root->value)), viewport(), rectOf(node).toAlignedRect());
		}
		else
			QToolTip::hideText();
		return true;
	}
	return QAbstractScrollArea::viewportEvent(event);
}

void FlameGraph::mousePressEvent(QMouseEvent* event)
{
	const Node* node = nodeAt(event->position());
	if (event->button() == Qt::LeftButton && node)
	{
		_zoomed = node->parent ? node : nullptr;
		layoutBoxes();
	}
	else if (event->button() == Qt::RightButton && _zoomed)
	{
		_zoomed = nullptr;
		layoutBoxes();
	}
}

void FlameGraph::mouseDoubleClickEvent(QMouseEvent* event)
{
	// The first click has shown it alone, in the same row
	const Node* node = nodeAt(event->position());
	if (event->button() != Qt::LeftButton || !node || node->file.isEmpty())
		return;
	Place place;
	place.path = node->file;
	place.line = node->line;
	emit placeClicked(place);
}

// ---- The view ----

ProfileView::ProfileView(QWidget* parent) : QWidget(parent)
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	auto* top = new QHBoxLayout;
	top->setContentsMargins(4, 2, 4, 2);
	layout->addLayout(top);
	_status = new QLabel(tr("Profile the program or a test to see where its time or memory goes."), this);
	_status->setObjectName(QStringLiteral("goProfileStatus"));
	top->addWidget(_status, 1);
	_types = new QComboBox(this);
	_types->setObjectName(QStringLiteral("goProfileType"));
	_types->setSizeAdjustPolicy(QComboBox::AdjustToContents);
	_types->hide();
	top->addWidget(_types);
	_filter = new QLineEdit(this);
	_filter->setObjectName(QStringLiteral("goProfileFilter"));
	_filter->setPlaceholderText(tr("Find a function"));
	_filter->setClearButtonEnabled(true);
	_filter->setMaximumWidth(220);
	top->addWidget(_filter);
	auto* open = new QToolButton(this);
	open->setText(tr("Open..."));
	open->setToolTip(tr("A profile from a file, or from a program that serves net/http/pprof"));
	open->setAutoRaise(true);
	top->addWidget(open);
	_browser = new QToolButton(this);
	_browser->setText(tr("In Browser"));
	_browser->setToolTip(tr("Show it with the pages of go tool pprof"));
	_browser->setAutoRaise(true);
	_browser->setEnabled(false);
	top->addWidget(_browser);

	_tabs = new QTabWidget(this);
	_tabs->setDocumentMode(true);
	_graph = new FlameGraph(_tabs);
	_tabs->addTab(_graph, tr("Flame Graph"));
	_functions = new QTreeWidget(_tabs);
	_functions->setObjectName(QStringLiteral("goProfileFunctions"));
	_functions->setRootIsDecorated(false);
	_functions->setUniformRowHeights(true);
	_functions->setHeaderLabels({ tr("Function"), tr("Itself"), tr("%"), tr("With what it calls"), tr("%") });
	_functions->header()->setStretchLastSection(false);
	_functions->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
	_functions->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	_tabs->addTab(_functions, tr("Functions"));
	auto* legend = new QLabel(_tabs);
	const auto name = [this](int index, const QString& text)
	{
		return QStringLiteral("<span style=\"color:%1\">\u25a0</span> %2").arg(theme::series(index, palette().color(QPalette::Base).lightness() < 128).name(), text);
	};
	legend->setText(QStringList{ name(0, tr("Project")), name(1, tr("Other packages")), name(2, tr("Go")) }.join(QStringLiteral("&nbsp;&nbsp; ")) + QStringLiteral("&nbsp; "));
	_tabs->setCornerWidget(legend);
	layout->addWidget(_tabs, 1);

	connect(_types, &QComboBox::currentIndexChanged, this, &ProfileView::showType);
	connect(_filter, &QLineEdit::textChanged, this, &ProfileView::updateFilter);
	connect(open, &QToolButton::clicked, this, &ProfileView::openRequested);
	connect(_browser, &QToolButton::clicked, this, [this]() { emit browserRequested(_file); });
	connect(_graph, &FlameGraph::placeClicked, this, &ProfileView::placeClicked);
	connect(_functions, &QTreeWidget::itemActivated, this, [this](const QTreeWidgetItem* row)
	{
		Place place;
		place.path = row->data(0, pathRole).toString();
		place.line = row->data(0, lineRole).toInt();
		if (place.isValid())
			emit placeClicked(place);
	});
}

void ProfileView::setMessage(const QString& message)
{
	_status->setText(message);
}

void ProfileView::setProfile(const QString& title, const QString& file, const Profile& profile, const QString& module)
{
	_profile = profile;
	_file = file;
	_module = module;
	_browser->setEnabled(true);
	{
		const QSignalBlocker blocker(_types);
		_types->clear();
		static const QHash<QString, QString> names{ { QStringLiteral("samples"), tr("Samples") }, { QStringLiteral("cpu"), tr("Time") },
			{ QStringLiteral("alloc_objects"), tr("Objects allocated") }, { QStringLiteral("alloc_space"), tr("Memory allocated") },
			{ QStringLiteral("inuse_objects"), tr("Objects in use") }, { QStringLiteral("inuse_space"), tr("Memory in use") },
			{ QStringLiteral("contentions"), tr("Waits") }, { QStringLiteral("delay"), tr("Time waited") }, { QStringLiteral("goroutine"), tr("Goroutines") } };
		for (const QString& type : profile.types)
			_types->addItem(names.value(type.section(u'/', 0, 0), type));
		const auto isMain = [](const QString& type) { return type.startsWith(u"cpu") || type.startsWith(u"alloc_space") || type.startsWith(u"delay"); };
		const auto main = std::find_if(profile.types.cbegin(), profile.types.cend(), isMain);
		_types->setCurrentIndex(main == profile.types.cend() ? 0 : static_cast<int>(main - profile.types.cbegin()));
		_types->setVisible(profile.types.size() > 1);
	}
	_title = title;
	showType();
}

void ProfileView::showType()
{
	const int type = qMax(0, _types->currentIndex());
	const QString name = _profile.types.value(type);
	const qint64 total = totalOf(_profile, type);
	_status->setText(_title + QStringLiteral(" \u2013 ") + (total ? tr("%1 in all").arg(formatValue(static_cast<double>(total), name)) : tr("nothing was recorded")));
	_graph->setProfile(_profile, type, _module);
	_functions->setSortingEnabled(false);
	_functions->clear();
	for (const FunctionCost& cost : costsOf(_profile, type))
	{
		auto* row = new CostRow(_functions);
		row->setText(0, cost.function);
		row->setToolTip(0, cost.function);
		row->setText(1, formatValue(static_cast<double>(cost.flat), name));
		row->setText(2, share(cost.flat, total));
		row->setText(3, formatValue(static_cast<double>(cost.cumulative), name));
		row->setText(4, share(cost.cumulative, total));
		for (const auto& [column, value] : { std::pair(1, cost.flat), std::pair(2, cost.flat), std::pair(3, cost.cumulative), std::pair(4, cost.cumulative) })
		{
			row->setData(column, valueRole, value);
			row->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
		}
		row->setData(0, pathRole, cost.file);
		row->setData(0, lineRole, cost.line);
	}
	_functions->sortByColumn(1, Qt::DescendingOrder);
	_functions->setSortingEnabled(true);
	updateFilter();
}

void ProfileView::updateFilter()
{
	_graph->setFilter(_filter->text());
	for (int i = 0; i < _functions->topLevelItemCount(); ++i)
	{
		QTreeWidgetItem* row = _functions->topLevelItem(i);
		row->setHidden(!row->text(0).contains(_filter->text(), Qt::CaseInsensitive));
	}
}

}
