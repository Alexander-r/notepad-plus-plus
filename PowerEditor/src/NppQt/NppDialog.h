// This file is part of Notepad++ project
//
// The base of the application's dialogs, which gives Enter the meaning it has in Windows' dialogs.

#pragma once

#include <QDialog>
#include <QKeyEvent>
#include <QPushButton>

#include <algorithm>

#include "NppControls.h"
#include "NppPlatform.h"

// A dialog in which Enter presses the button with the focus, or else the default button, or else OK, as in Windows'
// dialogs. QDialog only knows the default button, as the buttons of the forms have no autoDefault.
class NppDialog : public QDialog
{
public:
	using QDialog::QDialog;

protected:
	void keyPressEvent(QKeyEvent* event) override
	{
		const bool isEnter = (event->key() == Qt::Key_Return && event->modifiers() == Qt::NoModifier)
			|| (event->key() == Qt::Key_Enter && (event->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier);
		if (isEnter)
		{
			auto* button = qobject_cast<QPushButton*>(focusWidget());
			if (!button && !hasDefaultButton())
				button = qobject_cast<QPushButton*>(nppFindControl(this, IDOK));
			if (button)
			{
				if (button->isVisible())
					button->click(); // does nothing when disabled
				return;
			}
		}
		QDialog::keyPressEvent(event);
	}

private:
	bool hasDefaultButton() const
	{
		const QList<QPushButton*> buttons = findChildren<QPushButton*>();
		return std::any_of(buttons.begin(), buttons.end(), [](const QPushButton* button) { return button->isDefault(); });
	}
};
