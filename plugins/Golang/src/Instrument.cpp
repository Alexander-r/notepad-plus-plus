#include "Instrument.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include "GoOutput.h"

namespace golang
{

namespace
{
	// The profile is written when main returns, or when there is a file PROFILE.ask, which the plugin makes before it ends
	// the program. A signal for that could be one that the program uses.
	constexpr char helperSource[] = R"(// Added by Notepad++ for this build alone, to profile and watch the program.

package main

// By other names, as the program may have its own of these
import (
	nppFmt "fmt"
	nppOs "os"
	nppRuntime "runtime"
	nppPprof "runtime/pprof"
	nppTrace "runtime/trace"
	nppSync "sync"
	nppTime "time"
)

var nppHelperFinish = func() {}

func nppHelperStart() {
	path, kind := nppOs.Getenv("NPP_GO_PROFILE"), nppOs.Getenv("NPP_GO_PROFILE_KIND")
	statistics := nppOs.Getenv("NPP_GO_STATISTICS")
	for _, name := range []string{"NPP_GO_PROFILE", "NPP_GO_PROFILE_KIND", "NPP_GO_STATISTICS"} {
		nppOs.Unsetenv(name)
	}
	if statistics != "" {
		go nppHelperWatch(statistics)
	}
	if path == "" {
		return
	}
	file, err := nppOs.Create(path + ".part")
	if err != nil {
		nppFmt.Fprintln(nppOs.Stderr, "No profile:", err)
		return
	}
	write := func(name string) {
		if profile := nppPprof.Lookup(name); profile != nil {
			profile.WriteTo(file, 0)
		}
	}
	stop := func() {}
	switch kind {
	case "cpu":
		err = nppPprof.StartCPUProfile(file)
		stop = nppPprof.StopCPUProfile
	case "trace":
		err = nppTrace.Start(file)
		stop = nppTrace.Stop
	case "memory":
		stop = func() {
			nppRuntime.GC()
			write("allocs")
		}
	case "block":
		nppRuntime.SetBlockProfileRate(1)
		stop = func() { write("block") }
	case "mutex":
		nppRuntime.SetMutexProfileFraction(1)
		stop = func() { write("mutex") }
	}
	if err != nil {
		nppFmt.Fprintln(nppOs.Stderr, "No profile:", err)
		return
	}
	var once nppSync.Once
	nppHelperFinish = func() {
		once.Do(func() {
			stop()
			file.Close()
			nppOs.Rename(path+".part", path)
		})
	}
	go func() {
		for {
			if _, err := nppOs.Stat(path + ".ask"); err == nil {
				nppHelperFinish()
				return
			}
			nppTime.Sleep(50 * nppTime.Millisecond)
		}
	}()
}

func nppHelperWatch(path string) {
	file, err := nppOs.OpenFile(path, nppOs.O_WRONLY, 0)
	if err != nil {
		return
	}
	defer file.Close()
	var memory nppRuntime.MemStats
	for {
		nppRuntime.ReadMemStats(&memory)
		if _, err := nppFmt.Fprintln(file, nppRuntime.NumGoroutine()-1, memory.HeapAlloc, memory.NumGC, memory.PauseTotalNs); err != nil {
			return
		}
		nppTime.Sleep(nppTime.Second)
	}
}

func main() {
	nppHelperStart()
	defer func() { nppHelperFinish() }()
	nppProgramMain()
}
)";

	// Go writes the coverage itself when a program ends, unless a signal ends it. Its coverage tool does not see files that
	// are added to a package, so this is added to Go's own package for it, which is not covered.
	constexpr char coverageSource[] = R"(// Added by Notepad++ for this build alone, to write the coverage before the program is ended.

package PACKAGE

import (
	nppOs "os"
	nppTime "time"
)

func init() {
	path := nppOs.Getenv("NPP_GO_PROFILE")
	if path == "" {
		return
	}
	nppOs.Unsetenv("NPP_GO_PROFILE")
	folder := nppOs.Getenv("GOCOVERDIR")
	go func() {
		for {
			if _, err := nppOs.Stat(path + ".ask"); err == nil {
				break
			}
			nppTime.Sleep(50 * nppTime.Millisecond)
		}
		if WriteMetaDir(folder) == nil {
			WriteCountersDir(folder)
		}
		nppOs.WriteFile(path, nil, 0600)
	}()
}
)";

	bool write(const QString& path, const QByteArray& content)
	{
		QFile file(path);
		return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
	}

	QString tr(const char* text)
	{
		return QCoreApplication::translate("golang::Instrument", text);
	}
}

QString profileName(ProfileKind kind)
{
	switch (kind)
	{
		case ProfileKind::cpu: return tr("CPU");
		case ProfileKind::memory: return tr("Memory");
		case ProfileKind::block: return tr("Waiting (Block)");
		case ProfileKind::mutex: return tr("Lock Contention (Mutex)");
		case ProfileKind::trace: return tr("Execution Trace");
	}
	return QString();
}

QString testProfileFlag(ProfileKind kind)
{
	switch (kind)
	{
		case ProfileKind::cpu: return QStringLiteral("-cpuprofile");
		case ProfileKind::memory: return QStringLiteral("-memprofile");
		case ProfileKind::block: return QStringLiteral("-blockprofile");
		case ProfileKind::mutex: return QStringLiteral("-mutexprofile");
		case ProfileKind::trace: return QStringLiteral("-trace");
	}
	return QString();
}

Instrumentation instrument(const QString& folder, const QStringList& files, const QString& workFolder)
{
	static const QRegularExpression mainFunction(QStringLiteral(R"(^func(\s+)main(\s*\(\s*\)))"), QRegularExpression::MultilineOption);
	Instrumentation result;
	QStringList sources = files;
	if (sources.isEmpty())
	{
		for (const QString& name : QDir(folder).entryList({ QStringLiteral("*.go") }, QDir::Files))
		{
			if (!name.endsWith(u"_test.go"))
				sources.append(folder + u'/' + name);
		}
	}
	QJsonObject replaced;
	// Build constraints may leave several files with a main(), of which one is built, so all are changed
	for (const QString& path : std::as_const(sources))
	{
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly))
			continue;
		QString text = QString::fromUtf8(file.readAll());
		if (packageNameIn(text) != u"main" || !text.contains(mainFunction))
			continue;
		text.replace(mainFunction, QStringLiteral("func\\1nppProgramMain\\2"));
		const QString copy = QStringLiteral("%1/main%2.go").arg(workFolder).arg(replaced.size());
		if (!write(copy, text.toUtf8()))
			break;
		replaced.insert(path, copy);
	}
	if (replaced.isEmpty())
	{
		result.error = tr("No function main() was found in %1.").arg(folder);
		return result;
	}
	result.helper = folder + QStringLiteral("/npp_go_helper.go");
	const QString helper = workFolder + QStringLiteral("/helper.go");
	replaced.insert(result.helper, helper);
	const QString overlay = workFolder + QStringLiteral("/overlay.json");
	if (!write(helper, helperSource) || !write(overlay, QJsonDocument(QJsonObject{ { QStringLiteral("Replace"), replaced } }).toJson()))
		result.error = tr("The helper cannot be written in %1.").arg(workFolder);
	else
		result.overlay = overlay;
	return result;
}

QString coverageOverlay(const QString& goRoot, const QString& workFolder)
{
	for (const QString& package : { QStringLiteral("internal/coverage/cfile"), QStringLiteral("runtime/coverage") }) // since Go 1.23, and before
	{
		const QDir folder(goRoot + QStringLiteral("/src/") + package);
		if (goRoot.isEmpty() || !folder.exists())
			continue;
		const QString helper = workFolder + QStringLiteral("/coverage.go");
		const QString overlay = workFolder + QStringLiteral("/overlay.json");
		const QJsonObject replaced{ { folder.filePath(QStringLiteral("npp_go_helper.go")), helper } };
		const bool isWritten = write(helper, QByteArray(coverageSource).replace("PACKAGE", folder.dirName().toLatin1()))
			&& write(overlay, QJsonDocument(QJsonObject{ { QStringLiteral("Replace"), replaced } }).toJson());
		return isWritten ? overlay : QString();
	}
	return QString();
}

}
