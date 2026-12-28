/****************************************************************************
**
** Copyright (C) 2024 David C. Partridge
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
// SavePicture.cpp : implementation file
//
#include "pch.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QGroupBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListView>
#include <QRadioButton>
#include <QVBoxLayout>

#include "SavePicture.h"

namespace
{
	const QStringList tiffSuffixes{ "tif", "tiff" };
	const QStringList fitsSuffixes{ "fits", "fit", "fts" };
}

namespace DSS
{
	SavePicture::SavePicture(QWidget* parent, const QString& caption, const QString& directory, const QString& filter) :
		QFileDialog(parent, caption, directory, filter),
		compressionGroup{ new QGroupBox(this) },
		compressionLayout{ new QHBoxLayout(compressionGroup) },
		compressionNone{ new QRadioButton(compressionGroup) },
		compressionZIP{new QRadioButton(compressionGroup)},
		compressionLZW{new QRadioButton(compressionGroup)},
		optionsGroup{new QGroupBox(this)},
		optionsLayout{new QVBoxLayout(optionsGroup)},
		applyAdjustments{new QRadioButton(optionsGroup)},
		noAdjustments{new QRadioButton(optionsGroup)},
		useRectangle{new QCheckBox(optionsGroup)},
		apply_{ false },
		useRect_{false}
	{
		//
		// Only used for saving files ...
		//
		setAcceptMode(QFileDialog::AcceptSave);

		compressionGroup->setObjectName("compressionGroup");
		compressionLayout->setObjectName("compressionLayout");
		compressionNone->setObjectName("compressionNone");
		compressionZIP->setObjectName("compressionZIP");
		compressionLZW->setObjectName("compressionLZW");

		optionsGroup->setObjectName("optionsGroup");
		optionsLayout->setObjectName("optionsLayout");
		applyAdjustments->setObjectName("applyAdjustments");
		noAdjustments->setObjectName("noAdjustments");
		useRectangle->setObjectName("useRectangle");

		compressionGroup->setLayout(compressionLayout);
		compressionLayout->addWidget(compressionNone);
		compressionLayout->addWidget(compressionZIP);
		compressionLayout->addWidget(compressionLZW);

		optionsGroup->setLayout(optionsLayout);
		optionsLayout->addWidget(applyAdjustments);
		optionsLayout->addWidget(noAdjustments);
		optionsLayout->addWidget(useRectangle);

		useRectangle->setEnabled(false);

		retranslateUi(this);

		//
		// Setting DontUseNativeDialog forces Qt to use a Widget based dialogue.
		//
		// This uses a QGridLayout to position the controls, and we can add 
		// additional controls using QGridLayout::addWidget()
		//
		setOption(QFileDialog::DontUseNativeDialog);

		QGridLayout* layout{ dynamic_cast<QGridLayout*>(this->layout()) };
		layout->addWidget(compressionGroup, layout->rowCount(), 0, 1, 2);
		layout->addWidget(optionsGroup, layout->rowCount(), 0, 1, 2);

		connectSignalsToSlots();
	}

	void SavePicture::retranslateUi([[maybe_unused]]QWidget* wdgt)
	{
		compressionGroup->setTitle(tr("Compression", "IDD_SAVEPICTURE"));
		compressionNone->setText(tr("None", "IDC_COMPRESSION_NONE"));
		compressionZIP->setText(tr("ZIP (Deflate)", "IDC_COMPRESSION_ZIP"));
		compressionLZW->setText(tr("LZW (Deprecated)", "IDC_COMPRESSION_LZW"));
		optionsGroup->setTitle(tr("Options", "IDD_SAVEPICTURE"));
		applyAdjustments->setText(tr("Apply adjustments to the saved image", "IDC_APPLIED"));
		applyAdjustments->setToolTip(tr("This option saves the image with any changes you have made.\n"
			"Use it if you plan to do further processing in other software.",
			"IDS_TT_APPLIED"));
		noAdjustments->setText(tr("Do not apply adjustments to the saved image", "IDS_SAVENOADJUSTMENT"));
		noAdjustments->setToolTip(tr("This option saves the unprocessed image.\n"
			"Use it if you plan to do all the processing in other software."));

		useRectangle->setText(tr("Create an image from the selected rectangle.", "IDC_USERECT"));
	}

	void SavePicture::connectSignalsToSlots()
	{
		connect(compressionNone, &QRadioButton::clicked, this, &SavePicture::onCompressionNone);
		connect(compressionZIP, &QRadioButton::clicked, this, &SavePicture::onCompressionZIP);
		connect(compressionLZW, &QRadioButton::clicked, this, &SavePicture::onCompressionLZW);
		connect(applyAdjustments, &QRadioButton::clicked, this, &SavePicture::onApply);
		connect(noAdjustments, &QRadioButton::clicked, this, &SavePicture::onEmbed);
		connect(useRectangle, &QCheckBox::clicked, this, &SavePicture::onRect);
		connect(this, &QFileDialog::filterSelected, this, &SavePicture::onFilter);

		//
		// When a file type is chosen, QFileDialog replaces whatever follows the
		// last '.' in the file name, so "M31.x5" would become "M31.fits". It does
		// that before it emits filterSelected, so remember the name beforehand
		// to allow onFilter() to put it back.
		//
		// currentIndexChanged is emitted before QFileDialog alters the name, but
		// not if the current file type is chosen again: the event filter is
		// there to handle that case.
		//
		if (auto* typeCombo{ findChild<QComboBox*>("fileTypeCombo") })
		{
			connect(typeCombo, &QComboBox::currentIndexChanged, this, &SavePicture::rememberName);
			typeCombo->installEventFilter(this);
		}
	}

	bool SavePicture::eventFilter(QObject* watched, QEvent* event)
	{
		// The file type combo box is the only object we are watching
		if (QEvent::MouseButtonPress == event->type() || QEvent::KeyPress == event->type())
			rememberName();

		return QFileDialog::eventFilter(watched, event);
	}

	void SavePicture::rememberName()
	{
		if (const auto* nameEdit{ findChild<QLineEdit*>("fileNameEdit") })
			rememberedName_ = nameEdit->text();
	}

	//
	// Slots
	//
	void SavePicture::onCompressionNone(bool checked)
	{
		if (checked) compression_ = TC_NONE;
	}

	void SavePicture::onCompressionZIP(bool checked)
	{
		if (checked) compression_ = TC_DEFLATE;
	}

	void SavePicture::onCompressionLZW(bool checked)
	{
		if (checked) compression_ = TC_LZW;
	}

	void SavePicture::onApply(bool checked)
	{
		if (checked) apply_ = true;
	}

	void SavePicture::onEmbed(bool checked)
	{
		if (checked) apply_ = false;
	}

	void SavePicture::onRect(bool checked)
	{
		useRect_ = checked;
	}


	bool SavePicture::isFITSFilter(const QString& filter) const
	{
		// The first three filters are the TIFF formats, the rest are FITS
		return nameFilters().indexOf(filter) > 2;
	}

	QString SavePicture::withExtension(const QString& fileName, const bool isFITS)
	{
		const QFileInfo info{ fileName };
		const QString suffix{ info.suffix().toLower() };

		if ((isFITS ? fitsSuffixes : tiffSuffixes).contains(suffix))
			return fileName;

		//
		// Replace the extension if it's one for the other format, otherwise
		// it's just part of the name so add to it.
		//
		QString name{ fileName };
		if ((isFITS ? tiffSuffixes : fitsSuffixes).contains(suffix))
			name.chop(suffix.size());
		while (name.endsWith('.'))
			name.chop(1);
		return name + (isFITS ? ".fits" : ".tif");
	}

	void SavePicture::onFilter(const QString& filter)
	{
		const bool isFITS{ isFITSFilter(filter) };

		setDefaultSuffix(isFITS ? "fits" : "tif");

		//
		// The compression chosen here is only used for TIFF files. Whether FITS
		// files are compressed is set on the "Intermediate Files" tab of the
		// stacking settings.
		//
		compressionGroup->setVisible(!isFITS);

		//
		// If what followed the last '.' wasn't a TIFF or FITS extension, it was
		// part of the name, so undo the change made by QFileDialog. The correct
		// extension will be added by accept().
		//
		const QString suffix{ QFileInfo(rememberedName_).suffix().toLower() };
		if (!suffix.isEmpty() && !tiffSuffixes.contains(suffix) && !fitsSuffixes.contains(suffix))
		{
			if (auto* nameEdit{ findChild<QLineEdit*>("fileNameEdit") })
				nameEdit->setText(rememberedName_);
		}
		rememberedName_.clear();
	}

	//
	// QFileDialog only adds the default suffix if there is no '.' anywhere in
	// the file name, so a name such as "M31 f5.6" would be saved without a
	// usable extension.  So make sure here that the name has an extension that
	// matches the selected format.
	//
	// This must be done before QFileDialog::accept() is called, so that its
	// check for overwriting an existing file uses the final name.
	//
	void SavePicture::accept()
	{
		const QStringList files{ selectedFiles() };
		auto* nameEdit{ findChild<QLineEdit*>("fileNameEdit") };

		if (!files.isEmpty() && nullptr != nameEdit)
		{
			const QFileInfo info{ files.first() };
			//
			// If it's a folder, QFileDialog::accept() will just navigate to it
			//
			if (!info.isDir() && !info.fileName().isEmpty())
			{
				const QString name{ withExtension(info.fileName(), isFITSFilter(selectedNameFilter())) };

				if (name != info.fileName())
				{
					//
					// A file selected in the list takes precedence over the name
					// in the edit control, so clear the selection first.
					//
					if (auto* listView{ findChild<QListView*>("listView") })
						listView->clearSelection();

					const QDir folder{ info.absoluteDir() };
					nameEdit->setText(folder == directory() ? name :
						QDir::toNativeSeparators(folder.absoluteFilePath(name)));
				}
			}
		}

		QFileDialog::accept();
	}

}
