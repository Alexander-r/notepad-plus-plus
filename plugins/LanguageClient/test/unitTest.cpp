// The parts of the Language Client that need no editor: texts and positions, snippets, globs, and the framing.

#include <QDir>
#include <QJsonArray>
#include <QRegularExpression>
#include <QTest>

#include "DocumentText.h"
#include "Protocol.h"
#include "Settings.h"
#include "Snippet.h"

using namespace lsp;

class UnitTest : public QObject
{
	Q_OBJECT

private slots:
	void positions()
	{
		// a, e acute (2 bytes), a face (4 bytes, 2 UTF-16 units), b
		const DocumentText text("x\r\na\xc3\xa9\xf0\x9f\x98\x80" "b\ry\n");
		QCOMPARE(text.lineCount(), 4);
		QCOMPARE(text.line(1), QStringLiteral("a\u00e9\U0001f600b"));
		const qsizetype b = text.bytes().indexOf('b');
		QCOMPARE(text.position(b, PositionEncoding::utf8), (Position{ 1, 7 }));
		QCOMPARE(text.position(b, PositionEncoding::utf16), (Position{ 1, 4 }));
		QCOMPARE(text.position(b, PositionEncoding::utf32), (Position{ 1, 3 }));
		for (const PositionEncoding encoding : { PositionEncoding::utf8, PositionEncoding::utf16, PositionEncoding::utf32 })
			QCOMPARE(text.offset(text.position(b, encoding), encoding), b);
		// Past the end of a line or of the document is its end
		QCOMPARE(text.offset({ 0, 99 }, PositionEncoding::utf16), 1);
		QCOMPARE(text.offset({ 99, 0 }, PositionEncoding::utf16), text.bytes().size());

		// An ANSI document, whose bytes are characters
		const DocumentText ansi("\xe9" "b", false);
		QCOMPARE(ansi.text(), QStringLiteral("\u00e9b"));
		QCOMPARE(ansi.position(1, PositionEncoding::utf8), (Position{ 0, 2 }));
		QCOMPARE(ansi.position(1, PositionEncoding::utf16), (Position{ 0, 1 }));
		QCOMPARE(ansi.encoded(QStringLiteral("\u00e9")), QByteArray("\xe9"));
	}

	void changes()
	{
		const auto change = [](const char* from, const char* to) { return DocumentText(from).changeTo(DocumentText(to)); };
		QVERIFY(!change("same", "same"));
		const auto inserted = change("ab", "aXb");
		QCOMPARE(inserted->start, 1);
		QCOMPARE(inserted->end, 1);
		QCOMPARE(inserted->text, QByteArray("X"));
		// Neither inside a character, whose first bytes are alike, nor between CR and LF
		const auto face = change("\xf0\x9f\x98\x80", "\xf0\x9f\x98\x81");
		QCOMPARE(face->start, 0);
		QCOMPARE(face->text, QByteArray("\xf0\x9f\x98\x81"));
		const auto lineEnd = change("a\rb", "a\r\nb");
		QCOMPARE(lineEnd->start, 1);
		QCOMPARE(lineEnd->text, QByteArray("\r\n"));
	}

	void edits()
	{
		const DocumentText text("one\r\ntwo\r\n");
		const QList<TextEdit> edits{ { { { 1, 0 }, { 1, 3 } }, QStringLiteral("2\n3") }, { { { 0, 0 }, { 0, 0 } }, QStringLiteral("a") }, { { { 0, 0 }, { 0, 0 } }, QStringLiteral("b") } };
		QCOMPARE(text.withEdits(text.offsetEdits(edits, PositionEncoding::utf16)), QByteArray("abone\r\n2\r\n3\r\n"));
		// A server that sends the whole text back only changes what differs
		const QList<OffsetEdit> whole = text.offsetEdits({ { { { 0, 0 }, { 9, 0 } }, QStringLiteral("one\ntoo\n") } }, PositionEncoding::utf16);
		QCOMPARE(whole.size(), 1);
		QCOMPARE(whole[0].start, 6);
		QCOMPARE(whole[0].text, QByteArray("o"));
	}

	void snippets()
	{
		const Snippet call = parseSnippet(QStringLiteral("f(${2:b}, ${1:a${3:n}}) \\$x\\} $0 $1"));
		QCOMPARE(call.text, QStringLiteral("f(b, an) $x}  "));
		QCOMPARE(call.stops.size(), 4);
		const QList<int> numbers{ call.stops[0].number, call.stops[1].number, call.stops[2].number, call.stops[3].number };
		QCOMPARE(numbers, QList<int>({ 1, 2, 3, 0 }));
		QCOMPARE(call.text.mid(call.stops[0].start, call.stops[0].length), QStringLiteral("an"));
		QCOMPARE(parseSnippet(QStringLiteral("${1|yes,no|}")).text, QStringLiteral("yes"));
		QCOMPARE(parseSnippet(QStringLiteral("${NAME:other} $5x ${TM/(.*)/${1:/upcase}/}.")).text, QStringLiteral("other x /}."));
		for (const QString& odd : { QStringLiteral("$"), QStringLiteral("${"), QStringLiteral("${1"), QStringLiteral("${1:"), QStringLiteral("${1|"), QStringLiteral("\\"), QStringLiteral("a$ b") })
			parseSnippet(odd); // ends
		QCOMPARE(parseSnippet(QStringLiteral("cost: 5$ each")).text, QStringLiteral("cost: 5$ each"));
	}

	void globs()
	{
		const auto fits = [](const QString& glob, const QString& path) { return QRegularExpression(globToRegularExpression(glob)).match(path).hasMatch(); };
		QVERIFY(fits(QStringLiteral("*.{c,h}"), QStringLiteral("/a/b.h")));
		QVERIFY(!fits(QStringLiteral("*.{c,h}"), QStringLiteral("/a/b.hpp")));
		QVERIFY(!fits(QStringLiteral("*.c"), QStringLiteral("/a/bxc")));
		QVERIFY(fits(QStringLiteral("**/*.go"), QStringLiteral("/a/b/c.go")));
		QVERIFY(fits(QStringLiteral("a/**/c.go"), QStringLiteral("/x/a/c.go")));
		QVERIFY(fits(QStringLiteral("go.mod"), QStringLiteral("/x/go.mod")));
		QVERIFY(!fits(QStringLiteral("go.mod"), QStringLiteral("/x/cargo.mod")));
		QVERIFY(fits(QStringLiteral("f[0-9].c"), QStringLiteral("f7.c")));
		QVERIFY(!fits(QStringLiteral("f[!0-9].c"), QStringLiteral("f7.c")));
		QVERIFY(fits(QStringLiteral("*.c++"), QStringLiteral("a.c++")));
		for (const ServerConfig& server : Settings::defaultServers())
		{
			for (const QString& pattern : server.patterns)
				QVERIFY(QRegularExpression(globToRegularExpression(pattern)).isValid());
		}
		QVERIFY(Settings::defaultServers()[0].matchesName(QStringLiteral("/x/a.hpp")));
		QVERIFY(Settings::defaultServers()[1].matchesName(QStringLiteral("/x/go.work")));
	}

	void fuzzy()
	{
		QVERIFY(fuzzyScore(u"", u"any") == 0);
		QVERIFY(fuzzyScore(u"xyz", u"any") < 0);
		QVERIFY(fuzzyScore(u"val", u"value") > fuzzyScore(u"val", u"interval"));
		QVERIFY(fuzzyScore(u"gp", u"getPath") > fuzzyScore(u"gp", u"grasps"));
		QVERIFY(fuzzyScore(u"ab", u"aXbAb") > 0);
		QVERIFY(fuzzyScore(u"tot", u"toTot") > 0);
	}

	void framing()
	{
		const QByteArray message = framed({ { QStringLiteral("text"), QStringLiteral("\u00e9") } });
		MessageReader reader;
		const QByteArray all = "noise\n" + message + "content-length: 3\r\n\r\n{x}" + message;
		int count = 0;
		for (const char byte : all) // however it is cut
		{
			reader.append(QByteArray(1, byte));
			while (const auto read = reader.next())
			{
				QCOMPARE((*read)[u"text"].toString(), QStringLiteral("\u00e9"));
				++count;
			}
		}
		QCOMPARE(count, 2); // what is no JSON is left out
	}

	void uris()
	{
		const QString path = QStringLiteral("/a b/c#d%\u00e9/e+f.cpp");
		QCOMPARE(pathFromUri(uriFromPath(path)), path);
		QCOMPARE(pathFromUri(QStringLiteral("file:///a%20b/c%2B%2b.h")), QStringLiteral("/a b/c++.h"));
		QCOMPARE(pathFromUri(QStringLiteral("jdt://contents/x")), QString());
		QVERIFY(isFilePath(QDir::tempPath()));
		QVERIFY(!isFilePath(QStringLiteral("new 1")));
		QVERIFY(!isFilePath(QStringLiteral(":a name")));
#ifdef Q_OS_WIN
		QCOMPARE(pathFromUri(QStringLiteral("file:///c%3A/a/b.h")), QStringLiteral("C:/a/b.h"));
		QCOMPARE(pathFromSystem(QStringLiteral("c:\\a\\b.h")), QStringLiteral("C:/a/b.h"));
#endif
	}
};

QTEST_GUILESS_MAIN(UnitTest)
#include "unitTest.moc"
