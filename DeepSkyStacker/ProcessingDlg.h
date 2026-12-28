#pragma once
/****************************************************************************
**
** Copyright (C) 2023 David C. Partridge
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

#include <atomic>
#include <memory>
#include <optional>
#include <QDialog>
#include "dssrect.h"
#include "histogram.h"
#include "processingcontrols.h"
#include "undoredostack.h"
#include "ui_ProcessingDlg.h"
#include "StackedBitmap.h"

namespace DSS
{
	class ExclusionRects;
	class SelectRect;
	class ProcessingControls;

	class ProcessingDlg final: public QWidget, public Ui::ProcessingDlg
	{
		Q_OBJECT

	public:
		ProcessingDlg(QWidget *parent, ProcessingControls* processingControls);
		~ProcessingDlg() override;
		ProcessingDlg(const ProcessingDlg&) = delete;
		ProcessingDlg& operator=(const ProcessingDlg&) = delete;
		ProcessingDlg(ProcessingDlg&&) = delete;


		inline bool dirty() const { return dirty_; }
		inline void setDirty(bool v = true) { dirty_ = v; }

		void copyToClipboard();
		void createStarMask();
		void loadStackedImage(const fs::path& file);
		void loadImage();
		bool saveImage();

		bool saveOnClose();

	protected:
		void changeEvent(QEvent* event) override;

	private:
		ProcessingControls* controls;
		bool dirty_;
		fs::path currentFile;
		DSS::UndoRedoStack& undoRedoStack;

		SelectRect* selectRect;
		DSSRect	selectionRect;


		//
		// Enum to identify the image processing function to be applied to the preview image.
		// There is one for each tab of the ProcessingControls UI: see currentFunction().
		//
		enum class ProcessingFunction
		{
			MtfStretch,
			AsinhStretch,
			ColourBalance,
			Saturation,
			GradientRemoval,	// Has no preview: see the section about gradient removal below
			PhotometricColour,	// Nor has this
		};

		// The function that belongs to the current tab
		ProcessingFunction currentFunction() const;

		// Update the preview if it is enabled and the current tab is for one of the stretches or the colour balance
		void previewCurrentTab();

		//
		// Set the default image adjustment parameters and the default state of the preview checkbox
		//
		void setAdjustmentControlDefaults();

		//
		// Set the image adjustment parameters to zero values
		//
		void zeroAsinHControls();
		void zeroColourBalanceControls();
		void zeroSaturationControls();

		inline void zeroAdjustmentControls()
		{
			zeroMtfControls();
			zeroAsinHControls();
			zeroColourBalanceControls();
			zeroSaturationControls();
		}

		void connectSignalsToSlots();

		void updateInformation();

		void processAndShow();		// Driven by Apply button

		//
		// Initial values for the Image adjustment parameters
		//
		static constexpr float DefaultAsinhBeta{ 100.0f };
		static constexpr float DefaultAsinhBP{ 0.001f };
		static constexpr float DefaultAsinhWP{ 1.0f };
		static constexpr float AsinHBPSliderScale{ 10000.0f };
		static constexpr float AsinhStretchSliderMaximum{ 500.0f };	// As in ProcessingControls.ui
		static constexpr float AsinhStretchSliderKnee{ 10.0f };		// Where the scale turns from linear to logarithmic

		// Convert between the asinh stretch value and the position of its slider
		static int asinhStretchToSlider(float beta);
		static float sliderToAsinhStretch(int position);

		static constexpr float AsinhWPSliderMaximum{ 500.0f };		// As in ProcessingControls.ui

		// Convert between the asinh white point and the position of its slider
		static int asinhWPToSlider(float whitePoint);
		static float sliderToAsinhWP(int position);

		bool useLogarithmicHistogram{ false };	// Whether to use a logarithmic scale for the histogram display

		void	drawHistogram(RGBHistogram& Histogram);
		void	drawHistoBar(QPainter& painter, double lNrReds, double lNrGreens, double lNrBlues, size_t X, int lHeight);
		void	drawGaussianCurves(QPainter& painter, RGBHistogram& Histogram, int lWidth, int lHeight);

		void showHistogram();	// Calls drawHistogram 
		void updateMtfClippingLabels(RGBHistogram& histogram);
		void setMtfClippingLabelText(double shadowPercent, double highlightPercent);
		void syncMtfSpinBoxesFromModel();
		void applyMtfSpinValues(float shadows, float midtones, float highlights, bool forceAllChannels = false);
		void getCurrentChannelValues(float& shadows, float& midtones, float& highlights) const;

		bool askToSave();

		bool imageLoaded{ false };	// Whether an image is loaded and can be processed	

		// Timer delay for MTF preview updates (milliseconds)
		static constexpr int mtfPreviewDelay{ 200 };

		//
		// Image adjustment parameters, which are used for the preview image and histogram when the preview
		// checkbox is checked, and are applied to the current DeepStack object when the user clicks the
		// Apply button.
		//
		float asinhBeta{ DefaultAsinhBeta };	// Asinh stretch value
		float asinhBP{ DefaultAsinhBP };		// Asinh black point value
		float asinhWP{ DefaultAsinhWP };		// Asinh white point value
		bool asinhHWLuminance{ true };	// Whether to use human weighted luminance for asinh stretch
		bool asinhNeutralSky{ true };	// Whether to remove the colour cast of the sky for asinh stretch
		
		int activeMtfChannel{ 0 }; // 0: Red, 1: Green, 2: Blue
		bool mtfMonochrome{ false };
		MTFStretchParameters mtfParameters {{0.0f, 0.0f, 0.0f}, {0.5f, 0.5f, 0.5f}, {1.0f, 1.0f, 1.0f}};
		// How much of the colour that the MTF stretch would lose to preserve, in percent
		static constexpr int DefaultMtfColour{ 60 };
		int mtfColour{ DefaultMtfColour };
		float mtfTargetBkg{ 0.125f };
		float mtfShadowClip{ 2.8f };

		float redShift{ 0.0f };		// Red channel shift value
		float greenShift{ 0.0f };	// Green channel shift value
		float blueShift{ 0.0f };	// Blue channel shift value

		float saturationShift{ 0.0f };	// Saturation shift value
		float vibranceFactor{ 0.0f };	// Vibrance factor value

		bool preview{ true };		// Whether to show a preview of the processed image

		//
		// Flag to control which DeepStack object to use for processAndShow() and showHistogram().
		// If true, use the preview DeepStack object, which is created by the doPreview() method
		// and is processed with the current settings for the asinh stretch and black point.
		//
		// If false, use the current DeepStack object from the undo-redo stack, which is not modified
		// until the user clicks the Apply button.
		//
		bool usePreviewDeepStack{ false };
		QMutex displayMutex;	// Mutex to protect access to the image updating code
		
		//
		// Timer to control handling of valueChanged signals from the asinh stretch and black point
		// sliders and spin boxes, to avoid excessive processing of the preview image when the user
		// is adjusting the sliders or spin boxes.
		// 
		// The timer is single shot and is restarted each time the valueChanged signal is emitted,
		// The timer is started or restarted in the valueChanged handlers for the sliders and spin boxes, and
		// the onPreview() slot is called when the timer times out, which applies the stretch to the preview image.
		//
		QTimer previewTimer;

		//
		// Timers to control the handling to valueChanged signals from the red, green and blue shift sliders
		// to avoid excessive processing of the preview image when the user is adjusting the sliders.
		//
		QTimer redSliderTimer;
		QTimer greenSliderTimer;
		QTimer blueSliderTimer;

		//
		// Timer to control handling of valueChanged signals from the MTF gradient sliders
		// and spin boxes, to avoid excessive processing of the preview image when the user
		// is adjusting the MTF controls.
		//
		QTimer mtfSliderTimer;

		// 
		// Timers for the Saturation and Vibrance controls, to avoid excessive processing of the preview image
		// when the user is adjusting the Saturation and Vibrance sliders.
		//
		QTimer saturationTimer;
		QTimer vibranceTimer;

		//
		// The DeepStack object used for the preview image and histogram, created by the doPreview() method
		//
		DeepStack previewDeepStack;	

		void doPreview(ProcessingFunction function);

		void updatePixelInfo(QPoint pos, QRgb colour);

		//
		// Gradient removal.
		//
		// This needs linear data, on which a gradient is hard to see.  So while its tab is selected and the
		// image is linear ("active"), a stretched copy is displayed instead of the image itself.  The
		// parameters of that stretch stay the same until the tab is left, so that the image can be compared
		// before and after the removal.
		//
		// All the slow work is done by runGradientJob() in another thread, on a copy of the image.
		//
		struct GradientJob;
		struct GradientOutcome;

		static std::shared_ptr<GradientOutcome> runGradientJob(const GradientJob& job);
		void startGradientJob(bool detect, bool remove);
		void gradientJobFinished(const GradientOutcome& outcome);

		void updateGradientMode();		// Become active or inactive as necessary
		void updateGradientControls();
		void gradientSettingsChanged();	// The boxes or the complexity: this keeps the result
		void resetGradientState();		// Before another image is loaded
		void forgetGradientStretch();	// Work out the display stretch again

		void gradientDetectClicked();
		void gradientRemoveClicked();
		void gradientApplyClicked();

		ExclusionRects* exclusionRects;
		// Written with displayMutex locked if it is set, as doPreview() reads it in another thread
		std::atomic<bool> gradientActive{ false };
		bool gradientBusy{ false };
		bool nebulaeDetected{ false };		// Whether they have been looked for in this image
		int gradientJobNumber{ 0 };			// To recognise the outcome of a job that isn't wanted any more
		std::optional<MTFStretchParameters> gradientStretch;
		std::shared_ptr<DeepStack> gradientDisplay;		// The stretched copy.  The ImageView refers to its image
		std::shared_ptr<StackedBitmap> gradientResult;	// The linear image without the gradient, not applied yet
		int gradientResultOrder{ 0 };
		QTimer gradientDisplayTimer;	// Combines several requests to update the display into one

		//
		// Photometric colour.
		//
		// This works like gradient removal: while its tab is selected and the image is in colour ("active"), a
		// copy is displayed, which is stretched if the image is linear.  The stretch has the same parameters for
		// all channels, so that it doesn't change the colours.
		//
		// The stars must be measured in linear data.  If the image has been stretched, that is the last
		// linear image before it in the undo stack.
		//
		struct PhotometricJob;
		struct PhotometricOutcome;

		static std::shared_ptr<PhotometricOutcome> runPhotometricJob(const PhotometricJob& job);
		void startPhotometricJob(bool calculate);
		void photometricJobFinished(const PhotometricOutcome& outcome);

		void updateToolModes();			// Both this and gradient removal
		void updatePhotometricMode();	// Become active or inactive as necessary
		void updatePhotometricControls();
		const StackedBitmap* lastLinearImage();	// nullptr if there is none

		void photometricCalculateClicked();
		void photometricApplyClicked();

		std::atomic<bool> photometricActive{ false };	// See gradientActive
		bool photometricBusy{ false };
		int photometricJobNumber{ 0 };
		std::shared_ptr<const TanSipSolution> photometricSolution;	// Of the current image, once it is known
		std::shared_ptr<DeepStack> photometricDisplay;		// The ImageView refers to its image
		std::shared_ptr<StackedBitmap> photometricResult;	// Not applied yet
		std::array<double, 3> photometricGains{ 1.0, 1.0, 1.0 };
		QTimer photometricDisplayTimer;

	signals:
		void asinhBPChanged(double value);
		void asinhWPChanged(double value);
		void asinhStretchChanged(double value);

	public slots:
		void setSelectionRect(const QRectF& rect);

	private slots:

		void updateControls();
		void onPreview(ProcessingFunction function);
		void onApply(ProcessingFunction function);
		void onUndo();
		void onRedo();
		void onReset();
		void onLinkToggled();
		void onAutostretch();
		void onAsinhAutostretch();

		//
		// Asinh stretch and black point sliders and spin boxes
		//
		// The multipliers and divisors in the slider handlers are to convert between the double values used in the spin boxes
		// and the integer values used in the sliders.
		// 
		// The asinhBP slider and spin box are designed to allow values between 0.00000 and 0.50000.  The spin box has a
		// resolution of 0.00001 and the slider one of 0.0001, hence the multiplier and divisor of 10000.0f
		// (AsinHBPSliderScale) and the slider maximum of 5000 in ProcessingControls.ui.
		//	
		// The asinhStretch slider and spin box are designed to allow values between 0.0 and 10000.0f.  The spin box has a
		// resolution of 0.1.  The scale of the slider is logarithmic, except near zero: see asinhStretchToSlider().
		//
		// The asinhWP slider and spin box are designed to allow values between 0.001 and 1.0.  The spin box has a resolution
		// of 0.00001, and the scale of the slider is logarithmic: see asinhWPToSlider().
		//
		// The slider positions must be rounded: 0.0007f * 10000.0f is just under 7, so a cast to int would move the
		// slider back to 6.
		//
		void asinhBPChangedHandler(float value)
		{
			if (value != asinhBP)
			{
				asinhBP = value;
				const QSignalBlocker spinBoxBlocker(controls->asinhBPSpinBox);
				const QSignalBlocker sliderBlocker(controls->asinhBPSlider);
				controls->asinhBPSpinBox->setValue(value);
				controls->asinhBPSlider->setValue(qRound(value * AsinHBPSliderScale));
				//
				// if preview is enabled, apply the stretch asynchronously to the preview image.
				// when the preview processing is complete, the apply button will be enabled
				//
				if (preview)
				{
					// Apply the stretch asynchronously to the preview image.
					emit onPreview(ProcessingFunction::AsinhStretch);
				}
				else controls->asinhApply->setEnabled(true);
			}
		}

		void setAsinhBP(double value)
		{
			if (value != asinhBP)
			{
				previewTimer.stop();	// Stop the timer
				//
				// Disconnect the timer so that any previous connections to the asinhBPChanged signal are removed
				//
				previewTimer.disconnect();

				//
				// Now set up so that when the timer expires it will emit the asinhBPChanged signal with the new
				// value which will call the asinhBPChangedHandler slot to update the preview image with the new
				// black point value.
				//
				previewTimer.callOnTimeout(this, [=, this]() {
					asinhBPChanged(value);
						});
				//
				// Stop and restart the timer to delay the preview processing until the user has finished
				// adjusting the slider or spin box.
				//
				previewTimer.start();
			}
		}

		void asinhBPSpinBoxChanged(double value)
		{
			setAsinhBP(value);
		}

		void asinhBPSliderChanged(int value)
		{
			setAsinhBP(static_cast<float>(value) / AsinHBPSliderScale);
		}

		void asinhWPChangedHandler(float value)
		{
			if (value != asinhWP)
			{
				asinhWP = value;
				const QSignalBlocker spinBoxBlocker(controls->asinhWPSpinBox);
				const QSignalBlocker sliderBlocker(controls->asinhWPSlider);
				controls->asinhWPSpinBox->setValue(value);
				controls->asinhWPSlider->setValue(asinhWPToSlider(value));
				//
				// if preview is enabled, apply the stretch asynchronously to the preview image.
				// when the preview processing is complete, the apply button will be enabled
				//
				if (preview)
				{
					// Apply the stretch asynchronously to the preview image.
					emit onPreview(ProcessingFunction::AsinhStretch);
				}
				else controls->asinhApply->setEnabled(true);
			}
		}

		void setAsinhWP(double value)
		{
			if (value != asinhWP)
			{
				previewTimer.stop();	// Stop the timer
				//
				// Disconnect the timer so that any previous connections to the asinhWPChanged signal are removed
				//
				previewTimer.disconnect();

				//
				// Now set up so that when the timer expires it will emit the asinhWPChanged signal with the new
				// value which will call the asinhWPChangedHandler slot to update the preview image with the new
				// white point value.
				//
				previewTimer.callOnTimeout(this, [=, this]() {
					asinhWPChanged(value);
						});
				//
				// Stop and restart the timer to delay the preview processing until the user has finished
				// adjusting the slider or spin box.
				//
				previewTimer.start();
			}
		}

		void asinhWPSpinBoxChanged(double value)
		{
			setAsinhWP(value);
		}

		void asinhWPSliderChanged(int value)
		{
			setAsinhWP(sliderToAsinhWP(value));
		}

		void asinhStretchChangedHandler(float value)
		{
			if (value != asinhBeta)
			{
				asinhBeta = value;
				const QSignalBlocker spinBoxBlocker(controls->asinhStretchSpinBox);
				const QSignalBlocker sliderBlocker(controls->asinhStretchSlider);
				controls->asinhStretchSpinBox->setValue(value);
				controls->asinhStretchSlider->setValue(asinhStretchToSlider(value));
				//
				// if preview is enabled, apply the stretch asynchronously to the preview image.
				// when the preview processing is complete, the apply button will be enabled
				//
				if (preview)
				{
					// Apply the stretch asynchronously to the preview image.
					emit onPreview(ProcessingFunction::AsinhStretch);
				}
				else controls->asinhApply->setEnabled(true);
			}
		}

		void setAsinhStretch(double value)
		{
			if (value != asinhBeta)
			{
				previewTimer.stop();	// Stop the timer 
				//
				// Disconnect the timer so that any previous connections to the asinhStretchChanged signal are removed
				//
				previewTimer.disconnect();

				//
				// Now set up so that when the timer expires it will emit the asinhStretchChanged signal with the new
				// value which will call the asinhStretchChangedHandler slot to update the preview image with the new
				// stretch value.
				//
				previewTimer.callOnTimeout(this, [=, this]() {
					asinhStretchChanged(value);
					});
				//
				// Stop and restart the timer to delay the preview processing until the user has finished
				// adjusting the slider or spin box.
				//
				previewTimer.start();
			}
		}

		void asinhStretchSpinBoxChanged(double value)
		{
			setAsinhStretch(value);
		}

		void asinhStretchSliderChanged(int value)
		{
			setAsinhStretch(sliderToAsinhStretch(value));
		}

		void asinhNeutralSkyChanged(bool checked)
		{
			asinhNeutralSky = checked;
			if (preview)
				emit onPreview(ProcessingFunction::AsinhStretch);
			else
				controls->asinhApply->setEnabled(true);
		}

		void asinhHumanWeightedChanged(Qt::CheckState state)
		{
			switch (state)
			{
			case Qt::Unchecked:
				asinhHWLuminance = false;
				break;
			default:
				asinhHWLuminance = true;
				break;
			}
			if (preview)
			{
				// Apply the stretch asynchronously to the preview image.
				emit onPreview(ProcessingFunction::AsinhStretch);
			}
			else controls->asinhApply->setEnabled(true);
		}

		void zeroMtfControls();

		void previewChanged(Qt::CheckState state)
		{
			switch (state)
			{
			case Qt::Unchecked:
				preview = false;
				break;
			default:
				preview = true;
				break;
			}
			if (preview)
			{
				emit onPreview(currentFunction());
			}
		}
		
		void redSliderChanged(int value)
		{
			//
			// Convert the slider value, which is between 0 and 200, to a shift value between -0.4 and +0.4,
			// with a default of 0.0 at the middle of the slider (i.e. when the slider value is 100).
			//
			redShift = (static_cast<float>(value) / 200.0f - 0.5f) * 0.8f;
			if (preview)
			{
				// Apply the adjustment asynchronously to the preview image.
				emit onPreview(ProcessingFunction::ColourBalance);
			}
			else controls->cbApply->setEnabled(true);
		}

		void greenSliderChanged(int value)
		{
			//
			// Convert the slider value, which is between 0 and 200, to a shift value between -0.4 and +0.4,
			// with a default of 0.0 at the middle of the slider (i.e. when the slider value is 100).
			//
			greenShift = (static_cast<float>(value) / 200.0f - 0.5f) * 0.8f;
			if (preview)
			{
				// Apply the adjustment asynchronously to the preview image.
				emit onPreview(ProcessingFunction::ColourBalance);
			}
			else controls->cbApply->setEnabled(true);
		}

		void blueSliderChanged(int value)
		{
			//
			// Convert the slider value, which is between 0 and 200, to a shift value between -0.4 and +0.4,
			// with a default of 0.0 at the middle of the slider (i.e. when the slider value is 100).
			//
			blueShift = (static_cast<float>(value) / 200.0f - 0.5f) * 0.8f;
			if (preview)
			{
				// Apply the adjustment asynchronously to the preview image.
				emit onPreview(ProcessingFunction::ColourBalance);
			}
			else controls->cbApply->setEnabled(true);
		}

		void saturationSliderChanged(int value)
		{
			//
			// Save slider value, which is between -10 and 50
			//
			saturationShift = (static_cast<float>(value));
			if (preview)
			{
				// Apply the adjustment asynchronously to the preview image.
				emit onPreview(ProcessingFunction::Saturation);
			}
			else controls->saApply->setEnabled(true);
		}

		void vibranceSliderChanged(int value)
		{
			//
			// Convert the slider value, which is between 0 and 99, to a shift value between 0.0 and 0.99
			//
			vibranceFactor = (static_cast<float>(value) / 100.0f);
			if (preview)
			{
				// Apply the adjustment asynchronously to the preview image.
				emit onPreview(ProcessingFunction::Saturation);
			}
			else controls->saApply->setEnabled(true);
		}


		void mtfRedGradientSliderMoved();
		void mtfGreenGradientSliderMoved();
		void mtfBlueGradientSliderMoved();
		void onAutostretchContextMenu(const QPoint& pos);
		void mtfShadowsSpinBoxChanged(double value);
		void mtfMidtonesSpinBoxChanged(double value);
		void mtfHighlightsSpinBoxChanged(double value);
		void mtfColourSliderChanged(int value);

		void onMtfAutostretchSettings();

		void mtfApplyPressed();

		void asinhApplyPressed()
		{
			controls->asinhApply->setEnabled(false);
			emit onApply(ProcessingFunction::AsinhStretch);
		}

		void cbApplyPressed()
		{
			controls->cbApply->setEnabled(false);
			emit onApply(ProcessingFunction::ColourBalance);
		}

		void saApplyPressed()
		{
			controls->saApply->setEnabled(false);
			emit onApply(ProcessingFunction::Saturation);
		}

		//
		// Triggered when the user changes the state of the "Show Clipping" checkbox, which
		// controls whether to show clipping of shadow and highlight pixels in the image
		//
		void clippingStateChanged(int);

		void tabChanged(int)
		{
			switch (currentFunction())
			{
			case ProcessingFunction::MtfStretch:
				controls->mtfApply->setEnabled(false);
				break;
			case ProcessingFunction::AsinhStretch:
				controls->asinhApply->setEnabled(false);
				break;
			case ProcessingFunction::ColourBalance:
				controls->cbApply->setEnabled(false);
				break;
			case ProcessingFunction::Saturation:
				controls->saApply->setEnabled(false);
				break;
			default:
				break;
			}
			updateToolModes();
		}

#if (0)
		void	UpdateMonochromeControls();


		// Implementation
	public:
		void	CopyPictureToClipboard();
		bool	SavePictureToFile();
		void	CreateStarMask();
#endif
	 
	};
} // namespace DSS
