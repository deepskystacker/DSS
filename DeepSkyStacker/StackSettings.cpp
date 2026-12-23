#include "pch.h"
#include "StackSettings.h"
#include "ui/ui_StackSettings.h"
#include "Workspace.h"
#include "DeepSkyStacker.h"
#include "Multitask.h"
#include "avx_simd_check.h"
#include "ResultParameters.h"
#include "CometStacking.h"
#include "AlignmentParameters.h"
#include "IntermediateFiles.h"
#include "PostCalibration.h"
#include "OutputTab.h"
#include "ChannelCombination.h"
#include "StackingParameters.h"

namespace DSS
{
	StackSettings::StackSettings(QWidget* parent) :
		QDialog(parent),
		ui(new Ui::StackSettings),
		initialised(false),
		startingTab(-1),
		registeringOnly(false),
		cometStacking(false),
		enableDark(false),
		enableFlat(false),
		enableBias(false),
		enableAll(false),
		customRectEnabled{ false },
		pStackingTasks(nullptr)

	{
		ui->setupUi(this);
		connect(ui->buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
		connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

		m_resultParameters = new ResultParameters(this);
		m_cometStacking = new CometStacking(this);
		m_alignmentParameters = new AlignmentParameters(this);
		m_intermediateFiles = new IntermediateFiles(this, registeringOnly);
		m_postCalibration = new PostCalibration(this);
		m_outputTab = new OutputTab(this);
		m_channelCombination = new ChannelCombination(this);

		m_lightFrames = new StackingParameters(this, PICTURETYPE_LIGHTFRAME);
		m_darkFrames = new StackingParameters(this, PICTURETYPE_DARKFRAME);
		m_flatFrames = new StackingParameters(this, PICTURETYPE_FLATFRAME);
		m_biasFrames = new StackingParameters(this, PICTURETYPE_OFFSETFRAME);

		resultTab = ui->tabWidget->addTab(m_resultParameters, m_resultParameters->windowTitle());
		cometTab = ui->tabWidget->addTab(m_cometStacking, m_cometStacking->windowTitle());;
		lightTab = ui->tabWidget->addTab(m_lightFrames, tr("Light", "IDS_TYPE_LIGHT"));;
		channelTab = ui->tabWidget->addTab(m_channelCombination, tr("Channel Combination", "IDS_CHANNELCOMBINATION"));
		// The changes can't be accepted while the channel combination settings are contradictory
		connect(m_channelCombination, &ChannelCombination::validityChanged, this, [this](const bool valid)
			{
				ui->buttonBox->button(QDialogButtonBox::Ok)->setEnabled(valid || !ui->tabWidget->isTabEnabled(channelTab));
			});
		darkTab = ui->tabWidget->addTab(m_darkFrames, tr("Dark", "IDS_TYPE_DARK"));;
		flatTab = ui->tabWidget->addTab(m_flatFrames, tr("Flat", "IDS_TYPE_FLAT"));;
		biasTab = ui->tabWidget->addTab(m_biasFrames, tr("Bias/Offset", "IDS_TYPE_OFFSET"));
		alignmentTab = ui->tabWidget->addTab(m_alignmentParameters, m_alignmentParameters->windowTitle());
		intermediateTab = ui->tabWidget->addTab(m_intermediateFiles, m_intermediateFiles->windowTitle());
		postCalibrationTab = ui->tabWidget->addTab(m_postCalibration, m_postCalibration->windowTitle());;
		outputTab = ui->tabWidget->addTab(m_outputTab, m_outputTab->windowTitle());

		ui->tabWidget->setTabEnabled(resultTab, false);
		ui->tabWidget->setTabEnabled(cometTab, false);
		ui->tabWidget->setTabEnabled(channelTab, false);
		ui->tabWidget->setTabEnabled(darkTab, false);
		ui->tabWidget->setTabEnabled(flatTab, false);
		ui->tabWidget->setTabEnabled(biasTab, false);
		ui->tabWidget->setTabEnabled(alignmentTab, false);
		ui->tabWidget->setTabEnabled(intermediateTab, false);
		ui->tabWidget->setTabEnabled(postCalibrationTab, false);
		ui->tabWidget->setTabEnabled(outputTab, false);

		//
		// If the user selects a tab we want to know.
		//
		connect(ui->tabWidget, &QTabWidget::currentChanged, this, &StackSettings::tabChanged);

		Workspace workspace;
		workspace.Push();
	}

	StackSettings::~StackSettings()
	{
		delete ui;
	}

	void StackSettings::onInitDialog()
	{
		QSettings settings;

		//
		// Restore Window position etc..
		//
		QByteArray ba = settings.value("Dialogs/StackSettings/geometry").toByteArray();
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

		//
		// Get number of processors we're allowed to use.   Normally this is the number of
		// real cores available, but this can artificially be limited by setting  
		// "MaxProcessors" to a specific value in the application settings (registry or ini file).
		//
		// If this is done the the number used will be min("MaxProcessors", cores)
		//
		ui->reducePriority->setChecked(Multitask::GetReducedThreadsPriority());

		// Get the number of processers we have available.
		int processors = Multitask::GetNrProcessors(true);

		if (processors > 1)
		{
			const auto processorCountSetting = QSettings{}.value("MaxProcessors", uint{ 0 }).toUInt();

			ui->processorCountSpinBox->setRange(1, processors);
			ui->processorCountSpinBox->setEnabled(true);
			ui->processorCountSpinBox->setValue((0 == processorCountSetting) ? processors : processorCountSetting);
		}
		else
		{
			ui->processorCountSpinBox->setRange(1, 1);
			ui->processorCountSpinBox->setEnabled(false);
			ui->processorCountSpinBox->setValue(1);
		}

		// Check if we're allowed to use SIMD vectorized code.
		const bool cpuSupportsAvx2 = AvxSimdCheck::checkAvx2CpuSupport();
		ui->useSimd->setChecked(cpuSupportsAvx2 && Multitask::GetUseSimd());
		ui->useSimd->setDisabled(!cpuSupportsAvx2);

		//
		// Get the temporary files folder
		//
		QString folder(CAllStackingTasks::GetTemporaryFilesFolder());
		ui->tempFilesFolder->setText(folder);

		if (-1 != startingTab)
		{
			ui->tabWidget->setCurrentIndex(startingTab);
			emit tabChanged(startingTab);
		}
		else if (ui->tabWidget->isTabEnabled(resultTab) && resultTab != ui->tabWidget->currentIndex())
		{
			ui->tabWidget->setCurrentIndex(resultTab);
			emit tabChanged(resultTab);
		}

		updateControls();
	}

	void StackSettings::updateControls()
	{
		if (registeringOnly)
		{
			if (enableDark || enableAll)
				ui->tabWidget->setTabEnabled(darkTab, true);
			if (enableFlat || enableAll)
				ui->tabWidget->setTabEnabled(flatTab, true);
			if (enableBias || enableAll)
				ui->tabWidget->setTabEnabled(biasTab, true);
			ui->tabWidget->setTabEnabled(intermediateTab, false);
		}
		else
		{
			ui->tabWidget->setTabEnabled(resultTab, true);
			ui->tabWidget->setTabEnabled(channelTab, true);
			if (cometStacking || enableAll)
				ui->tabWidget->setTabEnabled(cometTab, true);
			if (enableDark || enableAll)
				ui->tabWidget->setTabEnabled(darkTab, true);
			if (enableFlat || enableAll)
				ui->tabWidget->setTabEnabled(flatTab, true);
			if (enableBias || enableAll)
				ui->tabWidget->setTabEnabled(biasTab, true);
			ui->tabWidget->setTabEnabled(alignmentTab, true);
			ui->tabWidget->setTabEnabled(intermediateTab, true);
			ui->tabWidget->setTabEnabled(postCalibrationTab, true);
			ui->tabWidget->setTabEnabled(outputTab, true);
		};
	}

	void StackSettings::tabChanged(int tab)
	{
		QWidget* which = ui->tabWidget->widget(tab);
		if (nullptr != which)
			QMetaObject::invokeMethod(which, "onSetActive");
	}

	void StackSettings::on_chooseFolder_clicked(bool)
	{
		// There are known memory leaks in the Windows file dialog, many of them
		// on the shell's own threads, so disable VLD for all threads
		VLDGlobalDisable();
		QString dir =
			QFileDialog::getExistingDirectory(this, tr("Select Temporary Files Folder", "IDS_RECAP_SELECTTEMPFOLDER"),
				ui->tempFilesFolder->text(),
				QFileDialog::ShowDirsOnly
				| QFileDialog::DontResolveSymlinks
#ifdef Q_OS_LINUX
				//
				// Use the Qt Widget file dialog on Linux so that a file type filter specifying .cr2 also works for .CR2 files
				//
				| QFileDialog::DontUseNativeDialog
#endif // Q_OS_LINUX
				);
		VLDGlobalEnable();

		if (dir.length() > 0)
		{
			ui->tempFilesFolder->setText(dir);
		}

	}

	void StackSettings::accept()
	{
		// The OK button is disabled in this case, but Enter could still get here
		if (ui->tabWidget->isTabEnabled(channelTab) && !m_channelCombination->problem().isEmpty())
		{
			ui->tabWidget->setCurrentIndex(channelTab);
			return;
		}

		QSettings settings;
		Workspace workspace;

		settings.setValue("Dialogs/StackSettings/geometry", saveGeometry());

		//
		// Pop the preserved workspace setting and discard the saved values
		//
		workspace.Pop(false);

		//
		// Harden the workspace changes
		//
		workspace.saveSettings();

		// Save the maximum number of processors we're allowed to use,
		// and whether to run threads at reduced priority
		//
		Multitask::setMaxProcessors(ui->processorCountSpinBox->value());
		Multitask::SetReducedThreadsPriority(ui->reducePriority->isChecked());

		// Save whether to use SIMD vectorized code.
		Multitask::SetUseSimd(ui->useSimd->isChecked());

		//
		// Save the temporary files folder
		//
		CAllStackingTasks::SetTemporaryFilesFolder(ui->tempFilesFolder->text());

		//
		// Ask the output tab to save the Output Settings direct to QSettings
		//
		m_outputTab->saveOutputSettings();

		Inherited::accept();
	}

	void StackSettings::reject()
	{
		QSettings settings;
		Workspace workspace;

		settings.setValue("Dialogs/StackSettings/geometry", saveGeometry());

		//
		// Pop the preserved workspace setting and restore the status quo ante 
		//
		workspace.Pop(true);

		Inherited::reject();
	}

	void StackSettings::showEvent(QShowEvent* event)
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

	void StackSettings::changeEvent(QEvent* event)
	{
		if (event->type() == QEvent::LanguageChange)
		{
			ui->retranslateUi(this);
		}
		Inherited::changeEvent(event);
	}

	StackSettings& StackSettings::setStackingTasks(CAllStackingTasks* tasks) noexcept
	{
		pStackingTasks = tasks;
		m_resultParameters->setStackingTasks(pStackingTasks);
		m_channelCombination->setStackingTasks(pStackingTasks);
		return *this;
	}
}
