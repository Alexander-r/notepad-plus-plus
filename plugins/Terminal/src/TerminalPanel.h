// The docked panel with the terminals: tabs, each split into as many as the user likes.

#pragma once

#include <QPointer>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QWidget>

#include <string>

#include "Settings.h"
#include "TerminalView.h"

class QSplitter;

namespace terminal
{
	class TerminalPanel : public QWidget
	{
		Q_OBJECT

	public:
		TerminalPanel();

		// Puts it in a dock of Notepad++, which owns it from then on and brings it back at the next start by running the
		// command that shows it: its index in the menu, and the ID that Notepad++ gave it
		void dock(int commandIndex, int commandId);
		// Shells only start once Notepad++ is ready, and with it the folder of the document is known
		void setReady();
		void shutDown(); // ends the shells, as the panel itself is never deleted

		void toggle();
		void showTerminal(); // with the focus, and a shell if there is none
		void setShownWithoutShell() { setShown(true); } // for a caller that starts one itself
		TerminalView* current() const;
		TerminalView* addTab(const QString& folder);
		void split(Qt::Orientation orientation);
		void closeCurrent();
		void editSettings();
		void applyTheme();

	protected:
		bool event(QEvent* event) override;

	private:
		TerminalView* createTerminal(const QString& folder);
		QString startFolder() const;
		bool confirmClosing(const QList<TerminalView*>& terminals);
		void closeTab(int index);
		void remove(TerminalView* terminal); // whose shell has ended, or is to
		void nextTerminal();
		void updateTitles();
		QString schemeFor() const;
		QList<TerminalView*> terminalsOf(const QWidget* page) const;
		void setShown(bool isShown);
		QString settingsPath() const;

		Settings _settings;
		QTabWidget* _tabs = nullptr;
		QPointer<TerminalView> _last; // that had the focus
		QPointer<QAction> _toggleAction;
		QTemporaryDir _themes;
		bool _isReady = false;
		bool _isShown = false;
		int _commandId = 0;
		std::wstring _moduleName;
		std::wstring _title;
	};
}
