# Lesson 73 - How the sun lights the sea (O3)

## Understand

**Why the old highlight looked like plastic.** The sun's reflection was one Blinn-Phong lobe, `pow(dot(N, H), 128)`, with a fixed exponent. A fixed sharpness means the highlight is the same size close to the boat and at the horizon, on a calm sea and in a storm: a glossy blob. A real sea does not do that. Close up the sun is a glitter of tiny sparks; toward the horizon it spreads into one broad soft glow.

**A rough surface is a crowd of tiny mirrors.** Each microfacet reflects the sun like a mirror, and the eye sees the ones that face exactly halfway between the sun and the eye. So the brightness of a sun reflection depends on three things:
- **D**, how many microfacets face the halfway direction. GGX describes this: a sharp peak with long tails. The roughness `alpha` says how spread out the facets are.
- **G**, how many of them are not hidden behind their neighbours, from the sun or from the eye. Smith's masking function.
- **F**, how much of the light a facet reflects instead of letting in. Schlick's Fresnel: 2% looking straight down at water, rising to 100% at a grazing angle. The 2% comes from water's index of refraction, 1.333: `((n - 1) / (n + 1))^2`.
The reflection is `F D G / (4 cos(view))` times the sun's radiance.

## Where the roughness comes from

**Waves too small to see still tilt the surface.** The sea has waves from kilometres to millimetres long, and a pixel can only show waves bigger than itself. The rest are not drawn, but they are there: each tilts the surface a little. Their combined tilt, as a variance of the slope, is exactly what makes a surface rough. So the roughness of a pixel is the square root of the slope variance of the waves too small to resolve there.

**A wave adds `k^2 x (its height variance)` to the slope variance** (slope is the height's gradient, so a wave of wave number k has k times its height as slope). Summing over every mode of the spectrum from a wave number upward gives a table: the slope variance of the waves with wave number k or more, for 24 values of k, built once per sea. The test checks the units by comparing the table with the real slopes of the sea the FFT makes: both give 0.00575 for the middle band.

**How big a pixel is.** A pixel covers `footprint` metres of sea: more with distance, and more when you look at the surface at a grazing angle. Waves shorter than 4 pixels are the unresolved ones, so the cutoff wave number is `2 pi / (4 footprint)`. As the footprint grows, the cutoff falls, more of the table counts, and the roughness rises. It never falls with distance: the test checks that over a range of 5 mm to 5 km.

**The ripples the sea does not carry.** The FFT sea goes down to waves 47 cm long. Wind makes ripples much shorter than that, and they hold most of a real sea's slope variance (Cox and Munk measured the total, 0.003 + 0.00512 U, at wind speed U). What the spectrum lacks of that total is the "tail". Per octave of wave number it is about the same all the way down to 6 mm, so it is spread evenly over `log2 k`, and counted only for the waves shorter than the pixel's cutoff. A pixel of 5 mm sees most ripples as separate waves, so little of the tail counts (alpha 0.09); a pixel of 50 m or more counts all of it (alpha 0.21 at 8 m/s). Without this spread the roughness would hardly change with distance.

## How it was checked

**D is a distribution**: integrated over the hemisphere it equals 1 for alpha from 0.02 to 1. **Fresnel**: 0.02 head-on, 1 at grazing, and about 35% at 10 degrees above the surface, which is why the horizon is a mirror. **Energy**: with F = 1 the reflected light never exceeds the light that arrives, and falls with roughness the way single scattering is known to (about 7% lost at alpha 0.2, up to half at 0.7). **Peak**: the sun's brightest point falls as the surface gets rougher: the same light, spread wider.

**The shader is a copy.** `water_brdf.hlsli` repeats the functions of `WaterBrdf.h`. Here the HLSL was compiled as C++ through a small shim and compared with the tested C++ over hundreds of cases: they agree to float precision.

## What changed for the user

`glintSharpness` ("Highlight tightness") is deleted: the sharpness now comes from the waves. `glintStrength` stays as brightness: 1 is what the sun gives a sea this rough. The sky in the water is blurred by the same roughness, so a rough or distant sea mirrors a softer sky.

## Check yourself

1. At 8 m/s the roughness near the camera is 0.09 and at the horizon 0.21. At 20 m/s would the near value rise, the far value, or both, and by roughly what factor?
2. The reflection formula divides by `4 cos(view)`. Why does it not blow up when you look at the water at a grazing angle?
3. If you added the artist's choppiness sliders to the slope variance, what would double-count?
