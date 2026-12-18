// This file is part of Notepad++ project
// Copyright (C)2021 Don HO <don.h@free.fr>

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

#pragma once

#include <QDateTime>
#include <QHash>
#include <QTimer>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

// Looks for changes that other programs make to files, also on network drives, which tell of none. The files are looked
// at in another thread, as a drive that does not answer would stop the window. A change is told when the file has not
// changed again since the last look, as a program may still be writing it.
class NppFileChanges
{
public:
	struct File
	{
		const void* _id = nullptr;
		QString _path;
	};

	// The handler returns false to be told again at the next look. It is also told once of each file that is new.
	NppFileChanges(std::function<std::vector<File>()> files, std::function<bool(const File&)> handler);

	void setActive(bool isActive);

private:
	struct Stamp
	{
		qint64 _size = -1;
		QDateTime _modified;
		bool operator==(const Stamp&) const = default;
	};

	struct Look
	{
		std::vector<std::pair<File, Stamp>> _files;
		std::atomic<bool> _isDone = false;
	};

	struct Known
	{
		QString _path;
		Stamp _seen;
		Stamp _told;
	};

	void look();

	std::function<std::vector<File>()> _files;
	std::function<bool(const File&)> _handler;
	std::shared_ptr<Look> _look; // shared with the thread, which may outlast this
	QHash<const void*, Known> _known;
	QTimer _timer;
};
