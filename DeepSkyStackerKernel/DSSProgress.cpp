#include "pch.h"
#include <QCoreApplication>
#include "DSSProgress.h"
#include "Multitask.h"

namespace DSS
{
	void OldProgressBase::UpdateProcessorsUsed()
	{
		int nCurrentThreadCount = Multitask::GetNrCurrentOmpThreads();
		applyProcessorsUsed(nCurrentThreadCount);
	}
	ProgressBase::ProgressBase()
	{
		// The watcher is the context object, so the connections go away with it.
		auto connectTo = [](QFutureWatcher<void>& w, auto&& slot, auto signal)
		{
			QObject::connect(&w, signal, &w, slot);
		};

		connectTo(mainWatcher_, [this](int mn, int mx) { mainRange(mn, mx); }, &QFutureWatcherBase::progressRangeChanged);
		connectTo(mainWatcher_, [this](int v) { mainValue(v); }, &QFutureWatcherBase::progressValueChanged);
		connectTo(mainWatcher_, [this](const QString& t) { applyMainText(t); }, &QFutureWatcherBase::progressTextChanged);
		connectTo(mainWatcher_, [this]() { markCanceled(); }, &QFutureWatcherBase::canceled);
		connectTo(mainWatcher_, [this]() { progressFinished(canceled_); }, &QFutureWatcherBase::finished);

		// In joint mode the detail future takes over bar 1 and its text.
		connectTo(detailWatcher_, [this](int mn, int mx)
			{
				if (jointProgress_) mainRange(mn, mx); else applyDetailRange(mn, mx);
			}, &QFutureWatcherBase::progressRangeChanged);
		connectTo(detailWatcher_, [this](int v)
			{
				if (jointProgress_) mainValue(v); else applyDetailValue(v);
			}, &QFutureWatcherBase::progressValueChanged);
		connectTo(detailWatcher_, [this](const QString& t)
			{
				if (jointProgress_) applyMainText(t); else applyDetailText(t);
			}, &QFutureWatcherBase::progressTextChanged);
		connectTo(detailWatcher_, [this]()
			{
				if (!jointProgress_) applyDetailVisible(false);
			}, &QFutureWatcherBase::finished);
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
		if (jointProgress_)
		{
			// The detail run takes over bar 1, and restarts the estimate.
			timer_.start();
			mainRange(0, 0);
		}
		else
		{
			applyDetailRange(0, 0);
			applyDetailText({});
			applyDetailVisible(true);
		}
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

	void ProgressBase::mainRange(int minimum, int maximum)
	{
		minimum_ = minimum;
		maximum_ = maximum;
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
}
