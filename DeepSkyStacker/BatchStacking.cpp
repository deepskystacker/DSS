// BatchStacking.cpp : implementation file
//
#include "pch.h"
#include "BatchStacking.h"
#include "ui/ui_BatchStacking.h"
#include "ztrace.h"
#include "Workspace.h"
#include "StackingTasks.h"
#include "FrameList.h"
#include "progressdlg.h"
#include "StackingEngine.h"
#include "ChannelStackingEngine.h"
#include "TIFFUtil.h"
#include "FITSUtil.h"
#include "DeepSkyStacker.h"

namespace DSS

{
	class BatchMode
	{
	public: 
		BatchMode(FrameList* fl) : frameList{fl}
		{
			frameList->setBatchStacking(true);
			DeepSkyStacker::instance()->setCollectErrors(true);
		}
		~BatchMode()
		{
			frameList->setBatchStacking(false);
			DeepSkyStacker::instance()->setCollectErrors(false);
		}
		BatchMode(const BatchMode&) = delete;
		BatchMode(BatchMode&&) = delete;
		BatchMode& operator=(const BatchMode&) = delete;
		BatchMode& operator=(BatchMode&&) = delete;
	private:
		FrameList* frameList;
	};

	extern QStringList OUTPUTLIST_FILTERS;

	BatchStacking::BatchStacking(QWidget* parent) :
		Inherited(Behaviour::PersistGeometry, parent),
		stackingDlg{ dynamic_cast<StackingDlg*>(parent) },
		ui(new Ui::BatchStacking),
		m_fileListModel(new QStandardItemModel(this))
	{
		ZASSERT(nullptr != stackingDlg);
		ui->setupUi(this);
		connect(ui->buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
		connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
		connect(ui->addLists, &QAbstractButton::clicked, this, &BatchStacking::addLists);
		connect(ui->clearLists, &QAbstractButton::clicked, this, &BatchStacking::clearLists);

		ui->fileLists->setModel(m_fileListModel);
	}

	BatchStacking::~BatchStacking()
	{
		delete ui;
	}

	// Anything that goes wrong is given to reportError(), which keeps it for the
	// message that accept() shows when all the lists have been processed
	BatchStacking::Result BatchStacking::processList(const fs::path& fileList, QString& outputFile)
	{
		ZFUNCTRACE_RUNTIME();
		Result result = Result::Failed;
		Workspace workspace;
		CAllStackingTasks tasks;
		stackingDlg->clearList();		// Clear groups etc. for next filelist.

		workspace.Push();
		stackingDlg->frameList.loadFilesFromList(fileList);
		stackingDlg->frameList.fillTasks(tasks);
		tasks.ResolveTasks();

		// Registering can take a long time, so first check for anything that would only stop
		// the stacking afterwards.  The check uses the settings from the file list, so has to
		// be before Pop().
		if (!tasks.m_vStacks.empty() && tasks.isChannelCombining())
		{
			if (const QStringList problems = validateChannelCombination(tasks); !problems.isEmpty())
			{
				workspace.Pop();
				DSSBase::instance()->reportError(problems.join('\n'), "");
				return Result::Failed;
			}
		}

		if (const auto [verdict, reason] = stackingDlg->frameList.checkCompatibility();
			!tasks.m_vStacks.empty() && verdict != FrameList::Compatibility::Compatible)
		{
			workspace.Pop();
			DSSBase::instance()->reportError(tr("The checked pictures are not compatible: %1.").arg(reason), "");
			return Result::Failed;
		}

		if (!tasks.m_vStacks.empty())
		{
			bool bContinue = true;
			bool finished = false;
			CStackingEngine StackingEngine;

			// Gather what the worker thread needs: it must not touch the GUI objects.
			const bool needRegistering{ stackingDlg->frameList.countUnregisteredCheckedLightFrames() != 0 };
			const QString referenceFrame(stackingDlg->frameList.getReferenceFrame());
			const auto iff = workspace.value("Stacking/IntermediateFileFormat").toUInt();

			// Before stacking, as that removes the frames it can't use from the tasks
			const std::vector<fs::path> wanted = tasks.lightFramesToStack();

			const bool completed = runWithProgress(DeepSkyStacker::instance(), [&](ProgressBars* progress)
				{
					// First check that the images are registered
					if (needRegistering)
					{
						CRegisterEngine	RegisterEngine;
						bContinue = RegisterEngine.RegisterLightFrames(tasks, referenceFrame, false, progress);
					}

					if (bContinue)
					{
						// Only a message, as there may be nobody there to ask
						if (const QString difference = describeScaleDifferences(tasks); !difference.isEmpty())
							DSSBase::instance()->reportError(difference, "", DSSBase::Severity::Warning);

						if (!referenceFrame.isEmpty())
							StackingEngine.SetReferenceFrame(referenceFrame.toStdU16String());

						std::shared_ptr<CMemoryBitmap> pBitmap;
						StackingEngine.SetFileList(fileList);
						bContinue = StackingEngine.StackLightFrames(tasks, progress, pBitmap);
						if (bContinue)
						{
							fs::path file;

							if (StackingEngine.GetDefaultOutputFileName(file, fileList, iff == IFF_TIFF))
							{
								StackingEngine.WriteDescription(tasks, file);

								const QString strText(QCoreApplication::translate("BatchStacking", "Saving Final image in %1", "IDS_SAVINGFINAL").arg(QString::fromStdU16String(file.generic_u16string())));

								// A picture that couldn't be saved is a failure too
								if (iff == IFF_TIFF)
								{
									if (pBitmap->IsMonochrome())
										bContinue = WriteTIFF(file, pBitmap.get(), subBar(progress), TF_32BITGRAYFLOAT, TC_DEFLATE);
									else
										bContinue = WriteTIFF(file, pBitmap.get(), subBar(progress), TF_32BITRGBFLOAT, TC_DEFLATE);
								}
								else
								{
									if (pBitmap->IsMonochrome())
										bContinue = WriteFinalFITS(file, pBitmap.get(), subBar(progress), FF_32BITGRAYFLOAT);
									else
										bContinue = WriteFinalFITS(file, pBitmap.get(), subBar(progress), FF_32BITRGBFLOAT);
								}
								progress->endSub();
								if (!bContinue)
									DSSBase::instance()->reportError(QCoreApplication::translate("BatchStacking", "The final image could not be saved in %1")
										.arg(QString::fromStdU16String(file.generic_u16string())), "");
							}
							outputFile = QString::fromStdU16String(file.generic_u16string());
						}
					}
					finished = true;
				}, Questions::AnswerNo);
			// It isn't completed if the user cancelled or there was an exception,
			// but if there was an exception it didn't get to the end either
			if (finished && !completed)
				result = Result::Canceled;
			else if (bContinue && completed)
			{
				result = Result::Stacked;
				if (const QString unstacked = StackingEngine.describeUnstacked(wanted); !unstacked.isEmpty())
					DSSBase::instance()->reportError(unstacked, "");
			}
		}
		else if (std::error_code ec; !fs::is_regular_file(fileList, ec))
			DSSBase::instance()->reportError(tr("The file list could not be found."), "");
		else
			DSSBase::instance()->reportError(tr("There are no light frames to stack in the file list."), "");
		workspace.Pop();

		return result;
	}

	void BatchStacking::accept()
	{
		ZFUNCTRACE_RUNTIME();
		//
		// Tell the frameList it is doing batch processing.
		//
		BatchMode batchMode(&stackingDlg->frameList);

		long processedListCount = 0;
		bool canceled = false;
		QStringList failedLists;
		QStringList details;

		ZASSERT(nullptr != m_fileListModel);
		const auto rows = m_fileListModel->rowCount();
		for (auto i = 0; i < rows && !canceled; ++i) {
			auto item = m_fileListModel->item(i);
			ZASSERT(nullptr != item);
			if (item->checkState() == Qt::Checked) {
				const QString file = item->text();		// A copy, as the text is changed below
				QString outputFile;
				const Result result = processList(file.toStdString(), outputFile);
				canceled = result == Result::Canceled;
				// A cancelled list stays checked, like those after it, so that pressing OK
				// again carries on from there
				if (!canceled)
					item->setCheckState(Qt::Unchecked);
				++processedListCount;

				// The other lists are still processed if one fails, as the user may have left the
				// batch to run overnight.  There can be messages about a list that was stacked as
				// well, such as that some of its files were missing.
				QStringList messages = DeepSkyStacker::instance()->takeCollectedErrors();
				if (result == Result::Failed)
				{
					// Only the name, as long paths wrap badly.  The details have the whole path.
					failedLists.append(QFileInfo{ file }.fileName());
					if (messages.isEmpty())
						messages.append(tr("The light frames could not be stacked."));
				}
				// If the user cancelled, any messages are only the result of that
				if (!messages.isEmpty() && !canceled)
					details.append(file + ":\n\n" + messages.join("\n\n"));

				if (result == Result::Stacked) {
					item->setText(QStringLiteral("->") + outputFile);
					item->setEnabled(false);
					item->setCheckState(Qt::Unchecked);
				}
			}
		}

		if (!details.isEmpty())
		{
			QMessageBox box{ QMessageBox::Warning, "DeepSkyStacker",
				failedLists.isEmpty() ? tr("There were warnings about some of the file lists.")
					: tr("These file lists could not be stacked:\n\n%1").arg(failedLists.join('\n')),
				QMessageBox::Ok, this };
			// Shown when the user presses the "Show Details..." button
			box.setDetailedText(details.join("\n\n----------\n\n"));
			box.exec();
		}

		if (!processedListCount)
		{
			Inherited::accept();
		};
	}

	void BatchStacking::clearLists()
	{
		ZASSERT(nullptr != m_fileListModel);
		m_fileListModel->clear();
	}

	void BatchStacking::addLists()
	{
		QSettings settings;
		static const QString settingKey = QStringLiteral("Folders/ListFolder");
		const QString& baseDir = settings.value(settingKey, QString()).toString();
		//
		// Use the Qt Widget file dialog on Linux so that a file type filter specifying .cr2 also works for .CR2 files
		//
		QFileDialog::Options options;
#ifdef Q_OS_LINUX
		options = QFileDialog::DontUseNativeDialog;
#endif // Q_OS_LINUX

		// There are known memory leaks in the Windows file dialog, many of them
		// on the shell's own threads, so disable VLD for all threads
		VLDGlobalDisable();
		auto files = QFileDialog::getOpenFileNames(this, QString(), baseDir, OUTPUTLIST_FILTERS.join(QStringLiteral(";;")), nullptr, options);
		VLDGlobalEnable();

		const auto& filePaths = getFilePaths();
		QStringList pathsToAdd;
		for (const auto& file : files) {
			//TODO: this is doesn't take into account fs case-sensitivity
			//On the other hand filesystem::path::equivalent is probably way too heavy-duty for this purpose 
			const auto& nativeFilePath = QDir::toNativeSeparators(file);
			if (!filePaths.contains(file, Qt::CaseInsensitive)) {
				pathsToAdd.append(nativeFilePath);
			}
		}
		addItemsFor(pathsToAdd, true);

		if (!files.isEmpty()) {
			settings.setValue(settingKey, QFileInfo{ files.last() }.absolutePath());
		}
	}

	void BatchStacking::setMRUPaths(const std::vector<fs::path>& mruPaths)
	{
		QStringList filePaths;
		for (const auto& path : mruPaths) {
			filePaths.append(QString::fromStdU16String(path.generic_u16string()));
		}
		clearLists();
		addItemsFor(filePaths, false);
	}

	void BatchStacking::addItemsFor(const QStringList& paths, bool checked)
	{
		ZASSERT(nullptr != m_fileListModel);
		for (const auto& path : paths) {
			QStandardItem* item = new QStandardItem(path);
			item->setCheckable(true);
			item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
			item->setFlags(item->flags() & (~Qt::ItemIsEditable));
			m_fileListModel->appendRow(item);
		}
	}

	QStringList BatchStacking::getFilePaths() const
	{
		ZASSERT(nullptr != m_fileListModel);
		QStringList filePaths;
		const auto rows = m_fileListModel->rowCount();
		for (auto i = 0; i < rows; ++i) {
			auto item = m_fileListModel->item(i);
			ZASSERT(nullptr != item);
			filePaths.append(item->text());
		}
		return filePaths;
	}

}
