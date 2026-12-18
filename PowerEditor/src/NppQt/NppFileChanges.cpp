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

#include "NppFileChanges.h"

#include <QFileInfo>
#include <QThreadPool>

NppFileChanges::NppFileChanges(std::function<std::vector<File>()> files, std::function<bool(const File&)> handler)
	: _files(std::move(files)), _handler(std::move(handler))
{
	_timer.setInterval(400);
	QObject::connect(&_timer, &QTimer::timeout, &_timer, [this]() { look(); });
}

void NppFileChanges::setActive(bool isActive)
{
	if (isActive == _timer.isActive())
		return;

	if (isActive)
	{
		_timer.start();
	}
	else
	{
		_timer.stop();
		_look.reset();
		_known.clear();
	}
}

void NppFileChanges::look()
{
	if (_look)
	{
		if (!_look->_isDone)
			return;

		const std::shared_ptr<Look> done = std::move(_look);
		_look.reset();
		QHash<const void*, Known> known;
		for (const auto& [file, stamp] : done->_files)
		{
			Known one = _known.value(file._id);
			if (one._path != file._path)
				one = Known{ file._path, {}, {} };
			const bool isSettled = stamp == one._seen;
			one._seen = stamp;
			if (stamp._size >= 0 && isSettled && stamp != one._told && _handler(file))
				one._told = stamp;
			known.insert(file._id, one);
		}
		if (!_timer.isActive()) // the handler has turned it off
			return;
		_known = known;
	}

	_look = std::make_shared<Look>();
	for (File& file : _files())
		_look->_files.emplace_back(std::move(file), Stamp{});
	QThreadPool::globalInstance()->start([look = _look]()
	{
		for (auto& [file, stamp] : look->_files)
		{
			const QFileInfo info(file._path);
			if (info.isFile())
				stamp = Stamp{ info.size(), info.lastModified() };
		}
		look->_isDone = true;
	});
}
