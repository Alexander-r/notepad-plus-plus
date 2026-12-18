// The locator: one field to go to a file, a symbol of the document or of the project, or a line, over the top of the window.

#pragma once

#include <QFrame>
#include <QList>
#include <QPointer>

#include "Protocol.h"

class QLineEdit;
class QListWidget;

namespace lsp
{
	struct LocatorEntry
	{
		QString name;
		QString detail;
		int kind = 1; // SymbolKind
		Location location;
		bool hasRange = true; // a file is opened where it was left
	};

	class Locator : public QFrame
	{
		Q_OBJECT

	public:
		enum class Mode { files, documentSymbols, projectSymbols, types, functions, line };

		explicit Locator(QWidget* window);

		// The prefix chooses what is looked for: "." and ":" for symbols, as in Qt Creator
		void open(const QString& prefix);
		// What fits the text that is in the field now, the best first
		void setEntries(const QList<LocatorEntry>& entries);

		void refresh(); // looks again, if it is for symbols of the document that have come since

		static constexpr int maxEntries = 100;

	signals:
		void searched(lsp::Locator::Mode mode, const QString& text);
		void chosen(const lsp::LocatorEntry& entry);

	protected:
		bool eventFilter(QObject* watched, QEvent* event) override;

	private:
		void search();
		void accept();
		void fit();

		QLineEdit* _field = nullptr;
		QListWidget* _list = nullptr;
		QList<LocatorEntry> _entries;
		QPointer<QWidget> _lastFocus;
	};
}
