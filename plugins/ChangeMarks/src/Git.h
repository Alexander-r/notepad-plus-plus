// What Git has of a file. Nothing here changes the repository or runs a command that the repository's own settings name, as
// opening a file of an unknown one must do no harm.

#pragma once

#include <QByteArray>
#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>

#include <functional>
#include <optional>

class QProcess;

namespace changes
{
	// From the answers of git cat-file --batch: the first that is a file's content
	std::optional<QByteArray> contentIn(const QByteArray& answers);

	class Git : public QObject
	{
		Q_OBJECT

	public:
		explicit Git(QObject* parent = nullptr);
		~Git() override;

		static QString repositoryOf(const QString& path); // the folder with the .git, or empty
		// The file in the last commit, or in the index if it was only added since. None if Git does not have it.
		void read(const QString& path, std::function<void(const std::optional<QByteArray>&)> answer);

	signals:
		void changed(const QString& repository); // maybe with another commit

	private:
		void watch(const QString& repository);
		QFileSystemWatcher _watcher;
		QHash<QString, QString> _watched; // what is watched, and for which repository
		QSet<QString> _changed;
		QTimer _timer;
		QSet<QProcess*> _running;
	};
}
