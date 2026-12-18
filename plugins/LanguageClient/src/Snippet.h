// The snippets of completion items: text with numbered stops that the caret goes through with Tab.

#pragma once

#include <QList>
#include <QString>

namespace lsp
{
	struct SnippetStop
	{
		int number = 0; // 0 is where the caret ends
		qsizetype start = 0;
		qsizetype length = 0;
	};

	struct Snippet
	{
		QString text;
		QList<SnippetStop> stops; // in the order that the caret takes, with one number once
	};

	Snippet parseSnippet(const QString& source);
}
