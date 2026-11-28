# Lesson 72 - Deleting the old sea (O2, the clean-up)

## Understand

**Why delete.** The roadmap's third rule says two wave models at once is a bug. Since the FFT sea started drawing, the 16-wave Gerstner table was dead weight: nothing read it except a few settings and its own tests. Dead code is not harmless: it still has to compile, it misleads the next reader ("is this used?"), and sliders that do nothing teach the user not to trust the panel.

**What went.** `WaterWaves.h` (the table, its shoaling, shelter, wave groups and height bound), the shader's `waves.hlsli`, and these settings that existed only to steer the table: wave count, swell, swell angle, swell length, wave groups, directional spread, shelter, shore waves, swash and foam trail. What is left of the waves is the scene's wind (it makes the sea), the **height scale**, the **choppiness** and the **seed**.

**What a setting must be.** Rule 4: a setting is a physical quantity or an artistic intent that survives moving to another scene. "Wave count" was neither: it existed to trade cost against quality of one particular method. The FFT has no such knob. "Swell" and "directional spread" are not settings of the water either: they are facts about the sea that the wind and the spectrum already decide.

## How it was done

**Follow the compiler and the tests.** Deleting a header breaks everything that included it. Each break is a question: is this still needed? The settings struct lost its fields, its sections (a section is a list of fields written once, so reset, "modified" marks and presets all followed), its clamp lines and the scene file's field list. The editor lost the sliders that edited them. Water kept one number of the old table, the finest grid cell, now written out with the reason.

**Tests move with their subject.** The tests of the table (shoaling, folding, shelter, groups) were deleted: the code they tested is gone, and the waves are now tested where they live (the spectrum, the FFT, the GPU twins, the CPU mirror). The boat test is not deleted but moved: it now floats a hull on the CPU mirror, the same sea the camera and boats read, and checks the keel stays within half a significant wave height of the water.

**Old scenes.** A scene saved before this carries the removed keys. The scene file reader ignores keys it does not know and reads the rest, so such a scene opens (checked with a test file in the sandbox). The roadmap's second rule allows refusing old files; here, ignoring costs nothing.

## What is interim

The shore is still the soft limit of lesson 69, the foam trail behind a crest is off, and the water does not run up the beach: they come back, properly, as O6 to O8. They are listed under those items, together with what you saw in the editor.

## Check yourself

1. The settings were removed from the struct, from `VisitGroup`, from `Clamp`, from the scene macro and from the editor. If you had forgotten the scene macro, what would the compiler say, and what would a saved scene do?
2. `WaterSettings` used to give the table its parameters through `WaveParams()`. Why is it better that the water builds the sea from the scene's wind, the height scale and the seed directly?
3. The boat test now allows a miss of half the significant wave height. What would make that number too loose to be a useful test, and how would you tighten it?
