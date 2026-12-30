/****************************************************************************
**
** Copyright (C) 2025 David C. Partridge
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
// ProgressDlg.cpp : Implements the NEW DeepSkyStacker Progress Dialog
//
#include "pch.h"
#include "progressdlg.h"
#include "ui/ui_ProgressDlg.h"
#include "DeepSkyStacker.h"
#include "Multitask.h"
#include <QtConcurrentRun>
#include <QThreadPool>

namespace DSS
{
	ProgressDlg::ProgressDlg(QWidget* parent) :
		QDialog{ parent },
		ProgressBase{},
		ui{ std::make_unique<Ui::ProgressDlg>() }
	{
		ui->setupUi(this);
		setModal(true);
		// The only way out is the cancel button (which asks first).
		setWindowFlags(windowFlags() & ~(Qt::WindowContextHelpButtonHint | Qt::WindowCloseButtonHint));

		// Stop the layout jumping about as the second bar comes and goes.
		retainHiddenWidgetSize(*ui->topLabel);
		retainHiddenWidgetSize(*ui->bottomLabel);
		retainHiddenWidgetSize(*ui->totalProgress);
		retainHiddenWidgetSize(*ui->partialProgress);
		applyDetailVisible(false);

		connect(ui->cancelButton, &QPushButton::clicked, this, &ProgressDlg::cancelPressed);
	}

	ProgressDlg::~ProgressDlg()
	{
		// Don't leave the main window's sub dialogs disabled if we die early.
		enableSubDialogs();
	}

	void ProgressDlg::showEvent(QShowEvent* event)
	{
		QDialog::showEvent(event);
		// Disable child dialogs of DeepSkyStackerDlg while we are up.
		if (!subDialogsDisabled)
			if (auto* mainWindow = DeepSkyStacker::instance())
			{
				mainWindow->disableSubDialogs();
				subDialogsDisabled = true;
			}
	}

	void ProgressDlg::closeEvent(QCloseEvent* event)
	{
		cancelPressed();
		event->ignore();
	}

	void ProgressDlg::reject()
	{
		// Escape key: ask, don't close.  We close in progressFinished().
		cancelPressed();
	}

	void ProgressDlg::done(int result)
	{
		enableSubDialogs();
		QDialog::done(result);
	}

	void ProgressDlg::enableSubDialogs()
	{
		if (!subDialogsDisabled)
			return;
		subDialogsDisabled = false;
		if (auto* mainWindow = DeepSkyStacker::instance())
			mainWindow->enableSubDialogs();
	}

	void ProgressDlg::cancelPressed()
	{
		if (isCanceled())
			return;

		if (QMessageBox::question(this, "DeepSkyStacker",
			tr("Are you sure you wish to cancel this operation?"),
			QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
		{
			// We stay up until the worker really has finished.
			cancel();
		}
	}

	//
	// ProgressBase display hooks
	//
	void ProgressDlg::applyTitleText(const QString& title)
	{
		if (!title.isEmpty())
			setWindowTitle(title);
	}

	void ProgressDlg::applyCancelEnabled(bool enabled)
	{
		ui->cancelButton->setEnabled(enabled);
	}

	void ProgressDlg::applyMainRange(int min, int max)
	{
		// A 0,0 range shows a busy indicator.
		ui->totalProgress->setRange(min, max);
	}

	void ProgressDlg::applyMainValue(int value)
	{
		ui->totalProgress->setValue(value);
	}

	void ProgressDlg::applyMainText(const QString& text)
	{
		ui->topLabel->setText(text);
	}

	void ProgressDlg::applyDetailRange(int min, int max)
	{
		ui->partialProgress->setRange(min, max);
	}

	void ProgressDlg::applyDetailValue(int value)
	{
		ui->partialProgress->setValue(value);
	}

	void ProgressDlg::applyDetailText(const QString& text)
	{
		ui->bottomLabel->setText(text);
	}

	void ProgressDlg::applyDetailVisible(bool visible)
	{
		ui->bottomLabel->setVisible(visible);
		ui->partialProgress->setVisible(visible);
	}

	void ProgressDlg::applyTimeRemaining(const QString& text)
	{
		ui->timeRemaining->setText(text);
	}

	void ProgressDlg::applyProcessorsUsed(int count)
	{
		ui->processors->setText(tr("%n Processor(s) Used", nullptr, count));
	}

	void ProgressDlg::progressFinished(bool cancel)
	{
		done(cancel ? QDialog::Rejected : QDialog::Accepted);
	}

	void ProgressDlg::retainHiddenWidgetSize(QWidget& widget)
	{
		QSizePolicy policy = widget.sizePolicy();
		policy.setRetainSizeWhenHidden(true);
		widget.setSizePolicy(policy);
	}

	bool runWithProgress(QWidget* parent, std::function<void(ProgressBars*)> work, const Questions questions)
	{
		ProgressDlg dlg{ parent };
		const QPointer<ProgressDlg> dialog{ &dlg };

		// The hooks are called on the worker thread.  Each does its job on the
		// GUI thread, in order.  (Nothing can be left queued for a dialog that
		// has gone: we do not return until the worker has finished.)
		const auto post = [dialog](auto&& fn)
		{
			if (dialog)
				QMetaObject::invokeMethod(dialog.data(), [dialog, fn]() { if (dialog) fn(*dialog); }, Qt::QueuedConnection);
		};

		ProgressBars::Hooks hooks;
		hooks.title = [post](const QString& title) { post([title](ProgressDlg& d) { d.setTitleText(title); }); };
		hooks.cancelEnabled = [post](bool enabled) { post([enabled](ProgressDlg& d) { d.setCancelEnabled(enabled); }); };
		hooks.mainText = [post](const QString& text) { post([text](ProgressDlg& d) { d.showMainText(text); }); };
		hooks.detailText = [post](const QString& text) { post([text](ProgressDlg& d) { d.showDetailText(text); }); };
		hooks.processors = [post](int count) { post([count](ProgressDlg& d) { d.showProcessorsUsed(count); }); };
		hooks.detail = [post](const QFuture<void>& f) { post([f](ProgressDlg& d) { d.setDetailFuture(f); }); };
		hooks.warning = [dialog, questions](const QString& text)
		{
			if (questions == Questions::AnswerNo)
			{
				// The text ends with the question, so say what became of it
				DSSBase::instance()->reportError(text + "\n\n" +
					QCoreApplication::translate("DSS::ProgressDlg", "This was answered with No, as nobody may have been there to ask."), "");
				return false;
			}
			bool answer{ true };
			if (dialog)
				QMetaObject::invokeMethod(dialog.data(), [&]()
					{
						answer = (QMessageBox::question(dialog.data(), "", text) == QMessageBox::Yes);
					}, Qt::BlockingQueuedConnection);
			return answer;
		};

		// Our own pool, so that we cannot starve (or be starved by) the tasks that
		// the kernel code runs on the global pool.
		QThreadPool pool;
		pool.setMaxThreadCount(1);

		// Nothing may escape the worker unreported: an exception rethrown here
		// would go into the event loop of whatever called us.  So we catch it
		// there, and tell the user once the dialog has gone.
		QString error;

		QFuture<void> future = QtConcurrent::run(&pool,
			[workFn = std::move(work), progressHooks = std::move(hooks), &error](QPromise<void>& promise)
			{
				try
				{
					ProgressBars progress{ promise, progressHooks };
					workFn(&progress);
				}
				catch (const std::exception& e)
				{
					error = QString::fromUtf8(e.what());
					if (error.isEmpty())
						error = QCoreApplication::translate("DSS::ProgressDlg", "Unknown error");
				}
				catch (ZException& ze)
				{
					QString name(ze.name());
					QString fileName(ze.locationAtIndex(0)->fileName());
					QString functionName(ze.locationAtIndex(0)->functionName());
					QString text(ze.text(0));

					error = QString("Exception %1 thrown from %2 Function: %3() Line: %4\n\n%5")
						.arg(name)
						.arg(fileName)
						.arg(functionName)
						.arg(ze.locationAtIndex(0)->lineNumber())
						.arg(text);

				}
				catch (...)
				{
					error = QCoreApplication::translate("DSS::ProgressDlg", "Unknown error");
				}
			});

		dlg.setFuture(future);
		dlg.exec();				// Closes itself when the worker has finished
		future.waitForFinished();	// (The worker has caught what it threw)

		if (!error.isEmpty())
		{
			// Not a message box of our own, as that would hold up batch stacking
			DSSBase::instance()->reportError(
				QCoreApplication::translate("DSS::ProgressDlg", "The operation failed: %1").arg(error), "",
				DSSBase::Severity::Critical);
			return false;
		}

		return !dlg.isCanceled();
	}

	void runOnGuiThread(const std::function<void()>& fn)
	{
		if (QThread::currentThread() == QCoreApplication::instance()->thread())
			fn();
		else
			QMetaObject::invokeMethod(QCoreApplication::instance(), fn, Qt::BlockingQueuedConnection);
	}
}
