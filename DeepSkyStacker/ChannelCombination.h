#pragma once
#include "ChannelCombinationSettings.h"
#include "ui/ui_ChannelCombination.h"

class CAllStackingTasks;

namespace DSS
{
	//
	// The "Channel Combination" tab of the stacking settings: whether the stacks
	// of several filters are combined into one colour image, how each filter
	// contributes to the red, green and blue outputs, and how luminance is used.
	//
	class ChannelCombination : public QWidget, public Ui_ChannelCombination
	{
		Q_OBJECT

		typedef QWidget
			Inherited;

	public:
		explicit ChannelCombination(QWidget* parent = nullptr);

		// The filter names of the frames that are loaded, offered when editing.
		void setKnownFilters(const QStringList& filters);
		void setStackingTasks(const CAllStackingTasks* tasks);

		// Why the settings can't be accepted as they are, or empty if they can
		QString problem() const;

	signals:
		// Emitted when the settings become acceptable (true) or not
		void validityChanged(bool valid);

	public slots:
		void onSetActive();

	private:
		ChannelCombinationSettings settings_;
		QStringList knownFilters_;
		bool loading_{ false };		// true while the controls are being filled in

		void fillControls();
		void updateEnabled();
		void addRow(const FilterMapping& row);
		void readMatrix();
		void store();
		void updateProblem();

	private slots:
		void on_enableChannel_clicked(bool);
		void on_useLuminance_clicked(bool);
		void on_addFilter_clicked();
		void on_removeFilter_clicked();
		void on_resetCoefficients_clicked();
		void on_luminanceFilter1_editingFinished();
		void on_luminanceFilter2_editingFinished();
		void on_luminanceBlend_valueChanged(int);
		void on_coefficientRed_valueChanged(double);
		void on_coefficientGreen_valueChanged(double);
		void on_coefficientBlue_valueChanged(double);
		void on_matrix_cellChanged(int, int);
	};
}
