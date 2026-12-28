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

#include "Compare.h"
#include "Strings.h"
#include "NavDialog.h"
#include "NppHelpers.h"
#include "Tools.h"
#include "../resource.h" // not the one of Notepad++

#include <algorithm>

#include <QApplication>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QWheelEvent>


namespace // anonymous namespace
{

QColor toQColor(int color)
{
	return { GetRValue(color), GetGValue(color), GetBValue(color) };
}

} // anonymous namespace


// Shows the two bars, and takes the mouse for the dialog
class NavDialog::Canvas : public QWidget
{
public:
	explicit Canvas(NavDialog* dlg) : _dlg(dlg)
	{
		setObjectName(QStringLiteral("navigationBar"));
	}

	QSize sizeHint() const override
	{
		return { 60, 200 };
	}

protected:
	void paintEvent(QPaintEvent*) override
	{
		QPainter painter(this);
		_dlg->onPaint(painter);
	}

	void resizeEvent(QResizeEvent*) override
	{
		_dlg->setScalingFactor();
	}

	void mousePressEvent(QMouseEvent* event) override
	{
		if (event->button() == Qt::LeftButton)
			_dlg->setPos(event->position().toPoint().x(), event->position().toPoint().y());
	}

	void mouseMoveEvent(QMouseEvent* event) override
	{
		if (event->buttons() & Qt::LeftButton)
			_dlg->setPos(event->position().toPoint().x(), event->position().toPoint().y());
	}

	void wheelEvent(QWheelEvent* event) override
	{
		_dlg->onMouseWheel(event->angleDelta().y());
		event->accept();
	}

private:
	NavDialog* _dlg;
};


void NavDialog::NavView::paint(QPainter& painter, int xPos, int width, int height, int scale, int offset,
	int backColor) const
{
	const int h = std::min((maxBarLines() - offset) * scale, height);
	if (h <= 0)
		return;

	const QColor border(128, 128, 128);

	painter.fillRect(QRect(xPos + 1, 1, width, h), toQColor(backColor));

	// Lines of the same color in one piece
	const int end = std::min(offset + (h + scale - 1) / scale, maxBarLines());

	for (int first = offset, last; first < end; first = last)
	{
		for (last = first + 1; last < end && m_barColors[last] == m_barColors[first]; ++last);

		if (m_barColors[first] != backColor)
			painter.fillRect(QRect(xPos + 1, 1 + (first - offset) * scale, width, (last - first) * scale),
					toQColor(m_barColors[first]));
	}

	painter.setPen(border);
	painter.drawRect(xPos, 0, width + 1, h + 1);

	// What the editor shows of the document
	intptr_t firstVisible	= getDocLineFromVisible(m_view, m_firstVisible);
	intptr_t lastVisible	= getDocLineFromVisible(m_view,
			m_firstVisible + CallScintilla(m_view, SCI_LINESONSCREEN, 0, 0));

	if (firstVisible == lastVisible)
		++lastVisible;

	const int barLines		= h / scale;
	const int firstOnBar	= docToBarLine(firstVisible);
	const int lastOnBar		= docToBarLine(lastVisible);

	// Selector is out of scope so don't draw it
	if (firstOnBar > offset + barLines || lastOnBar < offset)
		return;

	const int top		= (std::max(firstOnBar, offset) - offset) * scale;
	const int bottom	= (std::min(lastOnBar, offset + barLines) - offset) * scale;

	QColor shade = toQColor(backColor ^ 0xFFFFFF);
	shade.setAlpha(80);

	painter.fillRect(QRect(xPos + 1, top + 1, width, bottom - top), shade);
	painter.drawRect(xPos, top, width + 1, bottom - top + 1);
}


int NavDialog::NavView::docToBarLine(intptr_t docLine) const
{
	if (m_lineMap.empty())
		return static_cast<int>(docLine);

	const auto it = std::lower_bound(m_lineMap.begin(), m_lineMap.end(), docLine);

	return (it == m_lineMap.end()) ? static_cast<int>(m_lineMap.size()) : static_cast<int>(it - m_lineMap.begin()) + 1;
}


NavDialog::NavDialog() : DockingDlgInterface(IDD_NAV_DIALOG) {}


void NavDialog::init(HINSTANCE hInst)
{
	DockingDlgInterface::init(hInst, nppData._nppHandle);

	m_view[0].m_view = MAIN_VIEW;
	m_view[1].m_view = SUB_VIEW;

	if (isRTLwindow(nppData._nppHandle))
		std::swap(m_view[0].m_view, m_view[1].m_view);
}


void NavDialog::createForm(QWidget* form)
{
	form->setWindowTitle(QString::fromStdWString(Strings::get()["HDR_NAV_BAR"]));

	m_canvas = new Canvas(this);

	m_scroll = new QScrollBar(Qt::Vertical);
	m_scroll->hide();
	QObject::connect(m_scroll, &QScrollBar::valueChanged, m_canvas, qOverload<>(&QWidget::update));

	auto* layout = new QHBoxLayout(form);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	layout->addWidget(m_canvas, 1);
	layout->addWidget(m_scroll);
}


void NavDialog::doDialog()
{
	if (!isCreated())
	{
		create(&_data);

		_icon = QIcon(QStringLiteral(":/ComparePlus/Standard/CompareDocking.ico"));

		// define the default docking behaviour
		_data.uMask			= DWS_DF_CONT_RIGHT | DWS_ICONTAB;
		_data.pszModuleName	= getPluginFileName();
		_data.dlgID			= CMD_NAV_BAR;
		_data.hIconTab		= &_icon;

		::SendMessage(_hParent, NPPM_DMMREGASDCKDLG, 0, (LPARAM)&_data);
	}
}


void NavDialog::Update()
{
	if (!isVisible())
		return;

	// The lines need to be read again
	if ((m_view[0].m_lines != getLinesCount(m_view[0].m_view)) ||
		(m_view[1].m_lines != getLinesCount(m_view[1].m_view)))
	{
		Show();
	}
	else
	{
		m_view[0].updateFirstVisible();
		m_view[1].updateFirstVisible();

		updateScroll();

		m_canvas->update();
	}
}


void NavDialog::Show()
{
	const QPointer<QWidget> focus = QApplication::focusWidget();

	doDialog();

	readColors();

	const bool wasShown = m_isShown;
	m_isShown = true;

	if (!wasShown)
		display(true);

	setScalingFactor();

	if (focus && focus != QApplication::focusWidget())
		setFocus(focus);
}


void NavDialog::Hide()
{
	if (!isCreated())
		return;

	const QPointer<QWidget> focus = QApplication::focusWidget();

	m_isShown = false;
	display(false);

	for (NavView& view : m_view)
	{
		view.m_lineColors.clear();
		view.m_barColors.clear();
		view.m_lineMap.clear();
	}

	if (focus && focus != QApplication::focusWidget())
		setFocus(focus);
}


void NavDialog::readColors()
{
	for (NavView& view : m_view)
	{
		view.m_lines = getLinesCount(view.m_view);
		view.m_lineColors.assign(view.m_lines, m_clr._default);

		for (intptr_t i = 0; i < view.m_lines; ++i)
		{
			const MarkerMask_t marker = CallScintilla(view.m_view, SCI_MARKERGET, i, 0);

			if (marker & MARKER_MASK_ADDED)			view.m_lineColors[i] = m_clr.added;
			else if (marker & MARKER_MASK_REMOVED)	view.m_lineColors[i] = m_clr.removed;
			else if (marker & MARKER_MASK_MOVED)	view.m_lineColors[i] = m_clr.moved;
			else if (marker & MARKER_MASK_CHANGED)	view.m_lineColors[i] = m_clr.changed;
		}
	}
}


// Qt port: also what createBitmaps() did, as the lines of the bar depend on its height
void NavDialog::setScalingFactor()
{
	if (!isVisible() || m_canvas->height() < 5)
		return;

	const int height			= m_canvas->height() - 2;
	const intptr_t maxLines		= std::max(m_view[0].m_lines, m_view[1].m_lines);
	const intptr_t reduction	= (maxLines > height) ? (maxLines + height - 1) / height : 0;

	for (NavView& view : m_view)
	{
		view.m_barColors.clear();
		view.m_lineMap.clear();

		if (!reduction)
		{
			view.m_barColors = view.m_lineColors;
			view.updateFirstVisible();
			continue;
		}

		// As many lines of the same color as this become one, so that no difference is left out
		intptr_t skipLine	= reduction;
		int prevColor		= m_clr._default;

		for (intptr_t i = 0; i < static_cast<intptr_t>(view.m_lineColors.size()); ++i)
		{
			const int color = view.m_lineColors[i];

			if (prevColor == color)
				--skipLine;

			if (prevColor != color || !skipLine)
			{
				skipLine = reduction;
				prevColor = color;

				view.m_lineMap.push_back(i);
				view.m_barColors.push_back(color);
			}
		}

		view.updateFirstVisible();
	}

	m_maxBarLines	= std::max({ m_view[0].maxBarLines(), m_view[1].maxBarLines(), 1 });
	m_syncView		= (m_maxBarLines == m_view[0].maxBarLines()) ? &m_view[0] : &m_view[1];

	m_navViewWidth1	= std::max((m_canvas->width() - 3) / 2, 0);
	m_navViewWidth2	= std::max(m_canvas->width() - 3 - m_navViewWidth1, 0);

	m_pixelsPerLine	= std::clamp(height / m_maxBarLines, 1, 5);
	m_navHeight		= std::min(m_pixelsPerLine * m_maxBarLines, height);

	const bool needsScroll = m_maxBarLines > height;

	if (needsScroll)
	{
		m_scroll->setRange(0, m_maxBarLines - m_navHeight);
		m_scroll->setPageStep(m_navHeight);
	}

	// Changes the width of the canvas, which comes back here
	m_scroll->setVisible(needsScroll);

	updateScroll();

	m_canvas->update();
}


int NavDialog::scrollOffset() const
{
	return m_scroll->isHidden() ? 0 : m_scroll->value();
}


void NavDialog::setPos(int x, int y)
{
	y -= 1;
	if (y < 0 || x < 1 || x > (m_navViewWidth1 + m_navViewWidth2 + 2))
		return;

	const NavView& currentView = m_view[(x < m_navViewWidth1 + 1) ? 0 : 1];

	const int offset = scrollOffset();

	if (y > std::min((currentView.maxBarLines() - offset) * m_pixelsPerLine, m_navHeight))
		return;

	const intptr_t currentLine = currentView.barToDocLine(y / m_pixelsPerLine + offset);

	centerAt(currentView.m_view, currentLine);

	if (Settings.FollowingCaret)
	{
		setFocus(getView(currentView.m_view));

		if (Settings.HideMatches || Settings.HideNewLines || Settings.HideChangedLines || Settings.HideMovedLines ||
				Settings.ShowOnlySelections)
			gotoClosestUnhiddenLine(currentView.m_view, currentLine);
		else
			CallScintilla(currentView.m_view, SCI_SETEMPTYSELECTION,
					getLineStart(currentView.m_view, currentLine), 0);
	}
	else
	{
		setFocus(getCurrentView());
	}
}


void NavDialog::onMouseWheel(int delta)
{
	// A touch pad sends parts of a step
	m_wheelDelta += delta;

	const int rolls = m_wheelDelta / QWheelEvent::DefaultDeltasPerStep;

	if (!rolls)
		return;

	m_wheelDelta -= rolls * QWheelEvent::DefaultDeltasPerStep;

	const intptr_t linesOnScreen	= CallScintilla(m_syncView->m_view, SCI_LINESONSCREEN, 0, 0);
	const intptr_t lastVisible		= getVisibleFromDocLine(m_syncView->m_view, m_syncView->m_lines);

	const intptr_t firstVisible = std::max<intptr_t>(
			std::min(m_syncView->m_firstVisible - rolls * linesOnScreen, lastVisible - linesOnScreen), 0);

	CallScintilla(m_syncView->m_view, SCI_SETFIRSTVISIBLELINE, firstVisible, 0);
}


void NavDialog::updateScroll()
{
	if (m_scroll->isHidden())
		return;

	const auto lastVisibleOf = [](const NavView& view)
	{
		return getDocLineFromVisible(view.m_view,
				view.m_firstVisible + CallScintilla(view.m_view, SCI_LINESONSCREEN, 0, 0));
	};

	const intptr_t firstVisible1 = getDocLineFromVisible(m_view[0].m_view, m_view[0].m_firstVisible);
	const intptr_t firstVisible2 = getDocLineFromVisible(m_view[1].m_view, m_view[1].m_firstVisible);

	const intptr_t lastVisible1 = lastVisibleOf(m_view[0]);
	const intptr_t lastVisible2 = lastVisibleOf(m_view[1]);

	const intptr_t firstVisible	= std::min(firstVisible1, firstVisible2);
	const intptr_t lastVisible	= std::max(lastVisible1, lastVisible2);

	const NavView& firstVisibleSyncView	= (firstVisible == firstVisible1) ? m_view[0] : m_view[1];
	const NavView& lastVisibleSyncView	= (lastVisible == lastVisible1) ? m_view[0] : m_view[1];

	const int currentScroll = m_scroll->value();

	if (firstVisibleSyncView.barToDocLine(currentScroll) > firstVisible)
		m_scroll->setValue(firstVisibleSyncView.docToBarLine(firstVisible) - 1);
	else if (lastVisibleSyncView.barToDocLine(currentScroll + m_navHeight - 1) < lastVisible)
		m_scroll->setValue(lastVisibleSyncView.docToBarLine(lastVisible) - m_navHeight);
}


void NavDialog::onPaint(QPainter& painter)
{
	painter.fillRect(m_canvas->rect(), toQColor(m_clr._default));

	// If side bar is too small, don't draw anything
	if (!isVisible() || (m_navViewWidth1 < 5) || (m_navHeight < 5))
		return;

	const int offset = scrollOffset();

	m_view[0].paint(painter, 0, m_navViewWidth1, m_navHeight, m_pixelsPerLine, offset, m_clr._default);
	m_view[1].paint(painter, m_navViewWidth1 + 1, m_navViewWidth2, m_navHeight, m_pixelsPerLine, offset,
			m_clr._default);
}


INT_PTR CALLBACK NavDialog::run_dlgProc(UINT Message, WPARAM wParam, LPARAM lParam)
{
	DockingDlgInterface::run_dlgProc(Message, wParam, lParam);

	if (Message == WM_NOTIFY)
	{
		const LPNMHDR pnmh = (LPNMHDR)lParam;

		if (pnmh->hwndFrom == _hParent && LOWORD(pnmh->code) == DMN_CLOSE)
		{
			ToggleNavigationBar();
			setFocus(getCurrentView());
			return TRUE;
		}
		else if ((pnmh->hwndFrom == _hParent && LOWORD(pnmh->code) == DMN_FLOAT) ||
				(pnmh->hwndFrom == _hParent && LOWORD(pnmh->code) == DMN_DOCK))
		{
			setScalingFactor();
			return TRUE;
		}
		else if (LOWORD(pnmh->code) == DMN_SWITCHIN)
		{
			Update();
			return TRUE;
		}
	}

	return FALSE;
}
