#pragma once

#include "BaseDialog.h"
#include "StackingDlg.h"

class QStandardItemModel;

namespace DSS
{
	namespace Ui {
		class BatchStacking;
	}

	class BatchStacking : public BaseDialog
	{
		Q_OBJECT

			typedef BaseDialog
			Inherited;

	public:
		BatchStacking(QWidget* parent);
		virtual ~BatchStacking() override;

		void setMRUPaths(const std::vector<fs::path>& mruPaths);

	public slots:
		void accept() override;
		void clearLists();
		void addLists();

	private:
		StackingDlg* stackingDlg;
		void addItemsFor(const QStringList& paths, bool checked);
		QStringList getFilePaths() const;

	private:
		Ui::BatchStacking*	ui{ nullptr };
		QStandardItemModel*	m_fileListModel{ nullptr };

	private:
		enum class Result
		{
			Stacked,
			Failed,
			Canceled	// By the user, which stops the whole batch
		};
		Result processList(const fs::path& fileList, QString& outputFile);
		Q_DISABLE_COPY(BatchStacking)
	};
}

