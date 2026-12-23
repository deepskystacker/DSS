#include "pch.h"
#include "ChannelCombination.h"
#include "StackingTasks.h"

namespace DSS
{
	namespace
	{
		enum Col : int { FilterCol = 0, RedCol, GreenCol, BlueCol, NrCols };

		//
		// Edits the name of a filter with an editable combo box, from which the
		// names of the filters of the loaded frames can be chosen.
		//
		class FilterNameDelegate final : public QStyledItemDelegate
		{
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
		// Multipliers are shown, and edited, with one decimal place.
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
			tr("Filter", "IDS_CHANNEL_FILTER"),
			tr("R-Out", "IDS_CHANNEL_ROUT"), tr("G-Out", "IDS_CHANNEL_GOUT"), tr("B-Out", "IDS_CHANNEL_BOUT") });
		matrix->setItemDelegateForColumn(FilterCol, new FilterNameDelegate{ knownFilters_, this });
		for (const int col : { RedCol, GreenCol, BlueCol })
			matrix->setItemDelegateForColumn(col, new MultiplierDelegate{ this });

		// The table needs no more room than its columns: a filter name and four narrow numbers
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
		matrix->setFixedWidth(tableWidth + matrix->style()->pixelMetric(QStyle::PM_ScrollBarExtent));

		// The permitted range of each coefficient is its default +/- 30%
		const std::array<QDoubleSpinBox*, 3> spinBoxes{ coefficientRed, coefficientGreen, coefficientBlue };
		for (size_t channel = 0; channel < spinBoxes.size(); ++channel)
		{
			spinBoxes[channel]->setRange(ChannelCombinationSettings::minimumCoefficient(channel), ChannelCombinationSettings::maximumCoefficient(channel));
			spinBoxes[channel]->setToolTip(tr("Default %L1 (permitted range %L2 to %L3)", "IDS_CHANNEL_COEFFICIENTTIP")
				.arg(ChannelCombinationSettings::defaultCoefficients[channel], 0, 'f', 4)
				.arg(ChannelCombinationSettings::minimumCoefficient(channel), 0, 'f', 4)
				.arg(ChannelCombinationSettings::maximumCoefficient(channel), 0, 'f', 4));
		}
	}

	void ChannelCombination::setKnownFilters(const QStringList& filters)
	{
		knownFilters_ = filters;
		auto* const completer = new QCompleter{ knownFilters_, this };
		completer->setCaseSensitivity(Qt::CaseInsensitive);
		luminanceFilter1->setCompleter(completer);
		luminanceFilter2->setCompleter(completer);
	}

	void ChannelCombination::setStackingTasks(const CAllStackingTasks* tasks)
	{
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
		settings_ = ChannelCombinationSettings::load();
		fillControls();
		updateProblem();
	}

	void ChannelCombination::fillControls()
	{
		const QSignalBlocker blockMatrix{ matrix };
		loading_ = true;

		enableChannel->setChecked(settings_.enabled);
		useLuminance->setChecked(settings_.useLuminance);

		matrix->setRowCount(0);
		for (const auto& row : settings_.matrix)
			addRow(row);

		luminanceFilter1->setText(settings_.luminanceFilter[0]);
		luminanceFilter2->setText(settings_.luminanceFilter[1]);
		luminanceBlend->setValue(static_cast<int>(std::lround(settings_.luminanceBlend * 100.0)));
		coefficientRed->setValue(settings_.luminanceCoefficients[0]);
		coefficientGreen->setValue(settings_.luminanceCoefficients[1]);
		coefficientBlue->setValue(settings_.luminanceCoefficients[2]);

		loading_ = false;
		updateEnabled();
	}

	void ChannelCombination::updateEnabled()
	{
		const bool enabled = enableChannel->isChecked();
		const bool luminance = enabled && useLuminance->isChecked();

		useLuminance->setEnabled(enabled);
		matrixGroup->setEnabled(enabled);
		luminanceGroup->setEnabled(luminance);
	}

	void ChannelCombination::addRow(const FilterMapping& row)
	{
		// Each cell changed signals cellChanged(), but the row isn't complete until all of them are in
		const QSignalBlocker blocker{ matrix };

		const int r = matrix->rowCount();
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

	void ChannelCombination::readMatrix()
	{
		settings_.matrix.clear();
		for (int r = 0; r < matrix->rowCount(); ++r)
		{
			// A cell may not have been created yet if a row is only partly built
			const auto value = [&](const int col) { const auto* const item = matrix->item(r, col); return item ? std::max(0.0, item->data(Qt::EditRole).toDouble()) : 0.0; };
			const auto* const name = matrix->item(r, FilterCol);
			settings_.matrix.push_back({ name ? name->text().simplified() : QString{}, value(RedCol), value(GreenCol), value(BlueCol) });
		}
	}

	void ChannelCombination::store()
	{
		if (!loading_)
			settings_.save();
		updateProblem();
	}

	void ChannelCombination::on_enableChannel_clicked(bool checked)
	{
		settings_.enabled = checked;
		updateEnabled();
		store();
	}

	void ChannelCombination::on_useLuminance_clicked(bool checked)
	{
		settings_.useLuminance = checked;
		updateEnabled();
		store();
	}

	void ChannelCombination::on_addFilter_clicked()
	{
		addRow(FilterMapping{});
		readMatrix();
		store();
		matrix->editItem(matrix->item(matrix->rowCount() - 1, FilterCol));
	}

	void ChannelCombination::on_removeFilter_clicked()
	{
		if (const int row = matrix->currentRow(); row >= 0)
		{
			matrix->removeRow(row);
			readMatrix();
			store();
		}
	}

	void ChannelCombination::on_matrix_cellChanged(int, int)
	{
		if (!loading_)
		{
			readMatrix();
			store();
		}
	}

	QString ChannelCombination::problem() const
	{
		// A luminance filter must not also be a row of the matrix, or its frames would be used twice
		if (settings_.enabled)
			for (const QString& name : settings_.luminanceFiltersInMatrix())
				return tr("The filter \"%1\" is a luminance filter and is also in the output channel table.\n"
					"Remove it from the output channel table, or set all its output values to 0.0 (which is valid), before accepting the changes.", "IDS_CHANNEL_LUMINANCEINTABLE").arg(name);
		return {};
	}

	void ChannelCombination::updateProblem()
	{
		const QString text = problem();
		problemLabel->setText(text);
		problemLabel->setVisible(!text.isEmpty());
		emit validityChanged(text.isEmpty());
	}

	void ChannelCombination::on_luminanceFilter1_editingFinished()
	{
		settings_.luminanceFilter[0] = luminanceFilter1->text().simplified();
		store();
	}

	void ChannelCombination::on_luminanceFilter2_editingFinished()
	{
		settings_.luminanceFilter[1] = luminanceFilter2->text().simplified();
		store();
	}

	void ChannelCombination::on_luminanceBlend_valueChanged(int value)
	{
		settings_.luminanceBlend = value / 100.0;
		store();
	}

	void ChannelCombination::on_coefficientRed_valueChanged(double value)
	{
		settings_.luminanceCoefficients[0] = value;
		store();
	}

	void ChannelCombination::on_coefficientGreen_valueChanged(double value)
	{
		settings_.luminanceCoefficients[1] = value;
		store();
	}

	void ChannelCombination::on_coefficientBlue_valueChanged(double value)
	{
		settings_.luminanceCoefficients[2] = value;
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
