# AI_Filament

Lighting research on [Google Filament](https://github.com/google/filament), in the RenderLab template of
[R_ImGUI](https://github.com/Anamikeya/R_ImGUI). The question it starts with: how close can a renderer that must run on a
cheap phone get to real light, if everything that bounces is computed beforehand?

| Baked light | One ambient light, best colour found | Path-traced reference |
|---|---|---|
| ![](docs/baked.jpg) | ![](docs/one-ambient-light.jpg) | ![](docs/reference.jpg) |

## What it does

The test room has a window the sun comes through, a back room only bounced light reaches, furniture, and three balls that
stand for things that move. Techniques (pick one, or two side by side):

- **Filament, baked light.** The sun and its shadows are drawn in real time. All other light comes from a lightmap for
  what stands still and a grid of probes (second-order spherical harmonics) for what moves. Both keep two layers, the
  sky's light and the sun's bounced light, so the sun's colour and strength can change without a new bake.
- **Filament, light grid.** The same without a lightmap: every pixel of what stands still reads the probes' grid, one 3D
  texture, at its own place. See "The light grid" below.
- **Filament, one ambient light.** The same room with one ambient light for the whole scene, the usual cheap way.
- **Path-traced reference.** Every pixel path traced on the graphics card. It shares only the sky's function with the
  baker, so that the two agree is a check of both.
- The template's own three techniques (forward PBR, Blinn-Phong, deferred + SSAO).

## Results

RMS error against the reference, in display values from 0 to 1, for the pictures' view at 1280 x 720 (RTX 3080, 2026-12-26;
the reference path traced for 4000 frames, probes 0.5 m apart):

| | Error |
|---|---|
| Baked, lightmap of 12 texels a metre, 512 paths a texel (the default) | 0.019 |
| Light grid, 0.5 m (the default), at four places of the grid | 0.020 to 0.025 |
| The same two with no shadows of the balls in the baked light | 0.021 and 0.022 |
| One ambient light, best colour found (0.4, 0.25, 0.16 of the sky's) | 0.140 |
| One ambient light, best brightness found, in the sky's own colour (0.25) | 0.166 |
| One ambient light, the open sky's level (1) | 0.348 |
| Baked, without the balls | 0.012, mean difference under 0.001 |
| Light grid, without the balls | 0.013, mean difference under 0.001 |

The best colour was picked from eight levels a channel, against this very picture, so it flatters the one ambient light.

The last two lines are the baker's own error; much of it is noise, the reference's included. The rest of the baked picture's error
is what the bake cannot know: the balls block part of the light, and the bake is made without them.

**The balls' shadows in baked light.** The materials take away the part of the baked light that each ball covers
(`materials/occlusion.glsl`: up to eight balls as a centre and a radius, the exact part of an even light from all sides that
a ball hides, no texture read). It gives the soft dark patch under a ball out of the sun and where two balls are close. Light
does not come evenly from all sides, so it is a look that is nearly right, not the light's true shadow: the error falls from
0.021 to 0.019. Off with `--no-ball-shadows`.

**Walls made of several boxes.** Each face of a box is baked and smoothed as a chart of its own, so a line showed where two
boxes make one wall, as round the window. Texels on a chart's edge now take the mean of both charts there (`stitch` in
`src/bake/bake.cpp`).

Costs on a phone are under "On a phone". Not measured: Filament's own GPU time. Filament draws in its own OpenGL context, so the
lab's GPU time for it cannot be relied on, and its CPU time includes waiting for the GPU.

Limits: boxes only, not turned; Lambert surfaces, no reflections; only balls dim the baked light, and only roughly. A new
sun direction (unless baked for a day, below), sky colour, wall colour or moved box needs a new bake, which runs in the
background.

## A sun that moves

A bake holds the sun's bounced light for one direction of the sun, so a day that passes would need a bake for every moment.
Baked for a day (`--sun-steps <n>`, "Sun heights baked", up to 16) it holds that layer for n heights of the sun along its
arc, from one horizon over the zenith to the other, and the layer for any height between is made from the two nearest
(`bake::set_sun`). The sun's elevation can then change freely; only another azimuth needs a new bake.

- **Cost of the bake:** every path serves all heights, and only the rays towards the sun are a height's own: 16 heights
  take 2.5 times as long as one (18.6 s against 7.3 s for the whole run here).
- **Cost when the sun moves:** two layers are added up on the processor and the same textures are filled anew, the grid's
  (280 KB here) and the lightmap's sun layer. Nothing changes in what a pixel does.
- **Memory:** one sun layer a height is kept beside what is drawn. As kept now (whole floats, nine coefficients, as seen
  and as fitted) that is 2.5 MB a height for this room's probes, and 12 bytes a lightmap texel; packed as the grid's texture
  is, it would be about 190 KB a height. Not packed yet.
- **How close it is** (RMS error against the reference path traced for that sun, light grid; a bake for that sun alone in
  brackets): at 60 and 120 degrees, which 16 heights hold, 0.018 (0.018); at 34 degrees 0.024 (0.021); at 30 degrees, half
  way between two heights, 0.037 (0.029); at 15 degrees 0.052 (0.050). With 9 heights: 0.041 at 34 degrees, 0.019 at 60.
  What the blend gets wrong is the bounce of a sunlit patch that moves across the floor: half of the patch before and half
  of the patch after is not the patch between.
- A low sun is drawn worse by every baked technique here (0.05 at 15 degrees, a bake for that sun included); the day bake
  adds nothing to that. Why has not been looked into.
- **Not done:** the phone app and the cooked room still hold one sun; a turning arc through the year; night.

## Triangle meshes

The baker began with boxes that stand straight, which no game's level is made of. `bake(Scene)` (`src/bake/scene.h`) bakes
meshes of triangles, each placed any number of times, turned, sized, sheared or mirrored. This is the part meant for the
engine: it needs nothing of the lab (its one tie is `src/bake/vec.h`, the vectors), no window and no graphics API.

- **Rays** go through a tree of boxes over each mesh and another over all the placements, so a mesh placed 20,000 times
  is held once. 1.6 million rays a second on one thread here.
- **No lightmap, so no second set of UVs and no unwrapping.** The light on the surfaces is traced at places spread over
  the triangles, about four across a cell of the grid, and the light grid is fitted to those as it was to the lightmap's
  texels. Everything that draws from the grid, the shadows of moving things and the moving sun work unchanged.
- **Solid or sheet:** a mesh that shuts a space in is solid, and no light is inside it; a probe or a place that mostly
  sees a solid from inside is left out. Any other mesh is a sheet, which stops light from both sides. A placement marked
  `two_sided` has the light fitted on both its sides.
- **The same as the boxes:** the test room as triangles blocks the same rays (none of 189,000 differ) and its probes
  hold the same light. Against the room's own lightmap the grid fitted to the triangles is off by 0.0144, the grid fitted
  to the lightmap by 0.0131; mirrored 0.0139; **turned 30 degrees, so that no wall follows the grid, 0.0160**.
- **A district:** 300 m square, 100 buildings each turned its own way and 20,000 small things (11.5 million triangles
  as placed), 2 m between probes, 128 paths a place and 256 a probe: 554,496 probes in 6.5 minutes on this PC (15 threads),
  of which the fit takes under one. A third of that across, 27 s.
- The same bytes with one thread and with many. `tests/mesh_tests.cpp`; `mesh_district` prints the times above.
- **Not done:** colour from textures (a placement has one colour), cut-out textures, glass and glowing surfaces;
  a mesh that is part solid and part sheet counts as a sheet; the lab's own room is still drawn from the box baker.

### A district, drawn

| Path traced | Light grid, 2 m | One ambient light, best level |
|---|---|---|
| ![](docs/district-reference.jpg) | ![](docs/district-grid.jpg) | ![](docs/district-one-light.jpg) |

`district_pictures` bakes a piece of a made-up town, draws it with Filament off screen (`src/mesh_view.*`) and holds it
against a picture path traced on the processor (`src/scene_reference.*`). The sun and its shadows are drawn in real time;
three balls in the street move, so the bake does not know of them. The one ambient light gets the level, by channel and for
each view, that comes nearest the path-traced picture, which no game can have. RMS error in display values, 0 to 1
(RTX 3080, 2026-12-26; 90 m square, 1,810 things, 640 x 360, 144 paths a pixel, so the reference's noise is in all of them):

| | Street | From above |
|---|---|---|
| Light grid, 2 m between probes (1.27 MB), small things by a light of their own | 0.036 | 0.013 |
| Light grid for everything that stands still | 0.048 | 0.015 |
| One ambient light, its best level | 0.070 | 0.022 |
| What moves: light from the probes it sees | 0.033 | |
| What moves: one ambient light | 0.074 | |

On a smaller district (60 m), with everything in the grid, closer probes bring the street from 0.047 (2 m, 0.42 MB) to 0.033
(1 m, 3.1 MB). The one ambient light's best level is 0.9 of the sky's in that street and 1.5 from above: one number cannot
serve both.

**Small things have a light of their own** (`Options::object_size`, in parts of the spacing; off unless asked for,
`district_pictures` uses 1). A thing smaller than a cell of the grid got blotches from it, some black. Now the light is traced
at 64 places over each such thing and kept as nine colours by the way a surface faces (`Baked::objects`), and the grid is
fitted without it. The bounced light alone in the 90 m street went from 0.128 to 0.038 (the best ambient light: 0.084), and
the bake takes no longer to speak of (33 s, was 31).

- **How they are drawn** (`materials/table.mat`): the nine colours of all such things lie in one texture, 56 bytes a thing, and
  a thing finds its own by the number of its entity, which Filament hands to the shader for picking. So things of one mesh and
  colour share a material instance, and Filament draws up to 64 of them in one call (its automatic instancing). It costs seven
  texel reads a pixel. The number is not in Filament's public list for materials: a later version may rename it, and then
  matc stops the build. `district_pictures` also draws the things each with a material instance of its own (`probe.mat`, as
  what moves): the pictures are at most 0.0005 apart.
- **What it costs to draw:** what the grid costs. `district_cost` times it (RTX 3080, OpenGL, 4 samples a pixel; ms a frame,
  street / from above). A whole frame is the wall clock's, many drawn in a row: about the slowest of the two threads and the
  card, which run beside each other.

  | 90 m, 1,810 things, 7680 x 4320, 3 rounds | Calling thread | Driver thread | Whole frame |
  |---|---|---|---|
  | All from the grid, instanced | 1.01 / 0.93 | 0.55 / 0.51 | 3.59 / 3.08 |
  | Small things from the table, instanced | 1.01 / 0.93 | 0.57 / 0.51 | 3.62 / 3.16 |
  | Small things from the table, not instanced | 0.99 / 0.91 | 1.87 / 1.88 | 3.39 / 3.10 |
  | A material instance a small thing | 1.58 / 1.73 | 1.96 / 2.02 | 3.44 / 3.04 |

  | 300 m, 20,000 things, 3840 x 2160, 2 rounds | Calling thread | Whole frame |
  |---|---|---|
  | All from the grid, instanced | 11.4 / 7.5 | 13.9 / 9.3 |
  | Small things from the table, instanced | 11.9 / 7.7 | 13.3 / 9.4 |
  | Small things from the table, not instanced | 10.3 / 5.8 | 23.1 / 18.8 |
  | A material instance a small thing | 21.3 / 16.0 | 26.8 / 23.7 |

  At 90 m the whole frame is the card's time, and all ways are within 0.25 ms of each other. At 300 m it is the processor's;
  the driver thread's own times are left out, as they fell in two groups there (6 and 13 ms for the same picture).
  What is left, about 11 ms on the calling thread in the street, is Filament going through 20,000 things one by one, whatever
  lights them: a level of that size needs far things left out or put together. The 300 m one is not measured on a phone.
- **What is still wrong:** the ground between things that stand close gets soft dark smudges where the picture has none.
  A light by direction only does not change along a thing: one half in a doorway's light is lit evenly.
  One that stands half under ground made of an open sheet (not a solid) is lit too dark, as its places below count too.

Two more faults this scene showed that the test room had not:

- **The fit left too much open.** Where few surfaces say what the light is, it gave probes any value at all, and round
  things came out black and blue. Every probe now keeps a little of what it saw (`Options::grid_hold`, 0.003; it was
  0.00001). The street at 60 m went from 0.085 to 0.047. More would be better there but lets light through thin walls: the
  test of walls a tenth of the spacing thick is off by 0.025 of the light, 0.067 with 0.01. The test room's picture moved
  by about 0.0001. The figures under "Results" and "The light grid" were measured with the old value.
- **The fit put values of hundreds where a wall only clips the corner of a cell** (up to 1742, beside 0.46), which cancel
  each other out in exact sums. Graphics cards round how much each point counts, and a phone's rounding showed them as thin
  upright lines on a wall. The fit now counts what that rounding does (`Options::grid_rounding`, a 256th): the largest value
  is 7.4, rounding moves the light on a wall by 0.5% where it was 14.5% (`mesh.rounding`), and the pictures are as near the
  reference as before (90 m: 0.0298 / 0.0122, from 0.0299 / 0.0123).
- **What moves must not read the fitted grid.** In the air, facing ways no surface near it does, its values are wrong at
  any setting. The balls that did were off by 0.24.

## The light grid

| Light grid, fitted | The same grid holding what its probes see | 
|---|---|
| ![](docs/light-grid.jpg) | ![](docs/light-grid-unfitted.jpg) |

A lightmap needs second texture coordinates on every model and a texture for every surface. A grid of probes that every
pixel reads needs neither: one 3D texture for the whole level, looked up by the pixel's place and the way it faces. Its usual
fault is on the right: the texture's filter cannot tell which probes a pixel can see, so light comes through walls (here they
are 0.2 m thick, the probes 0.5 m apart), and probes inside things darken what is near them.

Here the baker does not store what each probe sees. It knows the light on every surface, from the lightmap it has just
made, so it solves for the values with which the pixels' own lookup gives that light back best (least squares, by conjugate
gradients, over all probes at once). A thin wall comes out right because its two sides face opposite ways, and a probe
holds other light for each way it is asked. The lightmap is then no longer needed to draw.

- **What a pixel does:** three reads of one RGBA16F texture, filtered by the graphics card: red, green and blue (three slabs
  one above the other, since levels are wide and not tall and a texture's sides are limited), each as an average and a
  direction (two bands of spherical harmonics), read and added up in high precision. The lookup is made half a cell off the surface. No reads of
  neighbours, no test of what is seen.
- **Size:** 24 bytes a probe. This room and the ground round it (17 x 3.6 x 18 m, 11655 probes): 280 KB, where its two
  lightmap layers take 1.9 MB.
- **How much the spacing matters** (error as above, at two places of the grid): 0.35 m 0.022; 0.5 m 0.020 to 0.025; 0.75 m
  0.028 to 0.031; 1 m 0.034 to 0.035. Not fitted, at 0.5 m: 0.19, worse than one ambient light.
- **Other views:** the back room 0.017 (lightmap 0.016), from outside 0.013 to 0.014 (0.012), through the door 0.009
  (0.009), from the crate towards the window 0.033 to 0.038 (0.030); at 0.5 m, against 600 frames of the reference, measured
  before the balls' shadows and the 512 paths.
- **What it loses:** detail finer than the spacing, such as the dark line where the crate meets the floor. Light changes
  smoothly across a wall, as it does from a lightmap, only more coarsely.
- **What moves** still takes its light from the probes as they are, chosen by what the thing can see, on the processor
  (`ProbeGrid::sample`): the fitted values are right on surfaces, and not meant for the air between them.
- **A new sun colour or sky strength** fills the same texture anew; only a new bake makes a new one. A grid too large for
  the graphics card's 3D textures is refused with a message.
- **Not done:** surfaces that are not boxes' faces, the fit for a level of a district's size (it is one solve over
  everything).

## Build (Windows, Visual Studio with C++, CMake 3.25 or later, Ninja)

Filament is built from a local checkout at commit `4e2df5e24d745a332faacccd5dd10660f232e514`: by default
`../GameEngine/resources/filament`, or set `-DAIF_FILAMENT_DIR=<folder>`. The first build compiles it, which is long.
The build folder must be on the same drive as that checkout.

```
cmd /c "tools\msvc.cmd cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Release"
cmd /c "tools\msvc.cmd cmake --build build"
cmd /c "tools\msvc.cmd ctest --test-dir build -j 8 --output-on-failure"
```

The program is `build\bin\AI_Filament.exe`. The tests check the baker against answers worked out by hand, run every
technique in a hidden window, compare the baked and the light grid's pictures with the reference, and work the bridge to Filament through many
sizes and rebuilds.

Switches for scripted pictures, besides the lab's own (`--technique`, `--compare`, `--save-view`, `--frames`, `--hidden`,
...): `--samples <n>`, `--probe-spacing <m>`, `--no-smooth`, `--bounced-only`, `--ambient-level <x>` or `<r>,<g>,<b>`, `--no-balls`,
`--sun-steps <n>` (bake for a day), `--sun-elevation <degrees>` (with `--no-settings`),
`--no-fit` and `--off-surface <cells>` (the light grid), `--no-ball-shadows`, `--probe-shift <x>,<y>,<z>` (the grid moved by parts of its spacing),
`--look <x>,<y>,<z>,<x>,<y>,<z>` (the camera: from where, towards where).

## Lamps

A lamp (`bake::Lamp`, a point that shines all round or in a cone, with Filament's own fall-off) gets a layer of its own in the
bake, for 1 candela of white. Light adds up, so it can then be switched, dimmed and coloured without baking again:
`bake::light_layers` keeps the parts, `LightLayers::mix` adds them up, `MeshView::set_light` fills the same texture anew. Up to
four lamps a bake. Lamps are for scenes of meshes; a room of boxes is made into one with `scene_of`.

`home_pictures` tries it on a home (`src/home.*`): a living room and, through a doorway, a store room without a window. The light that
comes straight from a lamp can be had in two ways: **baked**, all of it from the grid, or **live**, drawn by Filament with shadow maps,
and only what bounces from the grid.

| Path traced | Baked | Live, two bulbs with shadow maps |
|---|---|---|
| ![](docs/home-evening-reference.jpg) | ![](docs/home-evening-baked.jpg) | ![](docs/home-evening-live.jpg) |

RMS error in display values, living room / store room (480 x 270, 2026-12-27). It is taken against two path-traced pictures
whose noise differs, so that most of the noise is not in it; the other tables here have theirs in them. 0.25 m between probes
(1.4 MB as pixels read it):

| Light | Baked | Live |
|---|---|---|
| Day, no lamp | 0.010 / 0.008 | |
| Ceiling lamp | 0.022 / 0.009 | 0.013 / 0.009 |
| Table lamp | 0.005 / 0.005 | 0.006 / 0.005 |
| Evening, both and a little sky | 0.022 / 0.009 | 0.013 / 0.009 |

- **The distance between probes** matters more than for the sun, whose direct light is never in the grid. The ceiling lamp baked, living
  room: 0.043 at 0.5 m, 0.031 at 0.33 m, 0.022 at 0.25 m. Live: 0.022, 0.015, 0.013. (Rough pictures, but for the last.)
- **A lamp's fit has weights of its own.** With the sun's, which make dark places count for more, the store room's
  darkness behind the 15 cm wall pulled the lit wall dark at its ends: 0.100 baked and 0.053 live at 0.5 m, in place of 0.043 and 0.021.
- Baked shadows are as blurred as the grid: the table's is a soft patch. Things that move need their own soft shadows.
- A bake without lamps is the same, byte for byte, as before there were any.
- Checked by hand: in a shut grey box that throws back half, what bounces adds up to as much light as the lamp gives, within 3%.

## On a phone

`phone/` is an Android app (arm64, OpenGL ES, Android 10 or later, no permissions asked) that draws the same room from one
file baked on the PC, and measures what each kind of lighting costs:

- the engine's one ambient light (read from a cubemap of the sky), the cheapest one ambient light (nine numbers), baked light
  in two layers, baked light with the layers added up beforehand, and the light grid;
- at the screen's size and at 60% of it, with and without the sun's shadow map (1024, one cascade), without MSAA;
- at 32 x 18 as well, where nearly all that is left is the processor's work.

Pictures are timed off screen in batches, from an idle graphics card to an idle one, in rounds that take every case once in a
new order. The app also checks that twice the pictures take twice the time, and takes the pictures that the PC compares with
the path-traced reference. Last it shows each kind of lighting on the screen and counts frames. When it is done, a tap
changes the lighting.

The app can measure the district as well (`src/district_run.*`, baked by `cook_district`): its small things lit from the grid,
from the table, by a material instance each, or everything by one ambient light. It is the 90 m one, with balls of 80
triangles, not 528, and a shadow map as above, 30 m far. One way's scene is loaded at a time. A frame's time is a long batch's
less a short one's, so that starting and stopping are not in it. Besides the time a frame takes, it gives the processor time
of the calling thread and of all threads.

It needs the Windows build first (its tools, `cook_room`, `cook_district` and `cook_home`), and an Android SDK with NDK 29.0.14033849, CMake 3.31.5,
platform 36, and a JDK or Android Studio.

```
cmd /c "tools\android.cmd cmake -G Ninja -B build-android -DCMAKE_BUILD_TYPE=Release -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29"
cmd /c "tools\android.cmd cmake --build build-android"
powershell -File tools\measure_phone.ps1 -Out docs\phone\<name>
powershell -File tools\measure_phone.ps1 -Out docs\phone\<name>-district -District
powershell -File tools\measure_phone.ps1 -Out docs\phone\<name>-home -House
powershell -File tools\measure_phone.ps1 -Out docs\phone\<name>-heat -HeatMinutes 20
```

The phone must have USB or wireless debugging on, be unlocked, and be left alone for the few minutes it takes. For the emulator, build with
`-DANDROID_ABI=x86_64`: Filament's window code crashes in its translation of arm64 programs. Its times mean nothing.

### Measured: a Redmi A4 5G (Android 16, 1640 x 720 at 60 pictures a second), 26 December 2026

On the charger, 37 degrees at the battery, never slowed down for heat. Twice the pictures took 1.94 to 2.12 times as long
in every check. One phone; the figures are of a second run each, and the first gave the same within 0.1 ms at 60% size. Milliseconds a frame, the middle of 30 rounds (room) and of 8 (district). The room:

| Light | 60% size, shadows | 60% size, no shadows | Full size, shadows | Error against the reference |
|---|---|---|---|---|
| The engine's one ambient light | 4.3 | 2.9 | 11.4 | 0.141 |
| The cheapest one ambient light | 4.9 | 3.4 | 12.8 | 0.141 |
| Baked, two layers | 7.6 | 5.9 | 19.7 | 0.023 |
| Baked, one layer | 7.5 | 5.8 | 19.5 | 0.023 |
| Light grid | 8.2 | 6.4 | 21.4 | 0.024 |

Baked light costs about 3.2 ms more than the engine's own at 60% size and the grid 3.8, all of it for the pixels: at 32 x 18
the difference is lost in the noise. A frame at 60 a second has 16.7 ms, so every kind fits at 60% size, and baked light with
shadows does not at full size. A moving thing's light from the probes takes 2 microseconds.

The 90 m district, 1810 things, at 60% size with shadows (street / above):

| Way | ms a frame | All threads' processor time, ms |
|---|---|---|
| One ambient light for everything | 6.7 / 3.8 | 6.0 / 4.8 |
| All from the grid | 8.0 / 4.6 | 5.4 / 4.9 |
| Small things from the table | 8.5 / 4.9 | 6.0 / 5.1 |
| Small things from the table, not instanced | 9.4 / 5.7 | 6.6 / 5.2 |
| A material instance a small thing | 8.7 / 5.7 | 7.4 / 7.1 |

- The table costs 0.5 / 0.3 ms more than the grid (round by round), and a material instance a thing 0.9 / 1.1 ms. The whole of
  the baked light costs 1.8 / 1.1 ms more than one ambient light.
- At 32 x 18 the table costs more over the grid than at 60% size: 0.9 / 1.6 ms. Its reads are for each corner, so that is
  where it would show, but why it is more there than in the larger picture is not known.
- On the screen all ways, in both scenes, held 60 frames a second, the display's own rate, at 60% size with FXAA.
- The phone's pictures of the district are within 0.0011 of this PC's (root of the mean square). In the first run thin upright
  lines stood on the green building; the bake was at fault and is mended ("The fit put values of hundreds", above).

**Twenty minutes** of the district's street on the screen (small things from the table, 60% size, shadows, on the charger) did not
slow the phone down: 59.9 frames a second in every half minute, 99 in 100 frames within 23 ms, the longest 36 ms. The scene
alone, timed off screen every half minute, took 8.19 ms in the first five minutes and 8.21 in the last five. The battery
went from 31 to 35 degrees and stayed there from about the seventh minute; the skin, as the phone calls it, from 36 to 41, still
creeping up at the end (it slows down at 50); Android reported no slowing down at any time. The picture stood still and left the card idle about
half the time: a game that fills the 16.7 ms will be warmer.

**The home, and whole frames** (27 December 2026, 0.25 m between probes, the middle of 8 rounds; living room / store room, 60% size). "Whole" is with
FXAA, tone mapping and scaling up to 1640 x 720:

| Light | Scene alone, ms | Whole, ms |
|---|---|---|
| Day: sun with its shadow map | 6.3 / 5.6 | 9.4 / 8.4 |
| Evening, both lamps baked | 3.9 / 4.0 | 7.1 / 6.9 |
| One lamp live as a cone, one shadow map (512) | 14.3 / 14.7 | 12.0 / 11.3 |
| One lamp live as a bulb, six shadow maps | 17.5 / 18.1 | 14.9 / 13.9 |
| Both lamps live as bulbs | 24.7 / 24.9 | 21.3 / 19.4 |

- The last steps of a frame cost about 3 ms, which no figure above this table has in it.
- A baked lamp costs nothing more to draw. A live one costs 4 to 5 ms as a cone and 7 to 8 as a bulb.
- With live lamps the scene alone takes longer than the whole frame. The whole frames do have the lamps in them (the app checks), so
  it is the odd one; why is not known. The two draw to targets of another kind.
- Half a metre between probes in place of a quarter draws no faster (within 0.1 ms with baked lamps).
- Switching a lamp takes 13 ms of the processor's time at 0.25 m, 26 at the worst, and 2.5 at 0.5 m. On the screen, a lamp switched every half
  second, the longest of the three frames after a switch was 22 ms, no longer than the others' longest (23).
- The phone's pictures are within 0.0011 of this PC's.

The times above that table, but for those of the screen, are without FXAA, tone mapping and scaling up to the screen.

Not measured: heat with the card fully busy, battery use, a level larger than 90 m, moving things in the district, other phones.
Records: `docs/phone/redmi-a4-room`, `docs/phone/redmi-a4-district`, `docs/phone/redmi-a4-heat`, `docs/phone/redmi-a4-home`,
`docs/phone/redmi-a4-home-half-metre`.

## Code

| Path | What it is |
|---|---|
| `src/bake/` | The baker: CPU only, no graphics API. `bake.*` boxes and the lightmap, `scene.*` and `scene_bake.cpp` triangle meshes, `paths.h` the path tracing both share, `light_grid.*` the fit of the grid that pixels read, `vec.h` its one tie to the lab |
| `src/filament_room.*` | The bridge to Filament: a shared OpenGL context, drawing into the lab's texture |
| `src/techniques.cpp` | The four techniques, and baking in the background |
| `src/room.*`, `src/room_layout.*` | The test room: as the lab's objects, and as numbers |
| `src/mesh_view.*`, `src/scene_reference.*`, `src/district.*`, `src/district_pictures.cpp`, `src/district_cost.cpp` | Triangle meshes drawn by Filament off screen, the same view path traced, the made-up district, the program that compares them, and the one that times their frames |
| `src/cooked_room.*`, `src/cook_room.cpp` | The room with its baked light as one file, and the program that writes it |
| `src/cooked_district.*`, `src/cook_district.cpp`, `src/district_run.*` | The same for the district: its light as one file, the program that writes it, and its measuring on the phone |
| `src/home.*`, `src/home_pictures.cpp`, `src/cooked_home.*`, `src/cook_home.cpp`, `src/home_run.*` | The home with its lamps, its pictures held against path-traced ones, its light as one file, and its measuring on the phone |
| `src/room_view.*`, `src/phone_run.*` | The cooked room drawn by Filament alone, and the measuring: shared by the phone's app and `phone_rehearsal` |
| `phone/`, `tools/measure_phone.ps1` | The phone's app, and the script that runs it and brings back the results |
| `materials/`, `shaders/` | Filament materials; the lab's shaders, `reference.comp` among them |
| `rimgui/` | A copy of R_ImGUI's kit, with two additions: `LabConfig::place_camera` and `RenderTarget::version` |
