// How the sun lights the sea (roadmap O3, decision D11): a microfacet BRDF whose roughness comes from the waves too small to see.
// CPU twin: src/WaterBrdf.h, tested in tests/water_brdf_test.cpp. Every function here is a copy of the one of the same name there. Keep them in step.
//   D  GGX normal distribution   G  Smith masking and shadowing   F  Schlick Fresnel with F0 from water's index of refraction
//   roughness alpha = sqrt(slope variance of the waves shorter than a few pixels), from a table the CPU makes from the sea's spectrum
#ifndef WATER_BRDF_HLSLI
#define WATER_BRDF_HLSLI
#include "water_material.hlsli"

static const float kBrdfPi = 3.14159265f;
static const float kWaterF0 = 0.02037f;                  // ((n - 1) / (n + 1))^2 for n = 1.333: WaterBrdf::F0FromIor(kWaterIor)
static const int   kSlopeTableSize = 24;                 // WaterBrdf::kSlopeTableSize
static const float kSlopeLog2KMin = -9.0f;               // WaterBrdf::kLog2KMin
static const float kSlopeLog2KStep = 0.625f;             // WaterBrdf::kLog2KStep
static const float kUnresolvedWavelengthPixels = 4.0f;   // WaterBrdf::kUnresolvedWavelengthPixels
static const float kMinAlpha = 0.02f;                    // WaterBrdf::kMinAlpha

float SchlickFresnel(float cosTheta, float f0)
{
    const float m = 1.0f - saturate(cosTheta);
    const float m2 = m * m;
    return f0 + (1.0f - f0) * m2 * m2 * m;
}

float GgxD(float nDotH, float alpha)
{
    const float a2 = alpha * alpha;
    const float d = nDotH * nDotH * (a2 - 1.0f) + 1.0f;
    return a2 / (kBrdfPi * d * d);
}

float SmithLambda(float nDotX, float alpha)
{
    const float c = max(nDotX, 1e-4f);
    const float t2 = (1.0f - c * c) / (c * c);
    return 0.5f * (-1.0f + sqrt(1.0f + alpha * alpha * t2));
}

// The sun's reflection: BRDF * cos(light) = F D G / (4 cos(view)). Multiply by the sun's radiance.
float SunSpecular(float3 N, float3 V, float3 L, float alpha)
{
    const float3 H = normalize(L + V);
    const float nDotL = dot(N, L), nDotV = dot(N, V);
    if (nDotL <= 0.0f || nDotV <= 0.0f) return 0.0f;
    const float G = 1.0f / (1.0f + SmithLambda(nDotL, alpha) + SmithLambda(nDotV, alpha));
    return SchlickFresnel(dot(V, H), kWaterF0) * GgxD(saturate(dot(N, H)), alpha) * G / (4.0f * max(nDotV, 1e-3f));
}

// The slope variance of the waves with wave number k or more: the sea's (the table the CPU uploads, read in log k) and the ripples' (the part of
// the wind's ripple tail above k, spread evenly over log2 k).
float SlopeEntry(int i) { return waterSlopeVariance[i >> 2][i & 3]; }

float UnresolvedVariance(float k)
{
    const float log2k = log2(max(k, 1e-9f));
    const float f = clamp((log2k - kSlopeLog2KMin) / kSlopeLog2KStep, 0.0f, (float)(kSlopeTableSize - 1));
    const int i0 = (int)f;
    const int i1 = min(i0 + 1, kSlopeTableSize - 1);
    const float t = f - (float)i0;
    const float tail = waterSlopeInfo.x;
    const float tailStart = waterSlopeInfo.y;
    const float tailEnd = waterSlopeInfo.z;
    const float ripples = tail * saturate((tailEnd - max(log2k, tailStart)) / max(tailEnd - tailStart, 1e-6f));
    return lerp(SlopeEntry(i0), SlopeEntry(i1), t) + ripples;
}

// The roughness of a pixel covering `footprint` metres of sea along the line of sight.
float SeaRoughness(float footprint)
{
    const float k = 6.2831853f / (kUnresolvedWavelengthPixels * max(footprint, 1e-6f));
    return clamp(sqrt(UnresolvedVariance(k)), kMinAlpha, 1.0f);
}
#endif
