// What Go's programs write, as data: places in files, problems, tests, coverage and profiles. Nothing here needs Notepad++.

#pragma once

#include <QByteArray>
#include <QColor>
#include <QHash>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <optional>

namespace golang
{
	// A place in a file as Go names it, "calc/calc.go:12:5". Counted from 1, with 0 for what is not told.
	struct Place
	{
		QString path;
		int line = 0;
		int column = 0;
		bool isValid() const { return !path.isEmpty(); }
		bool operator==(const Place&) const = default;
	};

	struct PlaceInText : Place
	{
		qsizetype start = 0; // in the line of text
		qsizetype length = 0;
	};
	QList<PlaceInText> placesIn(const QString& line);

	// Paths have slashes and a capital drive letter in the whole plugin, on Windows too, where Notepad++ and Go have
	// backslashes
	QString pathFromSystem(const QString& path);

	// The file that a tool means, which names it from the folder that it ran in or from its package's
	QString resolvePath(const QString& path, const QStringList& folders);

	struct Problem : Place
	{
		QString message;
		QString tool;
	};
	// From lines such as "main.go:3:5: message". Lines that go on with a tab belong to the message, if the tool writes them so.
	QList<Problem> problemsIn(const QString& output, const QString& tool, bool hasContinuations = true);

	// ---- Text with the colours of a terminal ----

	struct StyledText
	{
		QString text;
		int color = -1; // 0 to 15 of the terminal's, or 16 to 255
		std::optional<QRgb> rgb;
		bool isBold = false;
	};

	class AnsiText
	{
	public:
		QList<StyledText> parse(const QString& text); // keeps an unfinished sequence for the next call

	private:
		void apply(const QString& parameters);
		QString _rest;
		StyledText _style;
	};

	// ---- Tests ----

	struct TestEvent
	{
		enum class Action { other, run, output, pass, fail, skip, buildOutput, buildFail };
		Action action = Action::other;
		QString package;
		QString test; // empty for the package itself
		QString output;
		double seconds = 0;
		bool isFrame = false; // "=== RUN" and such
	};
	std::optional<TestEvent> testEventOf(const QByteArray& line); // none for a line that is not one

	struct BenchmarkResult
	{
		QString name; // without the number of processors
		QString result;
	};
	std::optional<BenchmarkResult> benchmarkIn(const QString& line);

	// The functions of a file that can be run: main, tests, benchmarks, fuzz tests and examples
	struct Runnable
	{
		QString name;
		int line = 0; // counted from 0
		int endLine = 0;
		bool isMain() const { return name == u"main"; }
		bool isBenchmark() const { return name.startsWith(u"Benchmark"); }
	};
	QList<Runnable> runnablesIn(const QString& text, bool isTestFile);
	QString packageNameIn(const QString& text);
	// A pattern for go test -run that has only this test, also for a subtest "TestA/b"
	QString testPattern(const QString& test);

	// ---- Coverage ----

	struct CoverageBlock
	{
		int startLine = 0;
		int startColumn = 0;
		int endLine = 0;
		int endColumn = 0;
		int statements = 0;
		quint64 count = 0;
	};

	struct FileCoverage
	{
		QList<CoverageBlock> blocks;
		int statements() const;
		int covered() const;
		enum class Line { covered, uncovered, partial };
		QMap<int, Line> lines() const; // counted from 1
	};
	using Coverage = QMap<QString, FileCoverage>; // by the file's name in its package's import path
	Coverage coverageIn(const QByteArray& profile);

	// ---- Profiles, from go tool pprof -raw ----

	struct ProfileFrame
	{
		QString function;
		QString file;
		int line = 0;
	};

	struct ProfileSample
	{
		QList<qint64> values; // one for each type
		QList<int> frames; // into Profile::frames, the innermost first
	};

	struct Profile
	{
		QStringList types; // "cpu/nanoseconds"
		QList<ProfileFrame> frames;
		QList<ProfileSample> samples;
	};
	Profile profileIn(const QString& raw);
	QString formatValue(double value, const QString& type); // in the type's unit, "1.25 s" or "3.1 MB"

	struct FunctionCost
	{
		QString function;
		QString file;
		int line = 0; // where most of it is
		qint64 flat = 0;
		qint64 cumulative = 0;
	};
	QList<FunctionCost> costsOf(const Profile& profile, int type);
	qint64 totalOf(const Profile& profile, int type);

	// ---- Another machine ----

	// Pairs of folders, there and here, that are the same: the project's, Go's own and that of modules. From the sources that
	// Delve names there, and the project's files from its folder. With -trimpath they begin with the module's name instead.
	using FolderPairs = QList<std::pair<QString, QString>>;
	FolderPairs matchFolders(const QStringList& sourcesThere, const QStringList& projectFiles, const QString& projectFolder, const QString& goRoot, const QString& moduleCache);
	QString pathHere(const QString& there, const FolderPairs& pairs);
	QString pathThere(const QString& here, const FolderPairs& pairs);

	// ---- Environments ----

	using Variables = QList<std::pair<QString, QString>>;
	Variables variablesIn(const QString& envFile); // NAME=value lines, as in .env files
	QStringList splitArguments(const QString& text); // as a shell does, with quotes
	QString moduleNameIn(const QString& goMod);
}
