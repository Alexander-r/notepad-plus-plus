// This file is part of Notepad++ project
// Copyright (c) 2021 adzm / Adam D. Walling

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// at your option any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

#include "NppElevation.h"

#include <QMessageBox>
#include <QProcess>
#include <QStandardPaths>
#include <QString>
#include <QStringList>

#include <cerrno>

#ifdef _WIN32

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QTemporaryFile>

#include "NppWindows.h"

namespace
{
	const QString saveOperation = QStringLiteral("save");
	const QString moveOperation = QStringLiteral("move");
	const QString createOperation = QStringLiteral("create");
	const QString setWritableOperation = QStringLiteral("writable");

	QString toQ(const std::wstring& s)
	{
		return QString::fromStdWString(s);
	}

	QString digestOf(const QByteArray& content)
	{
		return QString::fromLatin1(QCryptographicHash::hash(content, QCryptographicHash::Sha256).toHex());
	}

	int errorOf(const QFileDevice& file)
	{
		return file.error() == QFileDevice::PermissionsError || file.error() == QFileDevice::OpenError ? EACCES : EIO;
	}

	// The content comes in a file that other programs of the user can change meanwhile, so it must be what was asked for
	int save(const QString& contentFile, const QString& digest, const QString& path)
	{
		QFile source(contentFile);
		if (!source.open(QIODevice::ReadOnly))
			return errorOf(source);
		const QByteArray content = source.readAll();
		if (digestOf(content) != digest)
			return EINVAL;

		// In place, so that an existing file keeps its owner, permissions and attributes
		QFile target(path);
		if (!target.open(QIODevice::ReadWrite))
			return errorOf(target);
		if (target.write(content) != content.size() || !target.resize(content.size()) || !target.flush())
			return errorOf(target);
		return 0;
	}

	int move(const QString& from, const QString& to)
	{
		if (!QFile::exists(from))
			return ENOENT;
		// A change of upper and lower case only is the same file
		if (from.compare(to, Qt::CaseInsensitive) != 0 && QFile::exists(to) && !QFile::remove(to))
			return EACCES;
		return QFile::rename(from, to) ? 0 : EACCES;
	}

	int create(const QString& path)
	{
		QFile file(path);
		return file.open(QIODevice::ReadWrite) ? 0 : errorOf(file);
	}

	int setWritable(const QString& path, bool isWritable)
	{
		const QFileDevice::Permissions write = QFileDevice::WriteOwner | QFileDevice::WriteUser | QFileDevice::WriteGroup | QFileDevice::WriteOther;
		const QFileDevice::Permissions now = QFile::permissions(path);
		return QFile::setPermissions(path, isWritable ? now | write : now & ~write) ? 0 : EACCES;
	}
}

DWORD nppElevatedSave(const std::wstring& path, const std::string& content)
{
	QTemporaryFile file;
	const QByteArray bytes = QByteArray::fromStdString(content);
	if (!file.open() || file.write(bytes) != bytes.size() || !file.flush())
		return EIO;
	const QString contentFile = QDir::toNativeSeparators(file.fileName());
	file.close(); // it is kept until the object is gone
	return static_cast<DWORD>(nppRunElevated({ saveOperation, contentFile, digestOf(bytes), toQ(path) }));
}

DWORD nppElevatedMove(const std::wstring& from, const std::wstring& to)
{
	return static_cast<DWORD>(nppRunElevated({ moveOperation, toQ(from), toQ(to) }));
}

DWORD nppElevatedCreateEmptyFile(const std::wstring& path)
{
	return static_cast<DWORD>(nppRunElevated({ createOperation, toQ(path) }));
}

DWORD nppElevatedSetWritable(const std::wstring& path, bool writable)
{
	return static_cast<DWORD>(nppRunElevated({ setWritableOperation, writable ? QStringLiteral("1") : QStringLiteral("0"), toQ(path) }));
}

bool nppDoElevatedOperation(int& exitCode)
{
	QStringList arguments;
	if (!nppIsElevatedHelper(arguments))
		return false;

	exitCode = EACCES;
	const QString operation = arguments.value(0);
	if (operation == saveOperation && arguments.size() == 4)
		exitCode = save(arguments[1], arguments[2], arguments[3]);
	else if (operation == moveOperation && arguments.size() == 3)
		exitCode = move(arguments[1], arguments[2]);
	else if (operation == createOperation && arguments.size() == 2)
		exitCode = create(arguments[1]);
	else if (operation == setWritableOperation && arguments.size() == 3)
		exitCode = setWritable(arguments[2], arguments[1] == QStringLiteral("1"));
	return true;
}

#else

namespace
{
	constexpr int pkexecNotAuthorized = 126; // also when the user dismisses the dialog
	constexpr int pkexecNoAgent = 127;

	DWORD runElevated(const QString& tool, const QStringList& arguments, const std::string* input = nullptr)
	{
		const QString pkexec = QStandardPaths::findExecutable(QStringLiteral("pkexec"));
		const QString toolPath = QStandardPaths::findExecutable(tool);
		if (pkexec.isEmpty() || toolPath.isEmpty())
		{
			QMessageBox::warning(nullptr, QStringLiteral("Notepad++"), QStringLiteral("Administrator rights are needed for this file, but pkexec is not available on this system."));
			return EACCES;
		}

		QProcess process;
		process.setStandardOutputFile(QProcess::nullDevice());
		process.start(pkexec, QStringList{toolPath} + arguments);
		if (!process.waitForStarted())
			return EACCES;

		if (input)
		{
			process.write(input->data(), static_cast<qint64>(input->size()));
			process.closeWriteChannel();
		}

		process.waitForFinished(-1); // the time the user takes to answer the password dialog

		if (process.exitStatus() != QProcess::NormalExit)
			return EIO;

		const int exitCode = process.exitCode();
		if (exitCode == 0)
			return NO_ERROR;
		if (exitCode == pkexecNotAuthorized)
			return EACCES;
		if (exitCode == pkexecNoAgent)
		{
			QMessageBox::warning(nullptr, QStringLiteral("Notepad++"), QStringLiteral("Administrator rights are needed for this file, but no authentication agent is running in this desktop session."));
			return EACCES;
		}
		return EIO;
	}

	QString toQ(const std::wstring& s)
	{
		return QString::fromStdWString(s);
	}
}

DWORD nppElevatedSave(const std::wstring& path, const std::string& content)
{
	return runElevated(QStringLiteral("tee"), {QStringLiteral("--"), toQ(path)}, &content);
}

DWORD nppElevatedMove(const std::wstring& from, const std::wstring& to)
{
	return runElevated(QStringLiteral("mv"), {QStringLiteral("-f"), QStringLiteral("--"), toQ(from), toQ(to)});
}

DWORD nppElevatedCreateEmptyFile(const std::wstring& path)
{
	return runElevated(QStringLiteral("touch"), {QStringLiteral("--"), toQ(path)});
}

DWORD nppElevatedSetWritable(const std::wstring& path, bool writable)
{
	return runElevated(QStringLiteral("chmod"), {writable ? QStringLiteral("u+w") : QStringLiteral("a-w"), QStringLiteral("--"), toQ(path)});
}

#endif
