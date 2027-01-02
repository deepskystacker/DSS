#include "pch.h"
#include "catch_amalgamated.hpp"
#include <QCoreApplication>
#include <QEventLoop>
#include <QFutureWatcher>
#include <QTimer>
#include <thread>
#include "DSSProgress.h"
#include "Multitask.h"

// The stand-in for Multitask::GetNrProcessors() returns this (AvxEntropyTest.cpp)
extern int testProcessorCount;

// A stand-in that just records the thread it was called on, so that the other
// tests go on using the same number of threads
static std::thread::id maxProcessorsThread;
void Multitask::applyMaxProcessors() { maxProcessorsThread = std::this_thread::get_id(); }

//
// Tests of ProgressBase, driven by a worker thread through ProgressBars,
// which is how the GUI (ProgressDlg) and the console use them.
//
namespace
{
	QCoreApplication& application()
	{
		static int argc{ 1 };
		static char name[] = "DeepSkyStackerTest";
		static char* argv[] = { name, nullptr };
		static QCoreApplication app{ argc, argv };
		return app;
	}

	// A "display" that just records what it is told
	class Recorder final : public DSS::ProgressBase
	{
	public:
		QEventLoop loop;
		QList<std::pair<int, int>> ranges;
		QList<int> values;
		QStringList texts;
		QList<int> detailValues;
		QStringList detailTexts;
		QStringList titles;
		QList<int> processors;
		bool detailVisible{ false };
		bool finishedCanceled{ false };
		bool finishedCalled{ false };

		Recorder() { setDetailHideDelay(0); }

	protected:
		void applyTitleText(const QString& title) override { titles << title; }
		void applyCancelEnabled(bool) override {}
		void applyMainRange(int min, int max) override { ranges << std::pair{ min, max }; }
		void applyMainValue(int value) override { values << value; }
		void applyMainText(const QString& text) override { texts << text; }
		void applyDetailRange(int, int) override {}
		void applyDetailValue(int value) override { detailValues << value; }
		void applyDetailText(const QString& text) override { detailTexts << text; }
		void applyDetailVisible(bool visible) override { detailVisible = visible; }
		void applyTimeRemaining(const QString&) override {}
		void applyProcessorsUsed(int count) override { processors << count; }
		void progressFinished(bool cancel) override
		{
			finishedCalled = true;
			finishedCanceled = cancel;
			loop.quit();
		}
	};

	// Run work on its own thread, as runWithProgress() does, and wait for it
	// The worker is given a sync() to call when it wants the display to have caught
	// up with it.  Otherwise a fast worker finishes phases before the display sees
	// them (which is fine for the display: it just shows the latest state).
	void run(Recorder& recorder, const std::function<void(DSS::ProgressBars*, const std::function<void()>&)>& work)
	{
		auto& app{ application() };
		const auto post = [&app](const std::function<void()>& fn)
		{
			QMetaObject::invokeMethod(&app, fn, Qt::QueuedConnection);
		};

		DSS::ProgressBars::Hooks hooks;
		hooks.title = [&](const QString& t) { post([&recorder, t]() { recorder.setTitleText(t); }); };
		hooks.mainText = [&](const QString& t) { post([&recorder, t]() { recorder.showMainText(t); }); };
		hooks.detailText = [&](const QString& t) { post([&recorder, t]() { recorder.showDetailText(t); }); };
		hooks.processors = [&](int count) { post([&recorder, count]() { recorder.showProcessorsUsed(count); }); };
		hooks.detail = [&](const QFuture<void>& f) { post([&recorder, f]() { recorder.setDetailFuture(f); }); };

		// What QtConcurrent::run() does for a worker taking a QPromise
		QPromise<void> promise;
		promise.start();
		QFuture<void> future = promise.future();
		std::thread worker{ [&]()
			{
				{
					DSS::ProgressBars progress{ promise, hooks };
					const auto sync = [&app]()
					{
						// Twice: what the first leads to is queued after it
						for (int i = 0; i < 2; ++i)
							QMetaObject::invokeMethod(&app, []() {}, Qt::BlockingQueuedConnection);
					};
					work(&progress, sync);
					sync();
				}
				promise.finish();
			} };
		recorder.setFuture(future);
		recorder.loop.exec();
		QCoreApplication::processEvents();
		worker.join();
	}
}

TEST_CASE("Progress", "[progress]")
{
	application();	// Must exist before any QEventLoop or QTimer is used

	SECTION("The subject is put before the titles until it is removed")
	{
		Recorder recorder;
		run(recorder, [](DSS::ProgressBars* progress, const std::function<void()>&)
			{
				progress->beginMain("Offsets", 10);
				progress->setSubject("Red (1/2)");
				progress->beginMain("Stacking", 10);
				progress->beginMain({}, 10);			// No title leaves it as it is
				progress->setSubject("100%2 (2/2)");	// Not a place for an argument
				progress->beginMain("Stacking", 10);
				progress->setSubject({});
				progress->setSubject({});				// Nothing left to remove
				progress->beginMain("Saving", 10);
			});
		CHECK(recorder.titles == QStringList{ "Offsets", "Red (1/2) - Stacking", "100%2 (2/2) - Stacking", "Stacking", "Saving" });
	}

	SECTION("Each beginMain restarts the bar, with its own range")
	{
		Recorder recorder;
		run(recorder, [](DSS::ProgressBars* progress, const std::function<void()>& sync)
			{
				progress->beginMain("Title", 100);
				for (int i = 1; i <= 100; ++i)
					progress->setMainProgress(i, "First");
				sync();
				progress->beginMain("Title", 10);
				progress->setMainProgress(5, "Second");
				progress->mainBar().setProgressValue(10);
				sync();
			});

		REQUIRE(recorder.finishedCalled);
		REQUIRE_FALSE(recorder.finishedCanceled);
		REQUIRE(recorder.titles.contains("Title"));
		REQUIRE(recorder.ranges.contains(std::pair{ 0, 100 }));
		REQUIRE(recorder.ranges.contains(std::pair{ 0, 10 }));
		// Second phase: range, then reset to 0, then up to its end
		REQUIRE(recorder.values.last() == 10);
		REQUIRE(recorder.values.contains(0));
		REQUIRE(recorder.texts.contains("First"));
		REQUIRE(recorder.texts.last() == "Second");
	}

	SECTION("The second bar for a sub-operation")
	{
		Recorder recorder;
		run(recorder, [](DSS::ProgressBars* progress, const std::function<void()>& sync)
			{
				progress->beginMain("Title", 10);
				progress->setMainProgress(1, "Main");
				QPromise<void>* sub = progress->subBar();
				sub->setProgressRange(0, 4);
				startProgressText(sub, "Detail");
				sub->setProgressValue(2);
				sub->setProgressValue(4);
				sync();
				progress->endSub();
				sync();
			});

		REQUIRE_FALSE(recorder.detailVisible);			// Hidden again by the end
		REQUIRE(recorder.detailValues.contains(4));
		REQUIRE(recorder.detailTexts.contains("Detail"));
	}

	SECTION("Joint progress puts the sub-operation on the first bar")
	{
		Recorder recorder;
		// Catch2 assertions aren't safe on the worker thread: check afterwards
		bool subIsMainBar{ false };
		run(recorder, [&](DSS::ProgressBars* progress, const std::function<void()>& sync)
			{
				progress->beginMain("Title", 0, false);
				progress->setJointProgress(true);
				QPromise<void>* sub = progress->subBar();
				subIsMainBar = sub == &progress->mainBar();
				sub->setProgressRange(0, 8);
				sub->setProgressValue(4);
				sub->setProgressValue(8);
				sync();
				progress->endSub();					// Nothing to do when joint
				progress->setJointProgress(false);
			});

		REQUIRE(subIsMainBar);
		REQUIRE(recorder.ranges.contains(std::pair{ 0, 8 }));
		REQUIRE(recorder.values.last() == 8);
		REQUIRE_FALSE(recorder.detailValues.contains(4));
	}

	SECTION("Cancelling reaches the worker, which then finishes")
	{
		Recorder recorder;
		bool workerSawCancel{ false };
		QTimer::singleShot(100, [&]() { recorder.cancel(); });
		run(recorder, [&](DSS::ProgressBars* progress, const std::function<void()>&)
			{
				progress->beginMain("Title", 1000);
				for (int i = 1; i <= 1000 && !progress->isCanceled(); ++i)
				{
					progress->mainBar().setProgressValue(i);
					QThread::msleep(10);
				}
				workerSawCancel = progress->isCanceled();
			});

		REQUIRE(workerSawCancel);
		REQUIRE(recorder.finishedCanceled);
		REQUIRE(recorder.isCanceled());
	}
}

TEST_CASE("Progress shows the number of processors", "[progress]")
{
	application();	// Must exist before any QEventLoop or QTimer is used

	// Not 1, which is what OpenMP says on the thread of the display
	testProcessorCount = 3;
	maxProcessorsThread = std::thread::id{};

	Recorder recorder;
	std::thread::id workerThread;
	run(recorder, [&workerThread](DSS::ProgressBars* progress, const std::function<void()>& sync)
		{
			workerThread = std::this_thread::get_id();
			progress->beginMain("Title", 2);
			progress->mainBar().setProgressValue(1);
			sync();
			{
				// Code that uses fewer, reporting on either of the bars
				const DSS::ProcessorLimit limit{ &progress->detailBar(), 2 };
				sync();
			}
			{
				const DSS::ProcessorLimit limit{ &progress->mainBar(), 1 };
				sync();
			}
			// These are not limits, so there is nothing to show
			const DSS::ProcessorLimit same{ &progress->mainBar(), 3 };
			const DSS::ProcessorLimit more{ &progress->mainBar(), 4 };
			const DSS::ProcessorLimit noProgress{ nullptr, 1 };
			sync();
		});
	testProcessorCount = 1;

	REQUIRE(recorder.processors == QList<int>{ 3, 2, 3, 1, 3 });
	// The limit has to be set on the thread of the worker
	REQUIRE(maxProcessorsThread == workerThread);
}

//
// What the kernel relies on of QPromise progress
//
TEST_CASE("QPromise progress semantics", "[progress]")
{
	application();

	QPromise<void> promise;
	promise.start();
	QFuture<void> future = promise.future();
	QFutureWatcher<void> watcher;
	QList<int> values;
	QStringList texts;
	QList<std::pair<int, int>> ranges;
	QObject::connect(&watcher, &QFutureWatcherBase::progressValueChanged, &watcher, [&](int v) { values << v; });
	QObject::connect(&watcher, &QFutureWatcherBase::progressTextChanged, &watcher, [&](const QString& t) { texts << t; });
	QObject::connect(&watcher, &QFutureWatcherBase::progressRangeChanged, &watcher, [&](int a, int b) { ranges << std::pair{ a, b }; });
	watcher.setFuture(future);

	promise.setProgressRange(0, 10);
	QThread::msleep(60); QCoreApplication::processEvents();
	promise.setProgressValueAndText(5, "first");
	QThread::msleep(60); QCoreApplication::processEvents();
	promise.setProgressValue(10);
	QThread::msleep(60); QCoreApplication::processEvents();
	// Restart the same promise
	promise.setProgressRange(0, 4);
	QThread::msleep(60); QCoreApplication::processEvents();
	promise.setProgressValueAndText(0, "zero");
	QThread::msleep(60); QCoreApplication::processEvents();
	promise.setProgressValueAndText(1, "second");
	QThread::msleep(60); QCoreApplication::processEvents();
	promise.setProgressValue(1);	// Same value again
	QThread::msleep(60); QCoreApplication::processEvents();
	promise.setProgressValueAndText(1, "same value, new text");
	QThread::msleep(60); QCoreApplication::processEvents();
	promise.setProgressValue(3);
	QThread::msleep(60); QCoreApplication::processEvents();
	promise.setProgressValue(2);	// Backwards
	QThread::msleep(60); QCoreApplication::processEvents();
	QCoreApplication::processEvents();

	const QList<std::pair<int, int>> expectedRanges{ { 0, 0 }, { 0, 10 }, { 0, 4 } };
	REQUIRE(ranges == expectedRanges);
	// Restarted: 5, 10, then 1, 3 (not dropped as being lower than 10).
	// The repeated 1 and the backwards 2 are ignored.
	const QList<int> expectedValues{ 0, 5, 10, 1, 3 };
	REQUIRE(values == expectedValues);
	REQUIRE(future.progressValue() == 3);
	// Text sent with an unchanged value ("zero", "same value, new text")
	// is dropped, which is why startProgressText() uses minimum + 1.
	const QStringList expectedTexts{ "first", "second" };
	REQUIRE(texts == expectedTexts);
	promise.finish();
}
