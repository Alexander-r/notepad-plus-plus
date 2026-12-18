// The windows that show up at the text without taking the focus from the editor.

#pragma once

#include <QAbstractListModel>
#include <QFrame>
#include <QJsonObject>
#include <QList>
#include <QPointer>

#include <functional>

#include "Protocol.h"

class QListView;
class QTextBrowser;

namespace lsp
{
	// Rich text at a place of the text, for tooltips and function hints
	class InfoPopup : public QFrame
	{
		Q_OBJECT

	public:
		enum class Side { above, below };

		explicit InfoPopup(const QString& name);

		void showMarkdown(QWidget* editor, const QString& markdown, const QRect& anchor, Side side);
		void showHtml(QWidget* editor, const QString& html, const QRect& anchor, Side side);
		void showBeside(QWidget* editor, const QString& markdown, const QRect& neighbour); // to the right or left of it
		QString text() const;

	signals:
		void linkActivated(const QUrl& url);

	private:
		void place(QWidget* editor, const QRect& anchor, Side side);
		void fit(QWidget* editor);

		QTextBrowser* _browser = nullptr;
	};

	struct CompletionItem
	{
		QString label;
		QString detail;
		QString sortText;
		QString filterText;
		int kind = 0;
		bool isDeprecated = false;
		QJsonObject json;
		int score = 0;
	};

	class CompletionModel : public QAbstractListModel
	{
		Q_OBJECT

	public:
		using QAbstractListModel::QAbstractListModel;

		int rowCount(const QModelIndex& parent = QModelIndex()) const override { return parent.isValid() ? 0 : static_cast<int>(_items.size()); }
		QVariant data(const QModelIndex& index, int role) const override;
		void setItems(QList<CompletionItem> items);
		const QList<CompletionItem>& items() const { return _items; }
		void setJson(int row, const QJsonObject& json) { _items[row].json = json; }

		static constexpr int detailRole = Qt::UserRole;
		static constexpr int deprecatedRole = Qt::UserRole + 1;

	private:
		QList<CompletionItem> _items;
	};

	class CompletionPopup : public QFrame
	{
		Q_OBJECT

	public:
		CompletionPopup();

		void showItems(QWidget* editor, const QList<CompletionItem>& items, const QRect& anchor);
		const CompletionItem* current() const;
		int currentRow() const;
		CompletionModel* model() const { return _model; }
		void move(int rows, bool isPage);
		void select(int row);

	signals:
		void currentChanged();
		void accepted();

	private:
		QListView* _view = nullptr;
		CompletionModel* _model = nullptr;
	};
}
