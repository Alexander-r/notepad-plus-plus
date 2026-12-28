/*
 * This file is part of ComparePlus plugin for Notepad++
 * Copyright (C)2009
 * Copyright (C)2017-2025 Pavel Nedev (pg.nedev@gmail.com)
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */

#pragma once

#include <string>

#include "PluginInterface.h"


// Qt port: written anew
class AboutDialog
{
public:
	AboutDialog(HINSTANCE, HWND hWnd, const std::wstring& gitVer, const std::wstring& sqlite3Ver) :
		_hParent(hWnd), _gitVer(gitVer), _sqlite3Ver(sqlite3Ver) {}

	UINT doDialog();

private:
	HWND			_hParent;

	std::wstring	_gitVer;
	std::wstring	_sqlite3Ver;
};
