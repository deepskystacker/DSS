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
#include "pch.h"
#include "PlateSolveData.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStorageInfo>

namespace DSS::PlateSolveData
{
	QString baseUrl()
	{
		return QStringLiteral("https://skyshot.app/downloads/releases/2026.10.17.2/");
	}

	//
	// These values are pinned from the skyshot-solver release catalogue
	// provenance/data-releases/2026.10.17.2/release.json (the installed sizes
	// are the totals of the file sizes in each bundle's manifest).  They must
	// be updated together with the version of the skyshot-solver library.
	//
	// They are installed in the order listed.  The largest comes first as that
	// gives the lowest peak use of disk space (see requiredBytes).
	//
	const std::vector<Bundle>& bundles()
	{
		static const std::vector<Bundle> list
		{
			{
				QStringLiteral("index-deep"),
				QStringLiteral("skyshot-deep-lgq-2026.10.17.2"),
				4'087'236'192LL,
				4'334'224'300LL,
				QByteArrayLiteral("d02baa20825305453937b14cb6d352e53a2b9d9c5bc475c4d003e30d62cf2dfe"),
				QByteArrayLiteral("b5edb48c428776a5203d795bfffbb4d2eae09e258c3c088c4463a8451feaf0e4")
			},
			{
				QStringLiteral("index"),
				QStringLiteral("skyshot-full-lgq-2026.10.17.2"),
				838'495'827LL,
				882'960'662LL,
				QByteArrayLiteral("72aae33b63c4642727e45aa97d076dbdc508cde28ddcc14acc6919f68929f0f1"),
				QByteArrayLiteral("ca23cdfe424d9b9de6147997a327bfa1de74231524c5521d7e7331db344e8d70")
			},
			{
				// The wide field companion: skyshot expects this directory name
				QStringLiteral("index-phone"),
				QStringLiteral("skyshot-wide-lgq-2026.10.17.2"),
				16'574'921LL,
				21'992'359LL,
				QByteArrayLiteral("ef9b7a7ae9f24597558303b81ae977715852499403141bbbb93ee0f5eb2dad23"),
				QByteArrayLiteral("08bb24d43a1637ac2d83db80a1e1f3c4610d962943db6f259a030d09c59f1a46")
			}
		};
		return list;
	}

	QString directory()
	{
		return QSettings{}.value(DirectorySettingsKey).toString();
	}

	void setDirectory(const QString& path)
	{
		QSettings{}.setValue(DirectorySettingsKey, path);
	}

	QString defaultDirectory()
	{
		return PlateSolveDirectory::defaultDirectory();
	}

	bool isBundleInstalled(const QString& directory, const Bundle& bundle)
	{
		if (directory.isEmpty())
			return false;

		const QDir dir{ QDir{ directory }.filePath(bundle.slot) };

		QFile manifest{ dir.filePath(QStringLiteral("bundle.json")) };
		if (!manifest.open(QIODevice::ReadOnly))
			return false;

		const QByteArray contents = manifest.readAll();
		if (QCryptographicHash::hash(contents, QCryptographicHash::Sha256).toHex() != bundle.manifestSha256)
			return false;

		const QJsonArray files = QJsonDocument::fromJson(contents).object().value(QStringLiteral("files")).toArray();
		if (files.isEmpty())
			return false;

		// By value: iterating a const QJsonArray yields temporary proxy objects
		for (const auto entry : files)
		{
			const QJsonObject file = entry.toObject();
			const QFileInfo info{ dir.filePath(file.value(QStringLiteral("path")).toString()) };
			if (!info.isFile() || info.size() != file.value(QStringLiteral("bytes")).toInteger(-1))
				return false;
		}
		return true;
	}

	bool isInstalled(const QString& directory)
	{
		return std::ranges::all_of(bundles(),
			[&directory](const Bundle& bundle) { return isBundleInstalled(directory, bundle); });
	}

	QString cacheDirectory(const QString& directory)
	{
		return QDir{ directory }.filePath(QStringLiteral(".download-cache"));
	}

	QString partialFileName(const QString& directory, const Bundle& bundle)
	{
		return QDir{ cacheDirectory(directory) }.filePath(bundle.bundleId + QStringLiteral(".tar.gz.part"));
	}

	QString stagingDirectory(const QString& directory, const Bundle& bundle)
	{
		return QDir{ directory }.filePath(QStringLiteral(".unpack-") + bundle.slot);
	}

	qint64 installedBytes(const QString& directory)
	{
		qint64 total = 0;
		for (const Bundle& bundle : bundles())
		{
			if (!isBundleInstalled(directory, bundle))
				total += bundle.installedBytes;
		}
		return total;
	}

	qint64 requiredBytes(const QString& directory)
	{
		// Allowance for filesystem overheads and the small documentation files
		constexpr qint64 margin = 256LL * 1024 * 1024;

		//
		// The bundles are installed one at a time.  While one is being unpacked
		// both its archive and its files are on disk, then the archive is
		// deleted.  So what is needed is the largest amount in use at any one
		// time, over and above what is on disk now.
		//
		qint64 used = 0;
		qint64 peak = 0;
		for (const Bundle& bundle : bundles())
		{
			if (isBundleInstalled(directory, bundle))
				continue;

			// QFileInfo::size() is zero if there's no partial download
			const qint64 downloaded = std::min(QFileInfo{ partialFileName(directory, bundle) }.size(), bundle.archiveBytes);

			//
			// A staging directory left by an interrupted installation is removed
			// before unpacking again, so the space it occupies can be reused.
			//
			qint64 staged = 0;
			const QDir staging{ stagingDirectory(directory, bundle) };
			for (const QFileInfo& file : staging.entryInfoList(QDir::Files))
				staged += file.size();

			peak = std::max(peak, used + bundle.archiveBytes - downloaded + bundle.installedBytes - staged);
			used += bundle.installedBytes - downloaded - staged;
		}
		return peak == 0 ? 0 : peak + margin;
	}

	qint64 availableBytes(const QString& directory)
	{
		//
		// The directory may not exist yet, so ask about the closest ancestor
		// that does.
		//
		QString path = QDir::cleanPath(directory);
		while (!QFileInfo::exists(path))
		{
			const QString parent = QFileInfo{ path }.path();
			if (parent == path)
				return -1;
			path = parent;
		}

		const QStorageInfo storage{ path };
		return storage.isValid() && storage.isReady() ? storage.bytesAvailable() : -1;
	}
}
