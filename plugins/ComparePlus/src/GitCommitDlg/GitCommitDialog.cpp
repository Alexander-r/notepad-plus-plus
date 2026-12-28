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

#include "GitCommitDialog.h"

#include <QLabel>
#include <QLineEdit>

#include "DlgControls.h"


UINT GitCommitDialog::doDialog(std::string& commit)
{
	QDialog dialog(_hParent);
	prepareDialog(dialog, _hParent, "HDR_GIT_COMMIT");

	auto* edit = withId(new QLineEdit, IDC_GIT_COMMIT_EDIT);
	edit->setMinimumWidth(edit->fontMetrics().averageCharWidth() * 60);

	auto* ok = okButton();
	QObject::connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);

	auto* layout = new QVBoxLayout(&dialog);
	layout->addWidget(withId(new QLabel(dlgText("IDC_GIT_COMMIT_MSG")), IDC_GIT_COMMIT_MSG));
	layout->addWidget(edit);
	layout->addLayout(buttonRow({ ok, cancelButton(dialog) }));

	edit->setFocus();

	if (runDialog(dialog) != IDOK)
		return IDCANCEL;

	commit = edit->text().trimmed().toStdString();

	return commit.empty() ? IDCANCEL : IDOK;
}
