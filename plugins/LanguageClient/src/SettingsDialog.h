// The settings: the language servers on one page, what the plugin does with them on the other.

#pragma once

#include <QDialog>

#include "Settings.h"

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QSpinBox;

namespace lsp
{
	class SettingsDialog : public QDialog
	{
		Q_OBJECT

	public:
		SettingsDialog(const Settings& settings, QWidget* parent);

		const Settings& settings() const { return _settings; }

	private:
		QWidget* createServersPage();
		QWidget* createEditorPage();
		void addServer(const ServerConfig& server);
		void showServer(int row);
		bool takeServer(); // from the fields, or says what is wrong with them
		void accept() override;

		Settings _settings;
		int _row = -1;
		QListWidget* _list = nullptr;
		QWidget* _fields = nullptr;
		QLineEdit* _name = nullptr;
		QLineEdit* _command = nullptr;
		QLineEdit* _arguments = nullptr;
		QLineEdit* _languages = nullptr;
		QLineEdit* _patterns = nullptr;
		QLineEdit* _rootMarkers = nullptr;
		QComboBox* _startup = nullptr;
		QPlainTextEdit* _initialization = nullptr;
		QPlainTextEdit* _workspace = nullptr;

		QList<std::pair<QCheckBox*, bool Settings::*>> _options;
		QSpinBox* _completionLength = nullptr;
	};
}
