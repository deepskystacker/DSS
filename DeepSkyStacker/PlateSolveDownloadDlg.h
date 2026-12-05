#pragma once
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
