// The parts of the plugin that do not need Notepad++: finding the differences, encodings, and what Git answers.

#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QStringEncoder>
#include <QTest>

#include "Diff.h"
#include "Git.h"
#include "Text.h"

using namespace changes;

class ChangeMarksUnitTest : public QObject
{
	Q_OBJECT

private:
	static QList<Hunk> compare(const QByteArray& before, const QByteArray& after) { return differences(linesOf(before), linesOf(after)); }

	// The new text, made from the old one and the differences
	static bool isRight(const QByteArray& before, const QByteArray& after, const QList<Hunk>& hunks)
	{
		const QList<QByteArrayView> oldLines = linesOf(before);
		const QList<QByteArrayView> newLines = linesOf(after);
		QList<QByteArrayView> made;
		qsizetype at = 0;
		for (const Hunk& hunk : hunks)
		{
			if (hunk.oldStart < at)
				return false;
			made += oldLines.mid(at, hunk.oldStart - at);
			if (made.size() != hunk.start)
				return false;
			made += newLines.mid(hunk.start, hunk.count);
			at = hunk.oldStart + hunk.oldCount;
		}
		made += oldLines.mid(at);
		return made == newLines;
	}

private slots:
	void lines()
	{
		QCOMPARE(linesOf("a\r\nb\nc\rd"), QList<QByteArrayView>({ "a", "b", "c", "d" }));
		QCOMPARE(linesOf("a\n"), QList<QByteArrayView>({ "a", "" }));
		QCOMPARE(linesOf("").size(), 1);
		QVERIFY(compare("a\r\nb\r\n", "a\nb\n").isEmpty());
	}

	void hunks()
	{
		QCOMPARE(compare("a\nb\nc\n", "a\nnew\nb\nc\n"), QList<Hunk>({ { 1, 1, 1, 0 } }));
		QCOMPARE(compare("a\nb\nc\n", "a\nB\nc\n"), QList<Hunk>({ { 1, 1, 1, 1 } }));
		QCOMPARE(compare("a\nb\nc\n", "a\nc\n"), QList<Hunk>({ { 1, 0, 1, 1 } }));
		QCOMPARE(compare("a\nb\nc", "a\nb"), QList<Hunk>({ { 2, 0, 2, 1 } }));
		QCOMPARE(compare("a\nb\nc\nd\ne\n", "A\nb\nc\nd\ne\nf\n"), QList<Hunk>({ { 0, 1, 0, 1 }, { 5, 1, 5, 0 } }));
		QCOMPARE(compare("", "a\nb\n").size(), 1);
	}

	void anyTexts()
	{
		QRandomGenerator random(7);
		for (int round = 0; round < 3000; ++round)
		{
			const auto text = [&random]()
			{
				QByteArray text;
				const int count = random.bounded(30);
				for (int i = 0; i < count; ++i)
					text += QByteArray(1, static_cast<char>('a' + random.bounded(5))) + (i + 1 < count ? "\n" : "");
				return text;
			};
			const QByteArray before = text();
			const QByteArray after = text();
			QVERIFY2(isRight(before, after, compare(before, after)), (before + "\n--\n" + after).constData());
		}
	}

	// Too different for the shortest way, but not all changed, and soon enough for typing
	void largeTexts()
	{
		QByteArray before;
		QByteArray after;
		for (int i = 0; i < 60000; ++i)
		{
			before += "line " + QByteArray::number(i) + "\n\n";
			after += (i % 10 == 0 ? "other " : "line ") + QByteArray::number(i) + "\n\n";
		}
		QElapsedTimer timer;
		timer.start();
		const QList<Hunk> hunks = compare(before, after);
		const qint64 elapsed = timer.elapsed();
		QVERIFY(isRight(before, after, hunks));
		QCOMPARE(hunks.size(), 6000);
		QVERIFY2(elapsed < 1000, qPrintable(QString::number(elapsed)));
	}

	void answers()
	{
		QCOMPARE(contentIn("422c blob 4\na\nb\n\n8ba3 blob 2\nn\n\n"), QByteArray("a\nb\n"));
		QCOMPARE(contentIn("HEAD:./a b.txt missing\n8ba3 blob 2\nn\n\n"), QByteArray("n\n"));
		QVERIFY(!contentIn("HEAD:./x missing\n:./x missing\n"));
		QVERIFY(!contentIn("8ba3 tree 3\nabc\n:./x missing\n")); // a submodule or folder
		QVERIFY(!contentIn(""));
	}

	void encodings()
	{
		QCOMPARE(editorText("\xEF\xBB\xBFtext", true, {}, {}), QByteArray("text"));
		QCOMPARE(editorText("\xC3\xA4", true, {}, {}), QByteArray("\xC3\xA4"));
		QCOMPARE(editorText("\xE4", false, {}, {}), QByteArray("\xE4")); // an editor with the bytes of the file
		QCOMPARE(editorText(QByteArray("\xFF\xFE" "a\0", 4), true, {}, {}), QByteArray("a"));
		if (!QStringDecoder("windows-1251").isValid())
			QSKIP("Qt has no other encodings here");
		// "дом" in the editor for E4 EE EC on the disk, so "мод" was EC EE E4
		QCOMPARE(editorText("\xEC\xEE\xE4", true, "\xE4\xEE\xEC", QString(QStringLiteral("дом")).toUtf8()), QString(QStringLiteral("мод")).toUtf8());
		QVERIFY(!editorText("\xEC\xEE\xE4", true, "\xE4\xEE\xEC", "other"));
	}
};

QTEST_GUILESS_MAIN(ChangeMarksUnitTest)
#include "unitTest.moc"
