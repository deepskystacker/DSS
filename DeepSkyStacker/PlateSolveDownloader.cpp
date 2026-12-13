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
// The download and installation steps follow tools/fetch_data.py and
// tools/install_data.py from the skyshot-solver repository:
//
//  * HTTPS only, resuming a partial download with a Range request
//  * the archive must match its pinned size and SHA256
//  * only the expected flat set of files is accepted from the archive
//  * bundle.json must match its pinned SHA256, and every file it lists must
//    match the size and SHA256 recorded there
//  * an existing index directory is never merged into or overwritten
//
// In the shared default directory the files are made readable by all users.
//
#include "pch.h"
#include "PlateSolveDownloader.h"
#include "PlateSolveElevation.h"

#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QMap>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QTimer>
#include <QUrl>

#include <array>
#include <memory>

#include <zlib.h>

namespace
{
	constexpr qint64 chunkSize = 1024 * 1024;

	struct Cancelled
	{
	};

	struct Failure
	{
		QString message;
	};

	//
	// Streaming reader for a gzip compressed file
	//
	class GzipReader
	{
	public:
		explicit GzipReader(const QString& fileName) :
			file_{ fileName },
			input_(chunkSize, Qt::Uninitialized)
		{
			// 15 + 16 => maximum window size, and expect a gzip header
			valid_ = file_.open(QIODevice::ReadOnly) && inflateInit2(&stream_, 15 + 16) == Z_OK;
		}

		~GzipReader()
		{
			if (valid_)
				inflateEnd(&stream_);
		}

		GzipReader(const GzipReader&) = delete;
		GzipReader& operator=(const GzipReader&) = delete;

		// Read exactly size bytes of uncompressed data
		bool read(char* output, const qint64 size)
		{
			if (!valid_)
				return false;

			stream_.next_out = reinterpret_cast<Bytef*>(output);
			stream_.avail_out = static_cast<uInt>(size);

			while (stream_.avail_out != 0)
			{
				if (stream_.avail_in == 0)
				{
					const qint64 got = file_.read(input_.data(), input_.size());
					if (got <= 0)
						return false;
					stream_.next_in = reinterpret_cast<Bytef*>(input_.data());
					stream_.avail_in = static_cast<uInt>(got);
				}

				const int result = inflate(&stream_, Z_NO_FLUSH);
				if (result == Z_STREAM_END)
					return stream_.avail_out == 0;
				if (result != Z_OK)
					return false;
			}
			return true;
		}

		qint64 compressedPosition() const
		{
			return file_.pos() - stream_.avail_in;
		}

	private:
		QFile file_;
		QByteArray input_;
		z_stream stream_{};
		bool valid_{ false };
	};

	//
	// On Linux and macOS give everyone read access (mode 755 for a directory,
	// 644 for a file), whatever the umask is.  On Windows the permissions are
	// inherited from the parent directory, so there's nothing to do.
	//
	void makeWorldReadable([[maybe_unused]] const QString& path, [[maybe_unused]] const bool isDirectory)
	{
#if !defined(Q_OS_WIN)
		QFileDevice::Permissions permissions = QFileDevice::ReadOwner | QFileDevice::WriteOwner |
			QFileDevice::ReadUser | QFileDevice::WriteUser | QFileDevice::ReadGroup | QFileDevice::ReadOther;
		if (isDirectory)
			permissions |= QFileDevice::ExeOwner | QFileDevice::ExeUser | QFileDevice::ExeGroup | QFileDevice::ExeOther;

		if (!QFile::setPermissions(path, permissions))
			throw Failure{ QCoreApplication::translate("PlateSolveDownloader", "Unable to set the permissions of %1").arg(path) };
#endif
	}

	// Only the default directory is intended to be shared between users
	bool isSharedDirectory(const QString& directory)
	{
		return QDir::cleanPath(directory) == QDir::cleanPath(DSS::PlateSolveData::defaultDirectory());
	}

	constexpr qint64 tarBlockSize = 512;

	// A NUL terminated (unless full) character field from a tar header
	QByteArray tarField(const char* data, const qsizetype length)
	{
		return QByteArray{ data, static_cast<qsizetype>(qstrnlen(data, static_cast<size_t>(length))) };
	}

	// The names that may appear in an index bundle
	bool isExpectedFile(const QString& name)
	{
		static const QSet<QString> expected
		{
			"bundle.json", "manifest.json", "codes.bin", "keys.bin", "stars.bin", "cells.bin",
			"deep.bin", "deep_cells.bin", "coder.f32", "coder.json",
			"INSTALL.md", "LICENSE-DATA.txt", "MODEL-CARD.md", "PROVENANCE.json"
		};
		return expected.contains(name);
	}
}

namespace DSS
{
	PlateSolveDownloader::PlateSolveDownloader(const QString& directory,
		const std::vector<PlateSolveData::Bundle>& theBundles, const QString& theBaseUrl, QObject* parent) :
		QThread{ parent },
		downloadDirectory{ directory },
		bundles{ theBundles },
		baseUrl{ theBaseUrl }
	{
	}

	PlateSolveDownloader::~PlateSolveDownloader()
	{
		requestInterruption();
		wait();
	}

	void PlateSolveDownloader::run()
	{
		try
		{
			// Note this before anything creates it
			const bool existed = QFileInfo::exists(downloadDirectory);

			if (!PlateSolveElevation::isWritable(downloadDirectory))
			{
				report(tr("Waiting for permission to create the directory..."), 0, 1);
				QString error;
				if (!PlateSolveElevation::makeWritable(downloadDirectory, parentWindow, error))
					throw Failure{ error };
				checkCancelled();
			}

			//
			// If we have just created the shared directory make it readable now,
			// so that it is even if this attempt doesn't finish.  The
			// permissions of a directory that already existed are left alone.
			//
			if (!existed && isSharedDirectory(downloadDirectory))
				makeWorldReadable(downloadDirectory, true);

			const QString cache = PlateSolveData::cacheDirectory(downloadDirectory);
			if (!QDir{}.mkpath(cache))
				throw Failure{ tr("Unable to create the directory %1").arg(QDir::toNativeSeparators(cache)) };

			//
			// Only one process at a time may write here.  A lock left behind
			// by a process that has died is recognised and removed.
			//
			QLockFile lock{ QDir{ cache }.filePath(QStringLiteral(".download.lock")) };
			lock.setStaleLockTime(0);
			if (!lock.tryLock())
				throw Failure{ tr("Another download is already using this directory.") };

			// The network manager must belong to this thread
			QNetworkAccessManager manager;

			for (const PlateSolveData::Bundle& bundle : bundles)
			{
				checkCancelled();
				if (PlateSolveData::isBundleInstalled(downloadDirectory, bundle))
					continue;

				// Find this out before spending hours downloading
				const QString target = QDir{ downloadDirectory }.filePath(bundle.slot);
				if (QFileInfo::exists(target))
					throw Failure{ tr("%1 already exists but is not a complete copy of the expected files. "
						"Remove it or choose another directory.").arg(QDir::toNativeSeparators(target)) };

				const QString fileName = PlateSolveData::partialFileName(downloadDirectory, bundle);
				download(manager, bundle, fileName);
				verify(bundle, fileName);
				install(bundle, fileName);
				QFile::remove(fileName);
			}

			lock.unlock();
			QDir{}.rmdir(cache);	// Only succeeds if it is empty
			succeeded_ = true;
		}
		catch (const Cancelled&)
		{
		}
		catch (const Failure& failure)
		{
			errorMessage_ = failure.message;
		}
		catch (const std::exception& e)
		{
			errorMessage_ = QString::fromLocal8Bit(e.what());
		}
	}

	void PlateSolveDownloader::download(QNetworkAccessManager& manager, const PlateSolveData::Bundle& bundle,
		const QString& fileName)
	{
		const qint64 expected = bundle.archiveBytes;

		QFile file{ fileName };
		qint64 have = file.exists() ? file.size() : 0;
		if (have > expected)
		{
			file.remove();
			have = 0;
		}
		if (have == expected)
			return;

		const QUrl url{ baseUrl + bundle.bundleId + QStringLiteral(".tar.gz") };
		if (url.scheme() != QStringLiteral("https"))
			throw Failure{ tr("Only HTTPS downloads are allowed.") };

		QNetworkRequest request{ url };
		// Redirects are allowed, but never from HTTPS to HTTP
		request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
		request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("DeepSkyStacker"));
		// We need the bytes exactly as stored, so that sizes and hashes match
		request.setRawHeader("Accept-Encoding", "identity");
		if (have > 0)
			request.setRawHeader("Range", QByteArray{ "bytes=" } + QByteArray::number(have) + '-');
		request.setTransferTimeout(60'000);

		const std::unique_ptr<QNetworkReply> reply{ manager.get(request) };
		// Don't let a fast connection buffer the whole file in memory
		reply->setReadBufferSize(4 * chunkSize);

		const QString description = tr("Downloading %1").arg(bundle.slot);
		QString failure;
		bool headersChecked = false;

		//
		// Exceptions must not propagate through the Qt event loop, so errors
		// are recorded here and thrown after the loop has exited.
		//
		const auto consume = [&]()
		{
			if (!failure.isEmpty() || reply->bytesAvailable() == 0)
				return;

			if (!headersChecked)
			{
				const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
				QIODevice::OpenMode mode = QIODevice::WriteOnly;
				if (status == 206)
				{
					const QByteArray range = QString("bytes %1-%2/%3").arg(have).arg(expected - 1).arg(expected).toLatin1();
					if (reply->rawHeader("Content-Range") != range)
						failure = tr("The server returned an unexpected range.");
					mode |= QIODevice::Append;
				}
				else if (status == 200)
				{
					have = 0;		// The server is sending the whole file
					mode |= QIODevice::Truncate;
				}
				else
					failure = tr("The server returned HTTP status %1.").arg(status);

				if (failure.isEmpty() && !file.open(mode))
					failure = file.errorString();
				headersChecked = true;
			}

			while (failure.isEmpty() && reply->bytesAvailable() > 0)
			{
				const QByteArray data = reply->read(chunkSize);
				if (data.isEmpty())
					break;
				have += data.size();
				if (have > expected)
					failure = tr("The download is larger than expected.");
				else if (file.write(data) != data.size())
					failure = file.errorString();
				else
					report(description, have, expected);
			}

			if (!failure.isEmpty())
				reply->abort();
		};

		QEventLoop loop;
		QTimer cancelTimer;
		connect(reply.get(), &QNetworkReply::readyRead, &loop, consume);
		connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
		connect(&cancelTimer, &QTimer::timeout, &loop, [this, &reply]()
		{
			if (isInterruptionRequested())
				reply->abort();
		});
		cancelTimer.start(200);

		report(description, have, expected);
		if (!reply->isFinished())
			loop.exec();
		consume();

		const bool flushed = !file.isOpen() || file.flush();
		file.close();

		checkCancelled();
		if (!failure.isEmpty())
			throw Failure{ failure };
		if (!flushed)
			throw Failure{ file.errorString() };
		if (reply->error() != QNetworkReply::NoError)
			throw Failure{ tr("Download failed: %1").arg(reply->errorString()) };
		if (have != expected)
			throw Failure{ tr("The download is incomplete.") };
	}

	void PlateSolveDownloader::verify(const PlateSolveData::Bundle& bundle, const QString& fileName)
	{
		QFile file{ fileName };
		if (!file.open(QIODevice::ReadOnly))
			throw Failure{ file.errorString() };

		const QString description = tr("Verifying %1").arg(bundle.slot);
		QCryptographicHash hash{ QCryptographicHash::Sha256 };
		QByteArray buffer(chunkSize, Qt::Uninitialized);
		qint64 done = 0;

		while (!file.atEnd())
		{
			checkCancelled();
			const qint64 got = file.read(buffer.data(), buffer.size());
			if (got < 0)
				throw Failure{ file.errorString() };
			hash.addData(QByteArrayView{ buffer.constData(), got });
			done += got;
			report(description, done, bundle.archiveBytes);
		}

		if (hash.result().toHex() != bundle.archiveSha256)
		{
			// Keeping it would make every subsequent attempt fail
			file.remove();
			throw Failure{ tr("The downloaded file is corrupt and has been removed. Please try again.") };
		}
	}

	void PlateSolveDownloader::install(const PlateSolveData::Bundle& bundle, const QString& fileName)
	{
		const QDir root{ downloadDirectory };
		//
		// Unpack into a staging directory, which is only renamed to its final
		// name once everything in it has been verified.
		//
		const QString staging = PlateSolveData::stagingDirectory(downloadDirectory, bundle);
		QDir stagingDir{ staging };
		if (stagingDir.exists() && !stagingDir.removeRecursively())
			throw Failure{ tr("Unable to remove %1").arg(QDir::toNativeSeparators(staging)) };
		if (!root.mkpath(staging))
			throw Failure{ tr("Unable to create the directory %1").arg(QDir::toNativeSeparators(staging)) };

		try
		{
			unpack(bundle, fileName, staging);
			if (isSharedDirectory(downloadDirectory))
			{
				for (const QFileInfo& file : stagingDir.entryInfoList(QDir::Files))
					makeWorldReadable(file.absoluteFilePath(), false);
				makeWorldReadable(staging, true);
			}
			if (!QDir{}.rename(staging, root.filePath(bundle.slot)))
				throw Failure{ tr("Unable to rename %1").arg(QDir::toNativeSeparators(staging)) };
		}
		catch (...)
		{
			stagingDir.removeRecursively();
			throw;
		}
	}

	void PlateSolveDownloader::unpack(const PlateSolveData::Bundle& bundle, const QString& fileName,
		const QString& stagingDirectory)
	{
		struct Unpacked
		{
			qint64 bytes;
			QByteArray sha256;
		};

		const Failure badArchive{ tr("The downloaded archive does not have the expected contents.") };
		const QString description = tr("Unpacking %1").arg(bundle.slot);
		const QDir staging{ stagingDirectory };

		GzipReader reader{ fileName };
		QByteArray buffer(chunkSize, Qt::Uninitialized);
		std::array<char, tarBlockSize> header{};
		QMap<QString, Unpacked> unpacked;

		for (;;)
		{
			checkCancelled();
			if (!reader.read(header.data(), tarBlockSize))
				throw badArchive;
			if (header[0] == '\0')		// End of archive marker
				break;

			//
			// POSIX ustar header: name at 0, size (octal) at 124, type at 156,
			// name prefix at 345.  Only regular files are accepted.
			//
			const char type = header[156];
			if ((type != '0' && type != '\0') || header[345] != '\0')
				throw badArchive;

			bool ok = false;
			const qint64 size = tarField(&header[124], 12).trimmed().toLongLong(&ok, 8);
			if (!ok || size < 0 || size > bundle.installedBytes)
				throw badArchive;

			//
			// The name must be <bundle id>/<one of the expected files>, which
			// also rules out any path traversal.
			//
			const QString memberName = QString::fromUtf8(tarField(header.data(), 100));
			const QString prefix = bundle.bundleId + '/';
			const QString name = memberName.mid(prefix.size());
			if (!memberName.startsWith(prefix) || !isExpectedFile(name) || unpacked.contains(name))
				throw badArchive;

			QFile output{ staging.filePath(name) };
			if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly))
				throw Failure{ output.errorString() };

			QCryptographicHash hash{ QCryptographicHash::Sha256 };
			for (qint64 remaining = size; remaining > 0; )
			{
				checkCancelled();
				const qint64 count = std::min(remaining, chunkSize);
				if (!reader.read(buffer.data(), count))
					throw badArchive;
				if (output.write(buffer.constData(), count) != count)
					throw Failure{ output.errorString() };
				hash.addData(QByteArrayView{ buffer.constData(), count });
				remaining -= count;
				report(description, reader.compressedPosition(), bundle.archiveBytes);
			}
			if (!output.flush())
				throw Failure{ output.errorString() };

			// Data is padded to a whole number of blocks
			const qint64 padding = (tarBlockSize - size % tarBlockSize) % tarBlockSize;
			if (padding != 0 && !reader.read(buffer.data(), padding))
				throw badArchive;

			unpacked.insert(name, Unpacked{ size, hash.result().toHex() });
		}

		//
		// Check everything against the bundle manifest, whose own hash is
		// pinned in the application.
		//
		const QString manifestName = QStringLiteral("bundle.json");
		if (!unpacked.contains(manifestName) || unpacked.value(manifestName).sha256 != bundle.manifestSha256)
			throw badArchive;

		QFile manifest{ staging.filePath(manifestName) };
		if (!manifest.open(QIODevice::ReadOnly))
			throw Failure{ manifest.errorString() };

		const QJsonArray files = QJsonDocument::fromJson(manifest.readAll()).object().value(QStringLiteral("files")).toArray();
		if (files.isEmpty())
			throw badArchive;

		// By value: iterating a const QJsonArray yields temporary proxy objects
		for (const auto entry : files)
		{
			const QJsonObject file = entry.toObject();
			const QString name = file.value(QStringLiteral("path")).toString();
			if (!unpacked.contains(name) ||
				unpacked.value(name).bytes != file.value(QStringLiteral("bytes")).toInteger(-1) ||
				unpacked.value(name).sha256 != file.value(QStringLiteral("sha256")).toString().toLatin1())
				throw badArchive;
		}
	}

	void PlateSolveDownloader::report(const QString& description, const qint64 done, const qint64 total)
	{
		const int permille = total > 0 ? static_cast<int>(std::min(done, total) * 1000 / total) : 0;
		// Only signal changes, so as not to flood the UI thread
		if (permille == lastPermille && description == lastDescription)
			return;
		lastPermille = permille;
		lastDescription = description;
		emit progressChanged(description, permille);
	}

	void PlateSolveDownloader::checkCancelled() const
	{
		if (isInterruptionRequested())
			throw Cancelled{};
	}
}
