#include "Git.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>

namespace changes
{

std::optional<QByteArray> contentIn(const QByteArray& answers)
{
	qsizetype at = 0;
	while (at < answers.size())
	{
		const qsizetype end = answers.indexOf('\n', at);
		if (end < 0)
			break;
		const QList<QByteArray> header = answers.mid(at, end - at).split(' ');
		at = end + 1;
		bool isNumber = false;
		const qsizetype size = header.last().toLongLong(&isNumber);
		if (header.size() != 3 || !isNumber) // "name missing"
			continue;
		if (header[1] == "blob" && at + size <= answers.size())
			return answers.mid(at, size);
		at += size + 1;
	}
	return std::nullopt;
}

Git::Git(QObject* parent) : QObject(parent)
{
	// A commit changes several files one after the other
	_timer.setSingleShot(true);
	_timer.setInterval(300);
	connect(&_timer, &QTimer::timeout, this, [this]()
	{
		for (const QString& repository : std::exchange(_changed, {}))
		{
			watch(repository); // again, as a file that was replaced is not watched any more
			emit changed(repository);
		}
	});
	const auto notice = [this](const QString& path)
	{
		_changed.insert(_watched.value(path));
		_timer.start();
	};
	connect(&_watcher, &QFileSystemWatcher::directoryChanged, this, notice);
	connect(&_watcher, &QFileSystemWatcher::fileChanged, this, notice);
}

Git::~Git()
{
	for (QProcess* process : std::as_const(_running))
	{
		process->disconnect(this);
		process->kill();
		process->waitForFinished(1000);
	}
}

QString Git::repositoryOf(const QString& path)
{
	for (QDir folder(QFileInfo(path).path());;)
	{
		if (QFileInfo::exists(folder.filePath(QStringLiteral(".git"))))
			return folder.path();
		if (!folder.cdUp())
			return QString();
	}
}

void Git::watch(const QString& repository)
{
	// A worktree or submodule has a file there, which names the folder
	QString folder = repository + QStringLiteral("/.git");
	if (QFile file(folder); QFileInfo(folder).isFile() && file.open(QIODevice::ReadOnly))
	{
		const QString text = QString::fromUtf8(file.readAll()).trimmed();
		if (text.startsWith(u"gitdir: "))
			folder = QDir::cleanPath(QDir(repository).absoluteFilePath(text.mid(8)));
	}
	for (const QString& path : { folder, folder + QStringLiteral("/logs/HEAD") })
	{
		if (!QFileInfo::exists(path))
			continue;
		_watched.insert(path, repository);
		if (!_watcher.files().contains(path) && !_watcher.directories().contains(path))
			_watcher.addPath(path);
	}
}

void Git::read(const QString& path, std::function<void(const std::optional<QByteArray>&)> answer)
{
	const QFileInfo file(path);
	const QString repository = repositoryOf(path);
	if (repository.isEmpty() || file.fileName().contains(u'\n'))
	{
		answer(std::nullopt);
		return;
	}
	watch(repository);

	auto* process = new QProcess(this);
	QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
	// Git sets these for an editor that it starts for a commit message, and they would name another repository
	for (const char* name : { "GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_PREFIX", "GIT_OBJECT_DIRECTORY" })
		environment.remove(QString::fromLatin1(name));
	environment.insert(QStringLiteral("GIT_NO_LAZY_FETCH"), QStringLiteral("1")); // nothing from the network
	environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
	process->setProcessEnvironment(environment);
	process->setWorkingDirectory(file.path());
	_running.insert(process);
	const auto finish = [this, process, answer](const std::optional<QByteArray>& content)
	{
		if (!_running.remove(process)) // told already
			return;
		process->deleteLater();
		answer(content);
	};
	connect(process, &QProcess::finished, this, [process, finish]() { finish(contentIn(process->readAllStandardOutput())); });
	connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error)
	{
		if (error == QProcess::FailedToStart) // Git is not installed
			finish(std::nullopt);
	});
	process->start(QStringLiteral("git"), { QStringLiteral("--no-optional-locks"), QStringLiteral("-c"), QStringLiteral("core.fsmonitor=false"),
		QStringLiteral("cat-file"), QStringLiteral("--batch") });
	const QByteArray name = QFile::encodeName(file.fileName());
	process->write("HEAD:./" + name + "\n:./" + name + '\n');
	process->closeWriteChannel();
}

}
