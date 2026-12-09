#pragma once
#include "DSSProgress.h"
#include "DSSCommon.h"
#include <QEventLoop>
#include <QTextStream>

namespace DSS
{
	class OldProgressConsole : public QObject, public OldProgressBase
	{
		Q_OBJECT

	private:
		QTextStream m_out;
		TERMINAL_OUTPUT_MODE m_style;
		QString m_strLastSent[3];

	public:
		OldProgressConsole(TERMINAL_OUTPUT_MODE mode) :
			OldProgressBase(),
			m_out(stdout),
			m_style(mode)
		{
		}
		virtual ~OldProgressConsole() override
		{
			if(m_style == TERMINAL_OUTPUT_MODE::COLOURED)
				m_out << "\033[0m";
			Close();
		}

		//
		// These eight mfs implement the public interface defined in DSS::OldProgressBase
		// They invoke the corresponding slots using QMetaObject::invokeMethod
		// so that they can be invoked from ANY thread in the application will run on
		// the GUI thread.
		//
		virtual void Start1(const QString& title, int total1, bool enableCancel = false) override
		{
			QMetaObject::invokeMethod(this, "slotStart1", Qt::AutoConnection,
				Q_ARG(const QString&, title),
				Q_ARG(int, total1),
				Q_ARG(bool, enableCancel));
		}

		virtual void Progress1(const QString& text, int achieved) override
		{
			QMetaObject::invokeMethod(this, "slotProgress1", Qt::AutoConnection,
				Q_ARG(const QString&, text),
				Q_ARG(int, achieved));
		}

		virtual void Start2(const QString& title, int total2) override
		{
			QMetaObject::invokeMethod(this, "slotStart2", Qt::AutoConnection,
				Q_ARG(const QString&, title),
				Q_ARG(int, total2));
		}

		virtual void Progress2(const QString& text, int achieved) override
		{
			QMetaObject::invokeMethod(this, "slotProgress2", Qt::AutoConnection,
				Q_ARG(const QString&, text),
				Q_ARG(int, achieved));
		}

		virtual void End2() override
		{
			QMetaObject::invokeMethod(this, "slotEnd2", Qt::AutoConnection);
		}

		virtual void Close() override
		{
			QMetaObject::invokeMethod(this, "slotClose", Qt::AutoConnection);
		}

		virtual bool IsCanceled() const override { return false; }

		virtual bool Warning(const QString& szText) override
		{
			return doWarning(szText);
		}

		void initialise(){}
		void applyStart1Text(const QString& strText) { PrintText(strText, OT_TEXT1); }
		void applyStart2Text(const QString& strText) 
		{
			if(m_total2>0)
				PrintText(strText, OT_TEXT2); 
		}
		void applyProgress1([[maybe_unused]] int lAchieved)
		{
			PrintText(GetProgress1Text(), OT_PROGRESS1);
		}
		void applyProgress2([[maybe_unused]] int lAchieved)
		{
			PrintText(GetProgress2Text(), OT_PROGRESS2);
		}
		void applyTitleText(const QString& strText) { PrintText(strText, OT_TITLE); }

		void endProgress2(){}
		void closeProgress() { }
		bool doWarning([[maybe_unused]] const QString& szText) { return true; }
		virtual void applyProcessorsUsed([[maybe_unused]] int nCount) override {}

	protected slots:
		virtual void slotStart1(const QString& szTitle, int lTotal1, bool bEnableCancel = true);
		virtual void slotProgress1(const QString& szText, int lAchieved1);
		virtual void slotStart2(const QString& szText, int lTotal2);
		virtual void slotProgress2(const QString& szText, int lAchieved2);
		virtual void slotEnd2();
		virtual void slotClose();

	private:
		void PrintText(const QString& szText, eOutputType type)
		{
			QString singleLineText(szText);
			singleLineText.replace('\n', ' ');

			switch (m_style)
			{
			case TERMINAL_OUTPUT_MODE::BASIC:
				PrintBasic(singleLineText, type, false);
				break;
			case TERMINAL_OUTPUT_MODE::COLOURED:
				PrintBasic(singleLineText, type, true);
				break;
			default: break;
			}
		}
		void PrintBasic(const QString& szText, eOutputType type, bool bColour)
		{
			switch(type)
			{
			case OT_TITLE:
				if (m_strLastSent[0].compare(szText) != 0)
				{
					m_out << (bColour ? "\033[036m" : "") << szText << "\n";
					m_strLastSent[0] = szText;
				}
				break;
			case OT_TEXT1:
				if (m_strLastSent[1].compare(szText) != 0)
				{
					// Don't echo out if the same as the title text.
					if (m_strLastSent[1].compare(m_strLastSent[0]) != 0)
						m_out << (bColour ? "\033[1;33m" : "") << szText << "\n";
					m_strLastSent[1] = szText;
				}
				break;
			case OT_TEXT2:
				if (m_strLastSent[2].compare(szText) != 0)
				{
					// Don't echo out if the same as the detail text
					if(m_strLastSent[2].compare(m_strLastSent[1]) != 0)
						m_out << (bColour ? "\033[1;33m" : "") << szText << "\n";
					m_strLastSent[2] = szText;
				}
					
				break;
			case OT_PROGRESS1:
			case OT_PROGRESS2:
				m_out << (bColour ? "\033[32m" : "") << szText << "\r";
				break;
			default:
				break;
			}
			m_out.flush();
		}
	};

	//
	// Console progress display driven by QFuture progress via ProgressBase.
	// Output is the same style as OldProgressConsole: title and text lines when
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
		void applyMainRange(int minimum, int maximum) override { mainMin_ = minimum; mainMax_ = maximum; }
		void applyMainValue(int value) override { printPercent(value, mainMin_, mainMax_, mainPercent_); }
		void applyMainText(const QString& text) override { printLine(text, 1, "\033[1;33m"); }
		void applyDetailRange(int minimum, int maximum) override { detailMin_ = minimum; detailMax_ = maximum; detailPercent_ = -1; }
		void applyDetailValue(int value) override { printPercent(value, detailMin_, detailMax_, detailPercent_); }
		void applyDetailText(const QString& text) override { printLine(text, 2, "\033[1;33m"); }
		void applyDetailVisible([[maybe_unused]] bool visible) override {}
		void applyTimeRemaining([[maybe_unused]] const QString& text) override {}
		void applyProcessorsUsed([[maybe_unused]] int count) override {}

		void progressFinished([[maybe_unused]] bool canceled) override
		{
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
