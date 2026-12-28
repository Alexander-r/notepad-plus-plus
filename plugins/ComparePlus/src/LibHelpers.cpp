/*
 * This file is part of ComparePlus plugin for Notepad++
 * Copyright (C)2013 Jean-Sebastien Leroy (jean.sebastien.leroy@gmail.com)
 * Copyright (C)2017-2025 Pavel Nedev (pg.nedev@gmail.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

// Qt port: written anew. SQLite is the system's, and found when it is first needed, as the original finds the DLL that
// comes with it. Git is the program and not libgit2, so that it reads whatever repository the installed Git makes.

#include "Compare.h"
#include "LibHelpers.h"
#include "Tools.h"
#include "Strings.h"

#include <optional>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QProcess>
#include <QStandardPaths>


namespace // anonymous namespace
{

void showMessage(const char* key)
{
	::MessageBox(nppData._nppHandle, Strings::get()[key].c_str(), PLUGIN_NAME,
			MB_OK | Strings::get().MsgBoxRTLFlag(nppData._nppHandle));
}


/**
 *  \struct
 *  \brief	The few functions of SQLite that reading a working copy of Subversion takes
 */
struct SQLite
{
	struct sqlite3;
	struct sqlite3_stmt;

	static constexpr int cOK			= 0;
	static constexpr int cRow			= 100;
	static constexpr int cOpenReadOnly	= 1;

	int (*open_v2)(const char* fileName, sqlite3** db, int flags, const char* vfs) = nullptr;
	int (*close)(sqlite3* db) = nullptr;
	int (*prepare_v2)(sqlite3* db, const char* sql, int len, sqlite3_stmt** statement, const char** tail) = nullptr;
	int (*bind_text)(sqlite3_stmt* statement, int index, const char* text, int len, void (*destructor)(void*)) = nullptr;
	int (*step)(sqlite3_stmt* statement) = nullptr;
	const unsigned char* (*column_text)(sqlite3_stmt* statement, int column) = nullptr;
	int (*finalize)(sqlite3_stmt* statement) = nullptr;
	const char* (*libversion)() = nullptr;

	// Null when there is no SQLite
	static const SQLite* load()
	{
		static const SQLite inst;

		return inst.libversion ? &inst : nullptr;
	}

private:
	SQLite()
	{
#ifdef _WIN32
		QLibrary library(QStringLiteral("winsqlite3")); // Windows has its own
#else
		QLibrary library(QStringLiteral("sqlite3"), 0);
#endif

		const bool hasAll =
			resolve(library, open_v2,		"sqlite3_open_v2") &&
			resolve(library, close,			"sqlite3_close") &&
			resolve(library, prepare_v2,	"sqlite3_prepare_v2") &&
			resolve(library, bind_text,		"sqlite3_bind_text") &&
			resolve(library, step,			"sqlite3_step") &&
			resolve(library, column_text,	"sqlite3_column_text") &&
			resolve(library, finalize,		"sqlite3_finalize") &&
			resolve(library, libversion,	"sqlite3_libversion");

		if (!hasAll)
			libversion = nullptr;
	}

	template <typename Function>
	static bool resolve(QLibrary& library, Function& function, const char* name)
	{
		function = reinterpret_cast<Function>(library.resolve(name));

		return function != nullptr;
	}
};


// The checksum of the file as it was checked out, like "$sha1$0beec7b5…"
QString svnChecksum(const SQLite& sqlite, const QString& database, const QString& relativePath)
{
	QString checksum;

	SQLite::sqlite3* db = nullptr;

	if (sqlite.open_v2(database.toUtf8().constData(), &db, SQLite::cOpenReadOnly, nullptr) == SQLite::cOK)
	{
		SQLite::sqlite3_stmt* statement = nullptr;

		if (sqlite.prepare_v2(db, "SELECT checksum FROM nodes_current WHERE local_relpath=?1;", -1, &statement,
				nullptr) == SQLite::cOK)
		{
			const QByteArray path = relativePath.toUtf8(); // stays there until the statement is done

			// A file that was added and not yet committed has none
			if (sqlite.bind_text(statement, 1, path.constData(), static_cast<int>(path.size()), nullptr) == SQLite::cOK &&
					sqlite.step(statement) == SQLite::cRow)
				checksum = QString::fromUtf8(reinterpret_cast<const char*>(sqlite.column_text(statement, 0)));

			sqlite.finalize(statement);
		}
	}

	sqlite.close(db); // also when it could not be opened

	return checksum;
}


QString gitProgram()
{
	static const QString program = QStandardPaths::findExecutable(QStringLiteral("git"));

	return program;
}


// What Git answers in the folder, or nothing when it fails
std::optional<QByteArray> runGit(const QString& folder, const QStringList& arguments)
{
	if (gitProgram().isEmpty())
		return std::nullopt;

	QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();

	// Git sets these for an editor that it starts for a commit message, and they would name another repository
	for (const char* name : { "GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_PREFIX", "GIT_OBJECT_DIRECTORY" })
		environment.remove(QString::fromLatin1(name));

	// Nothing from the network
	environment.insert(QStringLiteral("GIT_NO_LAZY_FETCH"), QStringLiteral("1"));
	environment.insert(QStringLiteral("GIT_LFS_SKIP_SMUDGE"), QStringLiteral("1"));
	environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));

	QProcess git;
	git.setProcessEnvironment(environment);
	git.setWorkingDirectory(folder);
	git.start(gitProgram(), QStringList { QStringLiteral("--no-optional-locks"), QStringLiteral("-c"),
			QStringLiteral("core.fsmonitor=false") } + arguments, QIODevice::ReadOnly);

	if (!git.waitForFinished(30000))
	{
		git.kill();
		git.waitForFinished(1000);
		return std::nullopt;
	}

	if (git.exitStatus() != QProcess::NormalExit || git.exitCode() != 0)
		return std::nullopt;

	return git.readAllStandardOutput();
}

} // anonymous namespace


bool isSQLlibFound()
{
	return SQLite::load() != nullptr;
}


bool isGITlibFound()
{
	return !gitProgram().isEmpty();
}


bool GetSvnFile(const wchar_t* fullFilePath, wchar_t* svnFile, unsigned svnFileSize)
{
	const QFileInfo file(QDir::fromNativeSeparators(QString::fromWCharArray(fullFilePath)));

	// Search upwards for the .svn folder
	QDir top(file.path());
	bool isFound = top.exists(QStringLiteral(".svn"));

	while (!isFound && top.cdUp())
		isFound = top.exists(QStringLiteral(".svn"));

	QString base;

	if (isFound)
	{
		// is it SVN 1.7 or above?
		const QString database = top.filePath(QStringLiteral(".svn/wc.db"));

		if (QFileInfo::exists(database))
		{
			const SQLite* sqlite = SQLite::load();

			if (!sqlite)
			{
				showMessage("SQLITE_FAIL");
				return false;
			}

			const QString checksum = svnChecksum(*sqlite, database, top.relativeFilePath(file.filePath()));

			// The file is named by the checksum without its kind, "$sha1$"
			if (checksum.size() > 8)
				base = top.filePath(QStringLiteral(".svn/pristine/%1/%2.svn-base").arg(checksum.mid(6, 2), checksum.mid(6)));
		}
		else
		{
			// Is it an old SVN version? It has the folder beside each file.
			base = file.dir().filePath(QStringLiteral(".svn/text-base/%1.svn-base").arg(file.fileName()));
		}
	}

	if (base.isEmpty() || !QFileInfo::exists(base))
	{
		showMessage("NO_SVN");
		return false;
	}

	wcscpy_s(svnFile, svnFileSize, QDir::toNativeSeparators(base).toStdWString().c_str());

	return true;
}


bool GetGitFile(const wchar_t* fullFilePath, wchar_t* gitFile, unsigned gitFileSize, const char* gitObjName)
{
	const QFileInfo file(QDir::fromNativeSeparators(QString::fromWCharArray(fullFilePath)));

	std::optional<QByteArray> content;
	QString object;

	if (gitObjName)
	{
		// Whatever names a commit: a hash, also a short one, a tag, a branch, or HEAD~2
		const auto commit = runGit(file.path(), { QStringLiteral("rev-parse"), QStringLiteral("--verify"),
				QStringLiteral("--quiet"), QStringLiteral("--end-of-options"),
				QString::fromUtf8(gitObjName) + QStringLiteral("^{commit}") });

		if (commit)
			object = QString::fromLatin1(commit->trimmed());
	}

	// As Git would check it out, with the line endings of the working copy. Without a commit it is what is staged.
	if (!gitObjName || !object.isEmpty())
		content = runGit(file.path(), { QStringLiteral("cat-file"), QStringLiteral("--filters"),
				object + QStringLiteral(":./") + file.fileName() });

	const std::wstring folder = getTempFolder();

	if (content && !folder.empty())
	{
		const std::wstring path = folder + nppPathSep + L"git-content";

		QFile out(QString::fromStdWString(path));

		if (path.size() < gitFileSize && out.open(QIODevice::WriteOnly) && out.write(*content) == content->size())
		{
			wcscpy_s(gitFile, gitFileSize, path.c_str());
			return true;
		}
	}

	showMessage("NO_GIT");

	return false;
}


std::wstring GetGitVer()
{
	const auto answer = runGit(QDir::tempPath(), { QStringLiteral("version") });

	return answer ? QString::fromUtf8(*answer).trimmed().section(u' ', 2, 2).toStdWString() : std::wstring();
}


std::wstring GetSQLite3Ver()
{
	const SQLite* sqlite = SQLite::load();

	return sqlite ? QString::fromLatin1(sqlite->libversion()).toStdWString() : std::wstring();
}
