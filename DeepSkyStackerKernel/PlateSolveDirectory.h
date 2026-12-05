#pragma once
//
// Where the plate solving index files are.  This is shared by the GUI, which
// downloads them, and the registration code, which uses them.
//
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QString>

namespace DSS::PlateSolveDirectory
{
	// QSettings key holding the directory that contains the index files.
	inline constexpr const char* SettingsKey = "PlateSolve/DataDirectory";

	//
	// The files are large, so by default they are put where all users of the
	// machine can share them.
	//
	inline QString defaultDirectory()
	{
#if defined(Q_OS_WIN)
		return QDir{ QDir::fromNativeSeparators(qEnvironmentVariable("ProgramData", "C:/ProgramData")) }
			.filePath(QStringLiteral("skyshot-solver"));
#elif defined(Q_OS_MACOS)
		return QStringLiteral("/Library/Application Support/skyshot-solver");
#else
		return QStringLiteral("/usr/local/share/skyshot-solver");
#endif
	}

	// The directory to use: the one recorded in QSettings, else the default
	inline QString current()
	{
		//
		// The command line program doesn't set an application name, so for it
		// look where the GUI stores its settings.
		//
		QString saved;
		if (QCoreApplication::organizationName().isEmpty())
		{
#if defined(Q_OS_MACOS)
			const QString organization = QStringLiteral("deepskystacker.free.fr");
#else
			const QString organization = QStringLiteral("DeepSkyStacker");
#endif
			saved = QSettings{ organization, QStringLiteral("DeepSkyStacker5") }.value(SettingsKey).toString();
		}
		else
			saved = QSettings{}.value(SettingsKey).toString();

		return saved.isEmpty() ? defaultDirectory() : saved;
	}
}
