#include "DebugView.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "Npp.h"
#include "Theme.h"
#include "Views.h"

namespace golang
{

namespace
{
	constexpr int pageSize = 100; // of the elements of a list that are shown at once
	enum Role { pathRole = Qt::UserRole, lineRole, idRole, keyRole, variableRole, loadedRole, firstRole };

	// Only a variable's value can be changed, and a watch's expression
	class VariableDelegate : public QStyledItemDelegate
	{
	public:
		using QStyledItemDelegate::QStyledItemDelegate;
		QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override
		{
			const QModelIndex first = index.siblingAtColumn(0);
			const bool isWatch = first.data(idRole).toInt() == 1;
			const bool canChange = index.column() == 1 && first.data(variableRole).toMap()[QStringLiteral("container")].toInt() != 0;
			return (canChange || (isWatch && index.column() == 0)) ? QStyledItemDelegate::createEditor(parent, option, index) : nullptr;
		}
	};
}

DebugView::DebugView(Debugger* debugger, QWidget* parent) : QWidget(parent), _debugger(debugger)
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);

	_tools = new QToolBar(this);
	_tools->setToolButtonStyle(Qt::ToolButtonTextOnly);
	layout->addWidget(_tools);
	const auto add = [this](const QString& text, const QString& key, auto run)
	{
		QAction* action = _tools->addAction(text, this, run);
		action->setToolTip(key.isEmpty() ? text : QStringLiteral("%1 (%2)").arg(text, key));
		return action;
	};
	_resume = add(tr("Resume"), QStringLiteral("F9"), [this]() { _debugger->resume(); });
	_pause = add(tr("Pause"), QString(), [this]() { _debugger->pause(); });
	_stop = add(tr("Stop"), QStringLiteral("Ctrl+Shift+F2"), [this]() { emit stopRequested(); });
	add(tr("Restart"), QString(), [this]() { emit restartRequested(); });
	_tools->addSeparator();
	_steps = { add(tr("Step Over"), QStringLiteral("F8"), [this]() { _debugger->stepOver(); }),
		add(tr("Step Into"), QStringLiteral("F7"), [this]() { _debugger->stepInto(); }),
		add(tr("Step Out"), QStringLiteral("Shift+F8"), [this]() { _debugger->stepOut(); }),
		add(tr("Run to Caret"), QStringLiteral("Alt+F9"), [this]() { emit runToCaretRequested(); }) };
	_tools->addSeparator();
	_status = new QLabel(_tools);
	_status->setObjectName(QStringLiteral("goDebugStatus"));
	_status->setMargin(4);
	_tools->addWidget(_status);

	auto* splitter = new QSplitter(this);
	layout->addWidget(splitter, 1);

	auto* stack = new QWidget(splitter);
	auto* stackLayout = new QVBoxLayout(stack);
	stackLayout->setContentsMargins(0, 0, 0, 0);
	stackLayout->setSpacing(2);
	_goroutines = new QComboBox(stack);
	_goroutines->setObjectName(QStringLiteral("goGoroutines"));
	_goroutines->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	_goroutines->setMinimumContentsLength(15);
	stackLayout->addWidget(_goroutines);
	_frames = new QTreeWidget(stack);
	_frames->setObjectName(QStringLiteral("goFrames"));
	_frames->setHeaderLabels({ tr("Function"), tr("Place") });
	_frames->setRootIsDecorated(false);
	_frames->header()->setStretchLastSection(true);
	_frames->header()->resizeSection(0, 180);
	stackLayout->addWidget(_frames, 1);

	_variables = new QTreeWidget(splitter);
	_variables->setObjectName(QStringLiteral("goVariables"));
	_variables->setHeaderLabels({ tr("Variable"), tr("Value"), tr("Type") });
	_variables->header()->resizeSection(0, 170);
	_variables->header()->resizeSection(1, 240);
	_variables->setItemDelegate(new VariableDelegate(_variables));
	_variables->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
	_variables->setExpandsOnDoubleClick(false);
	_variables->setContextMenuPolicy(Qt::CustomContextMenu);
	_locals = new QTreeWidgetItem(_variables, { tr("Variables") });
	_watches = new QTreeWidgetItem(_variables, { tr("Watches") });
	for (QTreeWidgetItem* group : { _locals, _watches })
	{
		group->setFirstColumnSpanned(true);
		group->setExpanded(true);
		group->setFlags(Qt::ItemIsEnabled);
	}

	_tabs = new QTabWidget(splitter);
	_tabs->setDocumentMode(true);
	auto* output = new QWidget(_tabs);
	auto* outputLayout = new QVBoxLayout(output);
	outputLayout->setContentsMargins(0, 0, 0, 0);
	outputLayout->setSpacing(2);
	_console = new ConsoleView(output);
	outputLayout->addWidget(_console, 1);
	_expression = new QLineEdit(output);
	_expression->setObjectName(QStringLiteral("goExpression"));
	_expression->setPlaceholderText(tr("Evaluate an expression, or call a function: call f(1)"));
	_expression->setEnabled(false);
	outputLayout->addWidget(_expression);
	_tabs->addTab(output, tr("Console"));
	_breakpoints = new QTreeWidget(_tabs);
	_breakpoints->setObjectName(QStringLiteral("goBreakpoints"));
	_breakpoints->setHeaderLabels({ tr("Breakpoint"), tr("Condition") });
	_breakpoints->setRootIsDecorated(false);
	_breakpoints->setContextMenuPolicy(Qt::CustomContextMenu);
	_breakpoints->header()->resizeSection(0, 200);
	_tabs->addTab(_breakpoints, tr("Breakpoints"));
	splitter->setSizes({ 270, 430, 400 });

	connect(_goroutines, &QComboBox::activated, this, [this](int index) { _debugger->selectGoroutine(_goroutines->itemData(index).toInt()); });
	connect(_frames, &QTreeWidget::itemClicked, this, [this](const QTreeWidgetItem* row)
	{
		const int index = row->data(0, idRole).toInt();
		if (index == _debugger->frame() && _debugger->frames().value(index).place.isValid())
			emit placeClicked(_debugger->frames().value(index).place);
		_debugger->selectFrame(index);
	});
	connect(_variables, &QTreeWidget::itemExpanded, this, &DebugView::expand);
	connect(_variables, &QTreeWidget::itemCollapsed, this, [this](const QTreeWidgetItem* row) { _expanded.remove(row->data(0, keyRole).toString()); });
	connect(_variables, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* row) { edited(row); });
	connect(_variables, &QTreeWidget::customContextMenuRequested, this, &DebugView::variablesMenu);
	connect(_expression, &QLineEdit::returnPressed, this, &DebugView::runExpression);
	connect(_breakpoints, &QTreeWidget::customContextMenuRequested, this, &DebugView::breakpointsMenu);
	const auto placeOf = [](const QTreeWidgetItem* row)
	{
		Place place;
		place.path = row->data(0, pathRole).toString();
		place.line = row->data(0, lineRole).toInt();
		return place;
	};
	connect(_breakpoints, &QTreeWidget::itemActivated, this, [this, placeOf](const QTreeWidgetItem* row) { emit placeClicked(placeOf(row)); });
	connect(_breakpoints, &QTreeWidget::itemChanged, this, [this, placeOf](const QTreeWidgetItem* row, int column)
	{
		if (!_isFilling && column == 0)
			emit breakpointToggled(placeOf(row), row->checkState(0) == Qt::Checked);
	});

	connect(_debugger, &Debugger::stateChanged, this, &DebugView::updateState);
	connect(_debugger, &Debugger::stopped, this, [this](const QString& why)
	{
		_why = why;
		if (!why.isEmpty())
			_console->text()->add(why + u'\n', OutputText::Kind::error);
		updateState();
	});
	connect(_debugger, &Debugger::goroutinesChanged, this, &DebugView::showGoroutines);
	connect(_debugger, &Debugger::frameChanged, this, [this]()
	{
		showFrames();
		reload();
	});
	connect(_debugger, &Debugger::output, this, [this](const QString& text, bool isError) { _console->text()->add(text, isError ? OutputText::Kind::error : OutputText::Kind::output); });
	connect(_debugger, &Debugger::message, this, [this](const QString& text) { _console->text()->add(text, OutputText::Kind::message); });
	connect(_debugger, &Debugger::ended, this, [this](const QString& how)
	{
		if (!how.isEmpty())
			_console->text()->add(how + u'\n', OutputText::Kind::message);
		_why = how.section(u'\n', 0, 0);
		updateState();
	});
	connect(_console, &ConsoleView::entered, this, [this](const QString& line) { _debugger->writeInput(line.toUtf8() + '\n'); });
	connect(_console, &ConsoleView::endOfInput, _debugger, &Debugger::closeInput);
	connect(_console->text(), &OutputText::placeClicked, this, &DebugView::placeClicked);
	_clearTimer.setSingleShot(true);
	_clearTimer.setInterval(300);
	connect(&_clearTimer, &QTimer::timeout, this, &DebugView::clear);
	updateState();
}

void DebugView::start()
{
	_why.clear();
	_values.clear();
	_newValues.clear();
	_function.clear();
	_console->text()->clearAll();
	_tabs->setCurrentIndex(0);
}

void DebugView::updateState()
{
	const Debugger::State state = _debugger->state();
	const bool isPaused = state == Debugger::State::paused;
	_resume->setEnabled(isPaused);
	_pause->setEnabled(state == Debugger::State::running);
	_stop->setEnabled(_debugger->isActive());
	for (QAction* step : std::as_const(_steps))
		step->setEnabled(isPaused);
	_expression->setEnabled(isPaused);
	_console->setRunning(_debugger->isActive());
	switch (state)
	{
		case Debugger::State::none: _status->setText(_why.isEmpty() ? tr("Not debugging") : _why); break;
		case Debugger::State::starting: _status->setText(tr("Starting...")); break;
		case Debugger::State::running: _status->setText(tr("Running")); break;
		case Debugger::State::paused: _status->setText(_why.isEmpty() ? tr("Paused") : tr("Paused: %1").arg(_why.section(u'\n', 0, 0))); break;
		case Debugger::State::ending: _status->setText(tr("Ending...")); break;
	}
	// A step takes a moment, for which what is shown stays
	if (state == Debugger::State::running)
	{
		if (!_clearTimer.isActive())
			_clearTimer.start();
	}
	else
		_clearTimer.stop();
	if (state == Debugger::State::none)
		clear();
}

void DebugView::clear()
{
	_goroutines->clear();
	_frames->clear();
	if (!_debugger->isActive())
	{
		qDeleteAll(_locals->takeChildren());
		for (int i = 0; i < _watches->childCount(); ++i)
		{
			QTreeWidgetItem* row = _watches->child(i);
			_isFilling = true;
			row->setText(1, QString());
			row->setText(2, QString());
			_isFilling = false;
			qDeleteAll(row->takeChildren());
		}
	}
	emit localsChanged({});
}

// ---- Goroutines and frames ----

void DebugView::showGoroutines()
{
	_goroutines->clear();
	for (const Goroutine& goroutine : _debugger->goroutines())
		_goroutines->addItem(goroutine.name, goroutine.id);
	_goroutines->setCurrentIndex(_goroutines->findData(_debugger->goroutine()));
}

void DebugView::showFrames()
{
	_frames->clear();
	const QList<Frame>& frames = _debugger->frames();
	for (int i = 0; i < frames.size(); ++i)
	{
		auto* row = new QTreeWidgetItem(_frames);
		row->setText(0, frames[i].function.section(u'/', -1));
		row->setToolTip(0, frames[i].function);
		row->setText(1, frames[i].place.isValid() ? QStringLiteral("%1:%2").arg(QFileInfo(frames[i].place.path).fileName()).arg(frames[i].place.line) : QString());
		row->setToolTip(1, frames[i].place.path);
		row->setData(0, idRole, i);
		if (frames[i].isSubtle || frames[i].function.startsWith(u"runtime."))
		{
			for (const int column : { 0, 1 })
				row->setForeground(column, palette().color(QPalette::PlaceholderText));
		}
		if (i == _debugger->frame())
			_frames->setCurrentItem(row);
	}
}

// ---- Variables ----

Variable DebugView::variableOf(const QTreeWidgetItem* row) const
{
	const QVariantMap map = row->data(0, variableRole).toMap();
	Variable variable;
	variable.name = map[QStringLiteral("name")].toString();
	variable.value = map[QStringLiteral("value")].toString();
	variable.type = map[QStringLiteral("type")].toString();
	variable.expression = map[QStringLiteral("expression")].toString();
	variable.reference = map[QStringLiteral("reference")].toInt();
	variable.indexed = map[QStringLiteral("indexed")].toInt();
	variable.container = map[QStringLiteral("container")].toInt();
	return variable;
}

void DebugView::show(QTreeWidgetItem* row, const Variable& variable, const QString& path)
{
	_isFilling = true;
	row->setText(0, variable.name);
	row->setText(1, variable.value);
	row->setToolTip(1, variable.value.size() > 60 ? variable.value.left(2000) : QString());
	row->setText(2, variable.type);
	row->setData(0, variableRole, QVariantMap{ { QStringLiteral("name"), variable.name }, { QStringLiteral("value"), variable.value }, { QStringLiteral("type"), variable.type },
		{ QStringLiteral("expression"), variable.expression }, { QStringLiteral("reference"), variable.reference }, { QStringLiteral("indexed"), variable.indexed }, { QStringLiteral("container"), variable.container } });
	row->setData(0, keyRole, path);
	row->setData(0, loadedRole, false);
	row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
	row->setChildIndicatorPolicy(variable.reference ? QTreeWidgetItem::ShowIndicator : QTreeWidgetItem::DontShowIndicator);
	const auto before = _values.constFind(path);
	const bool hasChanged = before != _values.cend() && *before != variable.value;
	row->setForeground(1, hasChanged ? QBrush(theme::series(1, palette().color(QPalette::Base).lightness() < 128)) : QBrush());
	_newValues.insert(path, variable.value);
	_isFilling = false;
}

void DebugView::fill(QTreeWidgetItem* parent, const QList<Variable>& variables)
{
	const QString path = parent->data(0, keyRole).toString();
	for (const Variable& variable : variables)
	{
		auto* row = new QTreeWidgetItem(parent);
		show(row, variable, path + u'/' + variable.name);
		if (variable.reference && _expanded.contains(row->data(0, keyRole).toString()))
			row->setExpanded(true); // which loads what is in it
	}
}

void DebugView::expand(QTreeWidgetItem* row)
{
	if (row == _locals || row == _watches)
		return;
	const QString path = row->data(0, keyRole).toString();
	_expanded.insert(path);
	if (row->data(0, loadedRole).toBool() || !_debugger->isPaused())
		return;
	_isFilling = true;
	row->setData(0, loadedRole, true);
	_isFilling = false;
	qDeleteAll(row->takeChildren());

	const Variable variable = variableOf(row);
	const int first = row->data(0, firstRole).toInt() - 1; // of a page, which is a row of its own in a long list
	if (variable.indexed > pageSize && first < 0)
	{
		for (int start = 0; start < variable.indexed; start += pageSize)
		{
			auto* page = new QTreeWidgetItem(row);
			Variable part = variable;
			part.name = QStringLiteral("[%1\u2026%2]").arg(start).arg(qMin(start + pageSize, variable.indexed) - 1);
			part.value.clear();
			part.type.clear();
			part.container = 0;
			show(page, part, path + u'/' + part.name);
			_isFilling = true;
			page->setData(0, firstRole, start + 1);
			_isFilling = false;
			if (_expanded.contains(page->data(0, keyRole).toString()))
				page->setExpanded(true);
		}
		return;
	}
	// The row may be gone when the answer comes, so it is looked for by its path
	_debugger->variables(variable.reference, [this, path](const QList<Variable>& variables)
	{
		for (QTreeWidgetItemIterator at(_variables); *at; ++at)
		{
			if ((*at)->data(0, keyRole).toString() == path && (*at)->childCount() == 0)
			{
				fill(*at, variables);
				return;
			}
		}
	}, qMax(0, first), first < 0 ? 0 : qMin(pageSize, variable.indexed - first));
}

void DebugView::reload()
{
	const QString function = _debugger->frames().value(_debugger->frame()).function;
	_values = (function == _function) ? _newValues : QHash<QString, QString>();
	_newValues.clear();
	_function = function;

	_debugger->locals([this](const QList<Variable>& variables)
	{
		// What is expanded loads again
		qDeleteAll(_locals->takeChildren());
		_isFilling = true;
		_locals->setData(0, keyRole, QStringLiteral("locals"));
		_isFilling = false;
		fill(_locals, variables);
		emit localsChanged(variables);
	});
	for (int i = 0; i < _watches->childCount(); ++i)
	{
		const QString expression = _watches->child(i)->text(0);
		_debugger->evaluate(expression, QStringLiteral("watch"), [this, i, expression](bool isValid, Variable variable)
		{
			QTreeWidgetItem* row = _watches->child(i);
			if (!row || row->text(0) != expression)
				return;
			qDeleteAll(row->takeChildren());
			show(row, variable, QStringLiteral("watches/") + expression);
			_isFilling = true;
			row->setData(0, idRole, 1);
			if (!isValid)
				row->setForeground(1, palette().color(QPalette::PlaceholderText));
			_isFilling = false;
			if (variable.reference && _expanded.contains(row->data(0, keyRole).toString()))
			{
				row->setExpanded(false);
				row->setExpanded(true);
			}
		});
	}
}

void DebugView::edited(QTreeWidgetItem* row)
{
	if (_isFilling || row == _locals || row == _watches)
		return;
	if (row->parent() == _watches)
	{
		const QString expression = row->text(0).trimmed();
		if (expression.isEmpty())
			delete row;
		emit watchesChanged(watches());
		if (_debugger->isPaused())
			reload();
		return;
	}
	const Variable variable = variableOf(row);
	const QString value = row->text(1).trimmed();
	if (value == variable.value || !variable.container)
		return;
	_debugger->setVariable(variable, value, [this, variable](bool isValid, const Variable& changed)
	{
		if (!isValid)
			_console->text()->add(tr("%1 cannot be changed: %2\n").arg(variable.name, changed.value), OutputText::Kind::error);
		reload(); // others may show the same
	});
}

QStringList DebugView::watches() const
{
	QStringList expressions;
	for (int i = 0; i < _watches->childCount(); ++i)
		expressions.append(_watches->child(i)->text(0).trimmed());
	return expressions;
}

void DebugView::setWatches(const QStringList& watches)
{
	if (watches == this->watches())
		return;
	_isFilling = true;
	qDeleteAll(_watches->takeChildren());
	for (const QString& expression : watches)
	{
		auto* row = new QTreeWidgetItem(_watches, { expression });
		row->setData(0, idRole, 1);
		row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
	}
	_isFilling = false;
	if (_debugger->isPaused())
		reload();
}

void DebugView::addWatch(const QString& expression)
{
	const QString text = expression.trimmed();
	if (text.isEmpty() || watches().contains(text))
		return;
	setWatches(watches() + QStringList{ text });
	emit watchesChanged(watches());
}

void DebugView::variablesMenu(const QPoint& point)
{
	QTreeWidgetItem* row = _variables->itemAt(point);
	const bool isVariable = row && row != _locals && row != _watches;
	const Variable variable = isVariable ? variableOf(row) : Variable();
	QMenu menu(this);
	menu.addAction(tr("Add Watch..."), this, [this]()
	{
		const QString expression = QInputDialog::getText(npp::window(), tr("Add Watch"), tr("Expression:"));
		addWatch(expression);
	});
	if (isVariable)
	{
		QAction* change = menu.addAction(tr("Change Value"), this, [this, row]() { _variables->editItem(row, 1); });
		change->setEnabled(variable.container != 0 && _debugger->isPaused());
		QAction* copy = menu.addAction(tr("Copy Value"), this, [this, variable]()
		{
			if (variable.expression.isEmpty() || !_debugger->isPaused())
				QApplication::clipboard()->setText(variable.value);
			else // all of a long text, of which only the start is shown
				_debugger->evaluate(variable.expression, QStringLiteral("clipboard"), [variable](bool isValid, const Variable& whole)
				{
					QApplication::clipboard()->setText(isValid ? whole.value : variable.value);
				});
		});
		copy->setEnabled(!variable.value.isEmpty());
		if (row->parent() == _watches)
			menu.addAction(tr("Remove Watch"), this, [this, expression = row->text(0)]()
			{
				QStringList left = watches();
				left.removeOne(expression);
				setWatches(left);
				emit watchesChanged(left);
			});
		else if (!variable.expression.isEmpty())
			menu.addAction(tr("Watch"), this, [this, variable]() { addWatch(variable.expression); });
	}
	menu.exec(_variables->viewport()->mapToGlobal(point));
}

void DebugView::evaluate(const QString& expression)
{
	_tabs->setCurrentIndex(0);
	if (!expression.isEmpty())
		_expression->setText(expression);
	_expression->setFocus();
	_expression->selectAll();
}

void DebugView::runExpression()
{
	const QString expression = _expression->text().trimmed();
	if (expression.isEmpty())
		return;
	_expression->selectAll();
	_debugger->evaluate(expression, QStringLiteral("repl"), [this, expression](bool isValid, const Variable& variable)
	{
		_console->text()->add(expression + QStringLiteral(" = ") + variable.value + u'\n', isValid ? OutputText::Kind::message : OutputText::Kind::error);
		if (expression.startsWith(u"call "))
			reload();
	});
}

// ---- Breakpoints ----

void DebugView::setBreakpoints(const QList<Breakpoint>& breakpoints, const QString& folder)
{
	_isFilling = true;
	_breakpoints->clear();
	for (const Breakpoint& breakpoint : breakpoints)
	{
		auto* row = new QTreeWidgetItem(_breakpoints);
		const QString path = breakpoint.path.startsWith(folder + u'/') ? breakpoint.path.mid(folder.size() + 1) : breakpoint.path;
		row->setText(0, QStringLiteral("%1:%2").arg(path).arg(breakpoint.line));
		QStringList conditions;
		if (!breakpoint.condition.isEmpty())
			conditions.append(breakpoint.condition);
		if (!breakpoint.hitCondition.isEmpty())
			conditions.append(tr("hits %1").arg(breakpoint.hitCondition));
		if (!breakpoint.logMessage.isEmpty())
			conditions.append(tr("writes \"%1\"").arg(breakpoint.logMessage));
		const bool isRefused = _debugger->isActive() && breakpoint.isEnabled && !_debugger->isVerified(breakpoint.path, breakpoint.line);
		row->setText(1, isRefused ? _debugger->whyNotVerified(breakpoint.path, breakpoint.line) : conditions.join(QStringLiteral(", ")));
		row->setToolTip(1, row->text(1));
		row->setCheckState(0, breakpoint.isEnabled ? Qt::Checked : Qt::Unchecked);
		row->setData(0, pathRole, breakpoint.path);
		row->setData(0, lineRole, breakpoint.line);
		if (isRefused)
			row->setForeground(1, theme::warning(palette().color(QPalette::Base).lightness() < 128));
	}
	_isFilling = false;
}

void DebugView::breakpointsMenu(const QPoint& point)
{
	const QTreeWidgetItem* row = _breakpoints->itemAt(point);
	if (!row)
		return;
	Place place;
	place.path = row->data(0, pathRole).toString();
	place.line = row->data(0, lineRole).toInt();
	QMenu menu(this);
	menu.addAction(tr("Go to"), this, [this, place]() { emit placeClicked(place); });
	menu.addAction(tr("Edit..."), this, [this, place]() { emit breakpointEdited(place); });
	menu.addAction(tr("Remove"), this, [this, place]() { emit breakpointRemoved(place); });
	menu.exec(_breakpoints->viewport()->mapToGlobal(point));
}

}
