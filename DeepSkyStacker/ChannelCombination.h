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
	// Like the other tabs, it works on the Workspace: onSetActive() loads the
	// settings and every change is saved at once.  StackSettings pushes the
	// Workspace when it opens, and pops it if the user cancels, which is how
	// Cancel undoes the changes made here.
	//
	// The widgets come from ui/ChannelCombination.ui, through Ui_ChannelCombination
	// (which this class inherits, so they are members), and the on_<widget>_<signal>
	// slots are connected to them by name by setupUi().
	//
	class ChannelCombination : public QWidget, public Ui_ChannelCombination
	{
		Q_OBJECT

		typedef QWidget
			Inherited;

	public:
		explicit ChannelCombination(QWidget* parent = nullptr);

		// The filter names of the frames that are loaded, offered when editing
		// (in the table, and as completions of the luminance filter names).
		// setStackingTasks() collects them from the light and flat frames.
		void setKnownFilters(const QStringList& filters);
		void setStackingTasks(const CAllStackingTasks* tasks);

		// Why the settings can't be accepted as they are, or empty if they can.
		// The same text is shown in red on the tab.
		QString problem() const;

	signals:
		// Emitted when the settings become acceptable (true) or not, so that
		// StackSettings can disable its OK button until they are
		void validityChanged(bool valid);

	public slots:
		void onSetActive();

	protected:
		// Deselects the row when the empty area of the table is clicked
		bool eventFilter(QObject* watched, QEvent* event) override;

	private:
		// A copy of what is in the Workspace, kept up to date as the controls change
		ChannelCombinationSettings settings;
		// Referred to (not copied) by the delegate of the filter column, so this
		// can be changed after the delegate has been made
		QStringList knownFilters;
		// True while the controls are being filled in from settings, when their
		// signals must not be taken as changes by the user (and saved)
		bool loading{ false };

		void fillControls();		// settings to the controls
		void updateEnabled();		// Greys out what doesn't apply to the choices made
		void insertRow(int r, const FilterMapping& row);	// Doesn't change settings
		int selectedRow() const;	// The highlighted row of the table, or -1
		// What the buttons and the table's menu do.  These save the settings.
		void addFilterAt(int r);
		void moveFilter(int from, int to);
		void removeFilterAt(int r);
		void readMatrix();			// The table to settings.matrix
		void store();				// Save settings, and check them
		void updateProblem();		// Show or hide the message, and say if the settings are valid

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
		void on_matrix_customContextMenuRequested(const QPoint& pos);
	};
}
