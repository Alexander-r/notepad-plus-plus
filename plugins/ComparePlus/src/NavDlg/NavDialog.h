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

// Qt port: the drawing and the mouse are Qt's. How lines are put on the bar and how it scrolls is the original's.

#pragma once

#include "Compare.h"
#include "Tools.h"
#include "DockingFeature/DockingDlgInterface.h"

#include <cstdint>
#include <vector>

#include <QIcon>
#include <QPointer>

class QPainter;
class QScrollBar;


class NavDialog : public DockingDlgInterface
{
public:
	NavDialog();

	NavDialog(const NavDialog&) = delete;
	NavDialog& operator=(const NavDialog&) = delete;

	using DockingDlgInterface::init;

	void init(HINSTANCE hInst);
	void destroy() override {}

	void Show();
	void Hide();

	bool isVisible() const
	{
		return isCreated() && m_isShown;
	}

	bool SetColors(const ColorSettings& colors, bool /*isDarkMode*/ = false)
	{
		m_clr = colors;

		if (isVisible())
		{
			Show();
			return true;
		}

		return false;
	}

	void Update();

protected:
	void createForm(QWidget* form) override;
	INT_PTR CALLBACK run_dlgProc(UINT message, WPARAM wParam, LPARAM lParam) override;

private:
	class Canvas;

	/**
	 *  \struct
	 *  \brief
	 */
	struct NavView
	{
		void paint(QPainter& painter, int xPos, int width, int height, int scale, int offset, int backColor) const;

		void updateFirstVisible()
		{
			m_firstVisible = CallScintilla(m_view, SCI_GETFIRSTVISIBLELINE, 0, 0);
		}

		int maxBarLines() const
		{
			return static_cast<int>(m_barColors.size());
		}

		intptr_t barToDocLine(int barLine) const
		{
			if (barLine < 0 || m_barColors.empty())
				return 0;
			else if (m_lineMap.empty())
				return barLine;
			else if (barLine < static_cast<int>(m_lineMap.size()))
				return m_lineMap[barLine];

			return m_lineMap.back();
		}

		int docToBarLine(intptr_t docLine) const;

		int						m_view {0};

		intptr_t				m_firstVisible {0};
		intptr_t				m_lines {0};

		std::vector<int>		m_lineColors;	// of the lines of the document
		std::vector<int>		m_barColors;	// of the lines of the bar, which can stand for several
		std::vector<intptr_t>	m_lineMap;		// the document's line of each, or empty when they are the same
	};

	void doDialog();

	void readColors();
	void setScalingFactor();

	void setPos(int x, int y);
	void onMouseWheel(int delta);
	void updateScroll();
	int scrollOffset() const;
	void onPaint(QPainter& painter);

	tTbData			_data {};
	QIcon			_icon;

	ColorSettings	m_clr {};

	bool			m_isShown {false};
	int				m_wheelDelta {0};

	QPointer<QWidget>		m_canvas;
	QPointer<QScrollBar>	m_scroll;

	int				m_navViewWidth1 {0};
	int				m_navViewWidth2 {0};
	int				m_navHeight {0};

	int				m_pixelsPerLine {1};
	int				m_maxBarLines {0};

	NavView			m_view[2];
	NavView*		m_syncView {&m_view[0]};
};
