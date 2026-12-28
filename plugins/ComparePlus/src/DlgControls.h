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

// Qt port: what the dialogs share. They have layouts in place of the templates of Compare.rc, and each control keeps
// its ID from there in the property nppId.

#pragma once

#include <initializer_list>
#include <string>

#include <QBoxLayout>
#include <QDialog>
#include <QGroupBox>
#include <QPushButton>

#include "Compare.h"
#include "Strings.h"
#include "Tools.h"
#include "resource.h"


inline QString dlgText(const char* key)
{
	return QString::fromStdWString(Strings::get()[key]);
}


template <typename Control>
Control* withId(Control* control, int id)
{
	control->setProperty("nppId", id);

	return control;
}


// The title and the direction of the dialog
inline void prepareDialog(QDialog& dialog, HWND parent, const char* titleKey)
{
	QString title = QString::fromWCharArray(PLUGIN_NAME);

	if (titleKey)
		title += QStringLiteral("   ") + dlgText(titleKey);

	dialog.setWindowTitle(title);
	dialog.setLayoutDirection(isRTLwindow(parent) && Strings::get().isLocalizationSuccessful() ?
			Qt::RightToLeft : Qt::LeftToRight);
}


// A group box with the widgets one below the other
inline QGroupBox* groupOf(const char* key, int id, std::initializer_list<QWidget*> widgets)
{
	auto* group		= withId(new QGroupBox(dlgText(key)), id);
	auto* layout	= new QVBoxLayout(group);

	for (QWidget* widget : widgets)
		layout->addWidget(widget);

	layout->addStretch();

	return group;
}


// The buttons in the middle, as in the original
inline QHBoxLayout* buttonRow(std::initializer_list<QPushButton*> buttons)
{
	auto* layout = new QHBoxLayout;

	layout->addStretch();

	for (QPushButton* button : buttons)
		layout->addWidget(button);

	layout->addStretch();

	return layout;
}


inline QPushButton* okButton()
{
	auto* button = withId(new QPushButton(dlgText("IDOK")), IDOK);
	button->setDefault(true);

	return button;
}


inline QPushButton* cancelButton(QDialog& dialog)
{
	auto* button = withId(new QPushButton(dlgText("IDCANCEL")), IDCANCEL);
	QObject::connect(button, &QPushButton::clicked, &dialog, &QDialog::reject);

	return button;
}


inline UINT runDialog(QDialog& dialog)
{
	return (dialog.exec() == QDialog::Accepted) ? IDOK : IDCANCEL;
}
