#include "pch.h"
#include <QCoreApplication>
#include <QTimer>
#include "DSSProgress.h"
#include "Multitask.h"
#include <mutex>
#include <vector>

namespace DSS
{
	ProgressBase::ProgressBase()
	{
		// The watcher is the context object, so the connections go away with it.
		auto connectTo = [](QFutureWatcher<void>& w, auto&& slot, auto signal)
		{
			QObject::connect(&w, signal, &w, slot);
		};

		connectTo(mainWatcher, [this](int v) { showStoredText(mainWatcher, lastMainText, true); mainValue(v); }, &QFutureWatcherBase::progressValueChanged);
				connectTo(mainWatcher, [this]() { markCanceled(); }, &QFutureWatcherBase::canceled);
		connectTo(mainWatcher, [this]() { progressFinished(canceled); }, &QFutureWatcherBase::finished);

		// A new range is a new operation: the bar goes back to its start
		connectTo(mainWatcher, [this](int mn, int mx) { mainRange(mn, mx); applyMainValue(mn); }, &QFutureWatcherBase::progressRangeChanged);
		connectTo(detailWatcher, [this](int mn, int mx)
			{
				++detailGeneration;
				if (mx != mn)
				{
					applyDetailRange(mn, mx);
					applyDetailValue(mn);
					applyDetailVisible(true);
					return;
				}

				// (0, 0) is "no sub-operation".  A series of short ones, one
				// after another, would have the bar flashing in and out, so
				// leave it as it is for a while: if another begins it will
				// not have gone.
				if (detailHideDelay <= 0)
				{
					applyDetailVisible(false);
					return;
				}
				QTimer::singleShot(detailHideDelay, &detailWatcher, [this, generation = detailGeneration]()
					{
						if (generation == detailGeneration)
							applyDetailVisible(false);
					});
			}, &QFutureWatcherBase::progressRangeChanged);
		connectTo(detailWatcher, [this](int v) { showStoredText(detailWatcher, lastDetailText, false); applyDetailValue(v); }, &QFutureWatcherBase::progressValueChanged);
		
	}

	void ProgressBase::setCancelEnabled(bool enabled)
	{
		applyCancelEnabled(enabled && !canceled);
	}

	void ProgressBase::setFuture(const QFuture<void>& future)
	{
		timer.start();
		minimum = 0;
		maximum = 0;
		applyMainRange(0, 0);	// Busy until the worker sets a real range
		applyTimeRemaining(QCoreApplication::translate("DSS::ProgressBase",
			"Estimated remaining time: Unknown", "IDS_ESTIMATEDUNKNOWN"));
		// The number the worker may use: code that uses fewer tells us with a
		// ProcessorLimit.  OpenMP can't be asked how many threads
		// are running, as we are not on the worker's thread: it would say 1.
		applyProcessorsUsed(Multitask::GetNrProcessors());
		mainWatcher.setFuture(future);
	}

	void ProgressBase::setDetailFuture(const QFuture<void>& future)
	{
		applyDetailVisible(false);
		detailWatcher.setFuture(future);
	}

	void ProgressBase::cancel()
	{
		markCanceled();
		// Makes QPromise::isCanceled() true in the worker(s).
		mainWatcher.cancel();
		detailWatcher.cancel();
	}

	void ProgressBase::markCanceled()
	{
		canceled = true;
		applyCancelEnabled(false);
	}

	// Qt gives the text to the watcher only with the progress callout that
	// carries it, and drops callouts that come too fast.  The text is kept by
	// the future, though, so we take it from there with each value we do see.
	void ProgressBase::showStoredText(QFutureWatcher<void>& watcher, QString& last, bool main)
	{
		const QString text = watcher.progressText();
		if (text.isEmpty() || text == last)
			return;
		last = text;
		if (main)
			applyMainText(text);
		else
			applyDetailText(text);
	}

	void ProgressBase::mainRange(int min, int max)
	{
		minimum = min;
		maximum = max;
		timer.start();		// A new operation
		applyMainRange(minimum, maximum);
	}

	void ProgressBase::mainValue(int value)
	{
		applyMainValue(value);
		updateTimeRemaining(value);
	}

	void ProgressBase::updateTimeRemaining(int value)
	{
		const auto tr = [](const char* text, const char* id) { return QCoreApplication::translate("DSS::ProgressBase", text, id); };

		const int completed = value - minimum;
		// Need some progress, and a real range, to be able to estimate.
		if (completed <= 0 || maximum <= minimum)
		{
			applyTimeRemaining(tr("Estimated remaining time: Unknown", "IDS_ESTIMATEDUNKNOWN"));
			return;
		}

		const int remainingSteps = std::max(maximum - value, 0);
		// Assume the remaining steps take as long, on average, as those so far.
		std::uint32_t remaining = static_cast<std::uint32_t>(
			static_cast<double>(timer.elapsed()) * remainingSteps / completed / 1000.0);

		const std::uint32_t hours = remaining / 3600;
		remaining -= hours * 3600;
		const std::uint32_t minutes = remaining / 60;
		const std::uint32_t seconds = remaining - minutes * 60;

		if (hours != 0)
			applyTimeRemaining(tr("Estimated remaining time: %1 hr %2 mn %3 s ", "IDS_ESTIMATED3").arg(hours).arg(minutes).arg(seconds));
		else if (minutes != 0)
			applyTimeRemaining(tr("Estimated remaining time: %1 mn %2 s ", "IDS_ESTIMATED2").arg(minutes).arg(seconds));
		else if (seconds != 0)
			applyTimeRemaining(tr("Estimated remaining time : %1 s ", "IDS_ESTIMATED1").arg(seconds));
		else
			applyTimeRemaining(tr("Estimated remaining time: < 1 s ", "IDS_ESTIMATED0"));
	}

	//
	// ProgressBars
	//
	namespace
	{
		// The ProgressBars that exist, to find the one of a promise
		std::mutex registryMutex;
		std::vector<ProgressBars*> registry;
	}

	ProgressBars::ProgressBars(QPromise<void>& main, Hooks hooks) :
		main_{ main },
		hooks_{ std::move(hooks) }
	{
		// We are made on the worker thread, which must keep to the limit as well
		Multitask::applyMaxProcessors();
		{
			std::lock_guard lock{ registryMutex };
			registry.push_back(this);
		}
		detail_.start();
		detail_.setProgressRange(0, 0);
		if (hooks_.detail)
			hooks_.detail(detail_.future());
	}

	ProgressBars::~ProgressBars()
	{
		{
			std::lock_guard lock{ registryMutex };
			std::erase(registry, this);
		}
		detail_.finish();
	}

	void ProgressBars::setTitle(const QString& title)
	{
		// No title means leave it as it is
		if (title.isEmpty())
			return;
		title_ = title;
		// The subject is first, as a long title may be cut off at its end.  The arguments are
		// given at once, as a filter name might have a % in it.
		if (hooks_.title)
			hooks_.title(subject_.isEmpty() ? title : QString("%1 - %2").arg(subject_, title));
	}

	void ProgressBars::setSubject(const QString& subject)
	{
		const bool removed = subject.isEmpty() && !subject_.isEmpty();
		subject_ = subject;
		if (removed)
			setTitle(title_);
	}

	void ProgressBars::setMainText(const QString& text)
	{
		if (hooks_.mainText)
			hooks_.mainText(text);
	}

	bool ProgressBars::setBarText(const QPromise<void>* bar, const QString& text)
	{
		if (bar == &detail_)
		{
			if (hooks_.detailText)
				hooks_.detailText(text);
			return true;
		}
		if (bar == &main_)
		{
			setMainText(text);
			return true;
		}
		return false;
	}

	void ProgressBars::setCancelEnabled(bool enabled)
	{
		if (hooks_.cancelEnabled)
			hooks_.cancelEnabled(enabled);
	}

	void ProgressBars::setProcessorsUsed(int count)
	{
		if (hooks_.processors)
			hooks_.processors(count);
	}

	bool ProgressBars::warning(const QString& text)
	{
		return hooks_.warning ? hooks_.warning(text) : true;
	}

	//
	// ProcessorLimit
	//
	namespace
	{
		void showProcessors(const QPromise<void>* bar, int count)
		{
#if defined(Q_CC_CLANG)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wthread-safety-negative"
#endif
			std::lock_guard lock{ registryMutex };
			for (ProgressBars* bars : registry)
				if (bars->ownsBar(bar))
					bars->setProcessorsUsed(count);
#if defined(Q_CC_CLANG)
#pragma clang diagnostic pop
#endif
		}
	}

	ProcessorLimit::ProcessorLimit(const QPromise<void>* bar, int count)
	{
		if (bar == nullptr || count >= Multitask::GetNrProcessors())
			return;
		bar_ = bar;
		showProcessors(bar_, count);
	}

	ProcessorLimit::~ProcessorLimit()
	{
		if (bar_ != nullptr)
			showProcessors(bar_, Multitask::GetNrProcessors());
	}
}

void startProgressText(QPromise<void>* promise, const QString& text)
{
	if (!promise)
		return;
#if defined(Q_CC_CLANG)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wthread-safety-negative"
#endif

	{
		std::lock_guard lock{ DSS::registryMutex };

		for (DSS::ProgressBars* bars : DSS::registry)
			if (bars->setBarText(promise, text))
				return;
	}
#if defined(Q_CC_CLANG)
#pragma clang diagnostic pop
#endif

	promise->setProgressValueAndText(promise->future().progressMinimum() + 1, text);
}
