/****************************************************************************
**
** Copyright (C) 2020, 2022, 2026 David C. Partridge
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
// RegisterSettings.cpp : implementation file
//
#include "pch.h"
#include "RegisterSettings.h"
#include "ui/ui_RegisterSettings.h"
#include "Workspace.h"
#include "DeepSkyStacker.h"
#include "StackingDlg.h"
#include "progressdlg.h"
#include "RecommendedSettings.h"
#include "StackSettings.h"
#include "RegisterEngine.h"
#include "PlateSolveDownloadDlg.h"
#include "ChannelCombinationSettings.h"

extern bool		g_bShowRefStars;

namespace DSS
{
	RegisterSettings::RegisterSettings(QWidget* parent) :
		QDialog(parent),
		ui(new Ui::RegisterSettings),
		workspace(new Workspace()),
		initialised(false),
		forceRegister(false),
		stackAfter(false),
		percentStack(0.0),
		noDarks(true),
		noFlats(true),
		noOffsets(true),
		detectionThreshold{ 0 },
		medianFilter(false),
		pStackingTasks(nullptr),
		settingsOnly(false)
	{
		ui->setupUi(this);

		perCentValidator = new QIntValidator(0, 100, this);
		ui->percentStack->setValidator(perCentValidator);

		workspace->Push();
	}


	RegisterSettings::~RegisterSettings()
	{
		delete ui;
	}

	void RegisterSettings::connectSignalsToSlots()
	{
		connect(ui->buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
		connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

		connect(ui->forceRegister, &QCheckBox::checkStateChanged, this, &RegisterSettings::forceRegister_stateChanged);
		connect(ui->plateSolve, &QCheckBox::checkStateChanged, this, &RegisterSettings::plateSolve_stateChanged);
		connect(ui->hotPixels, &QCheckBox::checkStateChanged, this, &RegisterSettings::hotPixels_stateChanged);
		connect(ui->stackAfter, &QGroupBox::clicked, this, &RegisterSettings::stackAfter_clicked);
		connect(ui->percentStack, &QLineEdit::editingFinished, this, &RegisterSettings::percentStack_editingFinished);

		connect(ui->recommendedSettings, &QPushButton::pressed, this, &RegisterSettings::recommendedSettings_clicked);
		connect(ui->stackingSettings, &QPushButton::pressed, this, &RegisterSettings::stackingSettings_clicked);

		connect(ui->luminanceThreshold, &QSlider::valueChanged, this, &RegisterSettings::luminanceThreshold_valueChanged);
		connect(ui->checkBox_autoThreshold, &QCheckBox::checkStateChanged, this, &RegisterSettings::autoThreshold_changed);
		connect(ui->computeDetectedStars, &QPushButton::pressed, this, &RegisterSettings::computeDetectedStars_clicked);
		connect(ui->medianFilter, &QCheckBox::checkStateChanged, this, &RegisterSettings::medianFilter_stateChanged);
	}


	void RegisterSettings::autoThreshold_changed(const int state)
	{
		ui->luminanceThreshold->setEnabled(state == 0);
		ui->label_4->setEnabled(state == 0);
		this->detectionThreshold = static_cast<uint>(state == 0 ? ui->luminanceThreshold->value() : 0);
	}

	void RegisterSettings::onInitDialog()
	{
		QSettings settings;
		QString string;
		bool plateSolve = workspace->value("Register/PlateSolve", false).toBool();
		// bool checked = false;

		//
		// Restore Window position etc..
		//
		QByteArray ba = settings.value("Dialogs/RegisterSettings/geometry").toByteArray();
		if (!ba.isEmpty())
		{
			restoreGeometry(ba);
		}
		else
		{
			//
			// Get main Window rectangle
			//
			const QRect r{ DeepSkyStacker::instance()->rect() };
			QSize size = this->size();

			int top = (r.top() + (r.height() / 2) - (size.height() / 2));
			int left = (r.left() + (r.width() / 2) - (size.width() / 2));
			move(left, top);
		}
		string = workspace->value("Register/PercentStack", "80").toString();
		ui->percentStack->setText(string);
		percentStack = string.toUInt();

		stackAfter = workspace->value("Register/StackAfter", false).toBool();
		ui->stackAfter->setChecked(stackAfter);
		ui->percentStack->setEnabled(stackAfter);

		//
		// Do we want to plate solve the images to do the registration?
		//
		ui->plateSolve->setChecked(plateSolve);

		ui->hotPixels->setChecked(workspace->value("Register/DetectHotPixels", false).toBool());

		const uint thresholdValue = workspace->value("Register/UseAutoThreshold", true).toBool()
			? 0
			: workspace->value("Register/DetectionThreshold", 10).toUInt();
		ui->luminanceThreshold->setSliderPosition(thresholdValue);
		ui->luminancePercent->setText(QString("%1%").arg(thresholdValue));

		this->detectionThreshold = thresholdValue;

		ui->checkBox_autoThreshold->setChecked(detectionThreshold == 0);

		ui->medianFilter->setChecked(workspace->value("Register/ApplyMedianFilter", false).toBool());

		DSS::StackingDlg& stackingDlg = DeepSkyStacker::instance()->getStackingDlg();
		//
		// If there are any stackable light frames, set up the 
		// stacking related stuff
		//
		if (stackingDlg.checkedImageCount(PICTURETYPE_LIGHTFRAME) > 0)
		{
			firstLightFrame = stackingDlg.getFirstCheckedLightFrame();

			forceRegister = stackingDlg.countUnregisteredCheckedLightFrames() == 0;
			noDarks = stackingDlg.checkedImageCount(PICTURETYPE_DARKFRAME) == 0;
			noFlats = stackingDlg.checkedImageCount(PICTURETYPE_FLATFRAME) == 0;
			noOffsets = stackingDlg.checkedImageCount(PICTURETYPE_OFFSETFRAME) == 0;
		}

		// Enable the computeDetected Stars button if there's a stackable light frame
		ui->computeDetectedStars->setEnabled(!firstLightFrame.empty());
		if (settingsOnly)
		{
			ui->recommendedSettings->setEnabled(false);
			ui->stackingSettings->setEnabled(false);

			ui->actionsTab->setEnabled(false);

			ui->tabWidget->setCurrentWidget(ui->advancedTab);
		}
		else
		{
			if (noDarks || noFlats || noOffsets)
			{
				if (noDarks && noFlats && noOffsets)
					string = tr("Don't forget to add and check dark, flat and offset frames before stacking.",
						"IDS_CHECK_DARKFLATOFFSET");
				else if (noDarks && noFlats)
					string = tr("Don't forget to add and check dark and flat frames before stacking.",
						"IDS_CHECK_DARKFLAT");
				else if (noDarks && noOffsets)
					string = tr("Don't forget to add and check dark and offset frames before stacking.",
						"IDS_CHECK_DARKOFFSET");
				else if (noFlats && noOffsets)
					string = tr("Don't forget to add and check flat and offset frames before stacking.",
						"IDS_CHECK_FLATOFFSET");
				else if (noDarks)
					string = tr("Don't forget to add and check dark frames before stacking.",
						"IDS_CHECK_DARK");
				else if (noFlats)
					string = tr("Don't forget to add and check flat frames before stacking.",
						"IDS_CHECK_FLAT");
				else if (noOffsets)
					string = tr("Don't forget to add and check offset frames before stacking.",
						"IDS_CHECK_OFFSET");

				switch (noDarks + noFlats + noOffsets)
				{
				case 3:
					ui->stackWarning->setStyleSheet(
						"QLabel { color: black; background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1,"
						"stop:0 rgb(252, 220, 221), stop:1 rgb(255, 64, 64)) }");
					break;
				case 2:
					ui->stackWarning->setStyleSheet(
						"QLabel { color: black; background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1,"
						"stop:0 rgb(252, 220, 221), stop:1 rgb(255, 171, 63)) }");
					break;
				case 1:
					ui->stackWarning->setStyleSheet(
						"QLabel { color: black; background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1,"
						"stop:0 rgb(252, 220, 221), stop:1 rgb(255, 234, 63)) }");
					break;
				default: break;
				};
			}
			else
			{
				string = tr("darks, flats and offsets/bias checked.",
					"IDS_CHECK_ALLOK");
				ui->stackWarning->setStyleSheet(
					"QLabel { color: black; background-color: qlineargradient(x1:0, y1:0, x2:1, y2:1,"
					"stop:0 rgb(229, 255, 193), stop:1 rgb(21, 223, 33)) }");
			};
			ui->stackWarning->setText(string);

		}

		ui->forceRegister->setChecked(forceRegister);
		// The signals aren't connected yet, so set the enabled states explicitly
		updatePlateSolve();
		updateDetectionControls();
		connectSignalsToSlots();

		//
		// Plate solving may already be selected, but the files it needs have
		// gone.  Check once this dialog is on the screen (we're still inside
		// its showEvent), so that the download dialog appears on top of it.
		//
		QTimer::singleShot(0, this, &RegisterSettings::checkPlateSolveData);
	}

	void RegisterSettings::forceRegister_stateChanged(int)
	{
		//
		// Only used by StackingDlg.cpp by invoking isForceRegister() after 
		// calling exec() on this dialog.  So only held as a class variable
		//
		forceRegister = ui->forceRegister->isChecked();
	}

	void RegisterSettings::plateSolve_stateChanged(int)
	{
		const bool plateSolve = ui->plateSolve->isChecked();

		// If the files can't be had turn plate solving back off, which calls
		// this slot again
		if (plateSolve && !PlateSolveDownloadDlg::ensureDataAvailable(this))
		{
			ui->plateSolve->setChecked(false);
			return;
		}

		workspace->setValue("Register/PlateSolve", plateSolve);

		//
		// Plate solving records where each frame is on the sky, so have stacking
		// use that to align them.  The user can still turn it off again in the
		// stacking settings, and turning plate solving off leaves it alone
		// because it also applies to files that already contain WCS data.
		//
		if (plateSolve)
			workspace->setValue("Stacking/UseWCS", true);

		updatePlateSolve();
		updateDetectionControls();
	}

	//
	// Channel combination can only align the frames by plate solving, so while it
	// is on plate solving can't be turned off.  Otherwise the user would only find
	// out when stacking, and have to register all the light frames again.
	//
	void RegisterSettings::updatePlateSolve()
	{
		const bool needed = ChannelCombinationSettings::load().enabled;
		const bool plateSolve = ui->plateSolve->isChecked();

		// If it is off although it is needed (the user didn't download the files),
		// the user must still be able to turn it on
		ui->plateSolve->setEnabled(!needed || !plateSolve);

		QString note;
		if (needed && plateSolve)
			note = tr("Channel combination needs plate solving.  To turn it off, first turn off channel combination in the stacking settings.");
		else if (needed)
			note = tr("Channel combination can't be used without plate solving.  Turn on plate solving, or turn off channel combination in the stacking settings.");
		ui->plateSolveNote->setText(note);
		ui->plateSolveNote->setVisible(!note.isEmpty());
	}

	void RegisterSettings::checkPlateSolveData()
	{
		// It may be off although channel combination needs it, if the settings came
		// from a file list or were saved by an earlier version.  Turning it on calls
		// plateSolve_stateChanged(), which also checks for the files.
		if (!ui->plateSolve->isChecked() && ChannelCombinationSettings::load().enabled)
			ui->plateSolve->setChecked(true);
		else if (ui->plateSolve->isChecked() && !PlateSolveDownloadDlg::ensureDataAvailable(this))
			ui->plateSolve->setChecked(false);
	}

	//
	// The star detection controls don't apply when plate solving
	//
	void RegisterSettings::updateDetectionControls()
	{
		const bool detect = !ui->plateSolve->isChecked();
		const bool manualThreshold = detect && !ui->checkBox_autoThreshold->isChecked();

		ui->luminanceThreshold->setEnabled(manualThreshold);
		ui->label_4->setEnabled(manualThreshold);
		ui->checkBox_autoThreshold->setEnabled(detect);
		// Computing the number of stars needs a light frame to work on
		ui->computeDetectedStars->setEnabled(detect && !firstLightFrame.empty());
		ui->medianFilter->setEnabled(detect);
	}

	void RegisterSettings::hotPixels_stateChanged(const int state)
	{
		const bool detectHotPixels = state != 0; //ui->hotPixels->isChecked();
		ui->hotPixels->setChecked(detectHotPixels); // If we were explicitly called, update the checkbox.
		workspace->setValue("Register/DetectHotPixels", detectHotPixels);
	}

	void RegisterSettings::stackAfter_clicked()
	{
		stackAfter = ui->stackAfter->isChecked();
		workspace->setValue("Register/StackAfter", stackAfter);
		// Enable stack after input field
		ui->percentStack->setEnabled(stackAfter);

	}

	void RegisterSettings::percentStack_editingFinished()
	{
		percentStack = ui->percentStack->text().toUInt();
		workspace->setValue("Register/PercentStack", percentStack);
	}

	void RegisterSettings::luminanceThreshold_valueChanged(int newValue)
	{
		if (detectionThreshold != static_cast<uint>(newValue))
		{
			detectionThreshold = newValue;
			// Display new value
			ui->luminancePercent->setText(QString("%1%").arg(newValue, 3));
		}
	}

	void RegisterSettings::computeDetectedStars_clicked()
	{
		// Retrieve the first checked light frame of the list
		CLightFrameInfo				fi;

		QFileInfo info(firstLightFrame);
		QString fileName = info.fileName();

		QString string = tr("Registering %1", "IDS_REGISTERINGNAME").arg(fileName);

		const fs::path lightFrame{ firstLightFrame };
		const double threshold{ static_cast<double>(detectionThreshold) / 100.0 };
		const bool median{ medianFilter };
		DSS::runWithProgress(DeepSkyStacker::instance(), [&](DSS::ProgressBars* progress)
			{
				progress->beginMain(string, 0, false);
				progress->setJointProgress(true);
				fi.RegisterPicture(lightFrame, threshold, true, median, subBar(progress));
				progress->setJointProgress(false);
			});

		string = tr("%1 star(s)", "IDC_NRSTARS").arg(fi.m_vStars.size());
		ui->starCount->setText(string);
	}

	void RegisterSettings::medianFilter_stateChanged(const int state)
	{
		this->medianFilter = state != 0; //ui->medianFilter->isChecked();
		ui->medianFilter->setChecked(medianFilter); // If we were explicitly called, update the checkbox.
		workspace->setValue("Register/ApplyMedianFilter", medianFilter);
	}

	void RegisterSettings::recommendedSettings_clicked()
	{
		RecommendedSettings		dlg;

		dlg.setStackingTasks(pStackingTasks);

		if (dlg.exec())
		{
			if (pStackingTasks)
				pStackingTasks->UpdateTasksMethods();

			ui->medianFilter->setChecked(workspace->value("Register/ApplyMedianFilter").toBool());
		};
	}

	void RegisterSettings::stackingSettings_clicked()
	{
		StackSettings dlg(this);

		if (pStackingTasks)
		{
			dlg.setTabVisibility(pStackingTasks->AreDarkUsed(),
				pStackingTasks->AreFlatUsed(),
				pStackingTasks->AreBiasUsed());

			//
			// Is comet data available?
			//
			if (pStackingTasks->IsCometAvailable())
				dlg.enableCometStacking(true);
		}

		if (!ui->stackAfter->isChecked())
			dlg.setRegisteringOnly(true);

		dlg.setStackingTasks(pStackingTasks);

		if (dlg.exec() && pStackingTasks)
			pStackingTasks->UpdateTasksMethods();

		//
		// Enabling channel combination in that dialog turns on plate solving, and
		// disabling it allows plate solving to be turned off, so show it here.  The
		// signal is blocked as nothing is to be changed: the slot would turn "use
		// WCS" back on if the user has just turned it off.
		//
		{
			const QSignalBlocker blocker{ ui->plateSolve };
			ui->plateSolve->setChecked(workspace->value("Register/PlateSolve", false).toBool());
		}
		updatePlateSolve();
		updateDetectionControls();
	}

	void RegisterSettings::accept()
	{
		QSettings settings;

		settings.setValue("Dialogs/RegisterSettings/geometry", saveGeometry());

		// Save the luminance detection threshold which wasn't saved in 
		// the valueChanged() slot
		workspace->setValue("Register/DetectionThreshold", detectionThreshold);
		workspace->setValue("Register/UseAutoThreshold", detectionThreshold == 0);
		//
		// Pop the preserved workspace setting and discard the saved values
		//
		workspace->Pop(false);

		//
		// Harden the workspace changes
		//
		workspace->saveSettings();

		Inherited::accept();
	}

	void RegisterSettings::reject()
	{
		QSettings settings;

		settings.setValue("Dialogs/RegisterSettings/geometry", saveGeometry());

		//
		// Pop the preserved workspace setting and restore the status quo ante 
		//
		workspace->Pop(true);

		Inherited::reject();

	}

	void RegisterSettings::showEvent(QShowEvent* event)
	{
		if (!event->spontaneous())
		{
			if (!initialised)
			{
				initialised = true;
				onInitDialog();
			}
		}
		// Invoke base class showEvent()
		return Inherited::showEvent(event);
	}
}
