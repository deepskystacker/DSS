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
#include "catch_amalgamated.hpp"
#include "BitmapExt.h"
#include "BitmapInfo.h"
#include <QFile>
#include <QTemporaryDir>

namespace
{
	// The smallest files that have all that GetPictureInfo() looks at.  They are written byte
	// by byte, so that no Qt image plugin is needed.
	QByteArray jpegFile()
	{
		return QByteArray::fromHex(
			"FFD8"										// Start of image
			"FFE0" "0010" "4A46494600" "0101" "00" "0001" "0001" "0000"	// JFIF header
			"FFC0" "0011" "08" "0014" "001E" "03" "011100" "021100" "031100"	// 8 bits, 20 high, 30 wide, 3 channels
			"FFD9");									// End of image
	}

	QByteArray pngFile()
	{
		return QByteArray::fromHex(
			"89504E470D0A1A0A"							// Signature
			"0000000D" "49484452" "0000001E" "00000014" "10" "00" "000000" "00000000"	// 30 wide, 20 high, 16 bits, gray
			"00000000" "49454E44" "AE426082");			// End of image
	}
}

// 128 KB used to be used from the start of the file, even if it was smaller than that.  The rest
// was whatever happened to be in the buffer, so a file that ends too early could seem to go on.
TEST_CASE("Information about small JPEG and PNG files", "[PictureInfo]")
{
	QTemporaryDir directory;
	REQUIRE(directory.isValid());
	const fs::path folder{ directory.path().toStdU16String() };

	// Every file has another name, as the information is cached
	const auto write = [&folder](const char* const name, const QByteArray& data)
	{
		const fs::path path = folder / name;
		QFile file{ path };
		REQUIRE(file.open(QIODevice::WriteOnly));
		REQUIRE(file.write(data) == data.size());
		return path;
	};
	BitmapInfo info;

	SECTION("JPEG")
	{
		REQUIRE(GetPictureInfo(write("small.jpg", jpegFile()), info));
		CHECK(info.m_strFileType == "JPEG");
		CHECK(info.m_lWidth == 30);
		CHECK(info.m_lHeight == 20);
		CHECK(info.m_lBitsPerChannel == 8);
		CHECK(info.m_lNrChannels == 3);
		CHECK(info.CanLoad());
	}
	SECTION("PNG")
	{
		REQUIRE(GetPictureInfo(write("small.png", pngFile()), info));
		CHECK(info.m_strFileType == "PNG");
		CHECK(info.m_lWidth == 30);
		CHECK(info.m_lHeight == 20);
		CHECK(info.m_lBitsPerChannel == 16);
		CHECK(info.m_lNrChannels == 1);
		CHECK(info.CanLoad());
	}
	SECTION("Files that end too early")
	{
		CHECK_FALSE(GetPictureInfo(write("header.jpg", jpegFile().first(20)), info));
		CHECK_FALSE(GetPictureInfo(write("header.png", pngFile().first(12)), info));
		CHECK_FALSE(GetPictureInfo(write("empty.jpg", {}), info));
		CHECK_FALSE(GetPictureInfo(write("empty.png", {}), info));
	}
}

// Registering an image that is only in memory asks for this
TEST_CASE("There is no information about an image without a file", "[PictureInfo]")
{
	BitmapInfo info;
	CHECK_FALSE(GetPictureInfo(fs::path{}, info));
}
