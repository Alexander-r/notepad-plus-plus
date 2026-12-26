// The Function List parsers against the samples in PowerEditor/Test/FunctionList. Each one runs the application with
// -export=functionList, which writes what the panel would show to a file next to the document, and quits.
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

class FunctionListTest : public QObject
{
	Q_OBJECT

private:
	QTemporaryDir _home;

	static QByteArray normalized(QByteArray text)
	{
		if (text.startsWith("\xEF\xBB\xBF"))
			text.remove(0, 3);
		text.replace("\r\n", "\n");
		text.replace("\\r\\n", "\\n"); // inside the names, which depends on the sample's line endings
		return text.trimmed();
	}

	static QByteArray readAll(const QString& path)
	{
		QFile file(path);
		return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
	}

	// Runs the application on a document with the settings of a home folder, and gives what it exports
	static QByteArray exportedFunctions(const QTemporaryDir& home, const QStringList& arguments, const QString& document)
	{
		QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
		environment.insert(QStringLiteral("HOME"), home.path());
		environment.insert(QStringLiteral("XDG_CONFIG_HOME"), home.filePath(QStringLiteral(".config")));
		environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));

		QProcess application;
		application.setProcessEnvironment(environment);
		application.setProcessChannelMode(QProcess::MergedChannels);
		application.start(QStringLiteral(NPP_APPLICATION), QStringList{ QStringLiteral("-export=functionList") } + arguments + QStringList{ document });
		if (!application.waitForFinished(30000) || application.exitStatus() != QProcess::NormalExit)
			return {}; // still running, which ends with the process object, or crashed
		return readAll(document + QStringLiteral(".result.json"));
	}

	static bool writeFile(const QString& path, const QByteArray& content)
	{
		QFile file(path);
		return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
	}

private slots:
	void initTestCase()
	{
		// Two more parsers, for the samples of a user defined language
		const QDir target(_home.filePath(QStringLiteral(".config/notepad++/functionList")));
		QVERIFY(target.mkpath(QStringLiteral(".")));
		const QDir source(QStringLiteral(NPP_FUNCTIONLIST_TESTFILES_DIR));
		const QStringList files = source.entryList(QDir::Files);
		for (const QString& name : files)
			QVERIFY(QFile::copy(source.filePath(name), target.filePath(name)));
	}

	void parser_data()
	{
		QTest::addColumn<QString>("sample");
		QTest::addColumn<QString>("language");
		QTest::addColumn<bool>("isCrlf");

		const QDir root(QStringLiteral(NPP_FUNCTIONLIST_DIR));
		const QStringList languages = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
		for (const QString& language : languages)
		{
			const QDir languageDir(root.filePath(language));
			if (languageDir.exists(QStringLiteral("unitTest")))
			{
				QTest::newRow(qPrintable(language)) << languageDir.path() << language << false;
				QTest::newRow(qPrintable(language + QStringLiteral(" crlf"))) << languageDir.path() << language << true;
			}

			const QStringList variants = languageDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
			for (const QString& variant : variants)
			{
				if (QDir(languageDir.filePath(variant)).exists(QStringLiteral("unitTest")))
				{
					const QString name = language + QLatin1Char('-') + variant;
					QTest::newRow(qPrintable(name)) << languageDir.filePath(variant) << language << false;
					QTest::newRow(qPrintable(name + QStringLiteral(" crlf"))) << languageDir.filePath(variant) << language << true;
				}
			}
		}
	}

	void parser()
	{
		QFETCH(QString, sample);
		QFETCH(QString, language);
		QFETCH(bool, isCrlf);

		// The result goes next to the document, so that is a copy. Upstream runs these with the CRLF of a Windows checkout.
		QTemporaryDir work;
		QVERIFY(work.isValid());
		const QString document = work.filePath(QStringLiteral("unitTest"));
		QByteArray text = readAll(QDir(sample).filePath(QStringLiteral("unitTest")));
		text.replace("\r\n", "\n");
		if (isCrlf)
			text.replace("\n", "\r\n");
		QVERIFY(writeFile(document, text));

		const QString languageArgument = language.startsWith(QStringLiteral("udl-"))
			? QStringLiteral("-udl=") + language.mid(4)
			: QStringLiteral("-l") + language;

		const QByteArray result = exportedFunctions(_home, { languageArgument }, document);
		QVERIFY2(!result.isEmpty(), qPrintable(sample));

		const QByteArray expected = normalized(readAll(QDir(sample).filePath(QStringLiteral("unitTest.expected.result"))));
		const QByteArray generated = normalized(result);
		QVERIFY(!expected.isEmpty());
		if (generated != expected)
			qWarning("Generated for %s:\n%s", qPrintable(sample), generated.left(600).constData());
		QCOMPARE(generated, expected);
	}

	// A parser of the user with an empty expression for its classes searched for them forever
	void emptyClassExpression()
	{
		QTemporaryDir home;
		QVERIFY(home.isValid());
		const QString parsers = home.filePath(QStringLiteral(".config/notepad++/functionList"));
		QVERIFY(QDir().mkpath(parsers));
		QVERIFY(writeFile(parsers + QStringLiteral("/java.xml"), "<NotepadPlus><functionList><parser id=\"java\" displayName=\"Java\">"
			"<classRange mainExpr=\"\"><function mainExpr=\"\\w+\\(\" /></classRange>"
			"<function mainExpr=\"\\w+\\(\"><functionName><nameExpr expr=\"\\w+\" /></functionName></function>"
			"</parser></functionList></NotepadPlus>"));
		const QString document = home.filePath(QStringLiteral("Sample.java"));
		QVERIFY(writeFile(document, "class Sample {\n\tvoid work() {\n\t}\n}\n"));

		// The functions outside of classes are still found
		const QByteArray result = exportedFunctions(home, { QStringLiteral("-ljava") }, document);
		QVERIFY2(result.contains("\"work\""), result.constData());
	}

	// A speed that is not a number, or too large for one, ended the program
	void badGhostTypingSpeed_data()
	{
		QTest::addColumn<QString>("argument");
		QTest::newRow("not a number") << QStringLiteral("-qSpeedfast");
		QTest::newRow("too large") << QStringLiteral("-qSpeed99999999999999999999");
	}

	void badGhostTypingSpeed()
	{
		QFETCH(QString, argument);
		QTemporaryDir home;
		QVERIFY(home.isValid());
		const QString document = home.filePath(QStringLiteral("sample.cpp"));
		QVERIFY(writeFile(document, "int main()\n{\n}\n"));
		const QByteArray result = exportedFunctions(home, { argument, QStringLiteral("-lcpp") }, document);
		QVERIFY2(result.contains("\"main\""), result.constData());
	}
};

QTEST_GUILESS_MAIN(FunctionListTest)
#include "functionListTest.moc"
