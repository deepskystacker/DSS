#pragma once
/****************************************************************************
**
** Copyright (C) 2023, 2025 David C. Partridge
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
// DSSProgress.h : Header file
//
#include <QObject>
#include <QElapsedTimer>
#include <QString>
// QFuture pulls in QException, which derives from std::exception
// and trips C4275 in projects that treat warnings as errors.
#if defined (_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4275)
#endif
#include <QFuture>
#include <QFutureWatcher>
#if defined (_MSC_VER)
#pragma warning(pop)
#endif
namespace DSS
{
	class OldProgressBase
	{
	protected:
		bool m_jointProgress;
		int m_total1;
		int m_total2;
		int m_lastTotal1;
		int m_lastTotal2;
		bool m_firstProgress;
		bool m_enableCancel;
		QElapsedTimer m_timer;

		enum eOutputType
		{
			OT_TITLE = 0,
			OT_TEXT1,
			OT_TEXT2,
			OT_PROGRESS1,
			OT_PROGRESS2,
			OT_MAX,
		};
		QString m_strLastOut[OT_MAX];

		static inline const QString m_strEmptyString {};
		static constexpr float m_minProgressStep{ 5.0f };

	public:
		OldProgressBase() :
			m_jointProgress{ false },
			m_total1{ 0 },
			m_total2{ 0 },
			m_lastTotal1{ 0 },
			m_lastTotal2{ 0 },
			m_firstProgress{ false },
			m_enableCancel{ false }
		{}

		virtual ~OldProgressBase() = default;

		//
		// These eight mfs define the interface implemented in subclasses
		//
		virtual void Start1(const QString& szTitle, int lTotal1, bool bEnableCancel = true) = 0 ;
		virtual void Progress1(const QString& szText, int lAchieved1) = 0;
		virtual void Start2(const QString& szText, int lTotal2) = 0;
		virtual void Progress2(const QString& szText, int lAchieved2) = 0;
		virtual void End2() = 0;
		virtual void Close() = 0;
		virtual bool IsCanceled() const = 0;
		virtual bool Warning(const QString& szText) = 0;

		void SetJointProgress(bool bJointProgress) { m_jointProgress = bJointProgress; }
		virtual const QString& GetStart1Text() const { return m_strLastOut[OT_TEXT1]; }
		virtual const QString& GetStart2Text() const { return m_strLastOut[OT_TEXT2]; }
		const QString& GetTitleText() const { return m_strLastOut[OT_TITLE]; }
		const QString& GetProgress1Text() const { return m_strLastOut[OT_PROGRESS1]; }
		const QString& GetProgress2Text() const { return m_strLastOut[OT_PROGRESS2]; }

		// Helper functions - when you just want to update the progress and not the text.
		void Start1(int lTotal1, bool bEnableCancel = true) { Start1(m_strEmptyString, lTotal1, bEnableCancel); }
		void Start2(int lTotal2) { Start2(m_strEmptyString, lTotal2); }
		void Progress1(int lAchieved1) { Progress1(m_strEmptyString, lAchieved1); }
		void Progress2(int lAchieved2) { Progress2(m_strEmptyString, lAchieved2); }

	protected:
		void UpdateProcessorsUsed();
		virtual void applyProcessorsUsed(int nCount) = 0;
	};


	//
	// Base class for the progress displays (the GUI dialog and the console)
	// that are driven by QFuture progress rather than by calls from the worker.
	//
	// The long running work runs on a worker thread, started with
	// QtConcurrent::run() with a QPromise<void>& as the first parameter of the
	// worker, which reports progress via setProgressRange(), setProgressValue()
	// and setProgressValueAndText(), and polls QPromise::isCanceled().
	// The display is told about the future(s) with setFuture() and
	// setDetailFuture().  All state changes are delivered by QFutureWatcher
	// to the thread that owns the watchers (the GUI/main thread), so the
	// apply...() hooks below are always called on that thread.
	//
	// Two levels of progress are supported, as in OldProgressBase:
	//  - the main future drives "bar 1", its text and the time estimate;
	//  - the detail future drives "bar 2" and its text, for a sub-operation.
	// With joint progress the detail future drives bar 1 instead, and bar 2
	// is never shown.
	//
	// This is deliberately not a QObject, so that a QDialog (or QObject)
	// subclass can derive from it.  The watchers are connected with lambdas.
	//
	class ProgressBase
	{
	public:
		ProgressBase();
		ProgressBase(const ProgressBase&) = delete;
		ProgressBase(ProgressBase&&) = delete;
		ProgressBase& operator=(const ProgressBase&) = delete;
		ProgressBase& operator=(ProgressBase&&) = delete;
		virtual ~ProgressBase() = default;

		void setTitleText(const QString& title) { applyTitleText(title); }
		void setCancelEnabled(bool enabled);

		// Set before setDetailFuture().
		void setJointProgress(bool joint) { jointProgress_ = joint; }
		bool jointProgress() const { return jointProgress_; }

		// Start watching the overall work.  The current state of the future
		// (even if finished already) is replayed through the hooks.
		void setFuture(const QFuture<void>& future);
		// Start watching a sub-operation.  May be called repeatedly.
		void setDetailFuture(const QFuture<void>& future);

		// Cancel the work.  The worker sees QPromise::isCanceled() and is
		// expected to return promptly; progressFinished() is called when it has.
		void cancel();
		bool isCanceled() const { return canceled_; }

	protected:
		//
		// Display hooks, called on the watchers' thread
		//
		virtual void applyTitleText(const QString& title) = 0;
		virtual void applyCancelEnabled(bool enabled) = 0;
		virtual void applyMainRange(int minimum, int maximum) = 0;
		virtual void applyMainValue(int value) = 0;
		virtual void applyMainText(const QString& text) = 0;
		virtual void applyDetailRange(int minimum, int maximum) = 0;
		virtual void applyDetailValue(int value) = 0;
		virtual void applyDetailText(const QString& text) = 0;
		virtual void applyDetailVisible(bool visible) = 0;
		virtual void applyTimeRemaining(const QString& text) = 0;
		virtual void applyProcessorsUsed(int count) = 0;
		// The main future has finished (completed or cancelled).
		virtual void progressFinished(bool canceled) = 0;

		// For subclasses that cancel from their own UI
		void markCanceled();

	private:
		QFutureWatcher<void> mainWatcher_;
		QFutureWatcher<void> detailWatcher_;
		QElapsedTimer timer_;
		bool canceled_{ false };
		bool jointProgress_{ false };
		int minimum_{ 0 };
		int maximum_{ 0 };

		void mainRange(int minimum, int maximum);
		void mainValue(int value);
		void updateTimeRemaining(int value);
	};
}
