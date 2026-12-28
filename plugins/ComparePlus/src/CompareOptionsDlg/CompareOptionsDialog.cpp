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

#include "CompareOptionsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QLineEdit>
#include <QRadioButton>

#include "DlgControls.h"
#include "Engine.h"


namespace // anonymous namespace
{

bool isRegexValid(QDialog& dialog, const std::wstring& regexStr)
{
	try
	{
		makeRegex(regexStr, boost::regex::perl);
	}
	catch (const boost::regex_error& err)
	{
		::MessageBoxA(&dialog, err.what(), "ComparePlus Bad Regex", MB_OK | MB_ICONWARNING);

		return false;
	}

	return true;
}

} // anonymous namespace


UINT CompareOptionsDialog::doDialog(UserSettings* settings)
{
	QDialog dialog(_hParent);
	prepareDialog(dialog, _hParent, "HDR_COMPARE_OPTIONS");

	// Each check box with its setting
	std::vector<std::pair<QCheckBox*, bool*>> checks;
	const auto check = [&checks](const char* key, int id, bool& setting)
	{
		auto* box = withId(new QCheckBox(dlgText(key)), id);
		box->setChecked(setting);
		checks.emplace_back(box, &setting);
		return box;
	};

	auto* moves			= check("IDC_DETECT_MOVES",				IDC_DETECT_MOVES,			settings->DetectMoves);
	auto* subBlock		= check("IDC_DETECT_SUB_BLOCK_DIFFS",	IDC_DETECT_SUB_BLOCK_DIFFS,	settings->DetectSubBlockDiffs);
	auto* subLineMoves	= check("IDC_DETECT_SUB_LINE_MOVES",	IDC_DETECT_SUB_LINE_MOVES,	settings->DetectSubLineMoves);
	auto* charDiffs		= check("IDC_DETECT_CHAR_DIFFS",		IDC_DETECT_CHAR_DIFFS,		settings->DetectCharDiffs);

	auto* detect		= withId(new QGroupBox(dlgText("IDC_DETECT")), IDC_DETECT);
	auto* detectLayout	= new QGridLayout(detect);
	detectLayout->addWidget(moves,			0, 0);
	detectLayout->addWidget(subBlock,		0, 1);
	detectLayout->addWidget(subLineMoves,	1, 0);
	detectLayout->addWidget(charDiffs,		1, 1);

	for (QCheckBox* box : { subLineMoves, charDiffs })
	{
		box->setEnabled(subBlock->isChecked());
		QObject::connect(subBlock, &QCheckBox::toggled, box, &QWidget::setEnabled);
	}

	settings->IgnoreChangedSpaces = settings->IgnoreChangedSpaces && !settings->IgnoreAllSpaces;

	auto* folded		= check("IDC_IGNORE_FOLDED_LINES",		IDC_IGNORE_FOLDED_LINES,	settings->IgnoreFoldedLines);
	auto* hidden		= check("IDC_IGNORE_HIDDEN_LINES",		IDC_IGNORE_HIDDEN_LINES,	settings->IgnoreHiddenLines);
	auto* empty			= check("IDC_IGNORE_EMPTY_LINES",		IDC_IGNORE_EMPTY_LINES,		settings->IgnoreEmptyLines);
	auto* letterCase	= check("IDC_IGNORE_CASE",				IDC_IGNORE_CASE,			settings->IgnoreCase);
	auto* eol			= check("IDC_IGNORE_EOL",				IDC_IGNORE_EOL,				settings->IgnoreEOL);
	auto* changedSpaces	= check("IDC_IGNORE_CHANGED_SPACES",	IDC_IGNORE_CHANGED_SPACES,	settings->IgnoreChangedSpaces);
	auto* allSpaces		= check("IDC_IGNORE_ALL_SPACES",		IDC_IGNORE_ALL_SPACES,		settings->IgnoreAllSpaces);

	auto* ignore		= withId(new QGroupBox(dlgText("IDC_IGNORE")), IDC_IGNORE);
	auto* ignoreLayout	= new QGridLayout(ignore);
	ignoreLayout->addWidget(folded,			0, 0);
	ignoreLayout->addWidget(hidden,			0, 1);
	ignoreLayout->addWidget(empty,			1, 0);
	ignoreLayout->addWidget(letterCase,		2, 0);
	ignoreLayout->addWidget(eol,			2, 1);
	ignoreLayout->addWidget(changedSpaces,	3, 0);
	ignoreLayout->addWidget(allSpaces,		3, 1);

	// Only one of these two, or none
	QObject::connect(changedSpaces, &QCheckBox::toggled, allSpaces,
			[allSpaces](bool isChecked) { if (isChecked) allSpaces->setChecked(false); });
	QObject::connect(allSpaces, &QCheckBox::toggled, changedSpaces,
			[changedSpaces](bool isChecked) { if (isChecked) changedSpaces->setChecked(false); });

	auto* useRegex	= check("IDC_IGNORE_REGEX",				IDC_IGNORE_REGEX,				settings->IgnoreRegex);
	auto* highlight	= check("IDC_HIGHLIGHT_REGEX_IGNORES",	IDC_HIGHLIGHT_REGEX_IGNORES,	settings->HighlightRegexIgnores);
	auto* noMatch	= check("IDC_REGEX_INCL_NOMATCH_LINES",	IDC_REGEX_INCL_NOMATCH_LINES,	settings->InclRegexNomatchLines);

	auto* regexStr	= withId(new QComboBox, IDC_IGNORE_REGEX_STR);
	regexStr->setEditable(true);
	regexStr->setInsertPolicy(QComboBox::NoInsert);
	regexStr->setCompleter(nullptr); // it would change the case of what is typed
	regexStr->lineEdit()->setMaxLength(UserSettings::cMaxRegexLen);
	regexStr->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	regexStr->setMinimumContentsLength(40);

	for (const auto& str : settings->IgnoreRegexStr)
	{
		if (str.empty())
			break;

		regexStr->addItem(QString::fromStdWString(str));
	}

	regexStr->setEditText(QString::fromStdWString(settings->IgnoreRegexStr[0]));

	auto* modeIgnore	= withId(new QRadioButton(dlgText("IDC_REGEX_MODE_IGNORE")), IDC_REGEX_MODE_IGNORE);
	auto* modeMatch		= withId(new QRadioButton(dlgText("IDC_REGEX_MODE_MATCH")), IDC_REGEX_MODE_MATCH);
	(settings->InvertRegex ? modeMatch : modeIgnore)->setChecked(true);

	auto* regex			= withId(new QGroupBox(dlgText("IDC_REGEX")), IDC_REGEX);
	auto* regexLayout	= new QGridLayout(regex);
	regexLayout->addWidget(useRegex,	0, 0);
	regexLayout->addWidget(highlight,	0, 1);
	regexLayout->addWidget(regexStr,	1, 0, 1, 2);
	regexLayout->addWidget(modeIgnore,	2, 0);
	regexLayout->addWidget(modeMatch,	2, 1);
	regexLayout->addWidget(noMatch,		3, 1);

	const auto enableRegex = [=]()
	{
		const bool isUsed = useRegex->isChecked();

		highlight->setEnabled(isUsed);
		regexStr->setEnabled(isUsed);
		modeIgnore->setEnabled(isUsed);
		modeMatch->setEnabled(isUsed);
		noMatch->setEnabled(isUsed && modeMatch->isChecked());
	};
	enableRegex();
	QObject::connect(useRegex, &QCheckBox::toggled, &dialog, enableRegex);
	QObject::connect(modeMatch, &QRadioButton::toggled, &dialog, enableRegex);

	auto* ok = okButton();
	QObject::connect(ok, &QPushButton::clicked, &dialog, [&]()
	{
		// Before any setting changes, so that Cancel after a bad one still leaves them all as they were
		if (useRegex->isChecked() && !isRegexValid(dialog, regexStr->currentText().toStdWString()))
		{
			regexStr->setFocus();
			return;
		}

		dialog.accept();
	});

	auto* layout = new QVBoxLayout(&dialog);
	layout->addWidget(detect);
	layout->addWidget(ignore);
	layout->addWidget(regex);
	layout->addLayout(buttonRow({ ok, cancelButton(dialog) }));

	if (runDialog(dialog) != IDOK)
		return IDCANCEL;

	for (const auto& [box, setting] : checks)
		*setting = box->isChecked();

	settings->InvertRegex = modeMatch->isChecked();

	std::wstring newRegex = regexStr->currentText().toStdWString();

	if (settings->IgnoreRegex && !newRegex.empty())
		settings->moveRegexToHistory(std::move(newRegex));

	settings->markAsDirty();

	return IDOK;
}
