// The text that was there before a change, beside its mark.

#pragma once

#include <QFrame>

class QFont;
class QLabel;
class QPlainTextEdit;
class QToolButton;

namespace changes
{
	class Popup : public QFrame
	{
		Q_OBJECT

	public:
		explicit Popup(QWidget* parent);
		void showText(const QString& title, const QString& text, const QFont& font, const QPoint& at, bool canRevert);

	signals:
		void revertRequested();
		void moveRequested(int step);

	private:
		QLabel* _title = nullptr;
		QPlainTextEdit* _text = nullptr;
		QToolButton* _revert = nullptr;
		QToolButton* _copy = nullptr;
	};
}
