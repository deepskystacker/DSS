#pragma once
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
			parentWindow_ = window;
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

		const QString directory_;
		const std::vector<PlateSolveData::Bundle> bundles_;
		const QString baseUrl_;
		QString errorMessage_;
		bool succeeded_{ false };
		quintptr parentWindow_{ 0 };
		QString lastDescription_;
		int lastPermille_{ -1 };
	};
}
