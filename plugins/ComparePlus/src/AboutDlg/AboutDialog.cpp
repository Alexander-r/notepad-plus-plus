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

#include "AboutDialog.h"

#include <QDesktopServices>
#include <QLabel>
#include <QUrl>

#include "DlgControls.h"


static const char cAuthor[]		= "Pavel Nedev";
static const char cDonate_URL[]	= "https://www.paypal.com/paypalme/pnedev";
static const char cRepo_URL[]	= "https://github.com/pnedev/comparePlus";
static const char cGuide_URL[]	= "https://github.com/pnedev/comparePlus/blob/master/Help.md";


UINT AboutDialog::doDialog()
{
	QDialog dialog(_hParent);
	prepareDialog(dialog, _hParent, nullptr);

	const auto line = [](const QString& text, int id)
	{
		auto* label = withId(new QLabel(text), id);
		label->setAlignment(Qt::AlignCenter);
		return label;
	};

	const auto link = [&line](const char* key, const char* url, int id)
	{
		auto* label = line(QStringLiteral("<a href=\"%1\">%2</a>").arg(QString::fromLatin1(url),
				dlgText(key).toHtmlEscaped()), id);
		label->setOpenExternalLinks(true);
		label->setToolTip(QString::fromLatin1(url));
		return label;
	};

	const auto library = [](const char* name, const std::wstring& version)
	{
		return QString::fromLatin1(name) + u' ' + dlgText("IDC_VERSION") + QStringLiteral(":  ") +
				(version.empty() ? dlgText("LIB_NOT_FOUND") : QString::fromStdWString(version));
	};

	auto* close = withId(new QPushButton(dlgText("IDC_CLOSE")), IDC_CLOSE);
	close->setDefault(true);
	QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);

	auto* donate = withId(new QPushButton(dlgText("IDC_DONATE")), IDC_DONATE);
	QObject::connect(donate, &QPushButton::clicked, &dialog,
			[]() { QDesktopServices::openUrl(QUrl(QString::fromLatin1(cDonate_URL))); });

	auto* layout = new QVBoxLayout(&dialog);
	layout->addWidget(groupOf("IDC_INFO", IDC_INFO, {
		line(dlgText("IDC_VERSION") + QStringLiteral(" " TO_STR(PLUGIN_VERSION)), IDC_VERSION),
		line(dlgText("IDC_BUILD_TIME") + QStringLiteral(":  " __DATE__ ", " __TIME__), IDC_BUILD_TIME),
		line(dlgText("IDC_AUTHOR") + QStringLiteral(":  ") + QString::fromLatin1(cAuthor), IDC_AUTHOR),
		line(QStringLiteral("ComparePlus is based on Compare plugin by\nTy Landercasper and Jean-S\u00E9bastien Leroy"),
				IDC_STATIC) }));
	layout->addWidget(groupOf("IDC_LIBS", IDC_LIBS, {
		line(library("Git", _gitVer), IDC_GITLIB_VER),
		line(library("SQLite3", _sqlite3Ver), IDC_SQLITE3_VER) }));
	layout->addWidget(groupOf("IDC_LINKS", IDC_LINKS, {
		link("IDC_REPO_URL", cRepo_URL, IDC_REPO_URL),
		link("IDC_GUIDE_URL", cGuide_URL, IDC_GUIDE_URL) }));
	layout->addLayout(buttonRow({ close, donate }));

	return runDialog(dialog);
}
