#pragma once

#include <QDialog>

#include "Settings.h"

class QCheckBox;
class QComboBox;
class QFontComboBox;
class QLineEdit;
class QSpinBox;

namespace terminal
{
	class SettingsDialog : public QDialog
	{
		Q_OBJECT

	public:
		SettingsDialog(const Settings& settings, QWidget* parent);
		Settings settings() const;

	private:
		QLineEdit* _shell = nullptr;
		QLineEdit* _arguments = nullptr;
		QComboBox* _folder = nullptr;
		QCheckBox* _ownFont = nullptr;
		QFontComboBox* _font = nullptr;
		QSpinBox* _fontSize = nullptr;
		QComboBox* _scheme = nullptr;
		QSpinBox* _history = nullptr;
		QComboBox* _cursor = nullptr;
		QCheckBox* _blinks = nullptr;
		QCheckBox* _copies = nullptr;
		QCheckBox* _confirms = nullptr;
	};
}
