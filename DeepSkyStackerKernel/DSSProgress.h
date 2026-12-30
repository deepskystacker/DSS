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
#include <functional>
#include <mutex>
#include <optional>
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
#include <QPromise>
#if defined (_MSC_VER)
#pragma warning(pop)
#endif
namespace DSS
{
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
	// Two levels of progress are supported:
	//  - the main future drives "bar 1", its text and the time estimate;
	//  - the detail future drives "bar 2" and its text, for a sub-operation.
	// A new range on a promise starts a new operation on its bar (see
	// ProgressBars, which the worker uses).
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
		void showMainText(const QString& text) { applyMainText(text); }
		void showDetailText(const QString& text) { applyDetailText(text); }
		void showProcessorsUsed(int count) { applyProcessorsUsed(count); }
		void setCancelEnabled(bool enabled);

		// Start watching the work: the future's progress drives bar 1, and
		// its finishing ends the display.  The current state of the future
		// (even if finished already) is replayed through the hooks.
		// The worker restarts the bar by setting a new range on its promise.
		void setFuture(const QFuture<void>& future);
		// Start watching the promise that drives bar 2.  The bar is shown while
		// the range of that promise is not the empty (0, 0) range.
		void setDetailFuture(const QFuture<void>& future);

		// How long bar 2 stays once its operation is over (0 for no time), so
		// that a run of short operations does not make it flash.
		void setDetailHideDelay(int milliseconds) { detailHideDelay = milliseconds; }

		// Cancel the work.  The worker sees QPromise::isCanceled() and is
		// expected to return promptly; progressFinished() is called when it has.
		void cancel();
		bool isCanceled() const { return canceled; }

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
		QFutureWatcher<void> mainWatcher;
		QFutureWatcher<void> detailWatcher;
		QElapsedTimer timer;
		QString lastMainText;
		QString lastDetailText;
		int detailHideDelay{ 400 };
		unsigned detailGeneration{ 0 };
		bool canceled{ false };
		int minimum{ 0 };
		int maximum{ 0 };

		void mainRange(int minimum, int maximum);
		void mainValue(int value);
		void showStoredText(QFutureWatcher<void>& watcher, QString& last, bool main);
		void updateTimeRemaining(int value);
	};

	//
	// The bars as seen by the worker thread, for the kernel's long running code.
	//
	// There are two bars, each driven by a QPromise: bar 1 by the promise of the
	// worker (see ProgressBase), bar 2, for a sub-operation, by one made here.
	// The code reports on a bar by using the promise directly:
	//   promise->setProgressRange(0, total)	starts, or restarts, the bar
	//   promise->setProgressValue(n)			progress (it only ever increases)
	//   promise->setProgressValueAndText(n, text)
	//   promise->isCanceled()
	// A new range puts the bar back at its start.  Bar 2 is shown only while its
	// range is not (0, 0); bar 1 shows a busy indicator for that range.
	// Text accompanies a value, it is not shown until the value increases.
	//
	// Functions that run one operation take the QPromise<void>* of the bar to
	// report it on (nullptr for no progress).  Those that sequence operations
	// take a ProgressBars*, and give each operation the bar it is to be shown
	// on with subBar().  With joint progress that is bar 1: just one bar is used.
	//
	// Safe to use from any thread (e.g. from OpenMP threads).
	//
	class ProgressBars
	{
	public:
		struct Hooks
		{
			// Called on the worker thread, and must do their own marshalling to
			// the thread of the display
			std::function<void(const QString&)> title;
			std::function<void(bool)> cancelEnabled;
			std::function<void(const QString&)> mainText;
			std::function<void(const QString&)> detailText;
			std::function<void(const QFuture<void>&)> detail;		// The future of bar 2
			std::function<bool(const QString&)> warning;			// May block, true for yes
			std::function<void(int)> processors;					// How many are used
		};

		ProgressBars(QPromise<void>& main, Hooks hooks);
		~ProgressBars();
		ProgressBars(const ProgressBars&) = delete;
		ProgressBars& operator=(const ProgressBars&) = delete;

		QPromise<void>& mainBar() { return main_; }
		QPromise<void>& detailBar() { return detail_; }
		// The bar for the operations of a stage: bar 2, or bar 1 if joint
		QPromise<void>* subBar() { return joint_ ? &main_ : &detail_; }

		void setJointProgress(bool joint) { joint_ = joint; }
		bool jointProgress() const { return joint_; }

		// Start a new operation on bar 1: the title of the window (what the bar
		// is doing is its text, which goes with its progress), whether it can be
		// cancelled, and its range.
		void beginMain(const QString& title, int total, bool enableCancel = true)
		{
			setTitle(title);
			setCancelEnabled(enableCancel);
			main_.setProgressRange(0, total);
		}

		// The text of bar 1.  Text goes with a value that increases, so it would
		// not be shown for the first step (or one repeated): the stages, which
		// work in steps like that, give it separately.
		void setMainText(const QString& text);
		// The text of the bar of this promise (ours, or none if it is not)
		bool setBarText(const QPromise<void>* bar, const QString& text);
		void setMainProgress(int value, const QString& text)
		{
			setMainText(text);
			main_.setProgressValue(value);
		}

		// The title of the window (what bar 1 is doing is its text)
		void setTitle(const QString& title);
		// What the work is being done for (one filter of several, say).  It is put before
		// each title from the next one on, as the stages that set the titles don't know.
		// An empty subject removes it, from the title that is displayed as well.
		void setSubject(const QString& subject);
		void setCancelEnabled(bool enabled);
		// The number of processors used, see ProcessorLimit
		void setProcessorsUsed(int count);
		bool ownsBar(const QPromise<void>* bar) const { return bar == &main_ || bar == &detail_; }
		bool isCanceled() const { return main_.isCanceled(); }
		// Ask the user, which waits for them
		bool warning(const QString& text);

		// Finished with the sub-operation(s): hide bar 2
		void endSub() { if (!joint_) detail_.setProgressRange(0, 0); }

	private:
		QPromise<void>& main_;
		QPromise<void> detail_;
		Hooks hooks_;
		QString title_;			// Without the subject
		QString subject_;
		bool joint_{ false };
	};

	//
	// The display shows Multitask::GetNrProcessors() as the number of processors
	// used.  Code that uses fewer than that (a num_threads() clause, or a parallel
	// region that is switched off) makes one of these for as long as it runs, so
	// that the display shows the number that it does use.
	//
	// It only affects the display, and does nothing if there is no progress.
	//
	class ProcessorLimit
	{
	public:
		ProcessorLimit(const QPromise<void>* bar, int count);
		~ProcessorLimit();
		ProcessorLimit(const ProcessorLimit&) = delete;
		ProcessorLimit& operator=(const ProcessorLimit&) = delete;

	private:
		const QPromise<void>* bar_{ nullptr };	// Null if there is nothing to undo
	};
}

// Helpers for code that may have no progress (so are not in DSS: used all over)
// Gives the bar of a promise its text for when it starts.  Qt would drop the
// text along with the update that carries it if that comes soon after the
// last one, which it does for the first step of an operation, so the text
// goes to the display separately if the promise is one of a ProgressBars.
void startProgressText(QPromise<void>* promise, const QString& text);

// For code that may have no progress
inline QPromise<void>* mainBar(DSS::ProgressBars* bars) { return bars ? &bars->mainBar() : nullptr; }
inline QPromise<void>* subBar(DSS::ProgressBars* bars) { return bars ? bars->subBar() : nullptr; }
