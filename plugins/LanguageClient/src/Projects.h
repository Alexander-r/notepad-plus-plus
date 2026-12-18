// The folders opened as projects, and the files in them.

#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QThreadPool>

#include <atomic>
#include <memory>

namespace lsp
{
	class Projects : public QObject
	{
		Q_OBJECT

	public:
		explicit Projects(QObject* parent);
		~Projects() override;

		void open(const QString& folder);
		void close(const QString& folder);
		QStringList roots() const { return _roots; }
		QString rootOf(const QString& path) const; // the innermost, or nothing
		// With their time of change, by their path in the folder. Those that Git ignores are left out.
		const QHash<QString, qint64>& files(const QString& root) const;
		bool isScanned(const QString& root) const { return _files.contains(root); }

		void rescan(); // looks for what changed on disk
		void noteSaved(const QString& path); // so that a rescan does not tell of it again

	signals:
		void opened(const QString& root);
		void closed(const QString& root);
		void scanned(const QString& root); // also when nothing has changed
		void filesChanged(const QString& root, const QStringList& created, const QStringList& changed, const QStringList& deleted);

	private:
		void scan(const QString& root);
		void finishScan(const QString& root, const QHash<QString, qint64>& files);

		QStringList _roots;
		QHash<QString, QHash<QString, qint64>> _files;
		QStringList _scanning;
		QThreadPool _pool;
		std::shared_ptr<std::atomic_bool> _isCancelled = std::make_shared<std::atomic_bool>(false);
	};
}
