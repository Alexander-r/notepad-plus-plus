#include "Views.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSplitter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTextBlock>
#include <QToolButton>
#include <QVBoxLayout>

#include "Theme.h"

namespace golang
{

namespace
{
	constexpr int maximumLines = 100000;
	enum Role { packageRole = Qt::UserRole, testRole, pathRole, lineRole, columnRole, shareRole };

	bool isDark(const QWidget* widget)
	{
		return widget->palette().color(QPalette::Base).lightness() < 128;
	}

	QToolButton* button(QWidget* parent, const QString& text, const QString& name)
	{
		auto* button = new QToolButton(parent);
		button->setText(text);
		button->setObjectName(name);
		button->setAutoRaise(true);
		return button;
	}

	QString shortPath(const QString& path, const QStringList& folders)
	{
		for (const QString& folder : folders)
		{
			if (!folder.isEmpty() && path.startsWith(folder + u'/'))
				return path.mid(folder.size() + 1);
		}
		return path;
	}

	Place placeOf(const QTreeWidgetItem* row)
	{
		Place place;
		place.path = row->data(0, pathRole).toString();
		place.line = row->data(0, lineRole).toInt();
		place.column = row->data(0, columnRole).toInt();
		return place;
	}

	// A share of a hundred as a bar behind its number
	class ShareDelegate : public QStyledItemDelegate
	{
	public:
		using QStyledItemDelegate::QStyledItemDelegate;
		void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
		{
			const double share = index.data(shareRole).toDouble();
			QRectF bar = QRectF(option.rect).adjusted(4, 4, -60, -4);
			QColor track = option.palette.color(QPalette::Text);
			track.setAlphaF(0.12F);
			painter->save();
			if (option.state & QStyle::State_Selected)
				painter->fillRect(option.rect, option.palette.highlight());
			painter->setRenderHint(QPainter::Antialiasing);
			painter->setPen(Qt::NoPen);
			painter->setBrush(track);
			painter->drawRoundedRect(bar, 3, 3);
			bar.setWidth(bar.width() * share);
			painter->setBrush(theme::series(0, option.palette.color(QPalette::Base).lightness() < 128));
			if (share > 0)
				painter->drawRoundedRect(bar, 3, 3);
			painter->setPen(option.palette.color((option.state & QStyle::State_Selected) ? QPalette::HighlightedText : QPalette::Text));
			painter->drawText(option.rect.adjusted(0, 0, -6, 0), Qt::AlignRight | Qt::AlignVCenter, index.data().toString());
			painter->restore();
		}
	};
}

// ---- Output ----

OutputText::OutputText(QWidget* parent) : QPlainTextEdit(parent)
{
	setReadOnly(true);
	setUndoRedoEnabled(false);
	setMaximumBlockCount(maximumLines);
	setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
	setWordWrapMode(QTextOption::WrapAnywhere);
	viewport()->setMouseTracking(true);
}

void OutputText::clearAll()
{
	clear();
	for (AnsiText& ansi : _ansi)
		ansi = AnsiText();
}

void OutputText::add(const QString& text, Kind kind)
{
	if (kind == Kind::message)
	{
		StyledText part;
		part.text = text;
		addParts({ part }, kind);
	}
	else
		addParts(_ansi[kind == Kind::error].parse(text), kind);
}

void OutputText::addParts(const QList<StyledText>& parts, Kind kind)
{
	static constexpr QRgb darkColors[] = { 0x7f8794, 0xe06c75, 0x98c379, 0xe5c07b, 0x61afef, 0xc678dd, 0x56b6c2, 0xc8ccd4,
		0x9aa2ae, 0xff7b86, 0xb1e18b, 0xffd98c, 0x7cc3ff, 0xe090f5, 0x6bd5e1, 0xffffff };
	static constexpr QRgb lightColors[] = { 0x2e3436, 0xc01c28, 0x1e7b34, 0x8f6400, 0x1a5fb4, 0x8b3a9c, 0x0e7780, 0x6e6e6e,
		0x5e6468, 0xd9303c, 0x26913f, 0xa87600, 0x2f76cf, 0xa34fb5, 0x12909b, 0x4a4a4a };
	const bool isDarkText = isDark(this);
	const bool follows = verticalScrollBar()->value() >= verticalScrollBar()->maximum() - 1;
	QTextCursor cursor(document());
	cursor.movePosition(QTextCursor::End);
	cursor.beginEditBlock();
	for (const StyledText& part : parts)
	{
		QTextCharFormat format;
		if (part.rgb)
			format.setForeground(QColor(*part.rgb));
		else if (part.color >= 0 && part.color < 16)
			format.setForeground(QColor((isDarkText ? darkColors : lightColors)[part.color]));
		else if (part.color >= 232)
			format.setForeground(QColor(8 + (part.color - 232) * 10, 8 + (part.color - 232) * 10, 8 + (part.color - 232) * 10));
		else if (part.color >= 16)
		{
			const auto level = [](int value) { return value ? 55 + value * 40 : 0; };
			const int cube = part.color - 16;
			format.setForeground(QColor(level(cube / 36), level(cube / 6 % 6), level(cube % 6)));
		}
		else if (kind == Kind::error)
			format.setForeground(theme::bad(isDarkText));
		else if (kind == Kind::message)
		{
			QColor quiet = palette().color(QPalette::Text);
			quiet.setAlphaF(0.65F);
			format.setForeground(quiet);
		}
		if (part.isBold)
			format.setFontWeight(QFont::Bold);
		cursor.insertText(part.text, format);
	}
	cursor.endEditBlock();
	if (follows)
		verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

Place OutputText::placeAt(const QPoint& point, QTextCursor* text) const
{
	QTextCursor cursor = cursorForPosition(point);
	const QRect caret = cursorRect(cursor);
	if (point.y() > caret.bottom() || point.x() > caret.right() + fontMetrics().averageCharWidth() * 2) // beside the text
		return Place();
	const QTextBlock block = cursor.block();
	for (const PlaceInText& place : placesIn(block.text()))
	{
		const int at = cursor.positionInBlock();
		if (at < place.start || at > place.start + place.length)
			continue;
		Place found = place;
		found.path = resolvePath(place.path, _folders);
		if (found.path.isEmpty())
			return Place();
		if (text)
		{
			cursor.setPosition(block.position() + static_cast<int>(place.start));
			cursor.setPosition(block.position() + static_cast<int>(place.start + place.length), QTextCursor::KeepAnchor);
			*text = cursor;
		}
		return found;
	}
	return Place();
}

void OutputText::mouseMoveEvent(QMouseEvent* event)
{
	QPlainTextEdit::mouseMoveEvent(event);
	QTextEdit::ExtraSelection link;
	const bool isLink = event->buttons() == Qt::NoButton && placeAt(event->position().toPoint(), &link.cursor).isValid();
	link.format.setFontUnderline(true);
	setExtraSelections(isLink ? QList{ link } : QList<QTextEdit::ExtraSelection>());
	viewport()->setCursor(isLink ? Qt::PointingHandCursor : Qt::IBeamCursor);
}

void OutputText::mouseReleaseEvent(QMouseEvent* event)
{
	QPlainTextEdit::mouseReleaseEvent(event);
	if (event->button() != Qt::LeftButton || textCursor().hasSelection())
		return;
	if (const Place place = placeAt(event->position().toPoint()); place.isValid())
		emit placeClicked(place);
}

void OutputText::leaveEvent(QEvent* event)
{
	QPlainTextEdit::leaveEvent(event);
	setExtraSelections({});
}

void OutputText::contextMenuEvent(QContextMenuEvent* event)
{
	const std::unique_ptr<QMenu> menu(createStandardContextMenu());
	menu->addSeparator();
	menu->addAction(tr("Clear"), this, &OutputText::clearAll);
	menu->exec(event->globalPos());
}

ConsoleView::ConsoleView(QWidget* parent) : QWidget(parent)
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(2);
	_text = new OutputText(this);
	layout->addWidget(_text, 1);
	_input = new QLineEdit(this);
	_input->setObjectName(QStringLiteral("goInput"));
	_input->setPlaceholderText(tr("Input for the program. Enter sends the line, and Ctrl+D ends the input."));
	_input->installEventFilter(this);
	_input->hide();
	layout->addWidget(_input);
	connect(_input, &QLineEdit::returnPressed, this, [this]()
	{
		const QString line = _input->text();
		_input->clear();
		if (!line.isEmpty() && (_history.isEmpty() || _history.last() != line))
			_history.append(line);
		_historyIndex = _history.size();
		_text->add(line + u'\n', OutputText::Kind::message);
		emit entered(line);
	});
}

void ConsoleView::setRunning(bool isRunning)
{
	_input->setVisible(isRunning);
}

bool ConsoleView::eventFilter(QObject* watched, QEvent* event)
{
	if (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride)
	{
		auto* key = static_cast<QKeyEvent*>(event);
		const bool isEnd = key->key() == Qt::Key_D && key->modifiers() == Qt::ControlModifier;
		const int step = (key->key() == Qt::Key_Up) ? -1 : (key->key() == Qt::Key_Down) ? 1 : 0;
		if (event->type() == QEvent::ShortcutOverride)
		{
			if (isEnd)
				event->accept();
			return false;
		}
		if (isEnd)
		{
			emit endOfInput();
			return true;
		}
		if (step && !_history.isEmpty())
		{
			_historyIndex = qBound<qsizetype>(0, _historyIndex + step, _history.size());
			_input->setText(_history.value(_historyIndex));
			return true;
		}
	}
	return QWidget::eventFilter(watched, event);
}

// ---- Problems ----

ProblemsView::ProblemsView(QWidget* parent) : QWidget(parent)
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	auto* top = new QHBoxLayout;
	top->setContentsMargins(4, 2, 4, 2);
	layout->addLayout(top);
	_status = new QLabel(tr("Inspect the code to see its problems."), this);
	_status->setObjectName(QStringLiteral("goProblemsStatus"));
	top->addWidget(_status, 1);
	for (const char* tool : { "go vet", "staticcheck", "golangci-lint", "govulncheck" })
	{
		QToolButton* inspect = button(this, QString::fromLatin1(tool), QStringLiteral("goInspect_") + QString::fromLatin1(tool));
		inspect->setToolTip(tr("Inspect the project with %1").arg(QString::fromLatin1(tool)));
		top->addWidget(inspect);
		connect(inspect, &QToolButton::clicked, this, [this, tool]() { emit inspectRequested(QString::fromLatin1(tool)); });
	}
	_tree = new QTreeWidget(this);
	_tree->setObjectName(QStringLiteral("goProblems"));
	_tree->setHeaderLabels({ tr("Problem"), tr("Place"), tr("Found by") });
	_tree->setRootIsDecorated(false);
	_tree->setUniformRowHeights(false);
	_tree->setTextElideMode(Qt::ElideMiddle);
	_tree->header()->setStretchLastSection(false);
	_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	_tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	layout->addWidget(_tree, 1);
	connect(_tree, &QTreeWidget::itemActivated, this, [this](const QTreeWidgetItem* row) { emit placeClicked(placeOf(row)); });
	connect(_tree, &QTreeWidget::itemClicked, this, [this](const QTreeWidgetItem* row) { emit placeClicked(placeOf(row)); });
}

void ProblemsView::setProblems(const QString& title, const QList<Problem>& problems, const QStringList& folders)
{
	_title = title;
	_tree->clear();
	for (const Problem& problem : problems)
	{
		const QString path = resolvePath(problem.path, folders);
		auto* row = new QTreeWidgetItem(_tree);
		row->setText(0, problem.message);
		row->setToolTip(0, problem.message);
		row->setText(1, QStringLiteral("%1:%2").arg(shortPath(path.isEmpty() ? problem.path : path, folders)).arg(problem.line));
		row->setText(2, problem.tool);
		row->setData(0, pathRole, path);
		row->setData(0, lineRole, problem.line);
		row->setData(0, columnRole, problem.column);
	}
	_status->setText(problems.isEmpty() ? tr("%1: no problems").arg(title) : tr("%1: %2 problem(s)").arg(title).arg(problems.size()));
}

int ProblemsView::count() const
{
	return _tree->topLevelItemCount();
}

// ---- Tests ----

TestsView::TestsView(QWidget* parent) : QWidget(parent)
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	auto* top = new QHBoxLayout;
	top->setContentsMargins(4, 2, 4, 2);
	layout->addLayout(top);
	_status = new QLabel(tr("No tests have been run."), this);
	_status->setObjectName(QStringLiteral("goTestsStatus"));
	top->addWidget(_status, 1);
	QToolButton* rerun = button(this, tr("Run Again"), QStringLiteral("goTestsAgain"));
	top->addWidget(rerun);
	_rerunFailed = button(this, tr("Run Failed"), QStringLiteral("goTestsFailed"));
	_rerunFailed->setEnabled(false);
	top->addWidget(_rerunFailed);
	_hidesPassed = button(this, tr("Hide Passed"), QStringLiteral("goTestsHidePassed"));
	_hidesPassed->setCheckable(true);
	top->addWidget(_hidesPassed);

	auto* splitter = new QSplitter(this);
	layout->addWidget(splitter, 1);
	_tree = new QTreeWidget(splitter);
	_tree->setObjectName(QStringLiteral("goTests"));
	_tree->setHeaderLabels({ tr("Test"), tr("Result") });
	_tree->setColumnCount(2);
	_tree->header()->setStretchLastSection(false);
	_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	_tree->setContextMenuPolicy(Qt::CustomContextMenu);
	_tree->setExpandsOnDoubleClick(false);
	_text = new OutputText(splitter);
	splitter->setSizes({ 450, 550 });

	connect(rerun, &QToolButton::clicked, this, &TestsView::rerunRequested);
	connect(_rerunFailed, &QToolButton::clicked, this, [this]() { emit runRequested(failed(), false); });
	connect(_hidesPassed, &QToolButton::toggled, this, &TestsView::updateFilter);
	connect(_tree, &QTreeWidget::currentItemChanged, this, &TestsView::showOutput);
	connect(_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* row) { goTo(row); });
	connect(_tree, &QTreeWidget::customContextMenuRequested, this, &TestsView::contextMenu);
	connect(_text, &OutputText::placeClicked, this, &TestsView::placeClicked);
}

void TestsView::start(const QString& title)
{
	_items.clear();
	_counts.clear();
	_tree->clear();
	_text->clearAll();
	_title = title;
	_isRunning = true;
	_clock.start();
	updateStatus();
}

std::pair<QString, QString> TestsView::keyOf(const QTreeWidgetItem* row) const
{
	return { row->data(0, packageRole).toString(), row->data(0, testRole).toString() };
}

TestsView::Item& TestsView::itemOf(const QString& package, const QString& test)
{
	const std::pair key(package, test);
	if (const auto known = _items.find(key); known != _items.end())
		return *known;
	QTreeWidgetItem* parent = nullptr;
	if (!test.isEmpty())
	{
		const qsizetype slash = test.lastIndexOf(u'/');
		parent = itemOf(package, slash < 0 ? QString() : test.left(slash)).row;
	}
	Item item;
	item.row = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(_tree);
	item.row->setText(0, test.isEmpty() ? package : test.section(u'/', -1));
	item.row->setData(0, packageRole, package);
	item.row->setData(0, testRole, test);
	item.row->setText(1, _isRunning ? tr("...") : QString());
	if (parent && !parent->isExpanded())
		parent->setExpanded(true);
	return *_items.insert(key, item);
}

void TestsView::setState(Item& item, TestEvent::Action state)
{
	item.state = state;
	const bool dark = isDark(this);
	const auto show = [&item](const QString& sign, const QColor& color)
	{
		item.row->setText(1, sign + item.row->text(1).remove(QStringLiteral("...")));
		item.row->setForeground(1, color);
	};
	if (state == TestEvent::Action::pass)
		show(tr("\u2713 passed"), theme::good(dark));
	else if (state == TestEvent::Action::fail)
	{
		show(tr("\u2717 failed"), theme::bad(dark));
		item.row->setForeground(0, theme::bad(dark));
	}
	else if (state == TestEvent::Action::skip)
		show(item.row->data(0, testRole).toString().isEmpty() ? tr("no tests") : tr("\u2013 skipped"), theme::warning(dark));
}

void TestsView::add(const TestEvent& event)
{
	if (event.action == TestEvent::Action::other)
		return;
	// A package that does not build tells so under a name such as "example.com/a [example.com/a.test]"
	const QString package = event.package.section(u' ', 0, 0);
	Item& item = itemOf(package, event.test);
	switch (event.action)
	{
		case TestEvent::Action::output:
		case TestEvent::Action::buildOutput:
		{
			if (event.isFrame && event.output.startsWith(u"=== "))
				break;
			const QTreeWidgetItem* row = item.row; // as another item may move this one
			if (item.size < 4000000)
			{
				item.output.append({ event.output, event.action == TestEvent::Action::buildOutput });
				item.size += event.output.size();
			}
			if (const std::optional<BenchmarkResult> result = benchmarkIn(event.output))
			{
				Item& benchmark = itemOf(package, result->name);
				setState(benchmark, TestEvent::Action::pass);
				benchmark.row->setText(1, result->result);
				++_counts[TestEvent::Action::pass];
			}
			const auto* current = _tree->currentItem();
			if (!current || current == row)
			{
				_text->setFolders({ _folders.value(package) });
				_text->add(event.output, event.action == TestEvent::Action::buildOutput ? OutputText::Kind::error : OutputText::Kind::output);
			}
			break;
		}
		case TestEvent::Action::pass:
		case TestEvent::Action::fail:
		case TestEvent::Action::skip:
		{
			if (item.state != TestEvent::Action::run) // a benchmark that told its result
				break;
			item.row->setText(1, QString());
			setState(item, event.action);
			if (event.seconds > 0)
				item.row->setText(1, item.row->text(1) + tr(" (%1 s)").arg(event.seconds, 0, 'g', 3));
			// Those with subtests would be counted on top of them
			if (!event.test.isEmpty() && item.row->childCount() == 0)
				++_counts[event.action];
			else if (event.test.isEmpty() && event.action == TestEvent::Action::fail && item.row->childCount() == 0)
				++_counts[event.action]; // does not build
			updateFilter();
			break;
		}
		default:
			break;
	}
	updateStatus();
}

void TestsView::addText(const QString& text, bool isError)
{
	if (!_tree->currentItem())
		_text->add(text, isError ? OutputText::Kind::error : OutputText::Kind::output);
}

void TestsView::finish(const QString& how)
{
	_isRunning = false;
	for (Item& item : _items)
	{
		if (item.state == TestEvent::Action::run)
			item.row->setText(1, item.row->text(1).remove(QStringLiteral("...")));
	}
	_rerunFailed->setEnabled(!failed().isEmpty());
	updateStatus();
	if (_items.isEmpty())
		_status->setText(_title + QStringLiteral(": ") + how);
	// To the first that failed
	if (!_tree->currentItem())
	{
		for (QTreeWidgetItemIterator at(_tree); *at; ++at)
		{
			const Item item = _items.value(keyOf(*at));
			if (item.state != TestEvent::Action::fail)
				continue;
			bool hasFailedChild = false;
			for (int i = 0; i < (*at)->childCount(); ++i)
				hasFailedChild |= _items.value(keyOf((*at)->child(i))).state == TestEvent::Action::fail;
			if (!hasFailedChild)
			{
				_tree->setCurrentItem(*at);
				break;
			}
		}
	}
	emit finishedAll();
}

QList<TestsView::Test> TestsView::failed() const
{
	QList<Test> tests;
	for (auto item = _items.cbegin(); item != _items.cend(); ++item)
	{
		if (item->state != TestEvent::Action::fail || item.key().second.contains(u'/'))
			continue;
		if (!item.key().second.isEmpty() || item->row->childCount() == 0)
			tests.append({ item.key().first, item.key().second });
	}
	return tests;
}

void TestsView::updateStatus()
{
	QStringList parts;
	const int failures = count(TestEvent::Action::fail);
	parts.append(tr("%1 passed").arg(count(TestEvent::Action::pass)));
	if (failures)
		parts.append(tr("%1 failed").arg(failures));
	if (const int skipped = count(TestEvent::Action::skip))
		parts.append(tr("%1 skipped").arg(skipped));
	_status->setText(QStringLiteral("%1: %2%3").arg(_title, parts.join(QStringLiteral(", ")),
		_isRunning ? tr(", running...") : tr(" in %1 s").arg(static_cast<double>(_clock.elapsed()) / 1000, 0, 'f', 1)));
	QPalette colors;
	if (failures || !_isRunning)
		colors.setColor(QPalette::WindowText, failures ? theme::bad(isDark(this)) : theme::good(isDark(this)));
	_status->setPalette(colors);
}

void TestsView::updateFilter()
{
	const bool hides = _hidesPassed->isChecked();
	for (const Item& item : std::as_const(_items))
		item.row->setHidden(hides && (item.state == TestEvent::Action::pass || item.state == TestEvent::Action::skip));
}

void TestsView::showOutput()
{
	const QTreeWidgetItem* row = _tree->currentItem();
	if (!row)
		return;
	_text->clearAll();
	_text->setFolders({ _folders.value(keyOf(row).first) });
	// With that of its subtests
	const std::function<void(const QTreeWidgetItem*)> add = [&](const QTreeWidgetItem* one)
	{
		const Item item = _items.value(keyOf(one));
		for (const auto& [text, isError] : item.output)
			_text->add(text, isError ? OutputText::Kind::error : OutputText::Kind::output);
		for (int i = 0; i < one->childCount(); ++i)
			add(one->child(i));
	};
	add(row);
}

Place placeOfTest(const QString& folder, const QString& test)
{
	const QRegularExpression pattern(QStringLiteral("^func\\s+%1\\s*\\(").arg(QRegularExpression::escape(test.section(u'/', 0, 0))), QRegularExpression::MultilineOption);
	for (const QFileInfo& info : QDir(folder).entryInfoList({ QStringLiteral("*_test.go") }, QDir::Files))
	{
		QFile file(info.filePath());
		if (!file.open(QIODevice::ReadOnly))
			continue;
		const QString text = QString::fromUtf8(file.readAll());
		if (const QRegularExpressionMatch match = pattern.match(text); match.hasMatch())
		{
			Place place;
			place.path = info.filePath();
			place.line = static_cast<int>(QStringView(text).left(match.capturedStart()).count(u'\n')) + 1;
			return place;
		}
	}
	return Place();
}

void TestsView::goTo(QTreeWidgetItem* row)
{
	const auto key = keyOf(row);
	const QString folder = _folders.value(key.first);
	// Where it failed, if it did
	for (const auto& [text, isError] : _items.value(key).output)
	{
		for (Place place : placesIn(text))
		{
			place.path = resolvePath(place.path, { folder });
			if (place.isValid())
			{
				emit placeClicked(place);
				return;
			}
		}
	}
	if (key.second.isEmpty())
		row->setExpanded(!row->isExpanded());
	else if (const Place place = placeOfTest(folder, key.second); place.isValid())
		emit placeClicked(place);
}

void TestsView::contextMenu(const QPoint& point)
{
	QTreeWidgetItem* row = _tree->itemAt(point);
	if (!row)
		return;
	const auto key = keyOf(row);
	const QList<Test> tests{ { key.first, key.second } };
	QMenu menu(this);
	menu.addAction(tr("Run"), this, [this, tests]() { emit runRequested(tests, false); });
	menu.addAction(tr("Debug"), this, [this, tests]() { emit runRequested(tests, true); });
	if (!key.second.isEmpty())
	{
		menu.addSeparator();
		menu.addAction(tr("Go to the Test"), this, [this, key]()
		{
			if (const Place place = placeOfTest(_folders.value(key.first), key.second); place.isValid())
				emit placeClicked(place);
		});
	}
	menu.exec(_tree->viewport()->mapToGlobal(point));
}

// ---- Coverage ----

CoverageView::CoverageView(QWidget* parent) : QWidget(parent)
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	auto* top = new QHBoxLayout;
	top->setContentsMargins(4, 2, 4, 2);
	layout->addLayout(top);
	_status = new QLabel(tr("Run tests or the program with coverage to see which code they reach."), this);
	_status->setObjectName(QStringLiteral("goCoverageStatus"));
	top->addWidget(_status, 1);
	QToolButton* clear = button(this, tr("Clear"), QStringLiteral("goCoverageClear"));
	top->addWidget(clear);
	_tree = new QTreeWidget(this);
	_tree->setObjectName(QStringLiteral("goCoverage"));
	_tree->setHeaderLabels({ tr("File"), tr("Covered"), tr("Statements") });
	_tree->header()->setStretchLastSection(false);
	_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	_tree->header()->resizeSection(1, 240);
	_tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	_tree->setItemDelegateForColumn(1, new ShareDelegate(_tree));
	layout->addWidget(_tree, 1);
	connect(clear, &QToolButton::clicked, this, [this]()
	{
		setCoverage({});
		emit cleared();
	});
	connect(_tree, &QTreeWidget::itemActivated, this, [this](const QTreeWidgetItem* row)
	{
		if (const Place place = placeOf(row); place.isValid())
			emit placeClicked(place);
	});
}

void CoverageView::setCoverage(const Coverage& coverage)
{
	_tree->clear();
	struct Sum { int statements = 0; int covered = 0; };
	const auto show = [](QTreeWidgetItem* row, const Sum& sum)
	{
		const double share = sum.statements ? static_cast<double>(sum.covered) / sum.statements : 0;
		row->setText(1, QStringLiteral("%1 %").arg(share * 100, 0, 'f', 1));
		row->setData(1, shareRole, share);
		row->setText(2, QStringLiteral("%1/%2").arg(sum.covered).arg(sum.statements));
		row->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
	};
	QHash<QString, std::pair<QTreeWidgetItem*, Sum>> folders;
	Sum all;
	for (auto file = coverage.cbegin(); file != coverage.cend(); ++file)
	{
		const Sum sum{ file->statements(), file->covered() };
		const QString folder = QFileInfo(file.key()).path();
		auto& [parent, folderSum] = folders[folder];
		if (!parent)
		{
			parent = new QTreeWidgetItem(_tree, { folder });
			parent->setExpanded(true);
		}
		auto* row = new QTreeWidgetItem(parent, { QFileInfo(file.key()).fileName() });
		row->setData(0, pathRole, file.key());
		const QMap<int, FileCoverage::Line> lines = file->lines();
		const auto uncovered = std::find(lines.cbegin(), lines.cend(), FileCoverage::Line::uncovered);
		row->setData(0, lineRole, uncovered == lines.cend() ? 0 : uncovered.key());
		show(row, sum);
		folderSum.statements += sum.statements;
		folderSum.covered += sum.covered;
		all.statements += sum.statements;
		all.covered += sum.covered;
	}
	for (const auto& [row, sum] : std::as_const(folders))
		show(row, sum);
	_tree->expandAll();
	_status->setText(all.statements ? tr("%1 % of the statements are covered").arg(100.0 * all.covered / all.statements, 0, 'f', 1) : tr("No coverage"));
}

}
