#pragma once
/****************************************************************************
**
** Copyright (C) 2026 David C. Partridge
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
//
// The plate solving files are shared by all users by default, in a directory
// that an ordinary user may not be able to create or write to.
//
// Only one thing is done with elevated privileges: the directory is created
// and the current user is given write access to it.  Downloading and unpacking
// then happen as the current user, so no network or archive handling code
// ever runs as administrator or root.
//
// These functions may block while the system asks for permission, so don't
// call them on the UI thread.
//
#include <QCoreApplication>
#include <QString>

namespace DSS::PlateSolveElevation
{
	// Can the current user create files in directory (creating it if needed)?
	bool isWritable(const QString& directory);

	//
	// Because ownership or permissions of the directory will be changed, only
	// a new or empty directory, or one holding nothing but our own files, is
	// acceptable.  Otherwise choosing (say) a system directory would hand it
	// to the user.
	//
	bool isSafeToTakeOver(const QString& directory);

	//
	// Ask for elevated privileges and make directory writable by the current
	// user.  window is the native handle of the window the request belongs to
	// (only used on Windows).  On failure returns false and sets error.
	//
	bool makeWritable(const QString& directory, quintptr window, QString& error);

#if defined(Q_OS_WIN)
	// The parameters passed to cmd.exe, separate so that they can be tested
	QString commandParameters(const QString& directory, const QString& userSid);
#endif
}
