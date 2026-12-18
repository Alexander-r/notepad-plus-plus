#include "Dialogs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "Monitor.h"

namespace golang
{

namespace
{
	QDialogButtonBox* addButtons(QDialog* dialog, QBoxLayout* layout)
	{
		auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
		QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
		QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
		layout->addWidget(buttons);
		return buttons;
	}

	QLabel* hint(const QString& text, QWidget* parent)
	{
		auto* label = new QLabel(text, parent);
		label->setWordWrap(true);
		label->setForegroundRole(QPalette::PlaceholderText);
		return label;
	}

	// A field with a button to choose a file or folder, given from the project's folder where it is in it
	QWidget* withChooser(QLineEdit* field, const QString& project, bool isFolder)
	{
		auto* row = new QWidget(field->parentWidget());
		auto* layout = new QHBoxLayout(row);
		layout->setContentsMargins(0, 0, 0, 0);
		layout->addWidget(field, 1);
		auto* choose = new QToolButton(row);
		choose->setText(QStringLiteral("..."));
		layout->addWidget(choose);
		QObject::connect(choose, &QToolButton::clicked, field, [field, project, isFolder]()
		{
			const QString start = field->text().isEmpty() ? project : QDir(project).absoluteFilePath(field->text());
			QString path = isFolder ? QFileDialog::getExistingDirectory(field->window(), QString(), start) : QFileDialog::getOpenFileName(field->window(), QString(), start);
			if (path.isEmpty())
				return;
			if (!project.isEmpty() && path.startsWith(project + u'/'))
				path = path.mid(project.size() + 1);
			field->setText(path);
		});
		return row;
	}
}

// ---- Variables ----

EnvironmentEdit::EnvironmentEdit(QWidget* parent) : QWidget(parent)
{
	auto* layout = new QHBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	_table = new QTableWidget(0, 2, this);
	_table->setHorizontalHeaderLabels({ tr("Name"), tr("Value") });
	_table->horizontalHeader()->setStretchLastSection(true);
	_table->horizontalHeader()->resizeSection(0, 150);
	_table->verticalHeader()->hide();
	_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	_table->setMinimumHeight(110);
	layout->addWidget(_table, 1);
	auto* buttons = new QVBoxLayout;
	layout->addLayout(buttons);
	auto* add = new QPushButton(tr("Add"), this);
	add->setObjectName(QStringLiteral("goAddVariable"));
	auto* remove = new QPushButton(tr("Remove"), this);
	for (QPushButton* button : { add, remove })
	{
		button->setAutoDefault(false);
		buttons->addWidget(button);
	}
	buttons->addStretch();
	connect(add, &QPushButton::clicked, this, [this]()
	{
		addRow(QString(), QString());
		_table->setCurrentCell(_table->rowCount() - 1, 0);
		_table->editItem(_table->currentItem());
	});
	connect(remove, &QPushButton::clicked, this, [this]()
	{
		if (_table->currentRow() >= 0)
			_table->removeRow(_table->currentRow());
	});
}

void EnvironmentEdit::addRow(const QString& name, const QString& value)
{
	const int row = _table->rowCount();
	_table->insertRow(row);
	_table->setItem(row, 0, new QTableWidgetItem(name));
	_table->setItem(row, 1, new QTableWidgetItem(value));
}

void EnvironmentEdit::setVariables(const Variables& variables)
{
	_table->setRowCount(0);
	for (const auto& [name, value] : variables)
		addRow(name, value);
}

Variables EnvironmentEdit::variables() const
{
	Variables variables;
	for (int row = 0; row < _table->rowCount(); ++row)
	{
		QString name = _table->item(row, 0) ? _table->item(row, 0)->text().trimmed() : QString();
		QString value = _table->item(row, 1) ? _table->item(row, 1)->text() : QString();
		if (value.isEmpty() && name.contains(u'=')) // all of it in the first field
		{
			value = name.section(u'=', 1);
			name = name.section(u'=', 0, 0).trimmed();
		}
		if (!name.isEmpty() && !name.contains(u'='))
			variables.append({ name, value });
	}
	return variables;
}

// ---- Configurations ----

ConfigurationsDialog::ConfigurationsDialog(const Project& project, const QStringList& targets, const QString& selected, QWidget* parent) : QDialog(parent), _project(project)
{
	setObjectName(QStringLiteral("goConfigurations"));
	setWindowTitle(tr("Run Configurations of %1").arg(QFileInfo(project.folder).fileName()));
	resize(820, 560);
	auto* layout = new QVBoxLayout(this);
	auto* main = new QHBoxLayout;
	layout->addLayout(main, 1);

	auto* left = new QVBoxLayout;
	main->addLayout(left);
	_list = new QListWidget(this);
	_list->setObjectName(QStringLiteral("goConfigurationList"));
	_list->setFixedWidth(200);
	left->addWidget(_list, 1);
	auto* buttons = new QHBoxLayout;
	left->addLayout(buttons);
	auto* addOne = new QPushButton(tr("Add"), this);
	addOne->setObjectName(QStringLiteral("goAddConfiguration"));
	auto* copy = new QPushButton(tr("Copy"), this);
	auto* remove = new QPushButton(tr("Remove"), this);
	auto* addRemote = new QPushButton(tr("Add Remote"), this);
	addRemote->setObjectName(QStringLiteral("goAddRemote"));
	addRemote->setAutoDefault(false);
	left->addWidget(addRemote);
	connect(addRemote, &QPushButton::clicked, this, [this]()
	{
		Configuration configuration;
		configuration.name = tr("remote");
		configuration.remote = QStringLiteral("127.0.0.1:2345");
		add(configuration);
	});
	for (QPushButton* button : { addOne, copy, remove })
	{
		button->setAutoDefault(false);
		buttons->addWidget(button);
	}

	_pages = new QStackedWidget(this);
	main->addWidget(_pages, 1);

	auto* common = new QWidget(_pages);
	auto* commonForm = new QFormLayout(common);
	commonForm->addRow(hint(tr("These are for all of Go's commands in this project: building, running, testing and inspecting."), common));
	_commonBuildFlags = new QLineEdit(common);
	_commonBuildFlags->setObjectName(QStringLiteral("goCommonBuildFlags"));
	_commonBuildFlags->setPlaceholderText(QStringLiteral("-tags=integration"));
	commonForm->addRow(tr("Build flags:"), _commonBuildFlags);
	_testFlags = new QLineEdit(common);
	_testFlags->setPlaceholderText(QStringLiteral("-race -count=1"));
	commonForm->addRow(tr("Test flags:"), _testFlags);
	_commonEnvironment = new EnvironmentEdit(common);
	commonForm->addRow(tr("Environment:"), _commonEnvironment);
	commonForm->addRow(hint(tr("Such as GOPATH, GOPROXY, GOOS or CGO_ENABLED. A value may use others, as in PATH=$PATH:/opt/bin."), common));
	_pages->addWidget(common);

	auto* page = new QWidget(_pages);
	auto* form = new QFormLayout(page);
	_name = new QLineEdit(page);
	_name->setObjectName(QStringLiteral("goConfigurationName"));
	form->addRow(tr("Name:"), _name);
	_target = new QComboBox(page);
	_target->setObjectName(QStringLiteral("goConfigurationTarget"));
	_target->setEditable(true);
	_target->addItems(targets);
	form->addRow(tr("Package or file:"), _target);
	_arguments = new QLineEdit(page);
	_arguments->setObjectName(QStringLiteral("goConfigurationArguments"));
	_arguments->setPlaceholderText(QStringLiteral("-port 8080 \"two words\""));
	form->addRow(tr("Program arguments:"), _arguments);
	_folder = new QLineEdit(page);
	_folder->setPlaceholderText(tr("The project's folder"));
	form->addRow(tr("Working folder:"), withChooser(_folder, project.folder, true));
	_buildFlags = new QLineEdit(page);
	_buildFlags->setPlaceholderText(QStringLiteral("-ldflags=\"-X main.version=1\""));
	form->addRow(tr("Build flags:"), _buildFlags);
	_race = new QCheckBox(tr("Find data races (-race)"), page);
	form->addRow(QString(), _race);
	_environmentFile = new QLineEdit(page);
	_environmentFile->setPlaceholderText(QStringLiteral(".env"));
	form->addRow(tr("Environment file:"), withChooser(_environmentFile, project.folder, false));
	_environment = new EnvironmentEdit(page);
	_environment->setObjectName(QStringLiteral("goConfigurationEnvironment"));
	form->addRow(tr("Environment:"), _environment);
	_pages->addWidget(page);

	auto* remotePage = new QWidget(_pages);
	auto* remoteForm = new QFormLayout(remotePage);
	remoteForm->addRow(hint(tr("For a program on another machine or in a container, where Delve waits for a debugger. It can only be debugged."), remotePage));
	_remoteName = new QLineEdit(remotePage);
	_remoteName->setObjectName(QStringLiteral("goRemoteName"));
	remoteForm->addRow(tr("Name:"), _remoteName);
	_remote = new QLineEdit(remotePage);
	_remote->setObjectName(QStringLiteral("goRemoteAddress"));
	_remote->setPlaceholderText(QStringLiteral("127.0.0.1:2345"));
	remoteForm->addRow(tr("Address:"), _remote);
	_ssh = new QLineEdit(remotePage);
	_ssh->setObjectName(QStringLiteral("goRemoteSsh"));
	_ssh->setPlaceholderText(tr("user@host, or empty to connect directly"));
	remoteForm->addRow(tr("Through SSH:"), _ssh);
	_endsRemote = new QCheckBox(tr("End the program when debugging is stopped"), remotePage);
	_endsRemote->setObjectName(QStringLiteral("goRemoteEnds"));
	remoteForm->addRow(QString(), _endsRemote);
	remoteForm->addRow(hint(tr("Start it there with one of these. The program should be built with -gcflags=\"all=-N -l\" from the same source as here:"), remotePage));
	for (const char* command : { "dlv exec --headless --accept-multiclient --continue --listen=127.0.0.1:2345 ./program",
		"dlv attach --headless --accept-multiclient --continue --listen=127.0.0.1:2345 PID" })
	{
		auto* line = new QLineEdit(QString::fromLatin1(command), remotePage);
		line->setReadOnly(true);
		line->setCursorPosition(0);
		remoteForm->addRow(line);
	}
	remoteForm->addRow(hint(tr("Who reaches that address can run anything there, as Delve asks for no password. So leave it at 127.0.0.1, and connect through SSH, for which the address is the one that the other machine itself uses. SSH cannot ask for a password here, so it needs a key."), remotePage));
	_pages->addWidget(remotePage);

	_list->addItem(tr("All Go Commands"));
	for (const Configuration& configuration : std::as_const(_project.configurations))
		_list->addItem(configuration.name);
	connect(_list, &QListWidget::currentRowChanged, this, [this](int row)
	{
		keep();
		show(row);
	});
	for (QLineEdit* field : { _name, _remoteName })
	{
		connect(field, &QLineEdit::textEdited, this, [this](const QString& name)
		{
			if (_row > 0)
				_list->item(_row)->setText(name);
		});
	}
	connect(addOne, &QPushButton::clicked, this, [this, targets]()
	{
		Configuration configuration;
		configuration.target = targets.value(0, QStringLiteral("."));
		configuration.name = (configuration.target == u"." || configuration.target == u"./") ? QFileInfo(_project.folder).fileName() : QFileInfo(configuration.target).completeBaseName();
		add(configuration);
	});
	connect(copy, &QPushButton::clicked, this, [this]()
	{
		keep();
		if (_row > 0)
			add(_project.configurations[_row - 1]);
	});
	connect(remove, &QPushButton::clicked, this, [this]()
	{
		const int row = _row;
		if (row <= 0)
			return;
		_row = -1; // its fields are not kept
		_project.configurations.removeAt(row - 1);
		{
			const QSignalBlocker blocker(_list);
			delete _list->takeItem(row);
		}
		show(_list->currentRow());
	});

	addButtons(this, layout);
	int row = 0;
	for (int i = 0; i < _project.configurations.size(); ++i)
	{
		if (_project.configurations[i].name == selected)
			row = i + 1;
	}
	_list->setCurrentRow(row);
}

void ConfigurationsDialog::add(Configuration configuration)
{
	keep();
	const QString name = configuration.name;
	for (int number = 2; _project.configuration(configuration.name); ++number)
		configuration.name = QStringLiteral("%1 %2").arg(name).arg(number);
	_project.configurations.append(configuration);
	_list->addItem(configuration.name);
	_list->setCurrentRow(_list->count() - 1);
	QLineEdit* field = shown()->isRemote() ? _remoteName : _name;
	field->setFocus();
	field->selectAll();
}

void ConfigurationsDialog::keep()
{
	if (_row == 0)
	{
		_project.buildFlags = _commonBuildFlags->text().trimmed();
		_project.testFlags = _testFlags->text().trimmed();
		_project.environment = _commonEnvironment->variables();
	}
	else if (_row > 0)
	{
		Configuration& configuration = _project.configurations[_row - 1];
		if (configuration.isRemote())
		{
			configuration.name = _remoteName->text().trimmed();
			const QString address = _remote->text().trimmed();
			configuration.remote = address.isEmpty() ? _remote->placeholderText() : address;
			configuration.ssh = _ssh->text().trimmed();
			configuration.isEndingRemote = _endsRemote->isChecked();
			return;
		}
		configuration.name = _name->text().trimmed();
		configuration.target = _target->currentText().trimmed();
		configuration.arguments = _arguments->text().trimmed();
		configuration.folder = _folder->text().trimmed();
		configuration.buildFlags = _buildFlags->text().trimmed();
		configuration.isRace = _race->isChecked();
		configuration.environmentFile = _environmentFile->text().trimmed();
		configuration.environment = _environment->variables();
	}
}

void ConfigurationsDialog::show(int row)
{
	_row = row;
	_pages->setCurrentIndex(row <= 0 ? 0 : shown()->isRemote() ? 2 : 1);
	if (row == 0)
	{
		_commonBuildFlags->setText(_project.buildFlags);
		_testFlags->setText(_project.testFlags);
		_commonEnvironment->setVariables(_project.environment);
	}
	else if (row > 0)
	{
		const Configuration& configuration = _project.configurations[row - 1];
		if (configuration.isRemote())
		{
			_remoteName->setText(configuration.name);
			_remote->setText(configuration.remote);
			_ssh->setText(configuration.ssh);
			_endsRemote->setChecked(configuration.isEndingRemote);
			return;
		}
		_name->setText(configuration.name);
		_target->setCurrentText(configuration.target);
		_arguments->setText(configuration.arguments);
		_folder->setText(configuration.folder);
		_buildFlags->setText(configuration.buildFlags);
		_race->setChecked(configuration.isRace);
		_environmentFile->setText(configuration.environmentFile);
		_environment->setVariables(configuration.environment);
	}
}

QString ConfigurationsDialog::selected() const
{
	return (_row > 0) ? _project.configurations[_row - 1].name : QString();
}

void ConfigurationsDialog::accept()
{
	if (QWidget* focused = focusWidget()) // a field of a table that is still being edited gives its text when it loses the focus
		focused->clearFocus();
	keep();
	QStringList names;
	for (const Configuration& configuration : std::as_const(_project.configurations))
	{
		if (configuration.name.isEmpty() || names.contains(configuration.name))
		{
			QMessageBox::warning(this, windowTitle(), tr("Each configuration needs a name of its own."));
			return;
		}
		if (configuration.target.isEmpty() && !configuration.isRemote())
		{
			QMessageBox::warning(this, windowTitle(), tr("%1 needs a package or file to run.").arg(configuration.name));
			return;
		}
		names.append(configuration.name);
	}
	QDialog::accept();
}

// ---- A breakpoint ----

BreakpointDialog::BreakpointDialog(const Breakpoint& breakpoint, QWidget* parent) : QDialog(parent), _breakpoint(breakpoint)
{
	setObjectName(QStringLiteral("goBreakpoint"));
	setWindowTitle(tr("Breakpoint at %1:%2").arg(QFileInfo(breakpoint.path).fileName()).arg(breakpoint.line));
	auto* layout = new QVBoxLayout(this);
	auto* form = new QFormLayout;
	layout->addLayout(form);
	_enabled = new QCheckBox(tr("Enabled"), this);
	_enabled->setChecked(breakpoint.isEnabled);
	form->addRow(QString(), _enabled);
	_condition = new QLineEdit(breakpoint.condition, this);
	_condition->setObjectName(QStringLiteral("goBreakpointCondition"));
	_condition->setPlaceholderText(QStringLiteral("i > 10 && name == \"x\""));
	_condition->setMinimumWidth(340);
	form->addRow(tr("Stop only if:"), _condition);
	_hits = new QLineEdit(breakpoint.hitCondition, this);
	_hits->setPlaceholderText(tr("> 5, or % 2 for every second time"));
	form->addRow(tr("Times it was reached:"), _hits);
	_message = new QLineEdit(breakpoint.logMessage, this);
	_message->setObjectName(QStringLiteral("goBreakpointMessage"));
	_message->setPlaceholderText(QStringLiteral("i is {i}"));
	form->addRow(tr("Write this, and do not stop:"), _message);
	addButtons(this, layout);
	_condition->setFocus();
}

Breakpoint BreakpointDialog::breakpoint() const
{
	Breakpoint breakpoint = _breakpoint;
	breakpoint.isEnabled = _enabled->isChecked();
	breakpoint.condition = _condition->text().trimmed();
	breakpoint.hitCondition = _hits->text().trimmed();
	breakpoint.logMessage = _message->text();
	return breakpoint;
}

// ---- Processes ----

ProcessDialog::ProcessDialog(const QString& title, QWidget* parent) : QDialog(parent)
{
	setObjectName(QStringLiteral("goProcesses"));
	setWindowTitle(title);
	resize(700, 420);
	auto* layout = new QVBoxLayout(this);
	_filter = new QLineEdit(this);
	_filter->setPlaceholderText(tr("Find a process by name, command or number"));
	layout->addWidget(_filter);
	_tree = new QTreeWidget(this);
	_tree->setRootIsDecorated(false);
	_tree->setHeaderLabels({ tr("Number"), tr("Name"), tr("Go"), tr("Command") });
	for (const RunningProcess& process : runningProcesses())
	{
		auto* row = new QTreeWidgetItem(_tree, { QString::number(process.id), process.name, process.isGo ? tr("yes") : QString(), process.command });
		row->setToolTip(3, process.command);
	}
	_tree->resizeColumnToContents(0);
	_tree->resizeColumnToContents(1);
	_tree->resizeColumnToContents(2);
	_tree->setCurrentItem(_tree->topLevelItem(0));
	layout->addWidget(_tree, 1);
	connect(_filter, &QLineEdit::textChanged, this, [this](const QString& text)
	{
		QTreeWidgetItem* first = nullptr;
		for (int i = 0; i < _tree->topLevelItemCount(); ++i)
		{
			QTreeWidgetItem* row = _tree->topLevelItem(i);
			const bool isFound = row->text(0).startsWith(text) || row->text(1).contains(text, Qt::CaseInsensitive) || row->text(3).contains(text, Qt::CaseInsensitive);
			row->setHidden(!isFound);
			if (isFound && !first)
				first = row;
		}
		_tree->setCurrentItem(first);
	});
	connect(_tree, &QTreeWidget::itemDoubleClicked, this, &QDialog::accept);
	addButtons(this, layout);
}

qint64 ProcessDialog::process() const
{
	return _tree->currentItem() ? _tree->currentItem()->text(0).toLongLong() : 0;
}

QString ProcessDialog::name() const
{
	return _tree->currentItem() ? _tree->currentItem()->text(1) : QString();
}

// ---- Settings ----

SettingsDialog::SettingsDialog(const Settings& settings, QWidget* parent) : QDialog(parent)
{
	setObjectName(QStringLiteral("goSettings"));
	setWindowTitle(tr("Golang Settings"));
	auto* layout = new QVBoxLayout(this);
	auto* form = new QFormLayout;
	layout->addLayout(form);
	_go = new QLineEdit(settings.go, this);
	_go->setObjectName(QStringLiteral("goProgram"));
	_go->setPlaceholderText(findProgram(QStringLiteral("go"), QString(), QProcessEnvironment::systemEnvironment()));
	_go->setMinimumWidth(340);
	form->addRow(tr("Go:"), withChooser(_go, QString(), false));
	_delve = new QLineEdit(settings.delve, this);
	_delve->setObjectName(QStringLiteral("goDelve"));
	_delve->setPlaceholderText(findProgram(QStringLiteral("dlv"), QString(), QProcessEnvironment::systemEnvironment()));
	form->addRow(tr("Delve, the debugger:"), withChooser(_delve, QString(), false));
	_linter = new QComboBox(this);
	_linter->setObjectName(QStringLiteral("goLinter"));
	_linter->addItem(tr("Nothing"), QString());
	_linter->addItem(tr("golangci-lint, if it is installed"), QStringLiteral("golangci-lint"));
	_linter->addItem(tr("staticcheck, if it is installed"), QStringLiteral("staticcheck"));
	_linter->setCurrentIndex(qMax(0, _linter->findData(settings.linter)));
	form->addRow(tr("Check a package when it is saved with:"), _linter);
	_saves = new QCheckBox(tr("Save changed Go files before building, running and testing"), this);
	_saves->setChecked(settings.savesBeforeRun);
	_inlineValues = new QCheckBox(tr("Show the variables' values beside the code while debugging"), this);
	_inlineValues->setChecked(settings.showsInlineValues);
	_system = new QCheckBox(tr("Hide the goroutines of Go itself while debugging"), this);
	_system->setChecked(settings.hidesSystemGoroutines);
	_details = new QCheckBox(tr("Show goroutines and heap in the monitor, with a helper in the program"), this);
	_details->setChecked(settings.hasRuntimeDetails);
	for (QCheckBox* box : { _saves, _inlineValues, _system, _details })
		form->addRow(box);
	form->addRow(hint(tr("The environment, such as GOPATH, is set for each project in Edit Configurations."), this));
	addButtons(this, layout);
}

void SettingsDialog::apply(Settings& settings) const
{
	settings.go = _go->text().trimmed();
	settings.delve = _delve->text().trimmed();
	settings.linter = _linter->currentData().toString();
	settings.savesBeforeRun = _saves->isChecked();
	settings.showsInlineValues = _inlineValues->isChecked();
	settings.hidesSystemGoroutines = _system->isChecked();
	settings.hasRuntimeDetails = _details->isChecked();
}

}
