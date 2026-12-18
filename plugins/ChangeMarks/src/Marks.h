// The marks of what has changed in the documents, in a margin of their own.

#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <optional>

#include "Diff.h"
#include "Git.h"

#include "PluginInterface.h"

namespace changes
{
	class Popup;

	struct Settings
	{
		bool isShown = true;
		bool usesGit = true;
		bool hidesOwn = true; // the margin of Notepad++'s Change History

		void load(const QString& path);
		bool save(const QString& path) const;
	};

	class Marks : public QObject
	{
		Q_OBJECT

	public:
		enum Option { shownOption, gitOption, ownOption };
		// Shows in the menu what is chosen. The documents are those with changes that came back from Notepad++'s backup.
		Marks(std::function<void(Option, bool)> check, const QSet<UINT_PTR>& restored);
		~Marks() override;
		void start();
		void handleNotification(const SCNotification& notification);

		void toggle(Option option);
		void next() { goTo(1); }
		void previous() { goTo(-1); }
		void showPrevious(); // of the change at the caret
		void revert();
		void clear(); // without Git, as after a reload there may be nothing to save

	protected:
		bool eventFilter(QObject* watched, QEvent* event) override;

	private:
		using BufferId = UINT_PTR;
		struct Document
		{
			QString path;
			QByteArray disk; // the file as it was last opened, saved or reloaded
			QByteArray base; // what to compare with without Git: the same, or what was there before a reload
			bool isReloaded = false;
			bool isRestored = false; // from the backup, for which the editor does not know of the changes
			bool isSavedUnseen = false; // by Save All, when its text cannot be asked for
			std::optional<QByteArray> committed; // as Git has it
			QString repository;
			bool isCommittedKnown = false;
			int request = 0; // the last one to Git
			// What the marks are of
			QByteArray text;
			QByteArray compared;
			QList<Hunk> hunks;
			bool isMarked = false;
		};

		void refresh(); // the documents that are shown
		void update(HWND editor, BufferId buffer);
		void askGit(HWND editor, BufferId buffer);
		void mark(HWND editor, const QList<Hunk>& hunks);
		QList<std::pair<LRESULT, int>> marksOf(HWND editor, const QList<Hunk>& hunks) const; // lines and their markers
		bool areMarked(HWND editor, const QList<Hunk>& hunks) const;
		void setUpMargin(HWND editor);
		void defineMarkers(HWND editor);
		void hideOwnMargin(HWND editor);
		void goTo(int step);
		const Hunk* hunkAt(HWND editor, int line);
		void showPopup(HWND editor, const Hunk& hunk);
		void revert(HWND editor, const Hunk& hunk);
		Document* documentIn(HWND editor);
		QString settingsPath() const;

		std::function<void(Option, bool)> _check;
		Settings _settings;
		Git _git;
		QHash<BufferId, Document> _documents;
		QSet<BufferId> _restored; // that are not among them yet
		struct OwnMargin
		{
			int width = 0;
			QList<LRESULT> symbols;
		};
		QHash<HWND, OwnMargin> _ownMargins; // Notepad++'s, where it is hidden
		QTimer _timer;
		QPointer<Popup> _popup;
		int _firstMarker = -1;
		int _requests = 0;
		int _delay = 200; // after a change, longer where looking for the differences takes long
		bool _isReady = false;
	};
}
