#include "Popup.h"

#include <QApplication>
#include <QClipboard>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QScreen>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace changes
{

Popup::Popup(QWidget* parent) : QFrame(parent, Qt::Popup)
{
	setObjectName(QStringLiteral("changePopup"));
	setFrameStyle(QFrame::StyledPanel | QFrame::Plain);
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(6, 4, 6, 6);
	layout->setSpacing(4);
	auto* top = new QHBoxLayout;
	layout->addLayout(top);
	_title = new QLabel(this);
	_title->setObjectName(QStringLiteral("changeTitle"));
	top->addWidget(_title, 1);
	const auto add = [this, top](const QString& text, const QString& name, const QString& tip)
	{
		auto* button = new QToolButton(this);
		button->setText(text);
		button->setObjectName(name);
		button->setToolTip(tip);
		button->setAutoRaise(true);
		top->addWidget(button);
		return button;
	};
	connect(add(QStringLiteral("\u2191"), QStringLiteral("changePrevious"), tr("Previous change")), &QToolButton::clicked, this, [this]() { emit moveRequested(-1); });
	connect(add(QStringLiteral("\u2193"), QStringLiteral("changeNext"), tr("Next change")), &QToolButton::clicked, this, [this]() { emit moveRequested(1); });
	_copy = add(tr("Copy"), QStringLiteral("changeCopy"), tr("Copy the previous text"));
	connect(_copy, &QToolButton::clicked, this, [this]()
	{
		QApplication::clipboard()->setText(_text->toPlainText());
		close();
	});
	_revert = add(tr("Revert"), QStringLiteral("changeRevert"), tr("Put the previous text back, which Undo takes back"));
	connect(_revert, &QToolButton::clicked, this, [this]()
	{
		close();
		emit revertRequested();
	});
	_text = new QPlainTextEdit(this);
	_text->setReadOnly(true);
	_text->setLineWrapMode(QPlainTextEdit::NoWrap);
	layout->addWidget(_text);
}

void Popup::showText(const QString& title, const QString& text, const QFont& font, const QPoint& at, bool canRevert)
{
	_title->setText(title);
	_text->setFont(font);
	_text->setPlainText(text);
	_text->setVisible(!text.isEmpty());
	_copy->setVisible(!text.isEmpty());
	_revert->setEnabled(canRevert);
	const QFontMetrics metrics(font);
	int width = 0;
	const QStringList lines = text.split(u'\n');
	for (const QString& line : lines)
		width = std::max(width, metrics.horizontalAdvance(line.left(300)));
	const int frame = 2 * _text->frameWidth() + 12;
	const int bar = _text->horizontalScrollBar()->sizeHint().height();
	_text->setFixedSize(std::clamp(width + frame + bar, 240, 800), static_cast<int>(std::min<qsizetype>(lines.size(), 15)) * metrics.lineSpacing() + frame + bar);
	adjustSize();
	QRect place(at, size());
	if (const QScreen* screen = QApplication::screenAt(at))
	{
		const QRect all = screen->availableGeometry();
		place.moveRight(std::min(place.right(), all.right()));
		place.moveBottom(std::min(place.bottom(), all.bottom()));
	}
	move(place.topLeft());
	show();
}

}
