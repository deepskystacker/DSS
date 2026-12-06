#pragma once
/****************************************************************************
**
** Copyright (C) 2026 David C. Partridge
**
** BSD License Usage
** You may use this file under the terms of the BSD license as follows:
**
** "Redistribution and use in source and binary forms, with or without
** modification, are permitted provided that the following conditions are
** met:
**   * Redistributions of source code must retain the above copyright
**     notice, this list of conditions and the following disclaimer.
**   * Redistributions in binary form must reproduce the above copyright
**     notice, this list of conditions and the following disclaimer in
**     the documentation and/or other materials provided with the
**     distribution.
**   * Neither the name of DeepSkyStacker nor the names of its
**     contributors may be used to endorse or promote products derived
**     from this software without specific prior written permission.
**
**
** THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
** "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
** LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
** A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
** OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
** SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
** LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
** DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
** THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
** (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
** OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE."
**
**
****************************************************************************/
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
