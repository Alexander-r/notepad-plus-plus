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

#include "SettingsDialog.h"

#include <functional>
#include <vector>

#include <QCheckBox>
#include <QColorDialog>
#include <QGridLayout>
#include <QLabel>
#include <QRadioButton>
#include <QSpinBox>

#include "DlgControls.h"
#include "NppHelpers.h"


namespace // anonymous namespace
{

// A button in its colour, which chooses another
class ColorButton : public QPushButton
{
public:
	ColorButton()
	{
		connect(this, &QPushButton::clicked, this, [this]()
		{
			const QColor chosen = QColorDialog::getColor(color(), this);

			if (chosen.isValid())
				setColor(RGB(chosen.red(), chosen.green(), chosen.blue()));
		});
	}

	int getColor() const
	{
		return _color;
	}

	void setColor(int newColor)
	{
		_color = newColor;

		QPixmap swatch(40, 12);
		swatch.fill(color());
		setIconSize(swatch.size());
		setIcon(swatch);
		setProperty("color", newColor); // for the tests
	}

private:
	QColor color() const
	{
		return { GetRValue(_color), GetGValue(_color), GetBValue(_color) };
	}

	int _color {0};
};


// Its arrows go to the next multiple of 5
class PercentBox : public QSpinBox
{
public:
	PercentBox(int min, int max)
	{
		setRange(min, max);
	}

	void stepBy(int steps) override
	{
		constexpr int cStep = 5;

		int newPos = value() / cStep;

		if (steps > 0)
			newPos += steps;
		else if (value() % cStep == 0)
			newPos += steps;
		else
			newPos += steps + 1;

		setValue(newPos * cStep);
		selectAll();
	}
};


UserSettings defaultSettings()
{
	UserSettings settings;

	settings.FirstFileIsNew			= (bool) DEFAULT_FIRST_IS_NEW;
	settings.NewFileViewId			= DEFAULT_NEW_IN_SUB_VIEW ? SUB_VIEW : MAIN_VIEW;
	settings.CompareToPrev			= (bool) DEFAULT_COMPARE_TO_PREV;
	settings.EncodingsCheck			= (bool) DEFAULT_ENCODINGS_CHECK;
	settings.ManualSyncCheck		= (bool) DEFAULT_MANUAL_SYNC_CHECK;
	settings.PromptToCloseOnMatch	= (bool) DEFAULT_PROMPT_CLOSE_ON_MATCH;
	settings.HideMargin				= (bool) DEFAULT_HIDE_MARGIN;
	settings.NeverMarkIgnored		= (bool) DEFAULT_NEVER_MARK_IGNORED;
	settings.FollowingCaret			= (bool) DEFAULT_FOLLOWING_CARET;
	settings.WrapAround				= (bool) DEFAULT_WRAP_AROUND;
	settings.NoBlinking				= (bool) DEFAULT_NO_BLINKING;
	settings.GotoFirstDiff			= (bool) DEFAULT_GOTO_FIRST_DIFF;

	settings.StatusInfo				= static_cast<StatusType>(DEFAULT_STATUS_INFO);

	settings.ChangedResemblPercent = DEFAULT_CHANGED_RESEMBLANCE;

	settings.EnableToolbar	= (bool) DEFAULT_ENABLE_TOOLBAR_TB;
	settings.SetAsFirstTB	= (bool) DEFAULT_SET_AS_FIRST_TB;
	settings.CompareTB		= (bool) DEFAULT_COMPARE_TB;
	settings.CompareSelTB	= (bool) DEFAULT_COMPARE_SEL_TB;
	settings.ClearCompareTB	= (bool) DEFAULT_CLEAR_COMPARE_TB;
	settings.NavigationTB	= (bool) DEFAULT_NAVIGATION_TB;
	settings.CompareOptsTB	= (bool) DEFAULT_COMPARE_OPTS_TB;
	settings.DiffsFilterTB	= (bool) DEFAULT_DIFFS_FILTER_TB;
	settings.NavBarTB		= (bool) DEFAULT_NAV_BAR_TB;

	return settings;
}


ColorSettings defaultColors()
{
	ColorSettings colors {};

	if (isDarkMode())
	{
		colors.added					= DEFAULT_ADDED_COLOR_DARK;
		colors.removed					= DEFAULT_REMOVED_COLOR_DARK;
		colors.moved					= DEFAULT_MOVED_COLOR_DARK;
		colors.changed					= DEFAULT_CHANGED_COLOR_DARK;
		colors.added_part				= DEFAULT_PART_COLOR_DARK;
		colors.removed_part				= DEFAULT_PART_COLOR_DARK;
		colors.moved_part				= DEFAULT_MOVED_PART_COLOR_DARK;
		colors.part_transparency		= DEFAULT_PART_TRANSP_DARK;
		colors.caret_line_transparency	= DEFAULT_CARET_LINE_TRANSP_DARK;
	}
	else
	{
		colors.added					= DEFAULT_ADDED_COLOR;
		colors.removed					= DEFAULT_REMOVED_COLOR;
		colors.moved					= DEFAULT_MOVED_COLOR;
		colors.changed					= DEFAULT_CHANGED_COLOR;
		colors.added_part				= DEFAULT_PART_COLOR;
		colors.removed_part				= DEFAULT_PART_COLOR;
		colors.moved_part				= DEFAULT_MOVED_PART_COLOR;
		colors.part_transparency		= DEFAULT_PART_TRANSP;
		colors.caret_line_transparency	= DEFAULT_CARET_LINE_TRANSP;
	}

	return colors;
}

} // anonymous namespace


UINT SettingsDialog::doDialog(UserSettings* settings)
{
	QDialog dialog(_hParent);
	prepareDialog(dialog, _hParent, "HDR_SETTINGS");

	// What shows the settings in the controls, and what takes them from there
	std::vector<std::function<void(const UserSettings&, const ColorSettings&)>> show;
	std::vector<std::function<void(UserSettings&, ColorSettings&)>> take;

	const auto radio = [](const char* key, int id) { return withId(new QRadioButton(dlgText(key)), id); };

	const auto check = [&](const char* key, int id, bool UserSettings::*setting)
	{
		auto* box = withId(new QCheckBox(dlgText(key)), id);
		show.emplace_back([=](const UserSettings& from, const ColorSettings&) { box->setChecked(from.*setting); });
		take.emplace_back([=](UserSettings& to, ColorSettings&) { to.*setting = box->isChecked(); });
		return box;
	};

	const bool isRTL = isRTLwindow(_hParent);

	auto* firstNew	= radio("IDC_FIRST_NEW", IDC_FIRST_NEW);
	auto* firstOld	= radio("IDC_FIRST_OLD", IDC_FIRST_OLD);
	auto* newInSub	= radio(isRTL ? "IDC_NEW_IN_SUB_RTL" : "IDC_NEW_IN_SUB", IDC_NEW_IN_SUB);
	auto* oldInSub	= radio(isRTL ? "IDC_OLD_IN_SUB_RTL" : "IDC_OLD_IN_SUB", IDC_OLD_IN_SUB);
	auto* toPrev	= radio("IDC_COMPARE_TO_PREV", IDC_COMPARE_TO_PREV);
	auto* toNext	= radio("IDC_COMPARE_TO_NEXT", IDC_COMPARE_TO_NEXT);
	auto* summary	= radio("IDC_DIFFS_SUMMARY", IDC_DIFFS_SUMMARY);
	auto* options	= radio("IDC_COMPARE_OPTIONS", IDC_COMPARE_OPTIONS);
	auto* noStatus	= radio("IDC_STATUS_DISABLED", IDC_STATUS_DISABLED);

	show.emplace_back([=](const UserSettings& from, const ColorSettings&)
	{
		(from.FirstFileIsNew ? firstNew : firstOld)->setChecked(true);
		(from.NewFileViewId == MAIN_VIEW ? oldInSub : newInSub)->setChecked(true);
		(from.CompareToPrev ? toPrev : toNext)->setChecked(true);
		(from.StatusInfo == DIFFS_SUMMARY ? summary : from.StatusInfo == COMPARE_OPTIONS ? options : noStatus)
				->setChecked(true);
	});
	take.emplace_back([=](UserSettings& to, ColorSettings&)
	{
		to.FirstFileIsNew	= firstNew->isChecked();
		to.NewFileViewId	= newInSub->isChecked() ? SUB_VIEW : MAIN_VIEW;
		to.CompareToPrev	= toPrev->isChecked();
		to.StatusInfo		= summary->isChecked() ? DIFFS_SUMMARY :
				options->isChecked() ? COMPARE_OPTIONS : STATUS_DISABLED;
	});

	auto* choices = new QVBoxLayout;
	choices->addWidget(groupOf("IDC_FIRST", IDC_FIRST, { firstNew, firstOld }));
	choices->addWidget(groupOf("IDC_FILES_POS", IDC_FILES_POS, { newInSub, oldInSub }));
	choices->addWidget(groupOf("IDC_DEFAULT_COMPARE", IDC_DEFAULT_COMPARE, { toPrev, toNext }));
	choices->addWidget(groupOf("IDC_STATUS_BAR", IDC_STATUS_BAR, { summary, options, noStatus }));

	auto* mainGroup		= withId(new QGroupBox(dlgText("IDC_MAIN")), IDC_MAIN);
	auto* mainLayout	= new QHBoxLayout(mainGroup);
	mainLayout->addLayout(choices);
	mainLayout->addWidget(groupOf("IDC_MISC", IDC_MISC, {
		check("IDC_ENCODINGS_CHECK",	IDC_ENCODINGS_CHECK,	&UserSettings::EncodingsCheck),
		check("IDC_MANUAL_SYNC_CHECK",	IDC_MANUAL_SYNC_CHECK,	&UserSettings::ManualSyncCheck),
		check("IDC_CLOSE_ON_MATCH",		IDC_CLOSE_ON_MATCH,		&UserSettings::PromptToCloseOnMatch),
		check("IDC_HIDE_MARGIN",		IDC_HIDE_MARGIN,		&UserSettings::HideMargin),
		check("IDC_NEVER_MARK_IGNORED",	IDC_NEVER_MARK_IGNORED,	&UserSettings::NeverMarkIgnored),
		check("IDC_FOLLOWING_CARET",	IDC_FOLLOWING_CARET,	&UserSettings::FollowingCaret),
		check("IDC_WRAP_AROUND",		IDC_WRAP_AROUND,		&UserSettings::WrapAround),
		check("IDC_NO_BLINKING",		IDC_NO_BLINKING,		&UserSettings::NoBlinking),
		check("IDC_GOTO_FIRST_DIFF",	IDC_GOTO_FIRST_DIFF,	&UserSettings::GotoFirstDiff) }));

	auto* coloring			= withId(new QGroupBox(dlgText("IDC_COLORS")), IDC_COLORS);
	auto* coloringLayout	= new QGridLayout(coloring);

	const auto addRow = [coloringLayout](const char* key, int labelId, QWidget* control)
	{
		auto* label = withId(new QLabel(dlgText(key)), labelId);
		label->setWordWrap(true);
		label->setMinimumWidth(label->fontMetrics().averageCharWidth() * 24);
		label->setBuddy(control);

		const int row = coloringLayout->rowCount();
		coloringLayout->addWidget(label, row, 0);
		coloringLayout->addWidget(control, row, 1);
	};

	const auto addColor = [&](const char* key, int labelId, int id, int ColorSettings::*setting)
	{
		auto* button = withId(new ColorButton, id);
		button->setAccessibleName(dlgText(key));
		addRow(key, labelId, button);
		show.emplace_back([=](const UserSettings&, const ColorSettings& from) { button->setColor(from.*setting); });
		take.emplace_back([=](UserSettings&, ColorSettings& to) { to.*setting = button->getColor(); });
	};

	addColor("IDC_ADDED",			IDC_ADDED,			IDC_COMBO_ADDED_COLOR,			&ColorSettings::added);
	addColor("IDC_REMOVED",			IDC_REMOVED,		IDC_COMBO_REMOVED_COLOR,		&ColorSettings::removed);
	addColor("IDC_MOVED",			IDC_MOVED,			IDC_COMBO_MOVED_COLOR,			&ColorSettings::moved);
	addColor("IDC_CHANGED",			IDC_CHANGED,		IDC_COMBO_CHANGED_COLOR,		&ColorSettings::changed);
	addColor("IDC_ADDED_PART",		IDC_ADDED_PART,		IDC_COMBO_ADDED_PART_COLOR,		&ColorSettings::added_part);
	addColor("IDC_REMOVED_PART",	IDC_REMOVED_PART,	IDC_COMBO_REMOVED_PART_COLOR,	&ColorSettings::removed_part);
	addColor("IDC_MOVED_PART",		IDC_MOVED_PART,		IDC_COMBO_MOVED_PART_COLOR,		&ColorSettings::moved_part);

	auto* partTransp	= withId(new PercentBox(0, 100), IDC_PART_TRANSP_EDIT);
	auto* caretTransp	= withId(new PercentBox(0, 100), IDC_CARET_TRANSP_EDIT);
	auto* resemblance	= withId(new PercentBox(1, 99), IDC_CHANGE_RES_EDIT);

	addRow("IDC_PART_TRANSP",		IDC_PART_TRANSP,	partTransp);
	addRow("IDC_CARET_TRANSP",		IDC_CARET_TRANSP,	caretTransp);
	addRow("IDC_CHANGE_RESEMBL",	IDC_CHANGE_RESEMBL,	resemblance);
	coloringLayout->setRowStretch(coloringLayout->rowCount(), 1);
	coloringLayout->setColumnStretch(0, 1);

	show.emplace_back([=](const UserSettings& from, const ColorSettings& colors)
	{
		partTransp->setValue(colors.part_transparency);
		caretTransp->setValue(colors.caret_line_transparency);
		resemblance->setValue(from.ChangedResemblPercent);
	});
	take.emplace_back([=](UserSettings& to, ColorSettings& colors)
	{
		colors.part_transparency		= partTransp->value();
		colors.caret_line_transparency	= caretTransp->value();
		to.ChangedResemblPercent		= resemblance->value();
	});

	const std::vector<QCheckBox*> buttons = {
		check("IDC_SET_AS_FIRST_TB",		IDC_SET_AS_FIRST_TB,		&UserSettings::SetAsFirstTB),
		check("IDC_COMPARE_TB",				IDC_COMPARE_TB,				&UserSettings::CompareTB),
		check("IDC_COMPARE_SELECTIONS_TB",	IDC_COMPARE_SELECTIONS_TB,	&UserSettings::CompareSelTB),
		check("IDC_CLEAR_COMPARE_TB",		IDC_CLEAR_COMPARE_TB,		&UserSettings::ClearCompareTB),
		check("IDC_NAVIGATION_TB",			IDC_NAVIGATION_TB,			&UserSettings::NavigationTB),
		check("IDC_COMPARE_OPTIONS_TB",		IDC_COMPARE_OPTIONS_TB,		&UserSettings::CompareOptsTB),
		check("IDC_DIFFS_FILTERS_TB",		IDC_DIFFS_FILTERS_TB,		&UserSettings::DiffsFilterTB),
		check("IDC_NAV_BAR_TB",				IDC_NAV_BAR_TB,				&UserSettings::NavBarTB)
	};

	auto* enableToolbar	= check("IDC_ENABLE_TOOLBAR", IDC_ENABLE_TOOLBAR, &UserSettings::EnableToolbar);
	auto* toolbar		= groupOf("IDC_TOOLBAR", IDC_TOOLBAR, { enableToolbar });
	auto* indented		= new QVBoxLayout;
	indented->setContentsMargins(20, 0, 0, 0);

	for (QCheckBox* box : buttons)
	{
		indented->addWidget(box);
		box->setEnabled(settings->EnableToolbar);
		QObject::connect(enableToolbar, &QCheckBox::toggled, box, &QWidget::setEnabled);
	}

	static_cast<QVBoxLayout*>(toolbar->layout())->insertLayout(1, indented);

	auto* ok = okButton();
	QObject::connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);

	const auto showAll = [&show](const UserSettings& from, const ColorSettings& colors)
	{
		for (const auto& one : show)
			one(from, colors);
	};
	showAll(*settings, settings->colors());

	auto* reset = withId(new QPushButton(dlgText("IDDEFAULT")), IDDEFAULT);
	QObject::connect(reset, &QPushButton::clicked, &dialog,
			[&showAll]() { showAll(defaultSettings(), defaultColors()); });

	auto* groups = new QHBoxLayout;
	groups->addWidget(mainGroup);
	groups->addWidget(coloring);
	groups->addWidget(toolbar);

	auto* layout = new QVBoxLayout(&dialog);
	layout->addLayout(groups);
	layout->addLayout(buttonRow({ ok, reset, cancelButton(dialog) }));

	if (runDialog(dialog) != IDOK)
		return IDCANCEL;

	for (const auto& one : take)
		one(*settings, settings->colors());

	settings->markAsDirty();

	return IDOK;
}
