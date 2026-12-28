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

// Qt port: written anew. On Windows the window has a thread of its own, which Qt's windows cannot have. Here the
// comparison itself paints it and looks for Cancel, whenever it tells its progress.

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

#include <QElapsedTimer>
#include <QPointer>

class QDialog;
class QLabel;
class QProgressBar;
class QPushButton;

class ProgressDlg;
using progress_ptr = std::shared_ptr<ProgressDlg>;


class ProgressDlg
{
public:
	static const std::string cCancelledCause;

	static progress_ptr& Open(const wchar_t* info = nullptr);

	static progress_ptr& Get()
	{
		return Inst;
	}

	static void Close()
	{
		Inst.reset();
	}

	~ProgressDlg();

	ProgressDlg(const ProgressDlg&) = delete;
	const ProgressDlg& operator=(const ProgressDlg&) = delete;

	// These may be called by any thread
	bool IsCancelled() const;
	void ThrowIfCancelled();

	unsigned NextPhase();
	void SetMaxCount(intptr_t max, unsigned phase = 0);
	void SetCount(intptr_t cnt, unsigned phase = 0);
	void Advance(intptr_t cnt = 1, unsigned phase = 0);

private:
	static const int cPBwidth;
	static const int cInitialShowDelay_ms = 500;
	static const int cUpdateInterval_ms = 50;

	static const int cPhases[];

	static progress_ptr Inst;

	ProgressDlg(const wchar_t* info);

	void create();
	void cancel();
	void updateWindow();
	int pos() const;

	std::wstring			_info;

	QPointer<QDialog>		_dialog;
	QLabel*					_text {nullptr};
	QProgressBar*			_bar {nullptr};
	QPushButton*			_cancelButton {nullptr};

	QElapsedTimer			_sinceOpen;
	qint64					_lastUpdate_ms {0};

	std::atomic<bool>		_cancelled {false};
	std::atomic<unsigned>	_phase {0};
	std::atomic<intptr_t>	_max;
	std::atomic<intptr_t>	_count {0};
};
