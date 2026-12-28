#include "pch.h"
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
#include <memory>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProgressDialog>
#include <QPromise>
#include <QSaveFile>
#include <QTimer>
#include <QtConcurrentRun>
#include "PhotometricColour.h"
#include "PlateSolveElevation.h"
#include "StarColourDownload.h"

namespace
{
	//
	// These describe one particular release, so must be updated together.  Both of the numbers are in
	// its description.
	//
	constexpr const char* Address = "https://github.com/deepskystacker/GaiaStarColours/releases/download/dr4-1/GaiaStarColours.dat";
	constexpr qint64 Size = 58'340'076;
	constexpr const char* Sha256 = "58ccbaaa74bc11d47af79c0d29fa1a2bf58cbaed4f420f0d2574490d46b1ffb6";

	constexpr int ProgressSteps = 1000;

	//
	// This runs in another thread, as asking for permission to write to the directory may block.  The
	// result is a message, which is empty if the file has been installed.
	//
	void download(QPromise<QString>& promise, const QString& fileName, const quintptr window)
	{
		promise.setProgressRange(0, ProgressSteps);
		const QString directory = QFileInfo{ fileName }.path();
		if (!DSS::PlateSolveElevation::isWritable(directory))
		{
			QString error;
			if (!DSS::PlateSolveElevation::makeWritable(directory, window, error))
			{
				promise.addResult(error);
				return;
			}
		}

		// This writes to a temporary file, which only replaces the real one if everything is right
		QSaveFile file{ fileName };
		if (!file.open(QIODevice::WriteOnly))
		{
			promise.addResult(file.errorString());
			return;
		}

		QNetworkAccessManager manager;		// Must belong to this thread
		QNetworkRequest request{ QUrl{ QString::fromLatin1(Address) } };
		// Redirects are allowed, but never from HTTPS to HTTP
		request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
		request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("DeepSkyStacker"));
		request.setTransferTimeout(60'000);
		const std::unique_ptr<QNetworkReply> reply{ manager.get(request) };

		QCryptographicHash hash{ QCryptographicHash::Sha256 };
		qint64 received = 0;
		QString failure;
		const auto consume = [&]()
		{
			const QByteArray data = reply->readAll();
			if (data.isEmpty() || !failure.isEmpty())
				return;
			received += data.size();
			hash.addData(data);
			if (received > Size)
				failure = QCoreApplication::translate("StarColourDownload", "The download is not the expected file.");
			else if (file.write(data) != data.size())
				failure = file.errorString();
			if (!failure.isEmpty())
				reply->abort();
			promise.setProgressValue(static_cast<int>(received * ProgressSteps / Size));
		};

		QEventLoop loop;
		QTimer cancelTimer;
		QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, consume);
		QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
		QObject::connect(&cancelTimer, &QTimer::timeout, &loop, [&promise, &reply]()
			{
				if (promise.isCanceled())
					reply->abort();
			});
		cancelTimer.start(200);
		if (!reply->isFinished())
			loop.exec();
		consume();

		if (promise.isCanceled())
			return;
		if (failure.isEmpty() && reply->error() != QNetworkReply::NoError)
			failure = reply->errorString();
		if (failure.isEmpty() && (received != Size || hash.result().toHex() != Sha256))
			failure = QCoreApplication::translate("StarColourDownload", "The download is not the expected file.");
#if !defined(Q_OS_WIN)
		// All users of the computer share it, whatever the umask is
		file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);
#endif
		if (failure.isEmpty() && !file.commit())
			failure = file.errorString();
		promise.addResult(failure);
	}
}

namespace DSS
{
	bool ensureStarColoursAvailable(QWidget* const parent)
	{
		const std::filesystem::path path = StarColours::defaultFile();
		if (StarColours::isUsable(path))
			return true;

		const QString fileName = QString::fromStdU16String(path.generic_u16string());
		const QString question = QCoreApplication::translate("StarColourDownload",
			"To correct the colours, DeepSkyStacker needs a file of the colours of stars from the Gaia catalogue. "
			"Do you want to download it now?\n\nSize: %1\nLocation: %2\n\n"
			"Credit: ESA/Gaia/DPAC. The licence of this data (CC BY-NC 3.0 IGO) doesn't allow commercial use.")
			.arg(QLocale{}.formattedDataSize(Size), QDir::toNativeSeparators(fileName));
		if (QMessageBox::question(parent, "DeepSkyStacker", question, QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) != QMessageBox::Yes)
			return false;

		QProgressDialog progress{ QCoreApplication::translate("StarColourDownload", "Downloading the star colours ..."),
			QCoreApplication::translate("StarColourDownload", "Cancel"), 0, ProgressSteps, parent };
		progress.setWindowTitle("DeepSkyStacker");
		progress.setWindowModality(Qt::WindowModal);
		progress.setMinimumDuration(0);
		// Not until the thread has finished
		progress.setAutoReset(false);
		progress.setAutoClose(false);

		QFutureWatcher<QString> watcher;
		QEventLoop loop;
		QObject::connect(&watcher, &QFutureWatcherBase::progressValueChanged, &progress, &QProgressDialog::setValue);
		QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
		QObject::connect(&progress, &QProgressDialog::canceled, &watcher, &QFutureWatcherBase::cancel);
		progress.setValue(0);
		const quintptr window = parent != nullptr ? static_cast<quintptr>(parent->window()->winId()) : 0;
		watcher.setFuture(QtConcurrent::run(download, fileName, window));
		loop.exec();
		watcher.waitForFinished();
		progress.reset();

		if (watcher.isCanceled())
			return false;
		const QString error = watcher.future().resultCount() > 0 ? watcher.result() : QString{};
		if (error.isEmpty() && StarColours::isUsable(path))
			return true;
		QMessageBox::warning(parent, "DeepSkyStacker",
			QCoreApplication::translate("StarColourDownload", "The star colours couldn't be downloaded.\n%1").arg(error));
		return false;
	}
}
