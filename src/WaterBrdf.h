#pragma once
// How the sun lights the sea (roadmap O3, decision D11). Pure: no Direct3D. Tests: tests/water_brdf_test.cpp. shaders/water_ps.hlsl has a copy of
// every function marked "shader copy"; change one, change the other.
//
// A rough surface is a crowd of tiny mirrors (microfacets). Light from the sun reaches the eye by the ones that face halfway between the two. Three
// things decide how bright that is, and each has a name:
//   D  the NORMAL DISTRIBUTION: how many microfacets face the halfway direction (GGX: a sharp peak with long tails)
//   G  MASKING and shadowing: facets hidden behind their neighbours, from the sun or from the eye (Smith)
//   F  FRESNEL: how much of the light a facet reflects instead of letting in (Schlick; water reflects 2% head-on, everything at a grazing angle)
// and the roughness alpha says how wide the spread of facet directions is.
//
// Where the roughness comes from (Bruneton): a wave smaller than a pixel cannot be drawn, but it still tilts the surface, so it must not vanish: its
// slope VARIANCE is added to the roughness. The variance of the slopes of the waves shorter than some wavelength is a sum over the spectrum, tabulated
// once per sea (SlopeTable). Far away or at a grazing angle a pixel covers more ground, more waves are too small to see, more variance goes into the
// roughness, and the sun's glitter on a calm patch near the boat becomes the broad soft glow of the horizon, with no extra setting.
#include "SeaSpectrum.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace WaterBrdf {

constexpr double kPi = 3.14159265358979323846;

// ---- Fresnel ---------------------------------------------------------------------------------------------------------------------------------
constexpr double kWaterIor = 1.333;   // index of refraction of water (air = 1)
// The reflectance looking straight at the surface: ((n - 1) / (n + 1))^2 = 0.0201 for water.
inline double F0FromIor(double n) { const double r = (n - 1.0) / (n + 1.0); return r * r; }
// Schlick's approximation of Fresnel's equations: F0 head-on, 1 at a grazing angle. `cosTheta` = the angle between the view and the facet normal.
inline double Schlick(double cosTheta, double f0)   // shader copy
{
    const double m = 1.0 - std::clamp(cosTheta, 0.0, 1.0);
    return f0 + (1.0 - f0) * m * m * m * m * m;
}

// ---- GGX distribution and Smith masking ------------------------------------------------------------------------------------------------------
// D(h): facets per unit of solid angle facing h, times the area they cover, normalised so that  integral of D(h) cos(theta_h) over the hemisphere = 1.
inline double GgxD(double nDotH, double alpha)   // shader copy
{
    const double a2 = alpha * alpha;
    const double d = nDotH * nDotH * (a2 - 1.0) + 1.0;
    return a2 / (kPi * d * d);
}
// Smith's lambda for GGX: how much of the surface is hidden when looked at from an angle whose cosine is `nDotX` (0 when looking straight on).
inline double SmithLambda(double nDotX, double alpha)   // shader copy
{
    const double c = std::max(nDotX, 1e-4), t2 = (1.0 - c * c) / (c * c);
    return 0.5 * (-1.0 + std::sqrt(1.0 + alpha * alpha * t2));
}
// Masking and shadowing together (height-correlated): the share of facets seen from BOTH the sun and the eye.
inline double SmithG2(double nDotL, double nDotV, double alpha) { return 1.0 / (1.0 + SmithLambda(nDotL, alpha) + SmithLambda(nDotV, alpha)); }

// The sun's reflection: BRDF * cos(light), that is F D G / (4 cos(view)), the factor the sun's radiance is multiplied by.
// nDotL, nDotV, nDotH, vDotH = the cosines between the normal and the sun, the eye, the halfway vector, and the eye and the halfway vector.
inline double SpecularTimesCos(double nDotL, double nDotV, double nDotH, double vDotH, double alpha, double f0)   // shader copy
{
    if (nDotL <= 0.0 || nDotV <= 0.0) return 0.0;
    return Schlick(vDotH, f0) * GgxD(nDotH, alpha) * SmithG2(nDotL, nDotV, alpha) / (4.0 * std::max(nDotV, 1e-3));
}

// ---- Roughness from the waves too small to resolve ----------------------------------------------------------------------------------------------
// The mean square slope of the waves with wave number k or more, for 24 values of k spaced half an octave and a bit apart (log2 k from kLog2KMin).
// Slope is the height's gradient, so a wave of wave number k and height variance E adds k^2 E to the slope variance (x and z together).
constexpr int kSlopeTableSize = 24;
constexpr double kLog2KMin = -9.0;               // k = 0.002 rad/m: waves 3 km long, longer than any the sea has
constexpr double kLog2KStep = 0.625;             // so the last entry is k = 41 rad/m (15 cm waves), shorter than the finest wave of the sea (47 cm)
constexpr double kUnresolvedWavelengthPixels = 4.0;   // waves shorter than this many pixels are "too small to see" (and also too small to filter well)
constexpr double kMinAlpha = 0.02;               // the sharpest the highlight gets: a mirror-flat sea would be one blinding point

constexpr double kRippleWavelength = 0.006;   // metres: the shortest ripples there are (surface tension and viscosity kill shorter ones)

struct SlopeTable {
    double variance[kSlopeTableSize] = {};   // [i] = slope variance of the waves with log2 k >= kLog2KMin + i * kLog2KStep
    // The ripples the sea does not carry (shorter than its finest wave, down to kRippleWavelength), from the wind (Cox and Munk). Their slope variance
    // per octave of wave number is about the same all the way down (the surface is "saturated"), so it is spread evenly over log2 k.
    double tail = 0.0;
    double tailLog2KStart = 0.0;             // log2 of the finest wave number the sea carries
    double tailLog2KEnd = 0.0;               // log2 of 2 pi / kRippleWavelength
    static double Log2K(int i) { return kLog2KMin + i * kLog2KStep; }
};

// Cox and Munk (1954): the mean square slope of a clean sea surface in a wind of U m/s, all wavelengths together: 0.003 + 0.00512 U.
inline double CoxMunkSlopeVariance(double windSpeed) { return 0.003 + 0.00512 * std::max(windSpeed, 0.0); }

// Tabulates the sea. The sea carries waves down to about 47 cm; the ripples shorter than that are what Cox and Munk's number adds on top, so the
// table's `tail` is whatever the measured total has more than the spectrum's.
inline SlopeTable BuildSlopeTable(const std::vector<SeaSpectrum::BandField>& fields, double windSpeed)
{
    SlopeTable table;
    double bin[kSlopeTableSize] = {};
    double finestK = 0.0;
    for (const SeaSpectrum::BandField& field : fields) {
        const int n = field.N();
        const double dk = field.band.DeltaK();
        finestK = std::max(finestK, kPi * n / field.band.patchSize);   // the Nyquist wave number of the band: the finest wave it can hold
        for (int j = 0; j < n; ++j) {
            const double kz = dk * SeaSpectrum::SignedFrequency(j, n);
            for (int i = 0; i < n; ++i) {
                const double kx = dk * SeaSpectrum::SignedFrequency(i, n), k2 = kx * kx + kz * kz;
                if (k2 < 1e-18) continue;
                const size_t index = field.Index(i, j), opposite = field.Opposite(i, j);
                const SeaSpectrum::Complex &a = field.h0[index], &b = field.h0[opposite];
                // the height variance this mode adds (phase-averaged): |h0(k)|^2 + |h0(-k)|^2, the same energy the spectrum's total variance sums
                const double energy = static_cast<double>(a.re) * a.re + static_cast<double>(a.im) * a.im + static_cast<double>(b.re) * b.re + static_cast<double>(b.im) * b.im;
                const double position = (0.5 * std::log2(k2) - kLog2KMin) / kLog2KStep;   // table position of this mode's k
                const int slot = std::clamp(static_cast<int>(std::floor(position)), 0, kSlopeTableSize - 1);
                bin[slot] += k2 * energy;
            }
        }
    }
    double running = 0.0;
    for (int i = kSlopeTableSize - 1; i >= 0; --i) { running += bin[i]; table.variance[i] = running; }   // the waves at slot i and every slot above it
    table.tail = std::max(0.0, CoxMunkSlopeVariance(windSpeed) - table.variance[0]);
    table.tailLog2KStart = finestK > 0.0 ? std::log2(finestK) : 0.0;
    table.tailLog2KEnd = std::log2(2.0 * kPi / kRippleWavelength);
    return table;
}

// The slope variance of the waves with wave number `k` or more: the sea's (the table, interpolated in log k) and the ripples' (the part of the tail that
// lies above k: all of it when k is below the finest wave of the sea, none when k is beyond the shortest ripple).
inline double UnresolvedVariance(const SlopeTable& table, double k)   // shader copy
{
    const double log2k = std::log2(std::max(k, 1e-9));
    const double f = std::clamp((log2k - kLog2KMin) / kLog2KStep, 0.0, static_cast<double>(kSlopeTableSize - 1));
    const int i0 = static_cast<int>(f), i1 = std::min(i0 + 1, kSlopeTableSize - 1);
    const double t = f - i0;
    const double span = std::max(table.tailLog2KEnd - table.tailLog2KStart, 1e-6);
    const double ripples = table.tail * std::clamp((table.tailLog2KEnd - std::max(log2k, table.tailLog2KStart)) / span, 0.0, 1.0);
    return table.variance[i0] + (table.variance[i1] - table.variance[i0]) * t + ripples;
}

// The roughness of a pixel. `footprint` = metres of sea across a pixel along the line of sight (distance / (pixels per unit); more at a grazing angle).
// Waves shorter than kUnresolvedWavelengthPixels pixels are the unresolved ones; their slope variance is the Beckmann m^2, and GGX's alpha is
// close to m, so alpha = sqrt(variance), never below kMinAlpha, never above 1.
inline double Alpha(const SlopeTable& table, double footprint)   // shader copy
{
    const double k = 2.0 * kPi / (kUnresolvedWavelengthPixels * std::max(footprint, 1e-6));
    return std::clamp(std::sqrt(UnresolvedVariance(table, k)), kMinAlpha, 1.0);
}

}   // namespace WaterBrdf
