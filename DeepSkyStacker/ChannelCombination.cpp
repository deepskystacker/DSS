#include "pch.h"
#include "ChannelCombination.h"
#include "PlateSolveDownloadDlg.h"
#include "StackingTasks.h"
#include "Workspace.h"
#include <QMenu>

namespace DSS
{
	namespace
	{
		// The columns of the table, which is one row of the matrix per filter
		enum Col : int { FilterCol = 0, RedCol, GreenCol, BlueCol, NrCols };

		//
		// Edits the name of a filter with an editable combo box, from which the
		// names of the filters of the loaded frames can be chosen (but any name can
		// be typed, as the frames may not have been added yet).
		//
		class FilterNameDelegate final : public QStyledItemDelegate
		{
			// A reference, as the names are only known after the table was made.
			// It is the owner's member, which lives as long as the table does.
			const QStringList& names;
		public:
			FilterNameDelegate(const QStringList& knownNames, QObject* parent) :
				QStyledItemDelegate{ parent },
				names{ knownNames }
			{}

			QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex&) const override
			{
				auto* const combo = new QComboBox{ parent };
				combo->setEditable(true);
				combo->addItems(names);
				return combo;
			}
			void setEditorData(QWidget* editor, const QModelIndex& index) const override
			{
				qobject_cast<QComboBox*>(editor)->setCurrentText(index.data(Qt::EditRole).toString());
			}
			void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override
			{
				model->setData(index, qobject_cast<QComboBox*>(editor)->currentText().simplified(), Qt::EditRole);
			}
		};

		//
		// Multipliers are shown, and edited, with one decimal place.  The value in
		// the item stays a double, and only the display is rounded.  displayText()
		// is given the locale of the widget, so the decimal point is the user's.
		// The range is 0 to 100: nobody needs a negative multiplier (a filter is
		// either added or not used), and 100 is more than enough for a weight.
		//
		class MultiplierDelegate final : public QStyledItemDelegate
		{
		public:
			using QStyledItemDelegate::QStyledItemDelegate;

			QString displayText(const QVariant& value, const QLocale& locale) const override
			{
				return locale.toString(value.toDouble(), 'f', 1);
			}
			QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex&) const override
			{
				auto* const spin = new QDoubleSpinBox{ parent };
				spin->setDecimals(1);
				spin->setSingleStep(0.1);
				spin->setRange(0.0, 100.0);
				return spin;
			}
			void setEditorData(QWidget* editor, const QModelIndex& index) const override
			{
				qobject_cast<QDoubleSpinBox*>(editor)->setValue(index.data(Qt::EditRole).toDouble());
			}
			void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override
			{
				model->setData(index, qobject_cast<QDoubleSpinBox*>(editor)->value(), Qt::EditRole);
			}
		};
	}

	ChannelCombination::ChannelCombination(QWidget* parent) :
		QWidget(parent)
	{
		setupUi(this);

		matrix->setColumnCount(NrCols);
		matrix->setHorizontalHeaderLabels({
			tr("Filter"),
			tr("R-Out"), tr("G-Out"), tr("B-Out") });
		matrix->setItemDelegateForColumn(FilterCol, new FilterNameDelegate{ knownFilters, this });
		for (const int col : { RedCol, GreenCol, BlueCol })
			matrix->setItemDelegateForColumn(col, new MultiplierDelegate{ this });

		// The table needs no more room than its columns: a filter name and three narrow numbers
		auto* const header = matrix->horizontalHeader();
		header->setSectionResizeMode(QHeaderView::Fixed);
		header->setStretchLastSection(false);
		constexpr std::array<int, NrCols> widths{ 130, 56, 56, 56 };
		int tableWidth = 2 * matrix->frameWidth();
		for (int col = 0; col < NrCols; ++col)
		{
			header->resizeSection(col, widths[static_cast<size_t>(col)]);
			tableWidth += widths[static_cast<size_t>(col)];
		}
		matrix->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

		// Tall enough for the default filters without a vertical scroll bar, and no taller: more
		// rows are reached with the scroll bar.  Worked out from the header and row heights, as
		// these depend on the font and the screen.
		const int defaultRows = static_cast<int>(ChannelCombinationSettings::defaultMatrix().size());
		matrix->setFixedHeight(header->sizeHint().height() + defaultRows * matrix->verticalHeader()->defaultSectionSize() + 2 * matrix->frameWidth());
		// The width includes room for the vertical scroll bar, so that adding rows beyond the
		// height doesn't hide a column behind it, or bring up a horizontal scroll bar
		matrix->setFixedWidth(tableWidth + matrix->style()->pixelMetric(QStyle::PM_ScrollBarExtent));

		// The mouse events of a table go to its viewport, not to the table
		matrix->viewport()->installEventFilter(this);

		// The permitted range of each coefficient is its default +/- 30%.  The spin boxes start
		// at 0, which setRange() moves to the lowest permitted value and signals.  That must not
		// be taken as the user's choice and saved, as it would replace the saved settings (which
		// haven't been loaded yet) with the defaults and the lowest coefficients.
		loading = true;
		const std::array<QDoubleSpinBox*, 3> spinBoxes{ coefficientRed, coefficientGreen, coefficientBlue };
		for (size_t channel = 0; channel < spinBoxes.size(); ++channel)
		{
			spinBoxes[channel]->setRange(ChannelCombinationSettings::minimumCoefficient(channel), ChannelCombinationSettings::maximumCoefficient(channel));
			// %L1 etc. format the numbers in the user's locale (QString::arg(double) does not)
			spinBoxes[channel]->setToolTip(tr("Default %L1 (permitted range %L2 to %L3)")
				.arg(ChannelCombinationSettings::defaultCoefficients[channel], 0, 'f', 4)
				.arg(ChannelCombinationSettings::minimumCoefficient(channel), 0, 'f', 4)
				.arg(ChannelCombinationSettings::maximumCoefficient(channel), 0, 'f', 4));
		}
		loading = false;
	}

	void ChannelCombination::setKnownFilters(const QStringList& filters)
	{
		// The delegate sees the new names, as it refers to knownFilters
		knownFilters = filters;
		auto* const completer = new QCompleter{ knownFilters, this };
		completer->setCaseSensitivity(Qt::CaseInsensitive);
		luminanceFilter1->setCompleter(completer);
		luminanceFilter2->setCompleter(completer);
	}

	void ChannelCombination::setStackingTasks(const CAllStackingTasks* tasks)
	{
		// Flats are included as well as lights, as a flat may have been taken for a
		// filter whose lights aren't loaded yet, and the user may want to set it up
		QStringList filters;
		if (tasks != nullptr)
		{
			for (const auto& task : tasks->m_vTasks)
				if (task.m_TaskType == PICTURETYPE_LIGHTFRAME || task.m_TaskType == PICTURETYPE_FLATFRAME)
					for (const auto& frame : task.m_vBitmaps)
						if (const QString name{ frame.m_filterName.simplified() }; !name.isEmpty() && !filters.contains(name, Qt::CaseInsensitive))
							filters.push_back(name);
		}
		filters.sort(Qt::CaseInsensitive);
		setKnownFilters(filters);
	}

	void ChannelCombination::onSetActive()
	{
		// Called each time the tab is shown, not just the first, as the Workspace may have been
		// changed (by loading a file list) since
		settings = ChannelCombinationSettings::load();
		plateSolveNote->clear();
		fillControls();
		updateProblem();
	}

	void ChannelCombination::fillControls()
	{
		// The table signals cellChanged() for every cell, which would read a half filled table
		const QSignalBlocker blockMatrix{ matrix };
		loading = true;

		enableChannel->setChecked(settings.enabled);
		useLuminance->setChecked(settings.useLuminance);

		matrix->setRowCount(0);
		for (const auto& row : settings.matrix)
			insertRow(matrix->rowCount(), row);

		luminanceFilter1->setText(settings.luminanceFilter[0]);
		luminanceFilter2->setText(settings.luminanceFilter[1]);
		luminanceBlend->setValue(static_cast<int>(std::lround(settings.luminanceBlend * 100.0)));
		coefficientRed->setValue(settings.luminanceCoefficients[0]);
		coefficientGreen->setValue(settings.luminanceCoefficients[1]);
		coefficientBlue->setValue(settings.luminanceCoefficients[2]);

		loading = false;
		updateEnabled();
	}

	void ChannelCombination::updateEnabled()
	{
		// Controls that have no effect are disabled rather than hidden, so the user can see
		// what is there to be used
		const bool enabled = enableChannel->isChecked();
		const bool luminance = enabled && useLuminance->isChecked();

		useLuminance->setEnabled(enabled);
		matrixGroup->setEnabled(enabled);
		luminanceGroup->setEnabled(luminance);
	}

	void ChannelCombination::insertRow(const int r, const FilterMapping& row)
	{
		// Each cell changed signals cellChanged(), but the row isn't complete until all of them are in
		const QSignalBlocker blocker{ matrix };

		matrix->insertRow(r);

		matrix->setItem(r, FilterCol, new QTableWidgetItem{ row.filterName });

		const std::array<double, 3> multipliers{ row.red, row.green, row.blue };
		for (int c = 0; c < 3; ++c)
		{
			auto* const item = new QTableWidgetItem;
			item->setData(Qt::EditRole, multipliers[c]);
			item->setTextAlignment(Qt::AlignCenter);
			matrix->setItem(r, RedCol + c, item);
		}
	}

	// The table is the only place the user's edits are held, so settings.matrix is made from it
	void ChannelCombination::readMatrix()
	{
		settings.matrix.clear();
		for (int r = 0; r < matrix->rowCount(); ++r)
		{
			// A cell may not have been created yet if a row is only partly built
			const auto value = [&](const int col) { const auto* const item = matrix->item(r, col); return item ? std::max(0.0, item->data(Qt::EditRole).toDouble()) : 0.0; };
			const auto* const name = matrix->item(r, FilterCol);
			settings.matrix.push_back({ name ? name->text().simplified() : QString{}, value(RedCol), value(GreenCol), value(BlueCol) });
		}
	}

	// Every change is saved at once, as the stacking settings dialog works that way.  It
	// pushes the Workspace before it is shown, and pops it if the user presses Cancel.
	void ChannelCombination::store()
	{
		if (!loading)
			settings.save();
		updateProblem();
	}

	void ChannelCombination::on_enableChannel_clicked(bool checked)
	{
		// The frames of the filters can only be aligned (they have different scales, and show
		// different stars) by plate solving, so rather than leaving the user to find out
		// when stacking, turn it on.  The Workspace is the one the Register settings use.
		plateSolveNote->clear();
		// It needs the index files, so if the user doesn't have them, and doesn't download them
		// when asked, channel combination can't be used.  setChecked() doesn't signal clicked().
		if (checked && !PlateSolveDownloadDlg::ensureDataAvailable(this))
		{
			checked = false;
			enableChannel->setChecked(false);
			plateSolveNote->setText(tr("Channel combination can't be used without the files that plate solving needs."));
		}
		if (checked)
		{
			Workspace workspace;
			if (!workspace.value("Register/PlateSolve", false).toBool())
			{
				workspace.setValue("Register/PlateSolve", true);
				// As the Register settings do, align the frames using the solution.  This is for
				// stacking without channel combination later, as that always uses it.
				workspace.setValue("Stacking/UseWCS", true);
				plateSolveNote->setText(tr("Plate solving has been turned on, as channel combination needs it.  "
					"Light frames that were registered without it must be registered again."));
			}
		}
		settings.enabled = checked;
		updateEnabled();
		store();
	}

	void ChannelCombination::on_useLuminance_clicked(bool checked)
	{
		settings.useLuminance = checked;
		updateEnabled();
		store();
	}

	//
	// A table keeps its selected row when the empty area below the rows is clicked, so the menu
	// would be for a row that the user didn't click.  Deselect it when either button is pressed,
	// which is before the menu is asked for.  The event still goes on to the table.
	//
	bool ChannelCombination::eventFilter(QObject* watched, QEvent* event)
	{
		if (watched == matrix->viewport() && event->type() == QEvent::MouseButtonPress
			&& !matrix->indexAt(static_cast<QMouseEvent*>(event)->position().toPoint()).isValid())
		{
			matrix->clearSelection();
			matrix->setCurrentIndex(QModelIndex{});
		}
		return Inherited::eventFilter(watched, event);
	}

	// The selected row rather than the current one, as the table can have a current row that
	// isn't highlighted, and the user must be able to see which row will be changed
	int ChannelCombination::selectedRow() const
	{
		const QModelIndexList rows = matrix->selectionModel()->selectedRows();
		return rows.isEmpty() ? -1 : rows.first().row();
	}

	void ChannelCombination::addFilterAt(const int r)
	{
		// The new row has an empty name, and zero multipliers, which makes it unused, so is
		// harmless until the user has typed a name.  It is saved at once so that it is kept.
		insertRow(r, FilterMapping{});
		readMatrix();
		store();
		matrix->setCurrentCell(r, FilterCol);
		matrix->editItem(matrix->item(r, FilterCol));
	}

	void ChannelCombination::moveFilter(const int from, const int to)
	{
		{
			// Exchange the cells of the two rows.  Each one signals cellChanged(), which would
			// read the table while cells are missing from it.
			const QSignalBlocker blocker{ matrix };
			for (int col = 0; col < NrCols; ++col)
			{
				auto* const moved = matrix->takeItem(from, col);
				matrix->setItem(from, col, matrix->takeItem(to, col));
				matrix->setItem(to, col, moved);
			}
		}
		readMatrix();
		store();
		// The selection follows the filter, so that it can be moved again
		matrix->setCurrentCell(to, FilterCol);
	}

	void ChannelCombination::removeFilterAt(const int r)
	{
		matrix->removeRow(r);
		readMatrix();
		store();
	}

	void ChannelCombination::on_addFilter_clicked()
	{
		addFilterAt(matrix->rowCount());
	}

	void ChannelCombination::on_removeFilter_clicked()
	{
		if (const int row = selectedRow(); row >= 0)
			removeFilterAt(row);
	}

	//
	// The menu of the table.  Pressing the right button on a row selects it, and on the empty
	// area deselects it (see eventFilter()), so the menu is for the selected row however it was
	// asked for (it can also be by the keyboard).  If no row is selected, or there are none, a
	// filter can only be added at the end.
	//
	void ChannelCombination::on_matrix_customContextMenuRequested(const QPoint& pos)
	{
		const int row = selectedRow();
		const int rows = matrix->rowCount();

		QMenu menu{ this };
		if (row >= 0)
		{
			menu.addAction(tr("Add filter before"), this, [this, row] { addFilterAt(row); });
			menu.addAction(tr("Add filter after"), this, [this, row] { addFilterAt(row + 1); });
		}
		menu.addAction(tr("Add filter at end"), this, [this, rows] { addFilterAt(rows); });
		if (row >= 0)
		{
			menu.addSeparator();
			menu.addAction(tr("Move up"), this, [this, row] { moveFilter(row, row - 1); })->setEnabled(row > 0);
			menu.addAction(tr("Move down"), this, [this, row] { moveFilter(row, row + 1); })->setEnabled(row < rows - 1);
			menu.addSeparator();
			menu.addAction(tr("Remove filter"), this, [this, row] { removeFilterAt(row); });
		}
		menu.exec(matrix->viewport()->mapToGlobal(pos));
	}

	void ChannelCombination::on_matrix_cellChanged(int, int)
	{
		if (!loading)
		{
			readMatrix();
			store();
		}
	}

	// This is the one thing that stops the settings being accepted.  Everything else that can be
	// wrong depends on the frames, so is checked by validateChannelCombination() when stacking.
	QString ChannelCombination::problem() const
	{
		// A luminance filter must not also be a row of the matrix, or its frames would be used twice
		// (as luminance, and as colour).  Only the first is reported, as one at a time is
		// easier to put right.
		if (!settings.enabled)
			return {};

		const QStringList names = settings.luminanceFiltersInMatrix();
		if (names.isEmpty())
			return {};

		const QString& name = names.first();
		return name.isEmpty()
			? tr("A row of the output channel table has no filter name.  Frames with no filter name are used as luminance.\n"
				"Give the row a name, remove it, or set all its output values to 0.0 (which is valid), before accepting the changes.")
			: tr("The filter \"%1\" is a luminance filter and is also in the output channel table.\n"
				"Remove it from the output channel table, or set all its output values to 0.0 (which is valid), before accepting the changes.").arg(name);
	}

	void ChannelCombination::updateProblem()
	{
		// The label is hidden when there is nothing to say, so doesn't take room
		const QString text = problem();
		problemLabel->setText(text);
		problemLabel->setVisible(!text.isEmpty());
		emit validityChanged(text.isEmpty());
	}

	// The luminance filter names are saved when editing is finished (return, or leaving the
	// field), not on every key, so a half typed name is never seen by the check for a problem
	void ChannelCombination::on_luminanceFilter1_editingFinished()
	{
		settings.luminanceFilter[0] = luminanceFilter1->text().simplified();
		store();
	}

	void ChannelCombination::on_luminanceFilter2_editingFinished()
	{
		settings.luminanceFilter[1] = luminanceFilter2->text().simplified();
		store();
	}

	void ChannelCombination::on_luminanceBlend_valueChanged(int value)
	{
		// The spin box is in percent
		settings.luminanceBlend = value / 100.0;
		store();
	}

	void ChannelCombination::on_coefficientRed_valueChanged(double value)
	{
		settings.luminanceCoefficients[0] = value;
		store();
	}

	void ChannelCombination::on_coefficientGreen_valueChanged(double value)
	{
		settings.luminanceCoefficients[1] = value;
		store();
	}

	void ChannelCombination::on_coefficientBlue_valueChanged(double value)
	{
		settings.luminanceCoefficients[2] = value;
		store();
	}

	void ChannelCombination::on_resetCoefficients_clicked()
	{
		// Each valueChanged() stores the new value
		coefficientRed->setValue(ChannelCombinationSettings::defaultCoefficients[0]);
		coefficientGreen->setValue(ChannelCombinationSettings::defaultCoefficients[1]);
		coefficientBlue->setValue(ChannelCombinationSettings::defaultCoefficients[2]);
	}
}
