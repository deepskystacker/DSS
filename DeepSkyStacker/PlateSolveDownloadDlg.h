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
// Dialog used to choose a directory for the plate solving index files and to
// download them.  It is accepted only when the files are present in the chosen
// directory, which is then recorded in QSettings.
//
#include "ui/ui_PlateSolveDownloadDlg.h"
#include <QDialog>

class QPushButton;

namespace DSS
{
	class PlateSolveDownloader;

	class PlateSolveDownloadDlg : public QDialog, public Ui::PlateSolveDownloadDlg
	{
		Q_OBJECT

		using Inherited = QDialog;

	public:
		explicit PlateSolveDownloadDlg(QWidget* parent = nullptr);
		~PlateSolveDownloadDlg() override;

		//
		// Plate solving needs the index files.  If they aren't present this offers
		// to download them.  Returns false if they are still not available, when
		// plate solving must not be turned on.
		//
		static bool ensureDataAvailable(QWidget* parent);

	public slots:
		void reject() override;

	private slots:
		void browse_clicked();
		void download_clicked();
		void updateState();
		void downloadProgress(const QString& description, int permille);
		void downloadFinished();

	private:
		QString chosenDirectory() const;
		bool isDownloading() const;
		void setDownloading(bool downloading);

		QPushButton* downloadButton;
		PlateSolveDownloader* downloader{ nullptr };
		// QThread::isInterruptionRequested() is false once a thread has
		// finished, so remember here that the user asked to cancel
		bool cancelRequested{ false };
	};
}
