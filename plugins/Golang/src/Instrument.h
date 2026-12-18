// What is built into a program for profiling it, or for goroutines and heap in the monitor. Go's -overlay flag adds it to
// the main package for one build, so nothing in the project's folder changes.

#pragma once

#include <QString>
#include <QStringList>

namespace golang
{
	enum class ProfileKind { cpu, memory, block, mutex, trace };
	inline constexpr ProfileKind profileKinds[] = { ProfileKind::cpu, ProfileKind::memory, ProfileKind::block, ProfileKind::mutex, ProfileKind::trace };
	QString profileName(ProfileKind kind); // for a person
	QString testProfileFlag(ProfileKind kind); // of go test, "-cpuprofile"

	// The variables that the helper reads, and takes out of the environment
	inline constexpr char16_t profileFileVariable[] = u"NPP_GO_PROFILE";
	inline constexpr char16_t profileKindVariable[] = u"NPP_GO_PROFILE_KIND";
	inline constexpr char16_t statisticsVariable[] = u"NPP_GO_STATISTICS";

	struct Instrumentation
	{
		QString overlay; // the file for -overlay, or empty if it cannot be done
		QString helper; // a file of the package, which is named when files are built rather than a package
		QString error;
	};
	// For the main package in a folder, or the one file of it that is run. What it writes goes into the work folder.
	Instrumentation instrument(const QString& folder, const QStringList& files, const QString& workFolder);
	// The file for -overlay of a build with -cover, so that the coverage can be asked for, or empty if it cannot be done
	QString coverageOverlay(const QString& goRoot, const QString& workFolder);
}
