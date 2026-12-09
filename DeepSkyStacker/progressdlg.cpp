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
#include "ui/ui_OldProgressDlg.h"
#include "DeepSkyStacker.h"
#include "Multitask.h"

namespace DSS
{
	ProgressDlg::ProgressDlg(QWidget* parent) :
		QDialog{ parent },
		ProgressBase{},
		ui{ std::make_unique<Ui::OldProgressDlg>() }
	{
		ui->setupUi(this);
		setModal(true);
		// The only way out is the cancel button (which asks first).
		setWindowFlags(windowFlags() & ~(Qt::WindowContextHelpButtonHint | Qt::WindowCloseButtonHint));

		// Stop the layout jumping about as the second bar comes and goes.
		retainHiddenWidgetSize(*ui->ProcessText1);
		retainHiddenWidgetSize(*ui->ProcessText2);
		retainHiddenWidgetSize(*ui->ProgressBar1);
		retainHiddenWidgetSize(*ui->ProgressBar2);
		applyDetailVisible(false);

		connect(ui->StopButton, &QPushButton::clicked, this, &ProgressDlg::cancelPressed);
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
		if (!subDialogsDisabled_)
			if (auto* mainWindow = DeepSkyStacker::instance())
			{
				mainWindow->disableSubDialogs();
				subDialogsDisabled_ = true;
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
		if (!subDialogsDisabled_)
			return;
		subDialogsDisabled_ = false;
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
		ui->StopButton->setEnabled(enabled);
	}

	void ProgressDlg::applyMainRange(int minimum, int maximum)
	{
		// A 0,0 range shows a busy indicator.
		ui->ProgressBar1->setRange(minimum, maximum);
	}

	void ProgressDlg::applyMainValue(int value)
	{
		ui->ProgressBar1->setValue(value);
	}

	void ProgressDlg::applyMainText(const QString& text)
	{
		ui->ProcessText1->setText(text);
	}

	void ProgressDlg::applyDetailRange(int minimum, int maximum)
	{
		ui->ProgressBar2->setRange(minimum, maximum);
	}

	void ProgressDlg::applyDetailValue(int value)
	{
		ui->ProgressBar2->setValue(value);
	}

	void ProgressDlg::applyDetailText(const QString& text)
	{
		ui->ProcessText2->setText(text);
	}

	void ProgressDlg::applyDetailVisible(bool visible)
	{
		ui->ProcessText2->setVisible(visible);
		ui->ProgressBar2->setVisible(visible);
	}

	void ProgressDlg::applyTimeRemaining(const QString& text)
	{
		ui->TimeRemaining->setText(text);
	}

	void ProgressDlg::applyProcessorsUsed(int count)
	{
		ui->Processors->setText(tr("%n Processor(s) Used", nullptr, count));
	}

	void ProgressDlg::progressFinished(bool canceled)
	{
		done(canceled ? QDialog::Rejected : QDialog::Accepted);
	}

	void ProgressDlg::retainHiddenWidgetSize(QWidget& widget)
	{
		QSizePolicy policy = widget.sizePolicy();
		policy.setRetainSizeWhenHidden(true);
		widget.setSizePolicy(policy);
	}
}
