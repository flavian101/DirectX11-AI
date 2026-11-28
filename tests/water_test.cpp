// Unit tests for src/WaterMesh.h, WaterShore.h and the weather settings. No Direct3D, no framework: a failed CHECK prints and the program exits 1.
//  - tile index lists: watertight, right winding, full area, and the border keeps every vertex (so neighbouring tiles at
//    different levels of detail can never crack apart)
//  - the tile grid chosen for a body's proportions
//  - the shore depth map, the sea connectivity and the tile growth the water needs from the ground
//  (The waves themselves are tested with the sea: sea_spectrum_test, ocean_fft_test, ocean_sea_test and the ocean_gpu_* tests.)
#include "SeaState.h"
#include "WaterMesh.h"
#include "WaterShore.h"
#include "Weather.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <utility>

static int g_failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::printf("FAIL line %d: %s\n", __LINE__, #condition); ++g_failures; } } while (0)

static float Random01(std::uint32_t& state)
{
	state = state * 1664525u + 1013904223u;
	return static_cast<float>(state >> 8) / 16777216.0f;
}

static double Area2(int row, uint32_t a, uint32_t b, uint32_t c)
{
	const double ax = a % row, az = a / row, bx = b % row, bz = b / row, cx = c % row, cz = c / row;
	return (bx - ax) * (cz - az) - (bz - az) * (cx - ax);
}

static void TestTileIndices()
{
	for (int cells : { 16, 32, 64 }) {
		for (int stride : { 1, 2, 4, 8 }) {
			const std::vector<uint32_t> indices = WaterMesh::BuildTileIndices(cells, stride);
			const int row = cells + 1;
			CHECK(indices.size() % 3 == 0);
			const double referenceSign = Area2(row, 0, row, row + 1);   // the winding of the plain quad (a, b, c)
			double total = 0.0;
			int flipped = 0;
			std::map<std::pair<uint32_t, uint32_t>, int> edges;   // directed edge -> how many triangles use it
			for (size_t i = 0; i < indices.size(); i += 3) {
				const double area = Area2(row, indices[i], indices[i + 1], indices[i + 2]);
				if (area * referenceSign <= 0.0) ++flipped;
				total += std::fabs(area) * 0.5;
				for (int e = 0; e < 3; ++e) ++edges[{ indices[i + e], indices[i + (e + 1) % 3] }];
			}
			CHECK(flipped == 0);                                          // every triangle faces the right way, none degenerate
			CHECK(std::fabs(total - cells * cells) < 1e-6);               // exactly covers the tile: no gaps, no overlaps
			int unmatched = 0, duplicates = 0;
			for (const auto& [edge, count] : edges) {
				if (count > 1) ++duplicates;
				if (edges.count({ edge.second, edge.first })) continue;   // an interior edge has a partner going the other way
				const int x1 = edge.first % row, z1 = edge.first / row, x2 = edge.second % row, z2 = edge.second / row;
				const bool onBorder = (x1 == x2 && (x1 == 0 || x1 == cells)) || (z1 == z2 && (z1 == 0 || z1 == cells));
				const bool unit = std::abs(x1 - x2) + std::abs(z1 - z2) == 1;
				if (!onBorder || !unit) ++unmatched;                      // an unmatched interior edge is a T-junction = a crack
			}
			CHECK(unmatched == 0);
			CHECK(duplicates == 0);
			int borderEdges = 0;   // all 4 * cells unit edges of the border are present, at EVERY level
			for (int i = 0; i < cells; ++i) {
				auto has = [&](uint32_t a, uint32_t b) { return edges.count({ a, b }) + edges.count({ b, a }); };
				borderEdges += has(i, i + 1) + has(cells * row + i, cells * row + i + 1) + has(i * row, (i + 1) * row) + has(i * row + cells, (i + 1) * row + cells);
			}
			CHECK(borderEdges == 4 * cells);
		}
	}
}

static void TestTileGrid()
{
	auto g = WaterMesh::ChooseTileGrid(180, 180);  CHECK(g.x == 8 && g.z == 8);
	g = WaterMesh::ChooseTileGrid(400, 50);        CHECK(g.x == 16 && g.z == 2);     // a river along X
	g = WaterMesh::ChooseTileGrid(50, 400);        CHECK(g.x == 2 && g.z == 16);     // the same river along Z
	g = WaterMesh::ChooseTileGrid(1000, 10);       CHECK(g.x == 16 && g.z == 1);     // beyond the table: the most stretched grid
	g = WaterMesh::ChooseTileGrid(0.0f, 0.0f);     CHECK(g.x >= 1 && g.z >= 1);      // degenerate sizes must not crash or return nothing
	// Hysteresis: from 2:1, 2.6:1 stays put (no rebuild while dragging a slider near a boundary); 3.6:1 moves on.
	g = WaterMesh::ChooseTileGrid(260, 100, 1);    CHECK(g.shapeClass == 1);
	g = WaterMesh::ChooseTileGrid(360, 100, 1);    CHECK(g.shapeClass == 2);
	// The tiles stay about square (so the grid cells do too) for every proportion the table covers.
	for (float ratio : { 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 12.0f, 16.0f }) {
		const WaterMesh::TileGrid q = WaterMesh::ChooseTileGrid(100.0f * ratio, 100.0f);
		float aspect = (100.0f * ratio / q.x) / (100.0f / q.z);
		if (aspect < 1.0f) aspect = 1.0f / aspect;
		CHECK(aspect < 1.45f);
	}
}

// S2: the ocean is the part of the water below sea level that is JOINED to the open sea. A hollow with a rim all round it is dry; cut a channel to the
// sea and it floods.
static void TestSeaConnectivity()
{
	// A square of side 200 m: sea floor at -10 m, a ring of land (+5 m) at 45..60 % of the half-width round a hollow whose floor is also -10 m.
	auto ground = [](bool channel) {
		return [channel](float wx, float wz, float& y) {
			const float distance = std::sqrt(wx * wx + wz * wz) / 100.0f;
			y = -10.0f;
			if (distance >= 0.45f && distance <= 0.60f) y = 5.0f;                       // the rim
			if (channel && wx > 0.0f && std::fabs(wz) < 12.0f) y = -10.0f;                // a cut through the rim, to the east
			return true;
		};
	};
	auto toWorld = [](float lx, float lz, float& wx, float& wz) { wx = lx * 100.0f; wz = lz * 100.0f; };
	const WaterShore::DepthField closed = WaterShore::Bake(64, 64, 0.0f, toWorld, ground(false));
	const WaterShore::DepthField open = WaterShore::Bake(64, 64, 0.0f, toWorld, ground(true));
	CHECK(closed.Sample(-0.9f, 0.0f) > 0.0f && closed.Sample(0.9f, 0.9f) > 0.0f);   // the sea outside the rim is sea
	CHECK(closed.Sample(0.52f, 0.0f) < 0.0f);                                          // the rim is land
	CHECK(closed.Sample(0.0f, 0.0f) < 0.0f && closed.Sample(0.2f, -0.1f) < 0.0f);      // the hollow is DRY although its floor is below the water
	CHECK(open.Sample(0.0f, 0.0f) > 0.0f && open.Sample(0.2f, -0.1f) > 0.0f);          // cut a channel and the sea comes in
	CHECK(open.Sample(0.0f, 0.52f) < 0.0f);                                            // the rest of the rim is still land
	// The depth where the sea is, is untouched by the rule: it only dries what the sea does not reach.
	CHECK(std::fabs(closed.Sample(-0.9f, 0.0f) - open.Sample(-0.9f, 0.0f)) < 1e-5f);
	// A beach (sea on one side, land on the other) and open water with no ground are all sea or land as before.
	const WaterShore::DepthField none = WaterShore::Bake(8, 8, 0.0f, toWorld, [](float, float, float&) { return false; });
	CHECK(none.Sample(0.0f, 0.0f) == WaterShore::kDeepWater);
	// The rule on a plain array: only wet texels joined to a wet edge texel stay wet.
	std::vector<float> depth = {  1, 1, 1, 1, 1,
								 -2,-2,-2,-2, 1,
								  1, 1, 1,-2, 1,   // wet texels that touch the left edge of the map
								 -2,-2,-2,-2, 1,
								 -2, 3, 3, 3,-2 };   // a row of wet texels at the bottom touching the bottom edge: sea
	WaterShore::KeepOnlyConnectedSea(depth, 5, 5);
	CHECK(depth[10] == 1.0f && depth[11] == 1.0f && depth[12] == 1.0f);   // touches the left edge of the map: joined to the sea
	CHECK(depth[21] == 3.0f && depth[22] == 3.0f && depth[23] == 3.0f);   // touches the bottom edge: joined to the sea
	std::vector<float> pocket = { 1, 1, 1, 1, 1,
								  1,-2,-2,-2, 1,
								  1,-2, 4,-2, 1,   // an island lake: wet texel in the middle, ringed by land
								  1,-2,-2,-2, 1,
								  1, 1, 1, 1, 1 };
	WaterShore::KeepOnlyConnectedSea(pocket, 5, 5);
	CHECK(pocket[12] == WaterShore::kDryHollow);   // dry
	CHECK(pocket[0] == 1.0f && pocket[6] == -2.0f);  // the sea and the land are untouched
}

// The depth map: bilinear reads, the bake, and how big it is for a pond and for a river.
static void TestShoreMap()
{
	// A beach along world X: the ground rises 0.1 per unit; the water is level 0; the body spans x in -50..50.
	const int width = 40, height = 8;
	const WaterShore::DepthField field = WaterShore::Bake(width, height, 0.0f,
		[](float lx, float lz, float& wx, float& wz) { wx = lx * 50.0f; wz = lz * 5.0f; },
		[](float wx, float, float& y) { y = 0.1f * wx; return true; });
	CHECK(field.Width() == width && field.Height() == height);
	for (float lx : { -0.9f, -0.4f, 0.0f, 0.3f, 0.8f }) {
		const float expected = std::min(-0.1f * (lx * 50.0f), WaterShore::kDeepWater);   // depth = level - ground
		CHECK(std::fabs(field.Sample(lx, 0.0f) - expected) < 0.1f);   // bilinear reproduces a linear slope (to within a texel)
	}
	CHECK(field.Sample(5.0f, 0.0f) == field.Sample(1.0f, 0.0f));      // outside the body: clamped to the edge, never garbage
	CHECK(field.Sample(-5.0f, -5.0f) == field.Sample(-1.0f, -1.0f));
	CHECK(WaterShore::DepthField().Sample(0.0f, 0.0f) == WaterShore::kDeepWater);   // no map: deep

	// Where there is no ground at all, the water is deep.
	const WaterShore::DepthField none = WaterShore::Bake(4, 4, 2.0f,
		[](float lx, float lz, float& wx, float& wz) { wx = lx; wz = lz; },
		[](float, float, float&) { return false; });
	CHECK(none.Sample(0.0f, 0.0f) == WaterShore::kDeepWater);

	WaterShore::DepthField bad;
	CHECK(!bad.Reset(3, 3, std::vector<float>(5, 0.0f)));   // wrong sample count: refused, nothing changes
	CHECK(bad.IsEmpty());

	// Resolution: bounded, roughly square texels, finer for a thin river than for a huge lake.
	for (auto extent : { std::make_pair(20.0f, 20.0f), std::make_pair(14.0f, 120.0f), std::make_pair(2000.0f, 2000.0f),
						 std::make_pair(2.0f, 2000.0f), std::make_pair(400.0f, 400.0f) }) {
		int w = 0, h = 0;
		WaterShore::ChooseResolution(extent.first, extent.second, w, h);
		CHECK(w >= WaterShore::kMinTexels && h >= WaterShore::kMinTexels);
		CHECK(w <= WaterShore::kMaxTexelsPerSide && h <= WaterShore::kMaxTexelsPerSide);
		CHECK(w * h <= WaterShore::kMaxTexelsTotal + 2 * WaterShore::kMaxTexelsPerSide);   // ceil() may add one row and column
	}
	int pondW = 0, pondH = 0, lakeW = 0, lakeH = 0;
	WaterShore::ChooseResolution(20.0f, 20.0f, pondW, pondH);
	WaterShore::ChooseResolution(2000.0f, 2000.0f, lakeW, lakeH);
	CHECK(20.0f / pondW < 2000.0f / lakeW);   // a pond's texels are finer than a lake's
}

// MaxDepthIn must never report less than the map holds anywhere in the rectangle (it decides which tiles are skipped).
static void TestMaxDepthIn()
{
	// A 16 x 16 map of dry land (-5) with one wet texel (+3) at texel (12, 4).
	std::vector<float> depth(16 * 16, -5.0f);
	depth[4 * 16 + 12] = 3.0f;
	WaterShore::DepthField field;
	CHECK(field.Reset(16, 16, depth));
	// The whole map sees the wet texel.
	CHECK(field.MaxDepthIn(-1.0f, 1.0f, -1.0f, 1.0f) == 3.0f);
	// The far corner (left, back) is dry.
	CHECK(field.MaxDepthIn(-1.0f, -0.6f, 0.6f, 1.0f) == -5.0f);
	// A rectangle that only touches the wet texel's neighbour still reports it (one texel of border: bilinear reads blend it in).
	CHECK(field.MaxDepthIn(0.55f, 0.70f, -0.62f, -0.55f) == 3.0f);
	// Whatever rectangle we ask about, no sampled value inside it may exceed the answer.
	std::uint32_t state = 12345u;
	for (int i = 0; i < 500; ++i) {
		const float ax = Random01(state) * 2.0f - 1.0f, bx = Random01(state) * 2.0f - 1.0f;
		const float az = Random01(state) * 2.0f - 1.0f, bz = Random01(state) * 2.0f - 1.0f;
		const float x0 = std::min(ax, bx), x1 = std::max(ax, bx), z0 = std::min(az, bz), z1 = std::max(az, bz);
		const float bound = field.MaxDepthIn(x0, x1, z0, z1);
		for (int j = 0; j < 20; ++j) {
			const float x = x0 + (x1 - x0) * Random01(state), z = z0 + (z1 - z0) * Random01(state);
			CHECK(field.Sample(x, z) <= bound + 1e-4f);
		}
	}
	CHECK(WaterShore::DepthField().MaxDepthIn(-1.0f, 1.0f, -1.0f, 1.0f) == WaterShore::kDeepWater);   // no map: deep
}

// The tile count grows with the body so the finest cell stays small (lesson 34); the old behaviour stays the default.
static void TestTileGrowth()
{
	// Small bodies: unchanged.
	auto g = WaterMesh::ChooseTileGrid(180, 180, -1, 32);       CHECK(g.x == 8 && g.z == 8);
	g = WaterMesh::ChooseTileGrid(400, 50, -1, 32);             CHECK(g.x == 16 && g.z == 2);
	// Bigger: more tiles, in steps.
	g = WaterMesh::ChooseTileGrid(300, 300, -1, 32);            CHECK(g.x == 12 && g.z == 12);     // 300 / 32 = 9.4 tiles -> 12
	g = WaterMesh::ChooseTileGrid(640, 640, -1, 32);            CHECK(g.x == 20 && g.z == 20);
	// Over the per-axis cap and the vertex budget: 20 x 20 (400 tiles) is the most.
	g = WaterMesh::ChooseTileGrid(2000, 2000, -1, 32);          CHECK(g.x == 20 && g.z == 20);
	// Finer tiles (64 cells) allow fewer of them: this stays at the base grid.
	g = WaterMesh::ChooseTileGrid(1000, 1000, -1, 64);          CHECK(g.x == 8 && g.z == 8);
	// A long thin body grows along its length only.
	g = WaterMesh::ChooseTileGrid(2000, 50, -1, 32);            CHECK(g.x == 24 && g.z == 2);
	// Without cellsPerTile nothing changes (the old table).
	g = WaterMesh::ChooseTileGrid(2000, 2000);                  CHECK(g.x == 8 && g.z == 8);
	// Always at least the base grid, never more than the budget, steps only; and the finest cell is on target when not capped.
	std::uint32_t seed = 4242;
	for (int i = 0; i < 2000; ++i) {
		const float ex = 5.0f + Random01(seed) * 1500.0f, ez = 5.0f + Random01(seed) * 1500.0f;
		const int cells = (Random01(seed) < 0.5f) ? 32 : (Random01(seed) < 0.5f ? 16 : 64);
		const float target = 0.5f + Random01(seed) * 1.5f;
		const auto base = WaterMesh::ChooseTileGrid(ex, ez);
		const auto grown = WaterMesh::ChooseTileGrid(ex, ez, -1, cells, target);
		CHECK(grown.x >= base.x && grown.z >= base.z);
		CHECK(grown.x * grown.z <= (std::max)(WaterMesh::MaxTiles(cells), base.x * base.z));
		CHECK(grown.x <= WaterMesh::kMaxTilesPerAxis && grown.z <= WaterMesh::kMaxTilesPerAxis);
		// When the grid that the sizes call for fits the budget, that is exactly what is built, and its cells are on target
		// (the tile count is rounded UP to a step, so cells are never coarser than asked, unless the per-axis cap was hit).
		const float tileWorld = cells * target;
		const int needX = WaterMesh::StepAtLeast(static_cast<int>(std::ceil(ex / tileWorld)), base.x);
		const int needZ = WaterMesh::StepAtLeast(static_cast<int>(std::ceil(ez / tileWorld)), base.z);
		if (needX * needZ <= WaterMesh::MaxTiles(cells)) {
			CHECK(grown.x == needX && grown.z == needZ);
			if (needX < WaterMesh::kMaxTilesPerAxis) CHECK(ex / (grown.x * cells) <= target + 1e-3f);
			if (needZ < WaterMesh::kMaxTilesPerAxis) CHECK(ez / (grown.z * cells) <= target + 1e-3f);
		}
	}
}

// Which way the land lies (lesson 35): the field must point toward the land in WORLD space, whatever the body's turn and scale.
static void TestShoreDirections()
{
	const float kPi = 3.14159265f;
	// A beach that rises toward +x, on a body turned by `yaw` and stretched to `sx` x `sz` world units.
	auto bakeBeach = [](float yaw, float sx, float sz) {
		const float c = std::cos(yaw), s = std::sin(yaw);
		return WaterShore::Bake(128, 128, 0.0f,
			[=](float lx, float lz, float& wx, float& wz) { const float x = lx * sx * 0.5f, z = lz * sz * 0.5f; wx = x * c + z * s; wz = -x * s + z * c; },
			[](float wx, float, float& groundY) { groundY = 0.2f * wx; return true; });   // ground height = 20% slope toward +x
	};
	for (float yaw : { 0.0f, 0.6f, 2.0f, -1.3f }) {
		const float sx = 300.0f, sz = 120.0f;
		const WaterShore::DepthField field = bakeBeach(yaw, sx, sz);
		CHECK(field.HasDirections());
		const float c = std::cos(yaw), s = std::sin(yaw);
		// Several spots in the middle of the body: in the world, the land is always toward +x.
		for (float lx : { -0.4f, 0.0f, 0.3f }) for (float lz : { -0.3f, 0.2f }) {
			float wx, wz;
			field.SampleToward(lx, lz, wx, wz);
			CHECK(wx > 0.95f && std::fabs(wz) < 0.05f);
			(void)c; (void)s;
		}
	}
	// An island: from every side the land lies toward the middle.
	{
		const WaterShore::DepthField field = WaterShore::Bake(160, 160, 0.0f,
			[](float lx, float lz, float& wx, float& wz) { wx = lx * 100.0f; wz = lz * 100.0f; },
			[](float wx, float wz, float& groundY) { const float r = std::hypot(wx, wz); groundY = -6.0f + 0.3f * (40.0f - r); return true; });
		for (int i = 0; i < 8; ++i) {
			const float angle = i * kPi / 4.0f;
			const float lx = 0.30f * std::cos(angle), lz = 0.30f * std::sin(angle);   // 30 units from the middle: open water
			float wx, wz;
			field.SampleToward(lx, lz, wx, wz);
			CHECK(wx * -std::cos(angle) + wz * -std::sin(angle) > 0.9f);   // points back toward the island
		}
	}
	// Flat deep water: no direction to speak of.
	{
		const WaterShore::DepthField field = WaterShore::Bake(64, 64, 0.0f,
			[](float lx, float lz, float& wx, float& wz) { wx = lx * 100.0f; wz = lz * 100.0f; },
			[](float, float, float& groundY) { groundY = -50.0f; return true; });
		for (size_t i = 0; i < field.TowardX().size(); ++i) CHECK(std::hypot(field.TowardX()[i], field.TowardZ()[i]) < 0.01f);
	}
	// Never longer than 1; the packed texels hold depth first.
	{
		const WaterShore::DepthField field = bakeBeach(0.4f, 200.0f, 200.0f);
		for (size_t i = 0; i < field.TowardX().size(); ++i) CHECK(std::hypot(field.TowardX()[i], field.TowardZ()[i]) <= 1.0001f);
		const std::vector<float> packed = field.PackedTexels();
		CHECK(packed.size() == field.Data().size() * 4);
		for (size_t i = 0; i < field.Data().size(); i += 97) CHECK(packed[i * 4] == field.Data()[i] && packed[i * 4 + 1] == field.TowardX()[i]);
	}
	// No map, no directions: reads as "not sure".
	{
		WaterShore::DepthField empty;
		float wx = 1.0f, wz = 1.0f;
		empty.SampleToward(0.0f, 0.0f, wx, wz);
		CHECK(wx == 0.0f && wz == 0.0f);
	}
}

// The scene wind's limits.
static void TestWeather()
{
	// Wind: the direction wraps, the speed (m/s) clamps. The default is a fresh breeze.
	WindSettings wind;
	wind.direction = -90.0f; wind.speed = 70.0f;
	wind.Clamp();
	CHECK(std::fabs(wind.direction - 270.0f) < 1e-4f && wind.speed == WindSettings::kSpeedMax);
	wind.direction = 725.0f; wind.speed = -1.0f;
	wind.Clamp();
	CHECK(std::fabs(wind.direction - 5.0f) < 1e-3f && wind.speed == 0.0f);
	CHECK(WindSettings{}.speed == 8.0f && SeaState::Beaufort(WindSettings{}.speed) == 5);
}

int main()
{
	TestTileIndices();
	TestTileGrid();
	TestShoreMap();
	TestSeaConnectivity();
	TestTileGrowth();
	TestShoreDirections();
	TestWeather();
	TestMaxDepthIn();
	if (g_failures == 0) std::printf("water tests: all passed\n");
	return g_failures == 0 ? 0 : 1;
}
