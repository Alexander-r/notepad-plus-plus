// The plugin's dialogs.

#pragma once

#include <QDialog>

#include "Settings.h"

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QStackedWidget;
class QTableWidget;
class QTreeWidget;

namespace golang
{
	class EnvironmentEdit : public QWidget
	{
		Q_OBJECT

	public:
		explicit EnvironmentEdit(QWidget* parent);
		void setVariables(const Variables& variables);
		Variables variables() const;

	private:
		void addRow(const QString& name, const QString& value);
		QTableWidget* _table = nullptr;
	};

	class ConfigurationsDialog : public QDialog
	{
		Q_OBJECT

	public:
		ConfigurationsDialog(const Project& project, const QStringList& targets, const QString& selected, QWidget* parent);
		Project project() const { return _project; }
		QString selected() const;
		void accept() override;

	private:
		void keep(); // what is in the fields
		void show(int row);
		void add(Configuration configuration);
		const Configuration* shown() const { return (_row > 0) ? &_project.configurations[_row - 1] : nullptr; }

		Project _project;
		int _row = -1; // that is in the fields, where 0 is what all commands have
		QListWidget* _list = nullptr;
		QStackedWidget* _pages = nullptr;
		QLineEdit* _commonBuildFlags = nullptr;
		QLineEdit* _testFlags = nullptr;
		EnvironmentEdit* _commonEnvironment = nullptr;
		QLineEdit* _name = nullptr;
		QComboBox* _target = nullptr;
		QLineEdit* _arguments = nullptr;
		QLineEdit* _folder = nullptr;
		QLineEdit* _buildFlags = nullptr;
		QCheckBox* _race = nullptr;
		QLineEdit* _environmentFile = nullptr;
		EnvironmentEdit* _environment = nullptr;
		QLineEdit* _remoteName = nullptr;
		QLineEdit* _remote = nullptr;
		QLineEdit* _ssh = nullptr;
		QCheckBox* _endsRemote = nullptr;
	};

	class BreakpointDialog : public QDialog
	{
		Q_OBJECT

	public:
		BreakpointDialog(const Breakpoint& breakpoint, QWidget* parent);
		Breakpoint breakpoint() const;

	private:
		Breakpoint _breakpoint;
		QCheckBox* _enabled = nullptr;
		QLineEdit* _condition = nullptr;
		QLineEdit* _hits = nullptr;
		QLineEdit* _message = nullptr;
	};

	class ProcessDialog : public QDialog
	{
		Q_OBJECT

	public:
		ProcessDialog(const QString& title, QWidget* parent);
		qint64 process() const;
		QString name() const;

	private:
		QLineEdit* _filter = nullptr;
		QTreeWidget* _tree = nullptr;
	};

	class SettingsDialog : public QDialog
	{
		Q_OBJECT

	public:
		SettingsDialog(const Settings& settings, QWidget* parent);
		void apply(Settings& settings) const;

	private:
		QLineEdit* _go = nullptr;
		QLineEdit* _delve = nullptr;
		QCheckBox* _saves = nullptr;
		QCheckBox* _inlineValues = nullptr;
		QCheckBox* _system = nullptr;
		QCheckBox* _details = nullptr;
		QComboBox* _linter = nullptr;
	};
}
