#include "Popups.h"

#include <QListView>
#include <QPainter>
#include <QScreen>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QTextBlock>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <memory>

#include "Npp.h"

namespace lsp
{

namespace
{
	constexpr Qt::WindowFlags popupFlags = Qt::ToolTip | Qt::FramelessWindowHint;

	// On Wayland a popup is placed relative to the window it belongs to, which has to be known before it shows
	void attach(QWidget* popup, QWidget* editor)
	{
		popup->winId();
		if (QWindow* window = popup->windowHandle())
		{
			window->setTransientParent(editor->window()->windowHandle());
			if (editor->screen() && window->screen() != editor->screen())
				window->setScreen(editor->screen());
		}
	}

	QRect availableRect(const QWidget* editor)
	{
		return editor->screen() ? editor->screen()->availableGeometry() : QRect(0, 0, 1920, 1080);
	}

	// Some compositors only place a popup when it maps
	void placeAt(QWidget* popup, const QRect& geometry)
	{
		if (popup->isVisible() && popup->geometry() == geometry)
			return;
		if (popup->isVisible() && popup->pos() != geometry.topLeft())
			popup->hide();
		popup->setGeometry(geometry);
		popup->show();
	}

	// Nothing that a server writes loads files or pictures by itself
	class Browser : public QTextBrowser
	{
	public:
		using QTextBrowser::QTextBrowser;
		QVariant loadResource(int, const QUrl&) override { return QVariant(); }
	};

	class CompletionDelegate : public QStyledItemDelegate
	{
	public:
		using QStyledItemDelegate::QStyledItemDelegate;

		void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override
		{
			QStyledItemDelegate::initStyleOption(option, index);
			option->font.setStrikeOut(index.data(CompletionModel::deprecatedRole).toBool());
			option->state &= ~QStyle::State_HasFocus;
			option->state |= QStyle::State_Active; // the editor keeps the focus
		}

		void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
		{
			QStyledItemDelegate::paint(painter, option, index);
			const QString detail = index.data(CompletionModel::detailRole).toString();
			if (detail.isEmpty())
				return;
			const int labelWidth = option.fontMetrics.horizontalAdvance(index.data().toString()) + option.decorationSize.width() + 24;
			const QRect rect = option.rect.adjusted(labelWidth, 0, -6, 0);
			if (rect.width() < 30)
				return;
			painter->save();
			const bool isSelected = option.state & QStyle::State_Selected;
			QColor color = option.palette.color(isSelected ? QPalette::HighlightedText : QPalette::Text);
			color.setAlphaF(0.65f);
			painter->setPen(color);
			painter->setFont(option.font);
			painter->drawText(rect, Qt::AlignRight | Qt::AlignVCenter, option.fontMetrics.elidedText(detail, Qt::ElideRight, rect.width()));
			painter->restore();
		}

		QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
		{
			QSize size = QStyledItemDelegate::sizeHint(option, index);
			const QString detail = index.data(CompletionModel::detailRole).toString();
			if (!detail.isEmpty())
				size.rwidth() += option.fontMetrics.horizontalAdvance(detail) + 24;
			return size;
		}
	};
}

InfoPopup::InfoPopup(const QString& name) : QFrame(nullptr, popupFlags)
{
	setObjectName(name);
	setAttribute(Qt::WA_ShowWithoutActivating);
	setFrameShape(QFrame::StyledPanel);
	setFocusPolicy(Qt::NoFocus);
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	_browser = new Browser(this);
	_browser->setFrameShape(QFrame::NoFrame);
	_browser->setFocusPolicy(Qt::NoFocus);
	_browser->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored); // its text sets the size, also to a single line
	_browser->setOpenLinks(false);
	_browser->document()->setDocumentMargin(6);
	_browser->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
	_browser->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	layout->addWidget(_browser);
	connect(_browser, &QTextBrowser::anchorClicked, this, &InfoPopup::linkActivated);
}

QString InfoPopup::text() const
{
	return _browser->toPlainText();
}

void InfoPopup::fit(QWidget* editor)
{
	QFont fixed = npp::fontOf(editor);
	const QRect available = availableRect(editor);
	const int widest = std::min(720, available.width() / 2);
	const int tallest = std::min(420, available.height() / 3);
	QTextDocument* document = _browser->document();

	// Code has the editor's font, which Markdown only marks as fixed
	for (QTextBlock block = document->begin(); block.isValid(); block = block.next())
	{
		for (auto it = block.begin(); !it.atEnd(); ++it)
		{
			const QTextFragment fragment = it.fragment();
			if (!fragment.charFormat().fontFixedPitch() && !block.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage)
				&& !block.blockFormat().hasProperty(QTextFormat::BlockCodeFence))
				continue;
			QTextCursor cursor(document);
			cursor.setPosition(fragment.position());
			cursor.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
			QTextCharFormat format;
			format.setFontFamilies(fixed.families());
			cursor.mergeCharFormat(format);
		}
	}

	// Measured on a copy, as the browser lays its own document out for the size that it has
	const std::unique_ptr<QTextDocument> copy(document->clone());
	copy->setDefaultFont(document->defaultFont());
	copy->setDocumentMargin(document->documentMargin());
	copy->setTextWidth(-1);
	const int width = std::min(widest, static_cast<int>(std::ceil(copy->idealWidth())) + 1);
	copy->setTextWidth(width);
	const int height = static_cast<int>(std::ceil(copy->size().height()));
	const bool scrolls = height > tallest;
	const int frame = 2 * frameWidth();
	_browser->setVerticalScrollBarPolicy(scrolls ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
	resize(width + frame + (scrolls ? _browser->verticalScrollBar()->sizeHint().width() : 0), std::min(height, tallest) + frame);
	_browser->verticalScrollBar()->setValue(0);
}

void InfoPopup::place(QWidget* editor, const QRect& anchor, Side side)
{
	attach(this, editor);
	fit(editor);
	const QRect available = availableRect(editor);
	const int above = anchor.top() - height() - 2;
	const int below = anchor.bottom() + 3;
	int y = (side == Side::above) ? above : below;
	if (y < available.top())
		y = below;
	else if (y + height() > available.bottom())
		y = above;
	const int x = std::max(available.left(), std::min(anchor.left(), available.right() - width()));
	placeAt(this, QRect(QPoint(x, y), size()));
}

void InfoPopup::showMarkdown(QWidget* editor, const QString& markdown, const QRect& anchor, Side side)
{
	_browser->document()->setMarkdown(markdown, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
	place(editor, anchor, side);
}

void InfoPopup::showHtml(QWidget* editor, const QString& html, const QRect& anchor, Side side)
{
	_browser->setHtml(html);
	place(editor, anchor, side);
}

void InfoPopup::showBeside(QWidget* editor, const QString& markdown, const QRect& neighbour)
{
	_browser->document()->setMarkdown(markdown, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
	attach(this, editor);
	fit(editor);
	const QRect available = availableRect(editor);
	int x = neighbour.right() + 2;
	if (x + width() > available.right())
		x = neighbour.left() - width() - 2;
	if (x < available.left()) // no room on either side
	{
		hide();
		return;
	}
	placeAt(this, QRect(QPoint(x, neighbour.top()), size()));
}

QVariant CompletionModel::data(const QModelIndex& index, int role) const
{
	if (!index.isValid() || index.row() >= _items.size())
		return QVariant();
	const CompletionItem& item = _items[index.row()];
	switch (role)
	{
		case Qt::DisplayRole: return item.label;
		case Qt::DecorationRole: return symbolKindIcon(symbolKindOfCompletion(item.kind));
		case detailRole: return item.detail;
		case deprecatedRole: return item.isDeprecated;
		default: return QVariant();
	}
}

void CompletionModel::setItems(QList<CompletionItem> items)
{
	beginResetModel();
	_items = std::move(items);
	endResetModel();
}

CompletionPopup::CompletionPopup() : QFrame(nullptr, popupFlags)
{
	setObjectName(QStringLiteral("lspCompletion"));
	setAttribute(Qt::WA_ShowWithoutActivating);
	setFrameShape(QFrame::StyledPanel);
	setFocusPolicy(Qt::NoFocus);
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	_model = new CompletionModel(this);
	_view = new QListView(this);
	_view->setModel(_model);
	_view->setItemDelegate(new CompletionDelegate(_view));
	_view->setFrameShape(QFrame::NoFrame);
	_view->setFocusPolicy(Qt::NoFocus);
	_view->setUniformItemSizes(true);
	_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	layout->addWidget(_view);
	connect(_view->selectionModel(), &QItemSelectionModel::currentChanged, this, &CompletionPopup::currentChanged);
	connect(_view, &QListView::doubleClicked, this, &CompletionPopup::accepted);
}

void CompletionPopup::showItems(QWidget* editor, const QList<CompletionItem>& items, const QRect& anchor)
{
	constexpr int visibleRows = 10;
	_view->setFont(npp::fontOf(editor));
	_model->setItems(items);
	attach(this, editor);

	// The widest of the first ones is wide enough
	int widest = 200;
	QStyleOptionViewItem option;
	option.initFrom(_view);
	option.font = _view->font();
	option.fontMetrics = QFontMetrics(_view->font());
	option.decorationSize = QSize(16, 16);
	for (int row = 0; row < std::min<int>(_model->rowCount(), 100); ++row)
		widest = std::max(widest, _view->itemDelegate()->sizeHint(option, _model->index(row)).width());
	const int rowHeight = std::max(_view->sizeHintForRow(0), 12);
	const int rows = std::min(_model->rowCount(), visibleRows);
	const int scrollBar = (_model->rowCount() > visibleRows) ? _view->verticalScrollBar()->sizeHint().width() : 0;
	const QRect available = availableRect(editor);
	const QSize size(std::min({ widest + scrollBar + 8, 640, available.width() }), rows * rowHeight + 2 * frameWidth() + 2);

	int y = anchor.bottom() + 2;
	if (y + size.height() > available.bottom())
		y = anchor.top() - size.height() - 2;
	const int x = std::max(available.left(), std::min(anchor.left() - 22, available.right() - size.width())); // the names in line with the text
	placeAt(this, QRect(QPoint(x, y), size));
	select(0);
}

int CompletionPopup::currentRow() const
{
	return _view->currentIndex().row();
}

const CompletionItem* CompletionPopup::current() const
{
	const int row = currentRow();
	return (row >= 0 && row < _model->items().size()) ? &_model->items()[row] : nullptr;
}

void CompletionPopup::select(int row)
{
	const QModelIndex index = _model->index(row);
	_view->setCurrentIndex(index);
	_view->scrollTo(index);
}

void CompletionPopup::move(int rows, bool isPage)
{
	const int count = _model->rowCount();
	if (!count)
		return;
	if (isPage)
		select(std::clamp(currentRow() + rows * 9, 0, count - 1));
	else
		select((currentRow() + rows + count) % count);
}

}
