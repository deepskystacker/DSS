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

		connectTo(mainWatcher_, [this](int v) { showStoredText(mainWatcher_, lastMainText_, true); mainValue(v); }, &QFutureWatcherBase::progressValueChanged);
				connectTo(mainWatcher_, [this]() { markCanceled(); }, &QFutureWatcherBase::canceled);
		connectTo(mainWatcher_, [this]() { progressFinished(canceled_); }, &QFutureWatcherBase::finished);

		// A new range is a new operation: the bar goes back to its start
		connectTo(mainWatcher_, [this](int mn, int mx) { mainRange(mn, mx); applyMainValue(mn); }, &QFutureWatcherBase::progressRangeChanged);
		connectTo(detailWatcher_, [this](int mn, int mx)
			{
				++detailGeneration_;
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
				if (detailHideDelay_ <= 0)
				{
					applyDetailVisible(false);
					return;
				}
				QTimer::singleShot(detailHideDelay_, &detailWatcher_, [this, generation = detailGeneration_]()
					{
						if (generation == detailGeneration_)
							applyDetailVisible(false);
					});
			}, &QFutureWatcherBase::progressRangeChanged);
		connectTo(detailWatcher_, [this](int v) { showStoredText(detailWatcher_, lastDetailText_, false); applyDetailValue(v); }, &QFutureWatcherBase::progressValueChanged);
		
	}

	void ProgressBase::setCancelEnabled(bool enabled)
	{
		applyCancelEnabled(enabled && !canceled_);
	}

	void ProgressBase::setFuture(const QFuture<void>& future)
	{
		timer_.start();
		minimum_ = 0;
		maximum_ = 0;
		applyMainRange(0, 0);	// Busy until the worker sets a real range
		applyTimeRemaining(QCoreApplication::translate("DSS::ProgressBase",
			"Estimated remaining time: Unknown", "IDS_ESTIMATEDUNKNOWN"));
		mainWatcher_.setFuture(future);
	}

	void ProgressBase::setDetailFuture(const QFuture<void>& future)
	{
		applyDetailVisible(false);
		detailWatcher_.setFuture(future);
	}

	void ProgressBase::cancel()
	{
		markCanceled();
		// Makes QPromise::isCanceled() true in the worker(s).
		mainWatcher_.cancel();
		detailWatcher_.cancel();
	}

	void ProgressBase::markCanceled()
	{
		canceled_ = true;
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

	void ProgressBase::mainRange(int minimum, int maximum)
	{
		minimum_ = minimum;
		maximum_ = maximum;
		timer_.start();		// A new operation
		applyMainRange(minimum, maximum);
	}

	void ProgressBase::mainValue(int value)
	{
		applyMainValue(value);
		updateTimeRemaining(value);
		applyProcessorsUsed(Multitask::GetNrCurrentOmpThreads());
	}

	void ProgressBase::updateTimeRemaining(int value)
	{
		const auto tr = [](const char* text, const char* id) { return QCoreApplication::translate("DSS::ProgressBase", text, id); };

		const int completed = value - minimum_;
		// Need some progress, and a real range, to be able to estimate.
		if (completed <= 0 || maximum_ <= minimum_)
		{
			applyTimeRemaining(tr("Estimated remaining time: Unknown", "IDS_ESTIMATEDUNKNOWN"));
			return;
		}

		const int remainingSteps = std::max(maximum_ - value, 0);
		// Assume the remaining steps take as long, on average, as those so far.
		std::uint32_t remaining = static_cast<std::uint32_t>(
			static_cast<double>(timer_.elapsed()) * remainingSteps / completed / 1000.0);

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
		if (hooks_.title && !title.isEmpty())
			hooks_.title(title);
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

	bool ProgressBars::warning(const QString& text)
	{
		return hooks_.warning ? hooks_.warning(text) : true;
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
