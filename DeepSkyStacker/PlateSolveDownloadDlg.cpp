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
#include "PlateSolveDownloadDlg.h"
#include "PlateSolveData.h"
#include "PlateSolveDownloader.h"

namespace DSS
{
	PlateSolveDownloadDlg::PlateSolveDownloadDlg(QWidget* parent) :
		QDialog(parent)
	{
		setupUi(this);

		downloadButton = buttonBox->addButton(tr("Download"), QDialogButtonBox::ActionRole);
		downloadButton->setDefault(true);

		const QString saved = PlateSolveData::directory();
		directoryEdit->setText(QDir::toNativeSeparators(saved.isEmpty() ? PlateSolveData::defaultDirectory() : saved));

		connect(buttonBox, &QDialogButtonBox::rejected, this, &PlateSolveDownloadDlg::reject);
		connect(downloadButton, &QPushButton::clicked, this, &PlateSolveDownloadDlg::download_clicked);
		connect(browse, &QPushButton::clicked, this, &PlateSolveDownloadDlg::browse_clicked);
		connect(directoryEdit, &QLineEdit::textChanged, this, &PlateSolveDownloadDlg::updateState);

		progressBar->setVisible(false);
		updateState();
	}

	PlateSolveDownloadDlg::~PlateSolveDownloadDlg()
	{
		delete downloader;		// Cancels and waits for the thread
	}

	bool PlateSolveDownloadDlg::ensureDataAvailable(QWidget* parent)
	{
		if (PlateSolveData::isInstalled(PlateSolveData::directory()))
			return true;

		PlateSolveDownloadDlg dlg{ parent };
		return dlg.exec() == QDialog::Accepted;
	}

	QString PlateSolveDownloadDlg::chosenDirectory() const
	{
		const QString text = directoryEdit->text().trimmed();
		return text.isEmpty() ? text : QDir::cleanPath(QDir::fromNativeSeparators(text));
	}

	bool PlateSolveDownloadDlg::isDownloading() const
	{
		return downloader != nullptr;
	}

	void PlateSolveDownloadDlg::browse_clicked()
	{
		// There are known memory leaks in the Windows file dialog, many of them
		// on the shell's own threads, so disable VLD for all threads
		VLDGlobalDisable();
		const QString directory = QFileDialog::getExistingDirectory(this,
			tr("Select the directory for the plate solving files"), chosenDirectory());
		VLDGlobalEnable();
		if (!directory.isEmpty())
			directoryEdit->setText(QDir::toNativeSeparators(directory));
	}

	//
	// Show how much space is needed and available, and only allow the download
	// to be started if it can succeed.
	//
	void PlateSolveDownloadDlg::updateState()
	{
		const QString directory = chosenDirectory();
		spaceLabel->setStyleSheet(QString{});

		if (directory.isEmpty() || QDir::isRelativePath(directory))
		{
			spaceLabel->setText(tr("Please enter the full path of a directory."));
			downloadButton->setEnabled(false);
			return;
		}

		if (PlateSolveData::isInstalled(directory))
		{
			spaceLabel->setText(tr("The files are already present in this directory."));
			downloadButton->setText(tr("Use"));
			downloadButton->setEnabled(true);
			return;
		}

		downloadButton->setText(tr("Download"));
		const qint64 required = PlateSolveData::requiredBytes(directory);
		const qint64 available = PlateSolveData::availableBytes(directory);
		const QLocale locale;

		if (available < 0)
		{
			spaceLabel->setText(tr("Unable to determine the free space for this directory."));
			spaceLabel->setStyleSheet(QStringLiteral("QLabel { color: red }"));
			downloadButton->setEnabled(false);
			return;
		}

		QString text = tr("The files will use %1.  Free space needed while installing: %2.  Available: %3.")
			.arg(locale.formattedDataSize(PlateSolveData::installedBytes(directory)))
			.arg(locale.formattedDataSize(required))
			.arg(locale.formattedDataSize(available));
		if (available < required)
		{
			text += QChar{ '\n' } + tr("There is not enough free space.");
			spaceLabel->setStyleSheet(QStringLiteral("QLabel { color: red }"));
		}
		spaceLabel->setText(text);
		downloadButton->setEnabled(available >= required);
	}

	void PlateSolveDownloadDlg::setDownloading(const bool downloading)
	{
		directoryEdit->setEnabled(!downloading);
		browse->setEnabled(!downloading);
		downloadButton->setEnabled(!downloading);
		progressBar->setVisible(downloading);
		progressBar->setValue(0);
	}

	void PlateSolveDownloadDlg::download_clicked()
	{
		// Free space may have changed since the directory was entered
		updateState();
		if (!downloadButton->isEnabled())
			return;

		//
		// Record the directory now, so that an interrupted download is offered
		// for resumption next time.
		//
		const QString directory = chosenDirectory();
		PlateSolveData::setDirectory(directory);

		if (PlateSolveData::isInstalled(directory))
		{
			accept();
			return;
		}

		downloader = new PlateSolveDownloader(directory, PlateSolveData::bundles(), PlateSolveData::baseUrl(), this);
		downloader->setParentWindow(static_cast<quintptr>(winId()));
		// These are queued connections: the slots run on the UI thread
		connect(downloader, &PlateSolveDownloader::progressChanged, this, &PlateSolveDownloadDlg::downloadProgress);
		connect(downloader, &QThread::finished, this, &PlateSolveDownloadDlg::downloadFinished);

		cancelRequested = false;
		setDownloading(true);
		statusLabel->setText(tr("Connecting..."));
		downloader->start();
	}

	void PlateSolveDownloadDlg::downloadProgress(const QString& description, const int permille)
	{
		if (!isDownloading() || cancelRequested)
			return;
		statusLabel->setText(description);
		progressBar->setValue(permille);
	}

	void PlateSolveDownloadDlg::downloadFinished()
	{
		downloader->wait();
		const bool succeeded = downloader->succeeded();
		const QString error = downloader->errorMessage();
		downloader->deleteLater();
		downloader = nullptr;

		if (succeeded)
		{
			accept();
			return;
		}
		if (cancelRequested)
		{
			Inherited::reject();
			return;
		}

		setDownloading(false);
		updateState();
		statusLabel->setText(error);
	}

	//
	// Cancel button, Escape key or window close.  If a download is running ask
	// it to stop, and close the dialog once it has (see downloadFinished).
	//
	void PlateSolveDownloadDlg::reject()
	{
		if (isDownloading())
		{
			cancelRequested = true;
			downloader->requestInterruption();
			statusLabel->setText(tr("Cancelling..."));
			return;
		}
		Inherited::reject();
	}
}
