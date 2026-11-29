# Lesson 73 - The ground outside the picture (H11, found in the editor)

## Understand

**What you saw.** Wide flat sheets and long parallel streaks across most of the terrain, as if the heightmap had been stretched. Editing the inspector then seemed to throw the detail away. The flat sheets were not in the file. They were ground the file says nothing about.

**The two numbers behind it.** A bounded world is made of whole tiles, and a tile is 256 cells of 4 m: 1024 m. The picture is 1024 m wide but is placed by its centre (H8) while tile (0, 0) starts at the origin, so it straddles four tiles. The world is 2048 m across and the picture covers a quarter of it. Your screenshot's readout `Ground: -724.7, 84.6, -865.1` is a point 212 m and 353 m beyond the picture's edges.

**What the code did out there.** The sampler had to answer for every point of the world, so it clamped the position into the picture. A point beyond the west edge got the west edge's height for its row, whatever its distance. Every row became a streak running away from the edge, and every corner became one flat sheet at the corner pixel's height. The clamp was right as a way to never crash and wrong as an answer. Nobody had decided what ground belongs there.

## How it works

**Mirror it.** A point d metres beyond an edge now reads what the point d metres inside that edge reads, folded back and forth like a ball between two walls. Every point gets its own piece of the picture, so it has real detail, and at the edge the two sides meet at the same height. `SampleHeightMirrored` does this and nothing else.

**Then sink it.** A mirrored mountain range going on forever is still invented ground, and the world ends in a wall. So beyond the edge the height is blended toward the lowest ground with a smoothstep, `s = t * t * (3 - 2t)` with `t` the distance from the picture over the width of the overhang. The smoothstep leaves the edge level and arrives level, so there is no crease where the fade starts and none where it ends. The setting `pictureEdgeFade` is how much of the overhang the sinking takes: 100% reaches the lowest ground exactly at the world's edge.

**Why not the others.** Repeating the edge is the bug. Wrapping the picture around (like a texture) shows a seam unless the picture tiles, and a heightmap never does. Fading from the edge pixel is the old streak with a ramp on it. Fitting the world exactly to the picture is the real answer, but it needs a grid offset or a snapped picture, which moves the island off the origin (roadmap, Later fixes 2). Mirror plus fade is the answer that needs no change to the grid.

**What it does not touch.** Inside the picture the heights are the same as before. The fade only starts at the picture's edge.

## The other symptom: the sliders

**Detail is not lost by the cell size.** The mesh has 4 m cells and the picture 0.5 m pixels, so each cell averages 8 x 8 pixels. That sounds like most of the detail gone, but the mean slope only drops from 54.9 to 44.9 degrees, and the height thrown away inside a typical cell is 0.75 m. The averaging is there on purpose, so a thin ridge does not alias into stairs.

**Scale is what changes the look.** Slope is height over distance, so widening the picture or lowering the relief flattens everything by the same factor. Measured on this picture at 240 m of relief:

| Picture width | 1 m cells | 4 m cells | 16 m cells |
|---|---|---|---|
| 1024 m (0.5 m per pixel) | 51.0 deg | 44.9 deg | 36.5 deg |
| 2048 m (1 m per pixel) | 35.4 deg | 29.1 deg | 23.5 deg |
| 4096 m (2 m per pixel) | 19.6 deg | 17.2 deg | 14.0 deg |

**The inspector now says it.** The Ground panel shows the picture's own typical slope (per pixel) and the one the mesh really has, and warns above 40 degrees. 1024 m wide with 240 m of relief is steeper than the file was probably made for, and that is what makes it look like terraces.

## What the tests show

**Measured on your picture, in the default world, over the 75% outside it.** Flat ground standing above the lowest ground: 24.8% of the cells before, 0.0% now. Streaks: 49.8% before, 1.6% now. All flat ground: 44.7% before, 16.9% now, and what remains is the picture's own sea basin (12.4% of its pixels are exactly the lowest level) mirrored, plus the last stretch of the fade. With no fade the only flat ground is the picture's own, 9.9%, the same share as inside it.

**Three ways to get it wrong are caught.** The edge repeating again, no fade at all, and a fade that jumps instead of easing each fail the tests.

## Check yourself

1. A point is 100 m beyond the west edge and 40 m beyond the north edge. What is its distance from the picture for the fade, and which two points of the picture does the mirror read?
2. The fade is 40 m wide and a mirrored hill is 80 m high at a point 10 m outside the edge. What height does it have there? Work out `s` first.
3. The sea level equals the lowest ground. What does the apron look like at the world's edge, and which one setting would put the apron under water?
4. Doubling the width of the picture with the same relief: what happens to the slope, and why is that not "losing detail"?
