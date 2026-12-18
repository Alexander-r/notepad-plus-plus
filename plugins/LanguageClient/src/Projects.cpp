#include "Projects.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QProcess>

namespace lsp
{

namespace
{
	constexpr int maxFiles = 200000;

	bool isSkipped(const QString& name)
	{
		return name.startsWith(u'.') || name == u"node_modules" || name == u"__pycache__" || name == u"CMakeFiles";
	}

	// What Git tracks or would, so that build folders stay out, or nothing if the folder is not Git's
	QStringList filesOfGit(const QString& root, const std::atomic_bool& isCancelled)
	{
		QProcess git;
		git.setWorkingDirectory(root);
		// The repository's own settings could name a program to run for fsmonitor
		git.start(QStringLiteral("git"), { QStringLiteral("-c"), QStringLiteral("core.fsmonitor=false"), QStringLiteral("ls-files"), QStringLiteral("-z"),
			QStringLiteral("--cached"), QStringLiteral("--others"), QStringLiteral("--exclude-standard") });
		git.closeWriteChannel();
		for (int i = 0; i < 300 && git.state() != QProcess::NotRunning && !isCancelled; ++i)
			git.waitForFinished(100);
		if (git.state() != QProcess::NotRunning)
		{
			git.kill();
			git.waitForFinished(1000);
			return {};
		}
		if (git.error() == QProcess::FailedToStart || git.exitStatus() != QProcess::NormalExit || git.exitCode() != 0)
			return {};
		QStringList files;
		const QList<QByteArray> names = git.readAllStandardOutput().split('\0');
		for (const QByteArray& name : names)
		{
			if (!name.isEmpty())
				files.append(QFile::decodeName(name));
		}
		return files;
	}

	void collect(const QString& root, const QString& folder, QStringList& files, const std::atomic_bool& isCancelled)
	{
		const QFileInfoList entries = QDir(root + u'/' + folder).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
		for (const QFileInfo& entry : entries)
		{
			if (isCancelled || files.size() >= maxFiles)
				return;
			const QString path = folder.isEmpty() ? entry.fileName() : folder + u'/' + entry.fileName();
			if (!entry.isDir())
				files.append(path);
			else if (!entry.isSymLink() && !isSkipped(entry.fileName()))
				collect(root, path, files, isCancelled);
		}
	}
}

Projects::Projects(QObject* parent) : QObject(parent)
{
	_pool.setMaxThreadCount(2);
}

Projects::~Projects()
{
	*_isCancelled = true;
	_pool.waitForDone();
}

void Projects::open(const QString& folder)
{
	const QString root = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
	if (_roots.contains(root) || !QFileInfo(root).isDir())
		return;
	_roots.append(root);
	emit opened(root);
	scan(root);
}

void Projects::close(const QString& folder)
{
	if (!_roots.removeOne(folder))
		return;
	_files.remove(folder);
	emit closed(folder);
}

QString Projects::rootOf(const QString& path) const
{
	QString found;
	for (const QString& root : _roots)
	{
		if (path.startsWith(root.endsWith(u'/') ? root : root + u'/') && root.size() > found.size())
			found = root;
	}
	return found;
}

const QHash<QString, qint64>& Projects::files(const QString& root) const
{
	static const QHash<QString, qint64> none;
	const auto found = _files.constFind(root);
	return (found == _files.cend()) ? none : *found;
}

void Projects::rescan()
{
	for (const QString& root : std::as_const(_roots))
		scan(root);
}

void Projects::scan(const QString& root)
{
	if (_scanning.contains(root))
		return;
	_scanning.append(root);
	_pool.start([this, root, isCancelled = _isCancelled]()
	{
		QStringList names = filesOfGit(root, *isCancelled);
		if (names.isEmpty())
			collect(root, QString(), names, *isCancelled);
		QHash<QString, qint64> files;
		files.reserve(names.size());
		for (const QString& name : std::as_const(names))
		{
			if (*isCancelled)
				return;
			const QFileInfo info(root + u'/' + name);
			if (info.isFile()) // Git also lists what it tracks and is no longer there
				files.insert(name, info.lastModified().toMSecsSinceEpoch());
		}
		QMetaObject::invokeMethod(this, [this, root, files]() { finishScan(root, files); }, Qt::QueuedConnection);
	});
}

void Projects::finishScan(const QString& root, const QHash<QString, qint64>& files)
{
	_scanning.removeOne(root);
	if (!_roots.contains(root))
		return;

	const bool isFirst = !_files.contains(root);
	const QHash<QString, qint64> before = _files.value(root);
	_files.insert(root, files);
	if (!isFirst)
	{
		QStringList created;
		QStringList changed;
		QStringList deleted;
		for (auto it = files.cbegin(); it != files.cend(); ++it)
		{
			const auto old = before.constFind(it.key());
			if (old == before.cend())
				created.append(root + u'/' + it.key());
			else if (*old != it.value())
				changed.append(root + u'/' + it.key());
		}
		for (auto it = before.cbegin(); it != before.cend(); ++it)
		{
			if (!files.contains(it.key()))
				deleted.append(root + u'/' + it.key());
		}
		if (!created.isEmpty() || !changed.isEmpty() || !deleted.isEmpty())
			emit filesChanged(root, created, changed, deleted);
	}
	emit scanned(root);
}

void Projects::noteSaved(const QString& path)
{
	const QString root = rootOf(path);
	const auto files = _files.find(root);
	if (files == _files.end())
		return;
	const auto file = files->find(path.mid(root.size() + 1));
	if (file != files->end())
		*file = QFileInfo(path).lastModified().toMSecsSinceEpoch();
}

}
