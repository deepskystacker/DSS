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
// ProgressLive.h : Defines the DSS Live Progress class
//
#include <QObject>
#include <QFutureWatcher>
#include <QPromise>
#include <memory>

namespace DSS
{
	//
	// The progress display of DeepSkyStackerLive: a bar in its window.
	//
	// The kernel code reports progress through the QPromise of a Bar, from
	// whatever thread it runs on.  A watcher (on the GUI thread) turns that
	// into the signals the window is connected to.  The file registrar and the
	// file stacker work at the same time, so each has its own Bar.
	//
	class ProgressLive : public QObject
	{
		Q_OBJECT

	signals:
		void progress(const QString& str, int achieved, int total);
		void endProgress();

	public:
		class Bar
		{
		public:
			explicit Bar(ProgressLive& owner);
			~Bar();
			Bar(const Bar&) = delete;
			Bar& operator=(const Bar&) = delete;

			// For the kernel code.
			QPromise<void>* promise() { return &promise_; }

			// An operation starts: its text goes to the log.
			void begin(const QString& text);
			// The operation has finished: hide the bar.
			void end();

		private:
			ProgressLive& owner_;
			QPromise<void> promise_;
			QFutureWatcher<void> watcher_;
			QString text_;
		};

		explicit ProgressLive(QObject* parent = nullptr);
		~ProgressLive() override;

		Bar& registrarBar() { return registrar_; }
		Bar& stackerBar() { return stacker_; }

	private:
		Bar registrar_;
		Bar stacker_;
	};
}
