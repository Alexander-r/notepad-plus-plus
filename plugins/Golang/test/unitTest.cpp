// The parts of the plugin that need neither Notepad++ nor Go: what Go's programs write, the settings and the environment.

#include <QTemporaryDir>
#include <QTest>

#include "GoOutput.h"
#include "Settings.h"

using namespace golang;

class GolangUnitTest : public QObject
{
	Q_OBJECT

private slots:
	void places()
	{
		const QList<PlaceInText> places = placesIn(QStringLiteral("\t/home/a b/x.go:3 ./calc/calc.go:12:5: wrong, see main_test.go:7, 10:30 or v1.go"));
		QCOMPARE(places.size(), 3);
		QCOMPARE(places[1].path, QStringLiteral("./calc/calc.go"));
		QCOMPARE(places[1].line, 12);
		QCOMPARE(places[1].column, 5);
		QCOMPARE(places[2].path, QStringLiteral("main_test.go"));
		QCOMPARE(places[2].column, 0);
		const QString trace = QStringLiteral("\t/usr/lib/go/src/fmt/print.go:314 +0x1d");
		QCOMPARE(placesIn(trace).value(0).path, QStringLiteral("/usr/lib/go/src/fmt/print.go"));
		QCOMPARE(trace.mid(placesIn(trace)[0].start, placesIn(trace)[0].length), QStringLiteral("/usr/lib/go/src/fmt/print.go:314"));
	}

	void problems()
	{
		const QList<Problem> build = problemsIn(QStringLiteral("# example.com/a\ncalc/bad.go:2:14: declared and not used: x\ncalc/bad.go:2:29: too many return values\n\thave (number)\n\twant ()\n"
			"# example.com/a\n# [example.com/a]\nvet: calc/bad.go:2:29: too many return values\n\thave (number)\nno.txt:1:1: not Go's\n"), QStringLiteral("go build"));
		QCOMPARE(build.size(), 2);
		QCOMPARE(build[0].path, QStringLiteral("calc/bad.go"));
		QCOMPARE(build[0].column, 14);
		QCOMPARE(build[1].message, QStringLiteral("too many return values\nhave (number)\nwant ()"));
		const QList<Problem> lint = problemsIn(QStringLiteral("main.go:3:2: unused (unused)\n\tx := 1\n\t^\n"), QStringLiteral("golangci-lint"), false);
		QCOMPARE(lint.size(), 1);
		QCOMPARE(lint[0].message, QStringLiteral("unused (unused)"));
		QCOMPARE(problemsIn(QStringLiteral("    #1: main.go:12:5: main.main calls x.Y\n"), QString()).value(0).line, 12);
		QCOMPARE(problemsIn(QStringLiteral("go.mod:5: unknown directive: foo\n"), QString()).value(0).path, QStringLiteral("go.mod"));
		// As on Windows
		const Problem drive = problemsIn(QStringLiteral("C:\\work\\main.go:7:3: undefined: x\n"), QString()).value(0);
		QCOMPARE(drive.path, QStringLiteral("C:\\work\\main.go"));
		QCOMPARE(drive.line, 7);
		QCOMPARE(problemsIn(QStringLiteral(".\\main.go:7:3: undefined: x\n"), QString()).value(0).path, QStringLiteral(".\\main.go"));
	}

	void ansi()
	{
		AnsiText text;
		QList<StyledText> parts = text.parse(QStringLiteral("a\x1b[1;31mred\x1b[0m b\x1b[38;5;208mo\x1b[38;2;1;2;3mr\x1b[3"));
		QCOMPARE(parts.size(), 5);
		QCOMPARE(parts[1].text, QStringLiteral("red"));
		QCOMPARE(parts[1].color, 1);
		QVERIFY(parts[1].isBold);
		QCOMPARE(parts[2].color, -1);
		QCOMPARE(parts[3].color, 208);
		QCOMPARE(*parts[4].rgb, qRgb(1, 2, 3));
		parts = text.parse(QStringLiteral("2mgreen\x1b]0;title\x07 end\r\n"));
		QCOMPARE(parts.size(), 1);
		QCOMPARE(parts[0].color, 2);
		QCOMPARE(parts[0].text, QStringLiteral("green end\n"));
	}

	void testEvents()
	{
		const auto event = testEventOf(R"({"Time":"2026-12-18T14:13:46.2+03:00","Action":"fail","Package":"example.com/a","Test":"TestAdd/bad","Elapsed":0.5})");
		QVERIFY(event);
		QCOMPARE(event->action, TestEvent::Action::fail);
		QCOMPARE(event->test, QStringLiteral("TestAdd/bad"));
		QCOMPARE(event->seconds, 0.5);
		QCOMPARE(testEventOf(R"({"ImportPath":"example.com/a","Action":"build-output","Output":"# x\n"})")->package, QStringLiteral("example.com/a"));
		QVERIFY(!testEventOf("FAIL example.com/a"));
		QVERIFY(!testEventOf("{}"));
		const auto benchmark = benchmarkIn(QStringLiteral("BenchmarkAdd/big-32    \t1000000000\t         0.1962 ns/op\t       0 B/op\n"));
		QVERIFY(benchmark);
		QCOMPARE(benchmark->name, QStringLiteral("BenchmarkAdd/big"));
		QCOMPARE(benchmark->result, QStringLiteral("0.1962 ns/op, 0 B/op"));
		QCOMPARE(testPattern(QStringLiteral("TestA/b+c")), QStringLiteral("^TestA$/^b\\+c$"));
	}

	void runnables()
	{
		const QString test = QStringLiteral("package a\n\nfunc TestOne(t *testing.T) {\n\tx()\n}\n\nfunc Testing() {}\nfunc TestMain(m *testing.M) {\n}\nfunc BenchmarkÄ(b *testing.B) {}\nfunc Test(t *testing.T) {\n");
		const QList<Runnable> tests = runnablesIn(test, true);
		QCOMPARE(tests.size(), 3);
		QCOMPARE(tests[0].name, QStringLiteral("TestOne"));
		QCOMPARE(tests[0].line, 2);
		QCOMPARE(tests[0].endLine, 4);
		QVERIFY(tests[1].isBenchmark());
		QCOMPARE(tests[2].name, QStringLiteral("Test"));
		QCOMPARE(runnablesIn(QStringLiteral("// about\npackage main\nfunc main() {\n}\n"), false).value(0).line, 2);
		QVERIFY(runnablesIn(QStringLiteral("package other\nfunc main() {\n}\n"), false).isEmpty());
	}

	void coverage()
	{
		const Coverage coverage = coverageIn("mode: set\na/b/c.go:4.20,6.2 1 1\na/b/c.go:8.2,8.11 1 0\na/b/c.go:8.12,10.3 2 3\na/b/c.go:8.2,8.11 1 0\n");
		QCOMPARE(coverage.size(), 1);
		const FileCoverage file = coverage.first();
		QCOMPARE(file.blocks.size(), 3);
		QCOMPARE(file.statements(), 4);
		QCOMPARE(file.covered(), 3);
		const QMap<int, FileCoverage::Line> lines = file.lines();
		QCOMPARE(lines.value(5), FileCoverage::Line::covered);
		QVERIFY(!lines.contains(6)); // the closing brace
		QCOMPARE(lines.value(8), FileCoverage::Line::partial);
	}

	void profile()
	{
		const Profile profile = profileIn(QStringLiteral("PeriodType: cpu nanoseconds\nPeriod: 10000000\nSamples:\nsamples/count cpu/nanoseconds[dflt]\n"
			"         21  210000000: 1 2 3 \n                bytes:[2048]\n          1   10000000: 4 2 3 \nLocations\n"
			"     1: 0x543b87 M=1 example.com/a.add /w/a.go:18:0 s=16\n             example.com/a.(*T).Sum[go.shape.int] /w/a.go:30:0 s=16\n"
			"     2: 0x4e2b0f M=1 main.main /w/main.go:219:0 s=197\n     3: 0x4e33bd M=1 runtime.main /go/proc.go:357:0 s=331\n     4: 0x543b8e M=1 example.com/a.add /w/a.go:19:0 s=16\n"
			"Mappings\n1: 0x400000/0x555000/0x0 /tmp/x  [FN]\n"));
		QCOMPARE(profile.types, QStringList({ QStringLiteral("samples/count"), QStringLiteral("cpu/nanoseconds") }));
		QCOMPARE(profile.samples.size(), 2);
		QCOMPARE(profile.samples[0].frames.size(), 4); // with the one that was inlined
		QCOMPARE(totalOf(profile, 1), 220000000);
		const QList<FunctionCost> costs = costsOf(profile, 1);
		QCOMPARE(costs[0].function, QStringLiteral("example.com/a.add"));
		QCOMPARE(costs[0].flat, 220000000);
		QCOMPARE(costs[0].line, 18);
		const auto sum = std::find_if(costs.cbegin(), costs.cend(), [](const FunctionCost& cost) { return cost.function == u"example.com/a.(*T).Sum[go.shape.int]"; });
		QVERIFY(sum != costs.cend());
		QCOMPARE(sum->cumulative, 210000000);
		QCOMPARE(sum->flat, 0);
		QCOMPARE(formatValue(220000000, QStringLiteral("cpu/nanoseconds")), QStringLiteral("220 ms"));
		QCOMPARE(formatValue(0, QStringLiteral("alloc_space/bytes")), QStringLiteral("0 B"));
		QCOMPARE(formatValue(1536, QStringLiteral("alloc_space/bytes")), QStringLiteral("1.50 KB"));
	}

	void foldersElsewhere()
	{
		const QStringList files{ QStringLiteral("main.go"), QStringLiteral("calc/calc.go"), QStringLiteral("cmd/x/main.go") };
		const QString here = QStringLiteral("/home/me/sample");
		const FolderPairs pairs = matchFolders({ QStringLiteral("/usr/local/go/src/runtime/proc.go"), QStringLiteral("/usr/local/go/src/fmt/print.go"), QStringLiteral("/build/app/main.go"),
			QStringLiteral("/build/app/calc/calc.go"), QStringLiteral("/go/pkg/mod/example.com/other@v1.2.0/main.go"), QStringLiteral("<autogenerated>") }, files, here, QStringLiteral("/usr/lib/go"), QStringLiteral("/home/me/go/pkg/mod"));
		QCOMPARE(pathHere(QStringLiteral("/build/app/calc/calc.go"), pairs), here + QStringLiteral("/calc/calc.go"));
		QCOMPARE(pathThere(here + QStringLiteral("/main.go"), pairs), QStringLiteral("/build/app/main.go"));
		QCOMPARE(pathHere(QStringLiteral("/usr/local/go/src/fmt/print.go"), pairs), QStringLiteral("/usr/lib/go/src/fmt/print.go"));
		QCOMPARE(pathHere(QStringLiteral("/go/pkg/mod/example.com/other@v1.2.0/main.go"), pairs), QStringLiteral("/home/me/go/pkg/mod/example.com/other@v1.2.0/main.go"));
		QCOMPARE(pathHere(QStringLiteral("/build/application/main.go"), pairs), QStringLiteral("/build/application/main.go")); // another folder
		// Built with -trimpath
		const FolderPairs trimmed = matchFolders({ QStringLiteral("example.com/sample/main.go"), QStringLiteral("example.com/sample/calc/calc.go"), QStringLiteral("runtime/proc.go") }, files, here, QString(), QString());
		QCOMPARE(pathThere(here + QStringLiteral("/calc/calc.go"), trimmed), QStringLiteral("example.com/sample/calc/calc.go"));
		QVERIFY(matchFolders({ QStringLiteral("/x/other.go") }, files, here, QString(), QString()).isEmpty());
	}

	void arguments()
	{
		QCOMPARE(splitArguments(QStringLiteral("-a 'b c' \"d \\\"e\" f\\ g '' -ldflags=\"-X main.v=1\"")),
			QStringList({ QStringLiteral("-a"), QStringLiteral("b c"), QStringLiteral("d \"e"), QStringLiteral("f g"), QString(), QStringLiteral("-ldflags=-X main.v=1") }));
		QCOMPARE(moduleNameIn(QStringLiteral("// a\nmodule \"example.com/a\"\n\ngo 1.27\n")), QStringLiteral("example.com/a"));
	}

	void environment()
	{
		QTemporaryDir folder;
		QFile file(folder.filePath(QStringLiteral(".env")));
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("# comment\nexport ONE=1\nTWO = \"a b\" # why\nTHREE='$ONE' \nFOUR=x # y\nNOT A LINE\n");
		file.close();
		Project project;
		project.folder = folder.path();
		project.environment = { { QStringLiteral("GOPATH"), QStringLiteral("$HOME/other") }, { QStringLiteral("PATH"), QStringLiteral("$PATH:${GOPATH}/bin") }, { QStringLiteral("PRICE"), QStringLiteral("5$$") } };
		Configuration configuration;
		configuration.environmentFile = QStringLiteral(".env");
		configuration.environment = { { QStringLiteral("FOUR"), QStringLiteral("$TWO!") } };
		QProcessEnvironment base;
		base.insert(QStringLiteral("HOME"), QStringLiteral("/h"));
		base.insert(QStringLiteral("PATH"), QStringLiteral("/bin"));
		const QProcessEnvironment common = environmentOf(base, project);
		QCOMPARE(common.value(QStringLiteral("GOPATH")), QStringLiteral("/h/other"));
		QCOMPARE(common.value(QStringLiteral("PATH")), QStringLiteral("/bin:/h/other/bin"));
		QCOMPARE(common.value(QStringLiteral("PRICE")), QStringLiteral("5$"));
		QVERIFY(!common.contains(QStringLiteral("ONE")));
		const QProcessEnvironment own = environmentOf(base, project, &configuration);
		QCOMPARE(own.value(QStringLiteral("ONE")), QStringLiteral("1"));
		QCOMPARE(own.value(QStringLiteral("TWO")), QStringLiteral("a b"));
		QCOMPARE(own.value(QStringLiteral("FOUR")), QStringLiteral("a b!"));
	}

	void settings()
	{
		QTemporaryDir folder;
		const QString path = folder.filePath(QStringLiteral("Golang.json"));
		Settings settings;
		settings.delve = QStringLiteral("/opt/dlv");
		settings.savesBeforeRun = false;
		Project& project = settings.projects[QStringLiteral("/p")];
		project.folder = QStringLiteral("/p");
		project.environment = { { QStringLiteral("B"), QStringLiteral("1=2") }, { QStringLiteral("A"), QString() } };
		project.watches = { QStringLiteral("x.y") };
		project.breakpoints = { { QStringLiteral("/p/a.go"), 7, false, QStringLiteral("i > 1"), QStringLiteral("> 2"), QStringLiteral("{i}") } };
		Configuration configuration;
		configuration.name = QStringLiteral("one");
		configuration.target = QStringLiteral("./cmd/one");
		configuration.isRace = true;
		Configuration remote;
		remote.name = QStringLiteral("far");
		remote.remote = QStringLiteral("host:1");
		remote.ssh = QStringLiteral("me@host");
		remote.isEndingRemote = true;
		project.configurations = { configuration, remote };
		QVERIFY(settings.save(path));
		Settings read;
		read.load(path);
		QCOMPARE(read.delve, settings.delve);
		QVERIFY(!read.savesBeforeRun);
		const Project again = read.projects.value(QStringLiteral("/p"));
		QCOMPARE(again.environment, project.environment);
		QCOMPARE(again.watches, project.watches);
		QCOMPARE(again.breakpoints.size(), 1);
		QCOMPARE(again.breakpoints[0].line, 7);
		QVERIFY(!again.breakpoints[0].isEnabled);
		QCOMPARE(again.breakpoints[0].logMessage, QStringLiteral("{i}"));
		QVERIFY(again.configuration(QStringLiteral("one"))->isRace);
		QVERIFY(!again.configuration(QStringLiteral("one"))->isRemote());
		QCOMPARE(again.configuration(QStringLiteral("far"))->remote, QStringLiteral("host:1"));
		QCOMPARE(again.configuration(QStringLiteral("far"))->ssh, QStringLiteral("me@host"));
		QVERIFY(again.configuration(QStringLiteral("far"))->isEndingRemote);
		QVERIFY(!again.configuration(QStringLiteral("two")));
	}

	void breakpointsMove()
	{
		const QString path = QStringLiteral("/a.go");
		const auto lines = [&path](std::initializer_list<int> all)
		{
			QList<Breakpoint> breakpoints;
			for (const int line : all)
				breakpoints.append({ path, line, true, QString(), QString(), QString() });
			return breakpoints;
		};
		const auto linesOf = [](const QList<Breakpoint>& breakpoints)
		{
			QList<int> all;
			for (const Breakpoint& breakpoint : breakpoints)
				all.append(breakpoint.line);
			return all;
		};
		QCOMPARE(linesOf(movedBreakpoints(lines({ 3, 5, 9 }), path, 5, 2, true)), QList({ 3, 7, 11 })); // put in over the line
		QCOMPARE(linesOf(movedBreakpoints(lines({ 3, 5, 9 }), path, 5, 2, false)), QList({ 3, 5, 11 })); // Enter within the line
		QCOMPARE(linesOf(movedBreakpoints(lines({ 3, 5, 6, 9 }), path, 5, -2, true)), QList({ 3, 7 })); // lines 5 and 6 removed
		QCOMPARE(linesOf(movedBreakpoints(lines({ 5, 6, 9 }), path, 5, -1, false)), QList({ 5, 8 })); // the next line joined to it
		QCOMPARE(linesOf(movedBreakpoints(lines({ 3 }), QStringLiteral("/b.go"), 1, 5, true)), QList({ 3 }));
	}
};

QTEST_GUILESS_MAIN(GolangUnitTest)
#include "unitTest.moc"
