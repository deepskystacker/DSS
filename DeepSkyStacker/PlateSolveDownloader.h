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
// Worker thread that downloads, verifies and unpacks the plate solving index
// files.  Nothing here runs on the UI thread apart from construction and the
// accessors, which must only be used once the thread has finished.
//
// Use requestInterruption() to cancel.  A partly downloaded archive is kept
// and the download resumes from there next time.
//
#include "PlateSolveData.h"

#include <QString>
#include <QThread>
#include <vector>

class QNetworkAccessManager;

namespace DSS
{
	class PlateSolveDownloader : public QThread
	{
		Q_OBJECT

	public:
		PlateSolveDownloader(const QString& directory, const std::vector<PlateSolveData::Bundle>& bundles,
			const QString& baseUrl, QObject* parent = nullptr);
		~PlateSolveDownloader() override;

		// Native handle of the window that any request for permission belongs to
		void setParentWindow(const quintptr window) noexcept
		{
			parentWindow = window;
		}

		// Empty if the run succeeded or was cancelled
		const QString& errorMessage() const noexcept
		{
			return errorMessage_;
		}

		bool succeeded() const noexcept
		{
			return succeeded_;
		}

	signals:
		void progressChanged(const QString& description, int permille);

	protected:
		void run() override;

	private:
		void download(QNetworkAccessManager& manager, const PlateSolveData::Bundle& bundle, const QString& fileName);
		void verify(const PlateSolveData::Bundle& bundle, const QString& fileName);
		void install(const PlateSolveData::Bundle& bundle, const QString& fileName);
		void unpack(const PlateSolveData::Bundle& bundle, const QString& fileName, const QString& stagingDirectory);
		void report(const QString& description, qint64 done, qint64 total);
		void checkCancelled() const;

		const QString downloadDirectory;
		const std::vector<PlateSolveData::Bundle> bundles;
		const QString baseUrl;
		QString errorMessage_;
		bool succeeded_{ false };
		quintptr parentWindow{ 0 };
		QString lastDescription;
		int lastPermille{ -1 };
	};
}
