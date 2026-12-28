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

#include "ProgressDlg.h"

#include <algorithm>
#include <stdexcept>

#include <QApplication>
#include <QDialog>
#include <QFontMetrics>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QThread>
#include <QVBoxLayout>

#include "Compare.h"
#include "Strings.h"
#include "resource.h"


const std::string ProgressDlg::cCancelledCause	= "OpCancelled";

const int ProgressDlg::cPBwidth				= 600;


// Different compare phases progress end positions
const int ProgressDlg::cPhases[] = {
	5,		// Docs1 hashes
	10,		// Docs2 hashes
	20,		// Docs diff
	90,		// Blocks diff
	100,	// Results colorization and presentation
};


progress_ptr ProgressDlg::Inst;


progress_ptr& ProgressDlg::Open(const wchar_t* info)
{
	if (!Inst)
		Inst.reset(new ProgressDlg(info));

	return Inst;
}


ProgressDlg::ProgressDlg(const wchar_t* info) : _info(info ? info : L""), _max(cPhases[0])
{
	_sinceOpen.start();
}


ProgressDlg::~ProgressDlg()
{
	delete _dialog;
}


bool ProgressDlg::IsCancelled() const
{
	return _cancelled;
}


void ProgressDlg::ThrowIfCancelled()
{
	updateWindow();

	if (_cancelled)
		throw std::runtime_error(ProgressDlg::cCancelledCause);
}


unsigned ProgressDlg::NextPhase()
{
	ThrowIfCancelled();

	if (_phase + 1 < _countof(cPhases))
	{
		_max = 1;
		_count = 0;
		++_phase;
	}
	else
	{
		_count = _max.load();
	}

	return _phase + 1;
}


void ProgressDlg::SetMaxCount(intptr_t max, unsigned phase)
{
	ThrowIfCancelled();

	if (phase == 0 || phase - 1 == _phase)
	{
		_count = 0;
		_max = std::max<intptr_t>(max, 1);
	}
}


void ProgressDlg::SetCount(intptr_t cnt, unsigned phase)
{
	ThrowIfCancelled();

	if ((phase == 0 || phase - 1 == _phase) && _count < cnt && cnt <= _max)
		_count = cnt;
}


void ProgressDlg::Advance(intptr_t cnt, unsigned phase)
{
	ThrowIfCancelled();

	if (phase == 0 || phase - 1 == _phase)
		_count += cnt;
}


int ProgressDlg::pos() const
{
	const unsigned phase	= _phase;
	const int start			= (phase == 0) ? 0 : cPhases[phase - 1];

	return start + static_cast<int>(std::min(_count.load(), _max.load()) * (cPhases[phase] - start) / _max);
}


void ProgressDlg::create()
{
	_dialog = new QDialog(nppData._nppHandle);
	_dialog->setWindowTitle(QString::fromWCharArray(PLUGIN_NAME));
	_dialog->setWindowModality(Qt::ApplicationModal);

	_text = new QLabel;
	_text->setTextFormat(Qt::PlainText);
	_text->setText(_text->fontMetrics().elidedText(QString::fromStdWString(_info), Qt::ElideMiddle, cPBwidth));

	_bar = new QProgressBar;
	_bar->setRange(0, cPhases[_countof(cPhases) - 1]);
	_bar->setMinimumWidth(cPBwidth);

	_cancelButton = new QPushButton(QString::fromStdWString(Strings::get()["IDCANCEL"]));
	_cancelButton->setProperty("nppId", IDCANCEL);

	auto* layout = new QVBoxLayout(_dialog);
	layout->addWidget(_text);
	layout->addWidget(_bar);
	layout->addWidget(_cancelButton, 0, Qt::AlignHCenter);

	QObject::connect(_cancelButton, &QPushButton::clicked, _dialog, &QDialog::reject);
	QObject::connect(_dialog, &QDialog::rejected, _dialog, [this]() { cancel(); }); // also Escape and closing it

	_dialog->show();
}


void ProgressDlg::cancel()
{
	_cancelled = true;
	_cancelButton->setEnabled(false);
	_text->setText(QString::fromStdWString(Strings::get()["COMPARE_CANCELLING"]));
}


void ProgressDlg::updateWindow()
{
	if (QThread::currentThread() != qApp->thread())
		return;

	const qint64 now = _sinceOpen.elapsed();

	if (now < cInitialShowDelay_ms || now < _lastUpdate_ms + cUpdateInterval_ms)
		return;

	_lastUpdate_ms = now;

	if (!_dialog)
		create();

	_bar->setValue(std::max(_bar->value(), pos()));

	// The dialog is modal, so of what the user does only its own events come through
	QCoreApplication::processEvents();

	_lastUpdate_ms = _sinceOpen.elapsed();
}
