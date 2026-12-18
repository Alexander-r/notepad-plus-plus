#include "Locator.h"

#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace lsp
{

Locator::Locator(QWidget* window) : QFrame(window)
{
	setObjectName(QStringLiteral("lspLocator"));
	setFrameShape(QFrame::StyledPanel);
	setAutoFillBackground(true);
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(6, 6, 6, 6);
	_field = new QLineEdit(this);
	_field->setPlaceholderText(tr("File name   ( . symbol of the document   : symbol of the project   c type   m function   l line )"));
	_list = new QListWidget(this);
	_list->setFocusPolicy(Qt::NoFocus);
	_list->setUniformItemSizes(true);
	_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	_list->setTextElideMode(Qt::ElideMiddle);
	layout->addWidget(_field);
	layout->addWidget(_list);
	hide();

	_field->installEventFilter(this);
	window->installEventFilter(this);
	connect(_field, &QLineEdit::textChanged, this, &Locator::search);
	connect(_list, &QListWidget::itemClicked, this, &Locator::accept);
}

void Locator::open(const QString& prefix)
{
	if (!isVisible())
		_lastFocus = QApplication::focusWidget();
	_list->clear();
	_entries.clear();
	fit();
	show();
	raise();
	_field->setFocus();
	{
		const QSignalBlocker blocker(_field);
		_field->setText(prefix);
	}
	search();
}

void Locator::fit()
{
	const QWidget* window = parentWidget();
	const int width = std::min(700, window->width() - 20);
	const int rows = static_cast<int>(std::min<qsizetype>(_list->count(), 14));
	const int rowHeight = std::max(_list->sizeHintForRow(0), fontMetrics().height() + 4);
	_list->setFixedHeight(std::min(rows * rowHeight + 2 * _list->frameWidth(), window->height() * 2 / 3));
	_list->setVisible(rows > 0);
	resize(width, sizeHint().height());
	setGeometry((window->width() - width) / 2, 60, width, sizeHint().height());
}

void Locator::search()
{
	const QString text = _field->text();
	static const struct
	{
		QLatin1String prefix;
		Mode mode;
	} prefixes[] = { { QLatin1String("."), Mode::documentSymbols }, { QLatin1String(":"), Mode::projectSymbols },
		{ QLatin1String("c "), Mode::types }, { QLatin1String("m "), Mode::functions }, { QLatin1String("l "), Mode::line } };
	for (const auto& [prefix, mode] : prefixes)
	{
		if (text.startsWith(prefix))
		{
			emit searched(mode, text.mid(prefix.size()).trimmed());
			return;
		}
	}
	emit searched(Mode::files, text.trimmed());
}

void Locator::refresh()
{
	if (_field->text().startsWith(u'.'))
		search();
}

void Locator::setEntries(const QList<LocatorEntry>& entries)
{
	_entries = entries.mid(0, maxEntries);
	_list->clear();
	for (const LocatorEntry& entry : std::as_const(_entries))
	{
		auto* item = new QListWidgetItem(entry.detail.isEmpty() ? entry.name : entry.name + QStringLiteral("  \u2013  ") + entry.detail);
		item->setIcon(symbolKindIcon(entry.kind));
		_list->addItem(item);
	}
	_list->setCurrentRow(0);
	fit();
}

void Locator::accept()
{
	const int row = _list->currentRow();
	if (row < 0 || row >= _entries.size())
		return;
	const LocatorEntry entry = _entries[row];
	hide();
	if (_lastFocus)
		_lastFocus->setFocus();
	emit chosen(entry);
}

bool Locator::eventFilter(QObject* watched, QEvent* event)
{
	if (watched == parent())
	{
		if (event->type() == QEvent::Resize && isVisible())
			fit();
		return false;
	}

	switch (event->type())
	{
		case QEvent::FocusOut:
			// Not for a menu of the field, or when the whole window loses it
			if (static_cast<QFocusEvent*>(event)->reason() != Qt::PopupFocusReason && static_cast<QFocusEvent*>(event)->reason() != Qt::ActiveWindowFocusReason)
				hide();
			break;
		case QEvent::ShortcutOverride: // the keys of the field and list come before Notepad++'s shortcuts
		case QEvent::KeyPress:
		{
			const auto* key = static_cast<QKeyEvent*>(event);
			const bool isPress = event->type() == QEvent::KeyPress;
			switch (key->key())
			{
				case Qt::Key_Escape:
					if (isPress)
					{
						hide();
						if (_lastFocus)
							_lastFocus->setFocus();
					}
					break;
				case Qt::Key_Return:
				case Qt::Key_Enter:
					if (isPress)
						accept();
					break;
				case Qt::Key_Up:
				case Qt::Key_Down:
				case Qt::Key_PageUp:
				case Qt::Key_PageDown:
					if (isPress)
						QApplication::sendEvent(_list, event);
					break;
				default:
					return false;
			}
			event->accept();
			return true;
		}
		default:
			break;
	}
	return false;
}

}
