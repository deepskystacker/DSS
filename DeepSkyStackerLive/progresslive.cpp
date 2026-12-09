/****************************************************************************
**
** Copyright (C) 2023 David C. Partridge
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
// ProgressLive.cpp : Implements most of the DSSLive Progress logic
#include "pch.h"
#include "DeepSkyStackerLive.h"
#include "progresslive.h"
#include <ztrace.h>

namespace
{
	QString stripString(const QString& s)
	{
		QString result{ s };
		result.replace('\n', ' ');
		return result + '\n';
	}
}

namespace DSS
{
	ProgressLive::Bar::Bar(ProgressLive& owner) :
		owner_{ owner }
	{
		promise_.start();

		// The watcher is on the GUI thread (the thread of the owner), so these run there.
		QObject::connect(&watcher_, &QFutureWatcher<void>::progressTextChanged, &owner_,
			[this](const QString& text)
			{
				text_ = text;
				DeepSkyStackerLive::instance()->writeToLog(stripString(text));
			});
		QObject::connect(&watcher_, &QFutureWatcher<void>::progressValueChanged, &owner_,
			[this](int value)
			{
				// Without a range there is no bar to show (a maximum of 0 would
				// make it a busy indicator, and Qt reports the initial state).
				if (watcher_.progressMaximum() > watcher_.progressMinimum())
					emit owner_.progress(text_, value, watcher_.progressMaximum());
			});
		QObject::connect(&watcher_, &QFutureWatcher<void>::progressRangeChanged, &owner_,
			[this](int minimum, int maximum)
			{
				// No range is how an operation says it is over.
				if (minimum == maximum)
					emit owner_.endProgress();
				else
					emit owner_.progress(text_, minimum, maximum);
			});
		watcher_.setFuture(promise_.future());
	}

	ProgressLive::Bar::~Bar()
	{
		watcher_.disconnect();
		promise_.finish();
	}

	void ProgressLive::Bar::begin(const QString& text)
	{
		if (!text.isEmpty())
			DeepSkyStackerLive::instance()->writeToLog(stripString(text));
		text_ = text;
		promise_.setProgressRange(0, 0);
		promise_.setProgressValueAndText(1, text);
	}

	void ProgressLive::Bar::end()
	{
		promise_.setProgressRange(0, 0);
	}

	ProgressLive::ProgressLive(QObject* parent) :
		QObject(parent),
		registrar_{ *this },
		stacker_{ *this }
	{
	}

	ProgressLive::~ProgressLive()
	{
	}
}
