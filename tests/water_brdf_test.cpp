// Unit tests for src/WaterBrdf.h (roadmap O3): the microfacet shading of the sea and the roughness that comes from the waves too small to see.
// No Direct3D, no framework: a failed CHECK prints and the program exits 1.
#include "OceanFFT.h"
#include "WaterBrdf.h"
#include <cmath>
#include <cstdio>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

using namespace WaterBrdf;

static void TestFresnel()
{
    CHECK(std::fabs(F0FromIor(kWaterIor) - 0.0204) < 1e-4 && F0FromIor(kWaterIor) > 0.019 && F0FromIor(kWaterIor) < 0.021);   // water reflects about 2% head-on
    const double f0 = F0FromIor(kWaterIor);
    CHECK(std::fabs(Schlick(1.0, f0) - f0) < 1e-12);           // looking straight at it
    CHECK(std::fabs(Schlick(0.0, f0) - 1.0) < 1e-12);          // at a grazing angle it is a mirror
    bool rising = true;
    double previous = Schlick(1.0, f0);
    for (double c = 0.99; c >= 0.0; c -= 0.01) { const double f = Schlick(c, f0); rising = rising && f >= previous; previous = f; }
    CHECK(rising);                                              // the flatter the view, the more it reflects
    CHECK(Schlick(2.0, f0) == Schlick(1.0, f0) && Schlick(-1.0, f0) == Schlick(0.0, f0));   // out-of-range cosines are clamped
    // At 80 degrees from the normal (10 above the surface) water already reflects about 35%, the reason the horizon is a mirror.
    CHECK(Schlick(std::cos(80.0 * kPi / 180.0), f0) > 0.3 && Schlick(std::cos(80.0 * kPi / 180.0), f0) < 0.45);
}

// D is a distribution of normals: its integral over the hemisphere, weighted by cos(theta_h), is exactly 1, however rough the surface is.
static void TestGgxIntegratesToOne()
{
    for (double alpha : { 0.02, 0.05, 0.1, 0.3, 0.6, 1.0 }) {
        const int steps = 4000000;
        const double dTheta = 0.5 * kPi / steps;
        double sum = 0.0;
        for (int s = 0; s < steps; ++s) {
            const double theta = (s + 0.5) * dTheta;
            sum += GgxD(std::cos(theta), alpha) * std::cos(theta) * std::sin(theta) * 2.0 * kPi * dTheta;
        }
        CHECK(std::fabs(sum - 1.0) < 2e-3);
        if (std::fabs(sum - 1.0) >= 2e-3) std::printf("  alpha %.2f: integral %.5f\n", alpha, sum);
    }
    // Rougher = a lower, wider peak.
    CHECK(GgxD(1.0, 0.1) > GgxD(1.0, 0.2) && GgxD(1.0, 0.2) > GgxD(1.0, 0.5));
    CHECK(GgxD(0.8, 0.5) > GgxD(0.8, 0.1));   // and fatter tails: away from the peak the rougher surface has MORE facets
}

static void TestSmith()
{
    CHECK(std::fabs(SmithLambda(1.0, 0.7)) < 1e-12);                       // looking straight on, nothing is hidden
    CHECK(SmithLambda(0.1, 0.5) > SmithLambda(0.5, 0.5));                  // a grazing view hides more
    CHECK(SmithLambda(0.3, 0.8) > SmithLambda(0.3, 0.2));                  // a rougher surface hides more
    CHECK(std::fabs(SmithG2(0.6, 0.3, 0.4) - SmithG2(0.3, 0.6, 0.4)) < 1e-12);   // sun and eye are interchangeable
    bool inRange = true;
    for (double a : { 0.02, 0.2, 0.6, 1.0 })
        for (double l = 0.01; l <= 1.0; l += 0.07)
            for (double v = 0.01; v <= 1.0; v += 0.07) { const double g = SmithG2(l, v, a); inRange = inRange && g > 0.0 && g <= 1.0; }
    CHECK(inRange);
    CHECK(SmithG2(0.5, 0.5, 0.001) > 0.999);                               // a smooth surface hides nothing
}

// Energy: with perfect Fresnel (F = 1) a facet mirror cannot reflect more than the light that arrives. A rough one loses the light that bounces from
// one facet to another (the single-scattering model leaves it out): about 7% at alpha 0.2, 23% at 0.4, up to half at 0.7. So the albedo is below 1,
// and falls with roughness in the known way.
static void TestAlbedo()
{
    for (double alpha : { 0.2, 0.4, 0.7 }) {
        for (double viewDegrees : { 10.0, 45.0, 75.0 }) {
            const double tv = viewDegrees * kPi / 180.0;
            const double vx = std::sin(tv), vz = std::cos(tv);
            const int nTheta = 600, nPhi = 600;
            double albedo = 0.0;
            for (int a = 0; a < nTheta; ++a) {
                const double tl = (a + 0.5) * 0.5 * kPi / nTheta;
                for (int b = 0; b < nPhi; ++b) {
                    const double pl = (b + 0.5) * 2.0 * kPi / nPhi;
                    const double lx = std::sin(tl) * std::cos(pl), ly = std::sin(tl) * std::sin(pl), lz = std::cos(tl);
                    double hx = lx + vx, hy = ly, hz = lz + vz;
                    const double hl = std::sqrt(hx * hx + hy * hy + hz * hz);
                    hx /= hl; hy /= hl; hz /= hl;
                    const double vDotH = vx * hx + vz * hz;
                    albedo += SpecularTimesCos(lz, vz, hz, vDotH, alpha, 1.0) * std::sin(tl) * (0.5 * kPi / nTheta) * (2.0 * kPi / nPhi);   // F = 1
                }
            }
            CHECK(albedo < 1.01);                      // never reflects more than arrives
            CHECK(albedo > (alpha < 0.3 ? 0.85 : (alpha < 0.5 ? 0.7 : 0.45)));   // and loses only what single scattering is known to lose
            if (albedo >= 1.01 || albedo <= 0.45) std::printf("  alpha %.1f view %.0f deg: albedo %.3f\n", alpha, viewDegrees, albedo);
        }
    }
    CHECK(SpecularTimesCos(-0.1, 0.5, 0.9, 0.5, 0.3, 0.02) == 0.0);   // the sun below the horizon: nothing
    CHECK(SpecularTimesCos(0.5, 0.0, 0.9, 0.5, 0.3, 0.02) == 0.0);    // looking from beneath: nothing (the underwater view is another shader)
}

// The brightness of the sun's reflection at its peak (the facet facing exactly halfway) falls as the surface gets rougher: the same light, spread wider.
static void TestPeakFallsWithRoughness()
{
    const double c = std::cos(30.0 * kPi / 180.0);
    double previous = 1e30;
    bool falling = true;
    for (double alpha : { 0.02, 0.05, 0.1, 0.2, 0.4, 0.7, 1.0 }) {
        const double peak = SpecularTimesCos(c, c, 1.0, c, alpha, F0FromIor(kWaterIor));
        falling = falling && peak < previous;
        previous = peak;
    }
    CHECK(falling);
}

// A sea with exactly one wave: its slope variance is k^2 times its height variance, and it is counted for table entries at or below its k only.
static void TestSlopeTableOneWave()
{
    SeaSpectrum::Settings settings;
    settings.windSpeed = 8.0;
    settings.seed = 3;
    const std::vector<SeaSpectrum::Band> bands = SeaSpectrum::DefaultBands();
    SeaSpectrum::BandField field = SeaSpectrum::Make(settings, bands[1], 1);
    const int n = field.N(), ix = 9, iz = 4;
    SeaSpectrum::Complex keep = field.h0[field.Index(ix, iz)];
    for (SeaSpectrum::Complex& c : field.h0) c = SeaSpectrum::Complex{ 0.0f, 0.0f };
    field.h0[field.Index(ix, iz)] = keep;   // one mode; its partner (-k) is zero, which is allowed: the energy is |h0(k)|^2 + |h0(-k)|^2
    const double dk = field.band.DeltaK(), kx = dk * ix, kz = dk * iz, k2 = kx * kx + kz * kz;
    // A real wave is a pair, k and -k, and both are modes: each carries |h0(k)|^2 + |h0(-k)|^2, so the pair's slope variance is 2 k^2 |h0(k)|^2.
    const double energy = 2.0 * (static_cast<double>(keep.re) * keep.re + static_cast<double>(keep.im) * keep.im);
    CHECK(energy > 0.0);
    const SlopeTable table = BuildSlopeTable({ field }, 0.0);
    const double kWave = std::sqrt(k2), position = (std::log2(kWave) - kLog2KMin) / kLog2KStep;
    for (int i = 0; i < kSlopeTableSize; ++i) {
        const double expected = i <= static_cast<int>(std::floor(position)) ? k2 * energy : 0.0;
        CHECK(std::fabs(table.variance[i] - expected) <= 1e-12 * (k2 * energy + 1e-30));
    }
    CHECK(n == 256 && std::fabs(table.tail - (CoxMunkSlopeVariance(0.0) - k2 * energy)) < 1e-12);   // no spectrum to speak of: Cox and Munk supplies the rest
    // The ripples start where the sea ends: at the Nyquist wave number of the finest band here (the one band given: 256 modes over 250 m).
    CHECK(std::fabs(table.tailLog2KStart - std::log2(kPi * 256 / 250.0)) < 1e-9 && table.tailLog2KEnd > table.tailLog2KStart);
}

// Units and bookkeeping on a whole sea: the table's total is the mean square slope of the sea OceanFFT::Evolve makes (the same height field the GPU draws).
static void TestSlopeTableMatchesTheSea()
{
    SeaSpectrum::Settings settings;
    settings.windSpeed = 8.0;
    settings.windRadians = 0.5;
    settings.seed = 5;
    const std::vector<SeaSpectrum::Band> bands = SeaSpectrum::DefaultBands();
    std::vector<SeaSpectrum::BandField> fields;
    for (int b = 0; b < 3; ++b) fields.push_back(SeaSpectrum::Make(settings, bands[static_cast<size_t>(b)], b));
    const SlopeTable table = BuildSlopeTable(fields, settings.windSpeed);

    // The table total, band by band, against the mean of sx^2 + sz^2 over the grid and a few times (random phases average out).
    for (int b = 0; b < 3; ++b) {
        const SlopeTable one = BuildSlopeTable({ fields[static_cast<size_t>(b)] }, 0.0);
        double measured = 0.0;
        const int times = 6;
        for (int t = 0; t < times; ++t) {
            const OceanFFT::Surface s = OceanFFT::Evolve(fields[static_cast<size_t>(b)], 11.0 * t + 1.0, 0.0);
            double sum = 0.0;
            for (size_t i = 0; i < s.slopeX.size(); ++i) sum += static_cast<double>(s.slopeX[i]) * s.slopeX[i] + static_cast<double>(s.slopeZ[i]) * s.slopeZ[i];
            measured += sum / s.slopeX.size() / times;
        }
        CHECK(one.variance[0] > 1e-6);
        CHECK(std::fabs(measured - one.variance[0]) < 0.25 * one.variance[0]);
        std::printf("  band %d: table %.5f, measured %.5f\n", b, one.variance[0], measured);
    }

    // It only ever falls as the cutoff rises (fewer waves counted), starts at everything and ends at nothing the sea does not carry.
    bool falling = true;
    for (int i = 1; i < kSlopeTableSize; ++i) falling = falling && table.variance[i] <= table.variance[i - 1];
    CHECK(falling);
    CHECK(table.variance[0] > 0.0 && table.variance[kSlopeTableSize - 1] == 0.0);   // nothing is shorter than 15 cm
    // The sea plus the ripples it does not carry is what Cox and Munk measured at this wind.
    CHECK(std::fabs(table.variance[0] + table.tail - std::max(CoxMunkSlopeVariance(8.0), table.variance[0])) < 1e-12);
    std::printf("  wind 8 m/s: sea %.4f + ripples %.4f = %.4f (Cox and Munk %.4f)\n", table.variance[0], table.tail, table.variance[0] + table.tail, CoxMunkSlopeVariance(8.0));

    // A taller sea (height scale 2) has 4x the slope variance: variance goes as height squared.
    SeaSpectrum::Settings tall = settings;
    tall.heightScale = 2.0;
    std::vector<SeaSpectrum::BandField> tallFields;
    for (int b = 0; b < 3; ++b) tallFields.push_back(SeaSpectrum::Make(tall, bands[static_cast<size_t>(b)], b));
    CHECK(std::fabs(BuildSlopeTable(tallFields, 8.0).variance[0] / table.variance[0] - 4.0) < 1e-3);
}

// The roughness of a pixel: it never falls as the pixel covers more sea (distance, or a grazing angle), is never below the floor or above 1, and
// is the right size: a few hundredths of alpha close by, a few tenths at the horizon.
static void TestAlpha()
{
    SeaSpectrum::Settings settings;
    settings.windSpeed = 8.0;
    settings.seed = 2;
    const std::vector<SeaSpectrum::Band> bands = SeaSpectrum::DefaultBands();
    std::vector<SeaSpectrum::BandField> fields;
    for (int b = 0; b < 3; ++b) fields.push_back(SeaSpectrum::Make(settings, bands[static_cast<size_t>(b)], b));
    const SlopeTable table = BuildSlopeTable(fields, 8.0);

    bool nonDecreasing = true, inRange = true;
    double previous = 0.0;
    for (double footprint = 0.001; footprint < 5000.0; footprint *= 1.05) {
        const double a = Alpha(table, footprint);
        nonDecreasing = nonDecreasing && a >= previous - 1e-15;
        inRange = inRange && a >= kMinAlpha && a <= 1.0;
        previous = a;
    }
    CHECK(nonDecreasing && inRange);
    const double near = Alpha(table, 0.005), mid = Alpha(table, 0.5), far = Alpha(table, 50.0), horizon = Alpha(table, 2000.0);
    std::printf("  alpha at a pixel of 5 mm: %.3f, 0.5 m: %.3f, 50 m: %.3f, 2 km: %.3f\n", near, mid, far, horizon);
    CHECK(near < mid && mid < far && far <= horizon);
    CHECK(near >= kMinAlpha && near < 0.12);     // close to the boat: the ripples are still resolved, the highlight is a sharp glitter
    CHECK(horizon > 0.18 && horizon <= 1.0);     // at the horizon every wave of the sea is inside a pixel: all the slope variance is roughness
    // All of it, in the end: the roughness at the horizon is the whole mean square slope of the sea (Cox and Munk's 0.044 at 8 m/s), under a root.
    CHECK(std::fabs(horizon * horizon - CoxMunkSlopeVariance(8.0)) < 0.002);
    // A calm sea has a sharper highlight than a stormy one, at every distance.
    SeaSpectrum::Settings calmSettings = settings;
    calmSettings.windSpeed = 3.0;
    std::vector<SeaSpectrum::BandField> calmFields;
    for (int b = 0; b < 3; ++b) calmFields.push_back(SeaSpectrum::Make(calmSettings, bands[static_cast<size_t>(b)], b));
    const SlopeTable calm = BuildSlopeTable(calmFields, 3.0);
    bool calmSharper = true;
    for (double footprint : { 0.01, 0.3, 5.0, 100.0, 2000.0 }) calmSharper = calmSharper && Alpha(calm, footprint) <= Alpha(table, footprint) + 1e-12;
    CHECK(calmSharper);
    // The table is read between its nodes by a straight line: the value at k is between its neighbours' values.
    const double k = std::pow(2.0, SlopeTable::Log2K(8) + 0.3 * kLog2KStep);
    const double v = UnresolvedVariance(table, k) - table.tail;
    CHECK(v <= table.variance[8] && v >= table.variance[9]);
}

int main()
{
    TestFresnel();
    TestGgxIntegratesToOne();
    TestSmith();
    TestAlbedo();
    TestPeakFallsWithRoughness();
    TestSlopeTableOneWave();
    TestSlopeTableMatchesTheSea();
    TestAlpha();
    if (failures) { std::printf("%d check(s) failed\n", failures); return 1; }
    std::printf("water_brdf_test: all passed\n");
    return 0;
}
