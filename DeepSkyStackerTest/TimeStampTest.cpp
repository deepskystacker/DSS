#include "pch.h"
#include "catch_amalgamated.hpp"

#include <chrono>
#include <format>

#if !defined(Q_OS_MAC)
namespace
{
	//
	// utc_clock needs the leap second table, so its first use makes the MSVC
	// STL load the entire time zone database (std::chrono::get_tzdb()).  The
	// STL deliberately never frees that process-lifetime singleton, so VLD
	// reports ~1000 bogus leaks (zone name strings, the leap second vector).
	// Load it up front with VLD disabled so those allocations aren't tracked.
	//
	void preloadTzdb()
	{
		VLDDisable();
		static_cast<void>(std::chrono::get_tzdb());
		VLDEnable();
	}
}

TEST_CASE("Chrono", "[Chrono]")
{
	preloadTzdb();

	SECTION("TimeStamp")
	{
		constexpr char const expected[] = "2024-11-13 13:42:07.615";  // hh:mm:ss.mmm
		constexpr long long milliseconds = 615LL + 7 * 1000LL + 42 * 60 * 1000LL + 13 * 60 * 60 * 1000LL +
			(2024 - 1970) * 365 * 24 * 60 * 60 * 1000LL + 11 * 30 * 24 * 60 * 60 * 1000LL + 13 * 24 * 60 * 60 * 1000LL
			- 13 * 24 * 60 * 60 * 1000LL + 27 * 1000LL; // These are the corrections

		char buffer[32] = { '\0' };

		const auto now = std::chrono::utc_clock::time_point{ std::chrono::milliseconds{ milliseconds } };
		std::format_to_n(buffer, std::size(buffer) - 1, "{:%F %T}", std::chrono::floor<std::chrono::milliseconds>(now));

		REQUIRE(std::string{ buffer } == std::string{ expected });
		// Test that the final string is terminated with a null character.
		REQUIRE(buffer[22] != '\0');
		REQUIRE(buffer[23] == '\0');
	}

	SECTION("utc_clock and system_clock")
	{
		std::chrono::time_point sys = std::chrono::time_point_cast<std::chrono::milliseconds>(std::chrono::system_clock::now());
		std::chrono::time_point utc = std::chrono::time_point_cast<std::chrono::milliseconds>(std::chrono::utc_clock::now());
		long long sys_since_utc_epoch = sys.time_since_epoch().count();
		long long utc_since_utc_epoch = utc.time_since_epoch().count();

		REQUIRE(utc_since_utc_epoch - sys_since_utc_epoch < 60000); // Difference between UTC (includes leap seconds) and SYS less than 60s.
	}
}
#endif
