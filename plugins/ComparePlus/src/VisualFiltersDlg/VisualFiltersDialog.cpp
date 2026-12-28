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

#include "VisualFiltersDialog.h"

#include <QCheckBox>
#include <QLabel>

#include "DlgControls.h"


UINT VisualFiltersDialog::doDialog(UserSettings* settings)
{
	QDialog dialog(_hParent);
	prepareDialog(dialog, _hParent, "HDR_VISUAL_FILTERS");

	const auto check = [](const char* key, int id, bool isChecked)
	{
		auto* box = withId(new QCheckBox(dlgText(key)), id);
		box->setChecked(isChecked);
		return box;
	};

	const bool hideAll = settings->HideNewLines && settings->HideChangedLines && settings->HideMovedLines;

	auto* matches	= check("IDC_HIDE_MATCHES",			IDC_HIDE_MATCHES,		settings->HideMatches);
	auto* allDiffs	= check("IDC_HIDE_ALL_DIFFS",		IDC_HIDE_ALL_DIFFS,		hideAll);
	auto* newLines	= check("IDC_HIDE_NEW_LINES",		IDC_HIDE_NEW_LINES,		settings->HideNewLines);
	auto* changed	= check("IDC_HIDE_CHANGED_LINES",	IDC_HIDE_CHANGED_LINES,	settings->HideChangedLines);
	auto* moved		= check("IDC_HIDE_MOVED_LINES",		IDC_HIDE_MOVED_LINES,	settings->HideMovedLines);
	auto* onlySel	= check("IDC_SHOW_ONLY_SELECTIONS",	IDC_SHOW_ONLY_SELECTIONS, settings->ShowOnlySelections);

	matches->setEnabled(!hideAll);

	QObject::connect(allDiffs, &QCheckBox::clicked, &dialog, [=](bool isChecked)
	{
		newLines->setChecked(isChecked);
		changed->setChecked(isChecked);
		moved->setChecked(isChecked);
		matches->setEnabled(!isChecked);
	});

	for (QCheckBox* box : { newLines, changed, moved })
	{
		QObject::connect(box, &QCheckBox::clicked, &dialog, [=]()
		{
			const bool all = newLines->isChecked() && changed->isChecked() && moved->isChecked();

			allDiffs->setChecked(all);
			matches->setEnabled(!all);
		});
	}

	auto* kinds = new QVBoxLayout;
	kinds->setContentsMargins(20, 0, 0, 0);
	kinds->addWidget(newLines);
	kinds->addWidget(changed);
	kinds->addWidget(moved);

	auto* filters		= withId(new QGroupBox(dlgText("IDC_FILTERS")), IDC_FILTERS);
	auto* filtersLayout	= new QVBoxLayout(filters);
	filtersLayout->addWidget(matches);
	filtersLayout->addWidget(allDiffs);
	filtersLayout->addLayout(kinds);

	auto* ok = okButton();
	QObject::connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);

	auto* layout = new QVBoxLayout(&dialog);
	layout->addWidget(withId(new QLabel(dlgText("IDC_NOTE")), IDC_NOTE));
	layout->addWidget(filters);
	layout->addWidget(onlySel);
	layout->addLayout(buttonRow({ ok, cancelButton(dialog) }));

	if (runDialog(dialog) != IDOK)
		return IDCANCEL;

	settings->HideMatches			= matches->isEnabled() && matches->isChecked();
	settings->HideNewLines			= newLines->isChecked();
	settings->HideChangedLines		= changed->isChecked();
	settings->HideMovedLines		= moved->isChecked();
	settings->ShowOnlySelections	= onlySel->isChecked();
	settings->markAsDirty();

	return IDOK;
}
