#include "SettingsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

namespace lsp
{

namespace
{
	QStringList listFrom(const QLineEdit* field)
	{
		QStringList list;
		const QStringList parts = field->text().split(u';', Qt::SkipEmptyParts);
		for (const QString& part : parts)
		{
			if (!part.trimmed().isEmpty())
				list.append(part.trimmed());
		}
		return list;
	}

	QString textOf(const QJsonObject& json)
	{
		return json.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(json).toJson()).trimmed();
	}
}

SettingsDialog::SettingsDialog(const Settings& settings, QWidget* parent) : QDialog(parent), _settings(settings)
{
	setObjectName(QStringLiteral("lspSettings"));
	setWindowTitle(tr("Language Client Settings"));
	auto* layout = new QVBoxLayout(this);
	auto* tabs = new QTabWidget(this);
	tabs->addTab(createServersPage(), tr("Servers"));
	tabs->addTab(createEditorPage(), tr("Editor"));
	layout->addWidget(tabs);

	auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons);

	for (const ServerConfig& server : std::as_const(_settings.servers))
		addServer(server);
	_list->setCurrentRow(0);
	showServer(_list->currentRow());
	resize(760, minimumSizeHint().height() + 40);
}

QWidget* SettingsDialog::createServersPage()
{
	auto* page = new QWidget(this);
	auto* layout = new QHBoxLayout(page);

	auto* left = new QVBoxLayout;
	_list = new QListWidget(page);
	_list->setObjectName(QStringLiteral("lspServerList"));
	_list->setMaximumWidth(180);
	auto* add = new QPushButton(tr("Add"), page);
	auto* remove = new QPushButton(tr("Delete"), page);
	auto* buttons = new QHBoxLayout;
	buttons->addWidget(add);
	buttons->addWidget(remove);
	left->addWidget(_list);
	left->addLayout(buttons);
	layout->addLayout(left);

	_fields = new QWidget(page);
	auto* form = new QFormLayout(_fields);
	form->setContentsMargins(0, 0, 0, 0);
	form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
	const auto addField = [this, form](const char* name, const QString& label, const QString& placeholder)
	{
		auto* field = new QLineEdit(_fields);
		field->setObjectName(QString::fromLatin1(name));
		field->setPlaceholderText(placeholder);
		form->addRow(label, field);
		return field;
	};
	_name = addField("lspName", tr("Name:"), QString());
	_command = addField("lspCommand", tr("Executable:"), tr("a program in PATH, or a full path"));
	_arguments = addField("lspArguments", tr("Arguments:"), QString());
	_languages = addField("lspLanguages", tr("Languages:"), tr("language IDs of the protocol, such as cpp; python"));
	_patterns = addField("lspPatterns", tr("File patterns:"), tr("such as *.py; *.{c,h}"));
	_rootMarkers = addField("lspRootMarkers", tr("Root markers:"), tr("files in the root folder, such as go.mod; .git"));
	_rootMarkers->setToolTip(tr("For a file that is in no open project, the server's root is the nearest folder above it with one of these."));
	_startup = new QComboBox(_fields);
	_startup->addItems({ tr("When a project with files for it is opened"), tr("When a file for it is opened") });
	form->addRow(tr("Startup behavior:"), _startup);
	const auto addJson = [this, form](const char* name, const QString& label)
	{
		auto* field = new QPlainTextEdit(_fields);
		field->setObjectName(QString::fromLatin1(name));
		field->setPlaceholderText(tr("a JSON object"));
		field->setTabChangesFocus(true);
		field->setMinimumHeight(field->fontMetrics().lineSpacing() * 5);
		form->addRow(label, field);
		return field;
	};
	_initialization = addJson("lspInitialization", tr("Initialization options:"));
	_workspace = addJson("lspWorkspace", tr("Workspace configuration:"));
	layout->addWidget(_fields, 1);

	connect(_list, &QListWidget::currentRowChanged, this, [this](int row)
	{
		if (row == _row)
			return;
		if (!takeServer()) // it stays on the one with the mistake
		{
			const QSignalBlocker blocker(_list);
			_list->setCurrentRow(_row);
			return;
		}
		showServer(row);
	});
	connect(add, &QPushButton::clicked, this, [this]()
	{
		if (!takeServer())
			return;
		ServerConfig server;
		server.name = tr("New server");
		_settings.servers.append(server);
		addServer(server);
		_list->setCurrentRow(_list->count() - 1);
		_name->setFocus();
		_name->selectAll();
	});
	connect(remove, &QPushButton::clicked, this, [this]()
	{
		const int row = _list->currentRow();
		if (row < 0)
			return;
		_settings.servers.removeAt(row);
		_row = -1;
		{
			const QSignalBlocker blocker(_list);
			delete _list->takeItem(row);
		}
		showServer(_list->currentRow());
	});
	return page;
}

QWidget* SettingsDialog::createEditorPage()
{
	auto* page = new QWidget(this);
	auto* layout = new QVBoxLayout(page);
	const auto addOption = [&](const QString& text, bool Settings::* member)
	{
		auto* box = new QCheckBox(text, page);
		box->setChecked(_settings.*member);
		layout->addWidget(box);
		_options.append({ box, member });
		return box;
	};
	QCheckBox* completes = addOption(tr("Complete code while typing"), &Settings::completesWhileTyping);
	auto* row = new QHBoxLayout;
	_completionLength = new QSpinBox(page);
	_completionLength->setRange(1, 20);
	_completionLength->setValue(_settings.completionLength);
	_completionLength->setEnabled(_settings.completesWhileTyping);
	auto* label = new QLabel(tr("Letters of a name before the list comes:"), page);
	label->setBuddy(_completionLength);
	row->addSpacing(24);
	row->addWidget(label);
	row->addWidget(_completionLength);
	row->addStretch();
	layout->addLayout(row);
	connect(completes, &QCheckBox::toggled, _completionLength, &QWidget::setEnabled);

	addOption(tr("Replace Notepad++'s own completion and function hints where a server has them"), &Settings::replacesOwnCompletion);
	addOption(tr("Show function hints while typing arguments"), &Settings::showsSignatures);
	addOption(tr("Show problems and symbols as tooltips under the mouse"), &Settings::showsTooltips);
	addOption(tr("Highlight the symbol under the caret"), &Settings::highlightsSymbol);
	addOption(tr("Semantic highlighting"), &Settings::highlightsSemantics);
	addOption(tr("Show the names of parameters and the types of variables within the text"), &Settings::showsInlineHints);
	addOption(tr("Check Go with all of staticcheck while typing, which takes gopls more memory"), &Settings::usesStaticcheck);
	addOption(tr("Format documents when they are saved"), &Settings::formatsOnSave);
	addOption(tr("Go to the definition with Ctrl + click, in place of adding a caret"), &Settings::followsCtrlClick);
	layout->addStretch();
	return page;
}

void SettingsDialog::addServer(const ServerConfig& server)
{
	const QSignalBlocker blocker(_list);
	auto* item = new QListWidgetItem(server.name, _list);
	item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
	item->setCheckState(server.isEnabled ? Qt::Checked : Qt::Unchecked);
}

void SettingsDialog::showServer(int row)
{
	_row = row;
	_fields->setEnabled(row >= 0);
	const ServerConfig server = (row >= 0) ? _settings.servers[row] : ServerConfig();
	const QString separator = QStringLiteral("; ");
	_name->setText(server.name);
	_command->setText(server.command);
	_arguments->setText(server.arguments);
	_languages->setText(server.languages.join(separator));
	_patterns->setText(server.patterns.join(separator));
	_rootMarkers->setText(server.rootMarkers.join(separator));
	_startup->setCurrentIndex(server.startsWithProject ? 0 : 1);
	_initialization->setPlainText(textOf(server.initializationOptions));
	_workspace->setPlainText(textOf(server.settings));
}

bool SettingsDialog::takeServer()
{
	if (_row < 0)
		return true;
	ServerConfig& server = _settings.servers[_row];
	const auto jsonFrom = [this](QPlainTextEdit* field, QJsonObject& json)
	{
		const QByteArray text = field->toPlainText().trimmed().toUtf8();
		QJsonParseError error;
		const QJsonDocument document = QJsonDocument::fromJson(text, &error);
		if (!text.isEmpty() && !document.isObject())
		{
			QMessageBox::warning(this, windowTitle(), tr("This is not a JSON object: %1").arg(error.errorString()));
			field->setFocus();
			return false;
		}
		json = document.object();
		return true;
	};
	if (!jsonFrom(_initialization, server.initializationOptions) || !jsonFrom(_workspace, server.settings))
		return false;

	server.name = _name->text().trimmed();
	server.command = _command->text().trimmed();
	server.arguments = _arguments->text().trimmed();
	server.languages = listFrom(_languages);
	server.patterns = listFrom(_patterns);
	server.rootMarkers = listFrom(_rootMarkers);
	server.startsWithProject = _startup->currentIndex() == 0;
	_list->item(_row)->setText(server.name);
	return true;
}

void SettingsDialog::accept()
{
	if (!takeServer())
		return;
	for (int row = 0; row < _list->count(); ++row)
		_settings.servers[row].isEnabled = _list->item(row)->checkState() == Qt::Checked;
	for (const auto& [box, member] : std::as_const(_options))
		_settings.*member = box->isChecked();
	_settings.completionLength = _completionLength->value();
	QDialog::accept();
}

}
