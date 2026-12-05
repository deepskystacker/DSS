#pragma once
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
