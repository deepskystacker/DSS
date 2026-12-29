#pragma once
/****************************************************************************
**
** Copyright (C) 2020, 2022 David C. Partridge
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
#include <QMutex>
#include "dssbase.h"
#include "undoredostack.h"
#include "tracecontrol.h"

extern bool g_bShowRefStars;
extern std::unique_ptr<std::uint8_t[]> backPocket;
extern DSS::TraceControl traceControl;
extern char const* global_program_name;
extern bool loadTranslations();

namespace DSS
{
	class ExplorerBar;
	class LowerDockWidget;
	class PictureList;
	class ProcessingControls;
	class ProcessingDlg;
	class ProgressDlg;
	class StackingDlg;
}
class QStackedWidget;

class DeepSkyStacker :
	public QMainWindow,
	public DSSBase
{
	typedef QMainWindow
		Inherited;

	Q_OBJECT

signals:
	void panelChanged(ActivePanel panel);

public slots:
	void help();

protected slots:
	void updateStatus(const QString& text);
	void qMessageBox(const QString& message, QMessageBox::Icon icon, bool terminate);
	void qErrorMessage(const QString& message, const QString& type, QMessageBox::Icon icon, bool terminate);

private:
	bool initialised;
	DSS::ExplorerBar* explorerBar;
	DSS::LowerDockWidget* lowerDockWidget;
	DSS::PictureList* pictureList;
	DSS::ProcessingControls* processingControls;
	QStackedWidget* stackedWidget;
	DSS::StackingDlg* stackingDlg;
	DSS::ProcessingDlg*	processingDlg;
	DSS::UndoRedoStack undoRedoImageStack;
	ActivePanel activePanel;
	QStringList args;
	QString baseTitle;
	QString currentPathName;
	QLabel* sponsorText;
	QLabel* statusBarText;
	QErrorMessage* errorMessageDialog;
	QLabel* eMDI;		// errorMessageDialogIcon pointer
	QShortcut* helpShortCut;
#if !defined(Q_OS_WIN)
	QProcess* helpProcess{ nullptr };
#endif // !defined(Q_OS_WIN)
	// DSS::ProgressDlg* progressDlg{ nullptr };

	void createStatusBar();
	void updatePanel();
	static inline DeepSkyStacker* theMainWindow{ nullptr };
	void connectSignalsToSlots();
	void setSponsorText();

protected:
	void changeEvent(QEvent* e) override;
	void closeEvent(QCloseEvent* e) override;
	void dragEnterEvent(QDragEnterEvent* e) override;
	void dropEvent(QDropEvent* e) override;

public:
	inline static DeepSkyStacker* instance()
	{
		return dynamic_cast<DeepSkyStacker*>(DSSBase::instance());
	}
	//inline DSS::ProgressDlg* progressDialog() const
	//{
	//	return progressDlg;
	//}

	DeepSkyStacker();
	~DeepSkyStacker() override {}

	inline qreal pixelRatio() { return devicePixelRatioF(); }
	inline ActivePanel panel() const { return activePanel; }


	QString statusMessage();
	DSS::UndoRedoStack& undoRedoStack() { return undoRedoImageStack; }
	DeepStack& deepStack() { return undoRedoImageStack.at(0); }
	void setPanel(ActivePanel panel);
	void disableSubDialogs();
	void enableSubDialogs();
	DSS::StackingDlg& getStackingDlg();
	DSS::ProcessingDlg& getProcessingDlg();
	DSS::ExplorerBar& GetExplorerBar();
	void setWindowFilePath(const QString& name);
	void reportError(const QString& message, const QString& type, Severity severity,
		Method method, bool terminate) override;

	// While errors are collected, reportError() keeps the messages instead of showing them, so that
	// batch stacking isn't held up until the user answers.  Fatal errors are always shown.
	void setCollectErrors(bool collect);
	// The messages collected since the last call
	QStringList takeCollectedErrors();

private:
	// Errors can be reported by any of the threads doing the stacking
	QMutex collectedErrorsMutex;
	QStringList collectedErrors;
	bool collectErrors{ false };
};
