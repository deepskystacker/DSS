#pragma once
//
// Description of the index files needed for plate solving, and where they
// live on this machine.
//
// The files are the Skyshot "complete" preset.  They are installed as
//
//   <directory>/index        the full index
//   <directory>/index-deep   the DEEP companion, used for narrow fields
//   <directory>/index-phone  the wide companion, used for wide fields
//
// which is the sibling layout that the skyshot engine looks for when asked to
// open <directory>/index.
//
#include "PlateSolveDirectory.h"
#include <QByteArray>
#include <QString>
#include <vector>

namespace DSS::PlateSolveData
{
	// QSettings key holding the directory that contains the index files.
	inline constexpr const char* DirectorySettingsKey = PlateSolveDirectory::SettingsKey;

	struct Bundle
	{
		QString		slot;				// Sub-directory it is installed into
		QString		bundleId;			// Top level directory in the archive
		qint64		archiveBytes;		// Size of the .tar.gz download
		qint64		installedBytes;		// Size of the unpacked runtime files
		QByteArray	archiveSha256;		// Hex digest of the .tar.gz
		QByteArray	manifestSha256;		// Hex digest of its bundle.json
	};

	// HTTPS location of the archives
	QString baseUrl();

	// The bundles that make up the full + deep + wide installation
	const std::vector<Bundle>& bundles();

	// The directory recorded in QSettings (empty if never set)
	QString directory();
	void setDirectory(const QString& path);

	// Suggested directory when none has been recorded
	QString defaultDirectory();

	// Is this bundle present in directory?  This checks the identity of
	// bundle.json and the sizes of the files it lists.  The file contents
	// were hashed when installed and are too large to re-hash here.
	bool isBundleInstalled(const QString& directory, const Bundle& bundle);

	// Are all of the bundles present in directory?
	bool isInstalled(const QString& directory);

	// Partially downloaded archives are kept here so they can be resumed
	QString cacheDirectory(const QString& directory);
	QString partialFileName(const QString& directory, const Bundle& bundle);

	// Where a bundle is unpacked before being renamed into place
	QString stagingDirectory(const QString& directory, const Bundle& bundle);

	// Space that the files still to be installed will occupy afterwards
	qint64 installedBytes(const QString& directory);

	// Free space needed to finish installing into directory.  This is more
	// than installedBytes() because of the temporary copy of the archive.
	qint64 requiredBytes(const QString& directory);

	// Free space on the filesystem that holds (or will hold) directory,
	// or -1 if that can't be determined
	qint64 availableBytes(const QString& directory);
}
