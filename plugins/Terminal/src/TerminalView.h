// One terminal: QTermWidget with a shell in it, and what Notepad++ needs of it around that.

#pragma once

#include <qtermwidget.h>

#include <QAction>
#include <QPointer>

#include "Settings.h"

namespace terminal
{
	class TerminalView : public QTermWidget
	{
		Q_OBJECT

	public:
		TerminalView(const Settings& settings, const QString& folder, QWidget* parent = nullptr);

		// The command of Notepad++ that shows and hides the panel, whose key is the only one that the terminal leaves alone
		void setToggleAction(QAction* action) { _toggleAction = action; }
		void apply(const Settings& settings, const QString& colorScheme);
		void start() { startShellProgram(); }

		QString name(); // what the shell calls itself, or else its program
		// The name of a program that runs in the shell, or nothing while the shell waits for a command
		QString runningProgram();
		// As if it was typed and entered
		void run(const QString& text);
		bool goToFolder(const QString& folder); // false while a program runs

	signals:
		// Keys of the panel, which no program in the terminal gets
		void newTabRequested();
		void splitRequested(Qt::Orientation orientation);
		void closeRequested();
		void nextTabRequested(int step);
		void nextTerminalRequested();
		void settingsRequested();

	protected:
		bool eventFilter(QObject* watched, QEvent* event) override;

	private:
		bool handleKey(const QKeyEvent* event, bool isPress);
		bool openFileAt(const QPoint& position);
		void openUrl(const QUrl& url);
		void showContextMenu(const QPoint& position);

		QPointer<QAction> _toggleAction;
		bool _isFollowingLink = false;
	};
}
