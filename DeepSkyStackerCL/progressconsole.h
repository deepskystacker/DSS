#pragma once
#include "DSSProgress.h"
#include "DSSCommon.h"
#include <QEventLoop>
#include <exception>
#include <thread>
#include <QTextStream>

namespace DSS
{

	//
	// Console progress display driven by QFuture progress via ProgressBase.
	// Output: title and text lines when
	// they change, and a percentage (overwritten in place) for each bar.
	//
	//   ProgressConsole progress{ mode };
	//   progress.setFuture(QtConcurrent::run(worker));
	//   progress.wait();	// Runs an event loop until the work is finished
	//
	class ProgressConsole final : public ProgressBase
	{
	public:
		explicit ProgressConsole(TERMINAL_OUTPUT_MODE mode) :
			out_{ stdout },
			style_{ mode }
		{
		}

		~ProgressConsole() override
		{
			if (style_ == TERMINAL_OUTPUT_MODE::COLOURED)
				out_ << "\033[0m";
			out_.flush();
		}

		// Returns true if the work ran to completion, false if cancelled.
		// There is no user interface to cancel, but cancel() may be called
		// from elsewhere (e.g. a signal handler hooked to the event loop).
		// Runs the work on a thread of its own, with the ProgressBars to pass
		// to the kernel code, while this thread displays its progress.
		// Exceptions from the work are rethrown here.
		// Returns false if the work was cancelled.
		bool run(const std::function<void(ProgressBars*)>& work)
		{
			QPromise<void> promise;
			promise.start();
			setFuture(promise.future());

			std::exception_ptr error;
			std::thread worker([&]
				{
					try
					{
						// The hooks run on this thread: the display is used on the other
						const auto post = [this](const std::function<void()>& fn)
						{
							QMetaObject::invokeMethod(QCoreApplication::instance(), fn, Qt::QueuedConnection);
						};
						ProgressBars::Hooks hooks;
						hooks.title = [&](const QString& t) { post([this, t]() { setTitleText(t); }); };
						hooks.mainText = [&](const QString& t) { post([this, t]() { showMainText(t); }); };
						hooks.detailText = [&](const QString& t) { post([this, t]() { showDetailText(t); }); };
						hooks.detail = [&](const QFuture<void>& f) { post([this, f]() { setDetailFuture(f); }); };
						ProgressBars bars{ promise, hooks };
						work(&bars);
					}
					catch (...)
					{
						error = std::current_exception();
					}
					promise.finish();
				});
			wait();
			worker.join();
			if (error)
				std::rethrow_exception(error);
			return !isCanceled();
		}

		bool wait()
		{
			QEventLoop loop;
			loop_ = &loop;
			// Futures that are already finished report via the event loop,
			// so there is no race with exec().
			loop.exec();
			loop_ = nullptr;
			return !isCanceled();
		}

	protected:
		void applyTitleText(const QString& title) override { printLine(title, 0, "\033[036m"); }
		void applyCancelEnabled([[maybe_unused]] bool enabled) override {}
		void applyMainRange(int minimum, int maximum) override
		{
			completePercent(mainMax_ > mainMin_, mainPercent_);
			mainMin_ = minimum;
			mainMax_ = maximum;
		}
		void applyMainValue(int value) override { printPercent(value, mainMin_, mainMax_, mainPercent_); }
		void applyMainText(const QString& text) override { printLine(text, 1, "\033[1;33m"); }
		void applyDetailRange(int minimum, int maximum) override
		{
			completePercent(detailMax_ > detailMin_, detailPercent_);
			detailMin_ = minimum;
			detailMax_ = maximum;
		}
		void applyDetailValue(int value) override { printPercent(value, detailMin_, detailMax_, detailPercent_); }
		void applyDetailText(const QString& text) override { printLine(text, 2, "\033[1;33m"); }
		void applyDetailVisible([[maybe_unused]] bool visible) override {}
		void applyTimeRemaining([[maybe_unused]] const QString& text) override {}
		void applyProcessorsUsed([[maybe_unused]] int count) override {}

		void progressFinished(bool canceled) override
		{
			if (!canceled)
			{
				completePercent(detailMax_ > detailMin_, detailPercent_);
				completePercent(mainMax_ > mainMin_, mainPercent_);
			}
			if (loop_)
				loop_->quit();
		}

	private:
		QTextStream out_;
		TERMINAL_OUTPUT_MODE style_;
		QEventLoop* loop_{ nullptr };
		QString lastLine_[3];
		int mainMin_{ 0 }, mainMax_{ 0 }, mainPercent_{ -1 };
		int detailMin_{ 0 }, detailMax_{ 0 }, detailPercent_{ -1 };

		bool output() const { return true; }

		void printLine(const QString& text, int which, const char* colour)
		{
			if (!output() || text.isEmpty() || lastLine_[which] == text)
				return;
			lastLine_[which] = text;
			QString line{ text };
			line.replace('\n', ' ');
			out_ << (style_ == TERMINAL_OUTPUT_MODE::COLOURED ? colour : "") << line << "\n";
			out_.flush();
		}

		// An operation that is over is complete, whatever the last value we saw
		// was: the work may not report its final step, and Qt drops updates
		// that come too fast.  Print the 100% so the line is not left short.
		// (Also starts the next operation afresh.)
		void completePercent(bool hadRange, int& lastPercent)
		{
			if (hadRange && lastPercent >= 0 && lastPercent < 100)
			{
				out_ << (style_ == TERMINAL_OUTPUT_MODE::COLOURED ? "\033[32m" : "") << "100%\r";
				out_.flush();
			}
			lastPercent = -1;
		}

		// Only print when the whole percentage changes, to keep output sane.
		void printPercent(int value, int minimum, int maximum, int& lastPercent)
		{
			if (!output() || maximum <= minimum)
				return;
			const int percent = static_cast<int>(100.0 * (value - minimum) / (maximum - minimum));
			if (percent == lastPercent)
				return;
			lastPercent = percent;
			out_ << (style_ == TERMINAL_OUTPUT_MODE::COLOURED ? "\033[32m" : "") << percent << "%\r";
			out_.flush();
		}
	};
}
