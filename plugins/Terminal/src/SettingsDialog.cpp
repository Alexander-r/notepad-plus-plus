#include "SettingsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QSpinBox>
#include <QVBoxLayout>

#include <qtermwidget.h>

namespace terminal
{

SettingsDialog::SettingsDialog(const Settings& settings, QWidget* parent) : QDialog(parent)
{
	setObjectName(QStringLiteral("terminalSettings"));
	setWindowTitle(tr("Terminal Settings"));
	auto* layout = new QVBoxLayout(this);
	auto* form = new QFormLayout;
	layout->addLayout(form);

	_shell = new QLineEdit(settings.shell, this);
	_shell->setObjectName(QStringLiteral("terminalShell"));
	_shell->setPlaceholderText(qEnvironmentVariable("SHELL", QStringLiteral("/bin/sh")));
	form->addRow(tr("Shell:"), _shell);
	_arguments = new QLineEdit(settings.arguments, this);
	form->addRow(tr("Arguments:"), _arguments);
	_folder = new QComboBox(this);
	_folder->addItems({ tr("The document's folder"), tr("The home folder") });
	_folder->setCurrentIndex(settings.startsInDocumentFolder ? 0 : 1);
	form->addRow(tr("Start in:"), _folder);

	const QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	_ownFont = new QCheckBox(tr("Another font than the system's fixed one:"), this);
	_ownFont->setChecked(!settings.fontFamily.isEmpty() || settings.fontSize > 0);
	_font = new QFontComboBox(this);
	_font->setFontFilters(QFontComboBox::MonospacedFonts);
	_font->setCurrentFont(settings.fontFamily.isEmpty() ? fixed : QFont(settings.fontFamily));
	_fontSize = new QSpinBox(this);
	_fontSize->setRange(5, 72);
	_fontSize->setValue(settings.fontSize > 0 ? settings.fontSize : qMax(5, fixed.pointSize()));
	auto* font = new QHBoxLayout;
	font->addWidget(_font, 1);
	font->addWidget(_fontSize);
	form->addRow(_ownFont);
	form->addRow(tr("Font:"), font);
	for (QWidget* field : { static_cast<QWidget*>(_font), static_cast<QWidget*>(_fontSize) })
	{
		field->setEnabled(_ownFont->isChecked());
		connect(_ownFont, &QCheckBox::toggled, field, &QWidget::setEnabled);
	}

	_scheme = new QComboBox(this);
	_scheme->setObjectName(QStringLiteral("terminalScheme"));
	_scheme->addItem(tr("As the editor's theme"), QString());
	QStringList schemes = QTermWidget::availableColorSchemes();
	schemes.removeDuplicates();
	schemes.sort();
	for (const QString& scheme : std::as_const(schemes))
	{
		if (!scheme.startsWith(u"notepad-")) // made from the theme
			_scheme->addItem(scheme, scheme);
	}
	_scheme->setCurrentIndex(qMax(0, _scheme->findData(settings.colorScheme)));
	form->addRow(tr("Colours:"), _scheme);

	_history = new QSpinBox(this);
	_history->setRange(-1, 10000000);
	_history->setSpecialValueText(tr("No limit"));
	_history->setValue(settings.historyLines);
	form->addRow(tr("Lines to scroll back:"), _history);
	_cursor = new QComboBox(this);
	_cursor->addItems({ tr("Block"), tr("Underline"), tr("Line") });
	_cursor->setCurrentIndex(settings.cursorShape);
	form->addRow(tr("Cursor:"), _cursor);
	_blinks = new QCheckBox(tr("The cursor blinks"), this);
	_blinks->setChecked(settings.cursorBlinks);
	_copies = new QCheckBox(tr("Copy what is selected at once"), this);
	_copies->setChecked(settings.copiesSelection);
	_confirms = new QCheckBox(tr("Ask before pasting several lines"), this);
	_confirms->setChecked(settings.confirmsMultilinePaste);
	for (QCheckBox* box : { _blinks, _copies, _confirms })
		form->addRow(box);

	auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons);
}

Settings SettingsDialog::settings() const
{
	Settings settings;
	settings.shell = _shell->text().trimmed();
	settings.arguments = _arguments->text().trimmed();
	settings.startsInDocumentFolder = _folder->currentIndex() == 0;
	if (_ownFont->isChecked())
	{
		settings.fontFamily = _font->currentFont().family();
		settings.fontSize = _fontSize->value();
	}
	settings.colorScheme = _scheme->currentData().toString();
	settings.historyLines = _history->value();
	settings.cursorShape = _cursor->currentIndex();
	settings.cursorBlinks = _blinks->isChecked();
	settings.copiesSelection = _copies->isChecked();
	settings.confirmsMultilinePaste = _confirms->isChecked();
	return settings;
}

}
