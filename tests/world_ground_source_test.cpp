// Unit tests for src/WorldGroundSource.h (roadmap H7): the raster and detail layers of the world's ground, in metres. No Direct3D, no
// framework: a failed CHECK prints and the program exits 1.
#include "HeightDetail.h"
#include "HeightRaster.h"
#include "HeightSample.h"
#include "WorldGroundSource.h"
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
static bool Near(double a, double b, double eps) { return std::fabs(a - b) <= eps; }
static const char* TerrainPicturePath() { return "assets/dark alien/Height Map.png"; }   // the world's default picture (run from the repository root)

// A 5 x 5 raster, 10 m between samples, the corner at (100, 200): metres rise by 3 per sample along x, 2 along z, from 50.
static std::shared_ptr<HeightRaster> MakeRamp()
{
    auto r = std::make_shared<HeightRaster>();
    r->width = r->height = 5;
    r->originX = 100.0; r->originZ = 200.0;
    r->spacingX = r->spacingZ = 10.0;
    r->metres.resize(25);
    for (int z = 0; z < 5; ++z)
        for (int x = 0; x < 5; ++x) r->metres[static_cast<size_t>(z) * 5 + x] = 50.0f + 3.0f * static_cast<float>(x) + 2.0f * static_cast<float>(z);
    return r;
}

// The ground value is (metres - lowestY) / relief, so world Y = lowestY + value * relief: the picture's metres come back exactly.
static void TestRasterUnits()
{
    const auto raster = MakeRamp();
    const float lowestY = 40.0f, relief = 80.0f;
    RasterHeightSource source(raster, lowestY, relief);
    for (int z = 0; z < 5; ++z)
        for (int x = 0; x < 5; ++x) {
            const double worldX = 100.0 + 10.0 * x, worldZ = 200.0 + 10.0 * z;
            const double metres = lowestY + static_cast<double>(source.Height01(worldX, worldZ)) * relief;
            CHECK(Near(metres, raster->At(x, z), 1e-3));   // through every sample
        }
    // A straight slope is exact between samples (3 m per 10 m along x).
    CHECK(Near(lowestY + source.Height01(115.0, 220.0) * relief, 50.0 + 3.0 * 1.5 + 2.0 * 2.0, 1e-3));
    // Outside the raster the ground is its mirror image (H11), not the edge repeated: 10 m beyond the west edge reads what 10 m inside it reads.
    CHECK(Near(lowestY + source.Height01(90.0, 200.0) * relief, raster->At(1, 0), 1e-3));
    CHECK(Near(lowestY + source.Height01(100.0, 190.0) * relief, raster->At(0, 1), 1e-3));
}

// Ground higher or lower than the range the tiles hold is held at the range's ends, never wrapped or folded.
static void TestRangeEnds()
{
    const auto raster = MakeRamp();
    RasterHeightSource lowCeiling(raster, 50.0f, 5.0f);   // the picture goes from 50 to 62, the range only to 55
    CHECK(lowCeiling.Height01(100.0, 200.0) == 0.0f);
    CHECK(lowCeiling.Height01(140.0, 240.0) == 1.0f);
    RasterHeightSource none(nullptr, 0.0f, 10.0f);
    CHECK(none.Height01(0.0, 0.0) == 0.0f);
}

// The detail layer is metres: strength 0 changes nothing, and with a strength the bump never exceeds it, whatever the relief.
static void TestDetail()
{
    const auto raster = MakeRamp();
    auto base = std::make_shared<RasterHeightSource>(raster, 0.0f, 200.0f);
    HeightDetailSettings off;   // strength 0
    DetailedHeightSource same(base, off, 200.0f);
    CHECK(same.Height01(123.0, 217.0) == base->Height01(123.0, 217.0));

    HeightDetailSettings on;
    on.strength = 4.0f; on.wavelength = 20.0f; on.octaves = 3; on.seed = 9;
    for (float relief : { 200.0f, 400.0f }) {
        auto b = std::make_shared<RasterHeightSource>(raster, 0.0f, relief);
        DetailedHeightSource detailed(b, on, relief);
        double largest = 0.0;
        for (int i = 0; i < 400; ++i) {
            const double x = 100.0 + 0.37 * i, z = 200.0 + 0.29 * i;
            const double metresDifference = (static_cast<double>(detailed.Height01(x, z)) - static_cast<double>(b->Height01(x, z))) * relief;
            largest = (std::max)(largest, std::fabs(metresDifference));
        }
        CHECK(largest <= 4.0 + 1e-3);   // never beyond the strength, in metres
        CHECK(largest > 0.5);           // and it really adds something
    }
    // Deterministic in world position.
    DetailedHeightSource a(base, on, 200.0f), b(base, on, 200.0f);
    CHECK(a.Height01(131.3, 244.7) == b.Height01(131.3, 244.7));
}

// H8: a picture is placed by its CENTRE. At (0, 0) the middle of the ground is the middle of the world, whatever the picture's size or shape, and
// moving the centre moves every point by exactly that much (the heights do not change, only where they are).
static void TestPlacedByItsCentre()
{
    const char* path = TerrainPicturePath();
    for (double width : { 1024.0, 3000.0 }) {
        HeightImportSettings import;
        import.widthMetres = width;
        std::shared_ptr<const HeightRaster> at00, moved;
        WorldPictureInfo info;
        std::string error;
        if (!ImportWorldRaster(path, import, 4.0, 0.0, 0.0, at00, info, error)) { std::printf("FAIL: %s\n", error.c_str()); ++failures; return; }
        CHECK(Near(at00->originX + 0.5 * at00->SizeX(), 0.0, 1e-6) && Near(at00->originZ + 0.5 * at00->SizeZ(), 0.0, 1e-6));
        CHECK(Near(at00->SizeX(), width, 1e-3));
        CHECK(info.valid && info.widthPixels > 1 && info.stats.highest > info.stats.lowest);
        CHECK(ImportWorldRaster(path, import, 4.0, 500.0, -250.0, moved, info, error));
        CHECK(Near(moved->originX - at00->originX, 500.0, 1e-6) && Near(moved->originZ - at00->originZ, -250.0, 1e-6));
        CHECK(moved->metres == at00->metres);   // the same heights
    }
}

// H11: the fade. Beyond the picture the mirror image sinks to the lowest ground, smoothly, and is there by the end of the fade.
static void TestEdgeFade()
{
    const auto raster = MakeRamp();   // x 100..140, z 200..240
    const float lowestY = 40.0f, relief = 80.0f, fade = 40.0f;
    RasterHeightSource none(raster, lowestY, relief, 0.0f), faded(raster, lowestY, relief, fade);
    auto metres = [&](const RasterHeightSource& s, double x, double z) { return static_cast<double>(lowestY) + static_cast<double>(s.Height01(x, z)) * relief; };

    // Inside the picture the fade changes nothing, bit for bit; on the edge too.
    bool untouched = true;
    for (int i = 0; i <= 40; ++i) for (int j = 0; j <= 40; ++j)
        if (none.Height01(100.0 + i, 200.0 + j) != faded.Height01(100.0 + i, 200.0 + j)) untouched = false;
    CHECK(untouched);

    // At distance d beyond the west edge: mirror height times (1 - s) plus lowest ground times s, s the smoothstep of d / fade.
    for (double d : { 1.0, 10.0, 20.0, 30.0, 39.0 }) {
        const double t = d / fade, s = t * t * (3.0 - 2.0 * t);
        const double mirrored = metres(none, 100.0 - d, 220.0);
        CHECK(Near(metres(faded, 100.0 - d, 220.0), mirrored + (static_cast<double>(lowestY) - mirrored) * s, 1e-3));
    }
    // It arrives at the lowest ground at the end of the fade and stays there, however far.
    for (double d : { 40.0, 41.0, 100.0, 5000.0 }) CHECK(faded.Height01(100.0 - d, 220.0) == 0.0f);
    // It leaves the edge without a jump (and with no slope of its own: the smoothstep starts level).
    CHECK(Near(metres(faded, 100.0 - 1e-6, 220.0), metres(faded, 100.0, 220.0), 1e-4));
    // The distance is to the RECTANGLE: a corner is farther than a side.
    CHECK(Near(DistanceOutsideRaster(*raster, 100.0 - 30.0, 200.0 - 40.0), 50.0, 1e-9));
    CHECK(DistanceOutsideRaster(*raster, 120.0, 220.0) == 0.0 && DistanceOutsideRaster(*raster, 140.0, 240.0) == 0.0);
    CHECK(DistanceOutsideRaster(HeightRaster{}, 5.0, 5.0) == 0.0);
}

// H11: how much of a bounded world the picture covers, and how wide the strip around it is. The default grid has 1024 m tiles.
static void TestOverhang()
{
    WorldGridSettings grid;   // 256 cells of 4 m = 1024 m tiles
    HeightRaster picture;
    picture.width = picture.height = 4;
    picture.spacingX = picture.spacingZ = 1024.0 / 3.0;
    picture.metres.assign(16, 0.0f);

    // 1024 m centred on the origin: the picture straddles four tiles, a quarter of the 2048 m world, a strip 512 m wide all round.
    picture.originX = picture.originZ = -512.0;
    const WorldBounds four = WorldBounds::Covering(grid, picture.originX, picture.originZ, picture.originX + picture.SizeX(), picture.originZ + picture.SizeZ());
    CHECK(four.TilesAcrossX() == 2 && four.TilesAcrossZ() == 2);
    CHECK(Near(PictureOverhangMetres(grid, four, picture), 512.0, 1e-6));
    CHECK(Near(PictureCoveredShare(grid, four, picture), 0.25, 1e-9));

    // The same picture with its corner on a tile corner fills one tile exactly: nothing is outside it.
    picture.originX = picture.originZ = 0.0;
    const WorldBounds one = WorldBounds::Covering(grid, 0.0, 0.0, picture.SizeX(), picture.SizeZ());
    CHECK(one.TilesAcrossX() == 1 && one.TilesAcrossZ() == 1);
    CHECK(PictureOverhangMetres(grid, one, picture) == 0.0);
    CHECK(Near(PictureCoveredShare(grid, one, picture), 1.0, 1e-9));

    // An endless world has nothing outside; an empty raster has no rectangle.
    CHECK(PictureOverhangMetres(grid, WorldBounds{}, picture) == 0.0 && PictureCoveredShare(grid, WorldBounds{}, picture) == 1.0);
    CHECK(PictureOverhangMetres(grid, four, HeightRaster{}) == 0.0);
}

// H11, measured on the real picture and the real default world (1024 m picture, 4 m cells, 2 x 2 tiles of 1024 m: 75% of the world lies outside the
// picture). Measured with the code as it was, over the part outside the picture: 44.7% of the cells were dead flat (24.8% of them standing ABOVE the
// lowest ground: sheets hanging in the air at the edge's height) and 49.8% were a smeared streak (changing along one axis and not the other).
// What stays flat now is only what the picture itself holds flat (12.4% of its pixels are exactly its lowest level: a sea basin) and the last
// stretch of the fade, where the ground arrives at the lowest ground.
struct OutsideCensus { double flatPercent = 0.0, flatAbovePercent = 0.0, streakPercent = 0.0; long cells = 0; };
static OutsideCensus CountOutside(const RasterHeightSource& source)
{
    const double half = 1024.0, cell = 4.0;
    const int n = static_cast<int>(2.0 * half / cell) + 1;
    std::vector<float> h(static_cast<size_t>(n) * n);
    for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) h[static_cast<size_t>(j) * n + i] = source.Height01(-half + i * cell, -half + j * cell) * 240.0f;
    auto at = [&](int i, int j) { return h[static_cast<size_t>(j) * n + i]; };
    long cells = 0, flat = 0, flatAbove = 0, streak = 0;
    for (int j = 1; j < n - 1; ++j) for (int i = 1; i < n - 1; ++i) {
        const double x = -half + i * cell, z = -half + j * cell;
        if (std::fabs(x) <= 512.0 && std::fabs(z) <= 512.0) continue;   // inside the picture
        ++cells;
        const float c = at(i, j);
        const float gx = std::fabs(at(i + 1, j) - at(i - 1, j)), gz = std::fabs(at(i, j + 1) - at(i, j - 1));
        if ((std::max)({ std::fabs(at(i + 1, j) - c), std::fabs(at(i - 1, j) - c), std::fabs(at(i, j + 1) - c), std::fabs(at(i, j - 1) - c) }) < 0.01f) { ++flat; if (c > 0.5f) ++flatAbove; }
        if ((gz < 0.01f && gx > 0.5f) || (gx < 0.01f && gz > 0.5f)) ++streak;
    }
    OutsideCensus out;
    out.cells = cells;
    out.flatPercent = 100.0 * flat / cells; out.flatAbovePercent = 100.0 * flatAbove / cells; out.streakPercent = 100.0 * streak / cells;
    return out;
}

static void TestTheRealWorldHasNoFlatSheets()
{
    HeightImportSettings import;   // 1024 m wide, lowest 0, relief 240
    import.lowestY = 0.0f; import.relief = 240.0f;
    std::shared_ptr<const HeightRaster> raster;
    WorldPictureInfo info;
    std::string error;
    if (!ImportWorldRaster(TerrainPicturePath(), import, 4.0, 0.0, 0.0, raster, info, error)) { std::printf("FAIL: %s\n", error.c_str()); ++failures; return; }
    WorldGridSettings grid;
    const WorldBounds bounds = WorldBounds::Covering(grid, raster->originX, raster->originZ, raster->originX + raster->SizeX(), raster->originZ + raster->SizeZ());
    const double overhang = PictureOverhangMetres(grid, bounds, *raster);
    CHECK(Near(overhang, 512.0, 1e-6));
    CHECK(Near(PictureCoveredShare(grid, bounds, *raster), 0.25, 1e-3));
    CHECK(info.slopeAtCellDegrees > 40.0 && info.slopeAtCellDegrees < 50.0);   // the mesh's slope, not the pixels' 54.9

    // The automatic fade (100%): sinks to the lowest ground by the world's edge.
    RasterHeightSource source(raster, 0.0f, 240.0f, static_cast<float>(overhang));
    const OutsideCensus faded = CountOutside(source);
    CHECK(faded.cells > 150000);
    CHECK(faded.flatAbovePercent < 0.5);   // was 24.8%: no sheet hangs above the lowest ground
    CHECK(faded.streakPercent < 2.5);      // was 49.8%
    CHECK(faded.flatPercent < 20.0);       // was 44.7%: the picture's own basin, mirrored, and the end of the fade

    // No fade at all (0%): the pure mirror. The only flat ground is what the picture holds flat: the same share as inside the picture (9.9%).
    RasterHeightSource mirror(raster, 0.0f, 240.0f, 0.0f);
    const OutsideCensus plainMirror = CountOutside(mirror);
    CHECK(plainMirror.flatPercent < 12.0);
    CHECK(plainMirror.streakPercent < 2.5);

    // The ground reaches the lowest ground at the middle of every side of the world (the world's edge), and in the corners, and never goes below it.
    const double half = 1024.0;
    CHECK(Near(source.Height01(-half, 0.0), 0.0, 1e-6) && Near(source.Height01(half, 0.0), 0.0, 1e-6));
    CHECK(Near(source.Height01(0.0, -half), 0.0, 1e-6) && Near(source.Height01(0.0, half), 0.0, 1e-6));
    CHECK(source.Height01(-half, -half) == 0.0f && source.Height01(half, half) == 0.0f);

    // Inside the picture nothing changed: the fade and the mirror never touch the picture's own ground.
    bool inside = true;
    for (int i = 0; i < 300; ++i) {
        const double x = -500.0 + 3.37 * i, z = -480.0 + 3.11 * i;
        if (source.Height01(x, z) != mirror.Height01(x, z)) inside = false;
        const double old = std::clamp(SampleHeightBicubic(*raster, x, z) / 240.0, 0.0, 1.0);   // what the world gave here before
        if (!Near(source.Height01(x, z), old, 1e-6)) inside = false;
    }
    CHECK(inside);
}

int main()
{
    TestPlacedByItsCentre();
    TestRasterUnits();
    TestRangeEnds();
    TestDetail();
    TestEdgeFade();
    TestOverhang();
    TestTheRealWorldHasNoFlatSheets();
    if (failures) { std::printf("%d check(s) failed\n", failures); return 1; }
    std::printf("world ground source tests: all passed\n");
    return 0;
}
