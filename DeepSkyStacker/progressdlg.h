#pragma once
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
// ProgressDlg.h : Defines the NEW DSS Progress Dialog class
//
#include <functional>
#include <memory>
#include <QDialog>
#include "DSSProgress.h"

namespace DSS
{
	namespace Ui {
		class ProgressDlg;
	}

	//
	// The GUI progress dialog, driven by QFuture progress via ProgressBase
	// (see DSSProgress.h).  It has two progress bars, as the old dialog did.
	//
	//   auto future = QtConcurrent::run([](QPromise<void>& promise)
	//   {
	//       promise.setProgressRange(0, nSteps);
	//       for (int i = 0; i < nSteps && !promise.isCanceled(); ++i)
	//       {
	//           doStep(i);
	//           promise.setProgressValueAndText(i + 1, "Doing step...");
	//       }
	//   });
	//   ProgressDlg dlg{ parent };
	//   dlg.setFuture(future);
	//   dlg.exec();	// Returns when the future finishes
	//
	// exec() returns QDialog::Accepted if the work ran to completion and
	// QDialog::Rejected if it was cancelled, after the worker has returned.
	//
	class ProgressDlg final : public QDialog, public ProgressBase
	{
		Q_OBJECT

	public:
		explicit ProgressDlg(QWidget* parent = nullptr);
		~ProgressDlg() override;

	protected:
		void showEvent(QShowEvent* event) override;
		void closeEvent(QCloseEvent* event) override;
		void done(int result) override;

		// ProgressBase
		void applyTitleText(const QString& title) override;
		void applyCancelEnabled(bool enabled) override;
		void applyMainRange(int minimum, int maximum) override;
		void applyMainValue(int value) override;
		void applyMainText(const QString& text) override;
		void applyDetailRange(int minimum, int maximum) override;
		void applyDetailValue(int value) override;
		void applyDetailText(const QString& text) override;
		void applyDetailVisible(bool visible) override;
		void applyTimeRemaining(const QString& text) override;
		void applyProcessorsUsed(int count) override;
		void progressFinished(bool canceled) override;

	public slots:
		// Escape and the close button ask for confirmation instead of closing.
		void reject() override;

	private slots:
		void cancelPressed();

	private:
		std::unique_ptr<Ui::ProgressDlg> ui;
		bool subDialogsDisabled{ false };

		void enableSubDialogs();
		static void retainHiddenWidgetSize(QWidget& widget);
	};

	//
	// Run long running work on a worker thread with a ProgressDlg showing its
	// progress, and wait for it (the GUI stays responsive).
	//
	// The work is given the ProgressBars to pass to the kernel code: stage
	// functions take it, and pass subBar(progress) to the leaf code (which
	// takes the QPromise of the bar to use).  The dialog watches the
	// promises.  The work should return early, as the kernel code does, if
	// progress->isCanceled().
	//
	// The work runs on another thread, so it must not touch widgets or other
	// objects of the GUI thread: gather what it needs beforehand, pass results
	// out through captured variables (it has finished when we return), and
	// do the GUI updates afterwards - or use runOnGuiThread().
	//
	// An exception from the work is reported to the user in a message box.
	//
	// The work can ask whether to go on in spite of a problem.  With
	// Questions::AnswerNo the user isn't asked, as they may not be there: the
	// problem is given to reportError() and the answer is No.
	//
	// Returns false if the user cancelled or the work failed.
	//
	enum class Questions
	{
		Ask,
		AnswerNo
	};
	bool runWithProgress(QWidget* parent, std::function<void(ProgressBars*)> work, Questions questions = Questions::Ask);

	// For use by the work: run fn on the GUI thread and wait for it to finish.
	void runOnGuiThread(const std::function<void()>& fn);
}
