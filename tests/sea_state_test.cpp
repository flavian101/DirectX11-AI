// Unit tests for src/SeaState.h (lesson 63): the physics of a sea made by the wind. No Direct3D, no framework: a failed CHECK prints and the
// program exits 1.
//  - the numbers of a real sea: significant height and peak wavelength of a wind, how a shorter fetch shrinks both
//  - the wind of the scene is the only wind (the water's settings have none)
// (The waves made from the spectrum are tested in sea_spectrum_test, ocean_fft_test, ocean_sea_test and the ocean_gpu_* tests.)
#include "SeaState.h"
#include "WaterSettings.h"
#include "Weather.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

static int g_failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::printf("FAIL line %d: %s\n", __LINE__, #condition); ++g_failures; } } while (0)

static void TestBeaufortAndFetch()
{
	CHECK(SeaState::Beaufort(0.0) == 0 && SeaState::Beaufort(0.2) == 0 && SeaState::Beaufort(1.0) == 1);
	CHECK(SeaState::Beaufort(7.9) == 4 && SeaState::Beaufort(8.0) == 5);   // a fresh breeze (force 5) starts at 8 m/s
	CHECK(SeaState::Beaufort(14.0) == 7 && SeaState::Beaufort(25.0) == 10 && SeaState::Beaufort(40.0) == 12);

	// gF/U^2: unlimited is the cap; a tiny fetch is held at the floor; it never leaves [20, 22000].
	CHECK(SeaState::NondimFetch(10.0, 0.0) == SeaState::kMaxFetchNondim);
	CHECK(SeaState::NondimFetch(10.0, 1.0) == SeaState::kMinFetchNondim);
	CHECK(SeaState::NondimFetch(10.0, 1e9) == SeaState::kMaxFetchNondim);
	CHECK(std::fabs(SeaState::NondimFetch(10.0, 1000.0) - SeaState::kGravity * 1000.0 / 100.0) < 1e-9);

	// A calm fades the height out under half a metre per second and does not run the periods away.
	CHECK(SeaState::CalmFactor(0.0) == 0.0 && SeaState::CalmFactor(0.25) == 0.5 && SeaState::CalmFactor(0.5) == 1.0 && SeaState::CalmFactor(20.0) == 1.0);
	const SeaState::Summary dead = SeaState::Describe(0.0, 0.0);
	CHECK(dead.significantHeight == 0.0 && std::isfinite(dead.peakWavelength) && std::isfinite(dead.peakPeriod));
}

// The numbers of a real sea (Pierson-Moskowitz for the open ocean, JONSWAP for a limited fetch).
static void TestRealSeaNumbers()
{
	// Open water, 10 m/s: about 2.1 m significant height (0.21 U^2/g), a peak period of about 8 s, a peak wavelength of 80 to 100 m.
	const SeaState::Summary ten = SeaState::Describe(10.0, 0.0);
	CHECK(std::fabs(ten.significantHeight - 0.2127 * 100.0 / SeaState::kGravity) < 0.02);
	CHECK(ten.peakPeriod > 6.5 && ten.peakPeriod < 9.5);
	CHECK(ten.peakWavelength > 70.0 && ten.peakWavelength < 110.0);
	// The wave travels at sqrt(g / k) in deep water: the period and the wavelength tell the same speed.
	CHECK(std::fabs(ten.peakSpeed - ten.peakWavelength / ten.peakPeriod) < 1e-6);
	CHECK(std::fabs(ten.peakSpeed - std::sqrt(SeaState::kGravity / ten.peakWavenumber)) < 1e-6);

	// A stronger wind: taller (about with the square of the speed), longer, faster, with a longer period.
	double lastHeight = -1.0, lastLength = -1.0, lastPeriod = -1.0;
	for (double wind : { 2.0, 4.0, 6.0, 8.0, 12.0, 16.0, 24.0 }) {
		const SeaState::Summary s = SeaState::Describe(wind, 0.0);
		CHECK(s.significantHeight > lastHeight && s.peakWavelength > lastLength && s.peakPeriod > lastPeriod);
		lastHeight = s.significantHeight; lastLength = s.peakWavelength; lastPeriod = s.peakPeriod;
	}
	const SeaState::Summary five = SeaState::Describe(5.0, 0.0), twenty = SeaState::Describe(20.0, 0.0);
	CHECK(std::fabs(twenty.significantHeight / five.significantHeight - 16.0) < 0.5);   // 4x the wind, 16x the height

	// A longer fetch: taller and longer until the sea is fully developed, then no more.
	double lastH = -1.0, lastL = -1.0;
	for (double fetch : { 100.0, 500.0, 2000.0, 10000.0, 50000.0, 200000.0 }) {
		const SeaState::Summary s = SeaState::Describe(12.0, fetch);
		CHECK(s.significantHeight > lastH && s.peakWavelength > lastL);
		lastH = s.significantHeight; lastL = s.peakWavelength;
	}
	const SeaState::Summary full = SeaState::Describe(12.0, 0.0), huge = SeaState::Describe(12.0, 1e9);
	CHECK(std::fabs(full.significantHeight - huge.significantHeight) < 1e-9);

	// A lake: 200 m of water in a gale (15 m/s) makes a short chop, nothing like the ocean's 15 m/s sea.
	const SeaState::Summary lake = SeaState::Describe(15.0, 200.0), ocean = SeaState::Describe(15.0, 0.0);
	CHECK(lake.significantHeight < 0.25 && lake.peakWavelength < 8.0);
	CHECK(ocean.significantHeight > 4.0 && ocean.peakWavelength > 150.0);
}

static void TestSettings()
{
	// There is no wind in the settings of the water: the scene's weather is the only wind.
	WindSettings wind;
	CHECK(wind.speed == 8.0f && WindSettings::kSpeedMax == 30.0f);
}

int main()
{
	TestBeaufortAndFetch();
	TestRealSeaNumbers();
	TestSettings();
	if (g_failures) {
		std::printf("%d check(s) failed\n", g_failures);
		return 1;
	}
	std::printf("sea state tests passed\n");
	return 0;
}
