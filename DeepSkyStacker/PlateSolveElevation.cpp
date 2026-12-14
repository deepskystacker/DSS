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
#include "pch.h"
#include "PlateSolveElevation.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>

#if defined(Q_OS_WIN)
#include <windows.h>
#include <objbase.h>
#include <sddl.h>
#include <shellapi.h>
#else
#include <unistd.h>
#endif

//
// Call QCoreApplication::translate() directly with literal arguments: lupdate
// can't find strings that are passed through a helper function.
//
namespace
{
#if defined(Q_OS_WIN)
	QString systemProgram(const QString& name)
	{
		wchar_t buffer[MAX_PATH]{};
		const UINT length = GetSystemDirectoryW(buffer, MAX_PATH);
		return QString::fromWCharArray(buffer, static_cast<qsizetype>(length)) + QChar{ '\\' } + name;
	}

	// The security identifier of the user running this process
	QString currentUserSid()
	{
		HANDLE token = nullptr;
		if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
			return {};

		QString result;
		DWORD size = 0;
		GetTokenInformation(token, TokenUser, nullptr, 0, &size);
		QByteArray buffer(static_cast<qsizetype>(size), '\0');
		LPWSTR text = nullptr;
		if (GetTokenInformation(token, TokenUser, buffer.data(), size, &size) &&
			ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(buffer.constData())->User.Sid, &text))
		{
			result = QString::fromWCharArray(text);
			LocalFree(text);
		}
		CloseHandle(token);
		return result;
	}
#else
	// The command the user can run to do the job of makeWritable() by hand
	QString manualCommand(const QString& user, const QString& group, const QString& path)
	{
		// Nothing is special to the shell within single quotes, so only a
		// quote itself has to be closed, escaped and reopened
		QString quoted{ path };
		quoted.replace(QChar{ '\'' }, QStringLiteral(R"('\'')"));
		return QStringLiteral("sudo install -d -m 755 -o %1 -g %2 -- '%3'").arg(user, group, quoted);
	}
#endif
}

namespace DSS::PlateSolveElevation
{
	bool isWritable(const QString& directory)
	{
		if (!QDir{}.mkpath(directory))
			return false;

		// Permission bits don't tell the whole story, so try it
		QTemporaryFile probe{ QDir{ directory }.filePath(QStringLiteral(".writetest-XXXXXX")) };
		return probe.open();
	}

	bool isSafeToTakeOver(const QString& directory)
	{
		const QFileInfo info{ directory };
		const QDir dir{ directory };
		if (info.isSymLink() || info.isJunction() || dir.isRoot() || QDir::isRelativePath(directory))
			return false;
		if (!info.exists())
		{
			// It must be possible to create it: no part of the path may be a file
			QString path = QDir::cleanPath(directory);
			while (!QFileInfo::exists(path) && QFileInfo{ path }.path() != path)
				path = QFileInfo{ path }.path();
			return QFileInfo{ path }.isDir();
		}
		// If it can't be listed we can't know that it's empty
		if (!info.isDir() || !info.isReadable())
			return false;

		for (const QString& name : dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
		{
			if (name != QStringLiteral("index") && name != QStringLiteral("index-deep") &&
				name != QStringLiteral("index-phone") &&
				name != QStringLiteral(".download-cache") && name != QStringLiteral(".DS_Store") &&
				!name.startsWith(QStringLiteral(".unpack-")))
				return false;
		}
		return true;
	}

#if defined(Q_OS_WIN)
	QString commandParameters(const QString& directory, const QString& userSid)
	{
		//
		// Create the directory, then grant the user modify access, inherited
		// by everything in it.  Within quotes cmd.exe treats everything but
		// % literally (/v:off disables ! expansion), and a path can't contain
		// a quote.  /d stops any AutoRun commands from being run.
		//
		return QStringLiteral(R"(/d /v:off /s /c "mkdir "%1" 2>nul & "%2" "%1" /grant *%3:(OI)(CI)M")")
			.arg(QDir::toNativeSeparators(directory), systemProgram(QStringLiteral("icacls.exe")), userSid);
	}
#endif

	bool makeWritable(const QString& directory, [[maybe_unused]] const quintptr window, QString& error)
	{
		const QString path = QDir::cleanPath(directory);
		if (!isSafeToTakeOver(path))
		{
			error = QCoreApplication::translate("PlateSolveElevation",
				"You don't have permission to write to %1. For safety, permissions will only be "
				"changed for a new or empty directory.").arg(QDir::toNativeSeparators(path));
			return false;
		}

		const QString refused = QCoreApplication::translate("PlateSolveElevation",
			"Permission to create %1 was not given.").arg(QDir::toNativeSeparators(path));

#if defined(Q_OS_WIN)
		const QString sid = currentUserSid();
		if (sid.isEmpty() || path.contains(QChar{ '%' }))
		{
			error = QCoreApplication::translate("PlateSolveElevation",
				"Unable to change the permissions of %1.").arg(QDir::toNativeSeparators(path));
			return false;
		}

		const std::wstring program = systemProgram(QStringLiteral("cmd.exe")).toStdWString();
		const std::wstring parameters = commandParameters(path, sid).toStdWString();

		const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

		SHELLEXECUTEINFOW info{};
		info.cbSize = sizeof(info);
		info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
		info.hwnd = reinterpret_cast<HWND>(window);
		info.lpVerb = L"runas";			// Causes the UAC prompt
		info.lpFile = program.c_str();
		info.lpParameters = parameters.c_str();
		info.nShow = SW_HIDE;

		DWORD exitCode = 1;
		if (ShellExecuteExW(&info) && info.hProcess != nullptr)
		{
			WaitForSingleObject(info.hProcess, INFINITE);
			GetExitCodeProcess(info.hProcess, &exitCode);
			CloseHandle(info.hProcess);
		}

		if (SUCCEEDED(com))
			CoUninitialize();

		const bool ran = exitCode == 0;
#else
		//
		// install -d creates the directory (and any parents) and sets its
		// owner.  The arguments are never interpreted by a shell.
		//
		const QString user = QString::number(getuid());
		const QString group = QString::number(getgid());
		QProcess process;

#if defined(Q_OS_MACOS)
		// AppleScript's "quoted form of" does the shell quoting
		process.start(QStringLiteral("/usr/bin/osascript"),
			{
				"-e", "on run argv",
				"-e", "do shell script \"/usr/bin/install -d -m 755 -o \" & quoted form of (item 1 of argv) & "
					"\" -g \" & quoted form of (item 2 of argv) & \" \" & quoted form of (item 3 of argv) "
					"with administrator privileges",
				"-e", "end run",
				user, group, path
			});
#else
		const QString pkexec = QStandardPaths::findExecutable(QStringLiteral("pkexec"));
		if (pkexec.isEmpty())
		{
			error = QCoreApplication::translate("PlateSolveElevation",
				"pkexec is not available. Please create the directory yourself with:\n%1")
				.arg(manualCommand(user, group, path));
			return false;
		}
		process.start(pkexec, { "/usr/bin/install", "-d", "-m", "755", "-o", user, "-g", group, "--", path });
#endif

		// No time limit: the user may take a while to enter a password
		const bool ran = process.waitForFinished(-1) &&
			process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;

		//
		// If the user dismisses the password dialog there's nothing to add.  Any
		// other failure may well mean that the user was never asked, for example
		// because DSS was started over SSH, or (on Linux) there is no polkit
		// authentication agent for this session.  So say what went wrong and how
		// to do the job by hand.
		//
		if (!ran)
		{
			QString reason = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
#if defined(Q_OS_MACOS)
			// osascript always exits with 1, so look for AppleScript's error
			// number for "User canceled", which is the same in all languages
			const bool dismissed = reason.contains(QStringLiteral("(-128)"));
#else
			// pkexec exits with 126 if the user dismisses the dialog
			const bool dismissed = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 126;
#endif
			if (!dismissed)
			{
				if (reason.isEmpty())
					reason = process.errorString();
				error = QCoreApplication::translate("PlateSolveElevation",
					"Unable to create %1:\n%2\n\nPlease create the directory yourself with:\n%3")
					.arg(QDir::toNativeSeparators(path), reason, manualCommand(user, group, path));
				return false;
			}
		}
#endif

		if (!ran || !isWritable(path))
		{
			error = refused;
			return false;
		}
		return true;
	}
}
