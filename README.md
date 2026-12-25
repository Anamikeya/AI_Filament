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
- **Filament, one ambient light.** The same room with one ambient light for the whole scene, the usual cheap way.
- **Path-traced reference.** Every pixel path traced on the graphics card. It shares only the sky's function with the
  baker, so that the two agree is a check of both.
- The template's own three techniques (forward PBR, Blinn-Phong, deferred + SSAO).

## Results

RMS error against the reference, in display values from 0 to 1, for the pictures' view at 1280 x 720 (RTX 3080, 2026-12-25):

| | Error |
|---|---|
| Baked, 1024 paths a texel | 0.022 |
| Baked, 256 paths a texel (the default) | 0.023 |
| One ambient light, best colour found (0.4, 0.25, 0.16 of the sky's) | 0.140 |
| One ambient light, best brightness found, in the sky's own colour (0.25) | 0.166 |
| One ambient light, the open sky's level (1) | 0.348 |
| Baked, without the balls | 0.014, mean difference under 0.001 |

The best colour was picked from eight levels a channel, against this very picture, so it flatters the one ambient light.

The last line is the baker's own error; much of it is noise, the reference's included. The rest of the baked picture's error
is what the bake cannot know: the balls block part of the light, and the bake is made without them.

Not measured: anything on a phone, or Filament's own GPU time. Filament draws in its own OpenGL context, so the
lab's GPU time for it cannot be relied on, and its CPU time includes waiting for the GPU.

Limits: boxes only, not turned; Lambert surfaces, no reflections; moving things cast no shadow in the baked light. A new
sun direction, sky colour, wall colour or moved box needs a new bake, which runs in the background.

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
technique in a hidden window, compare the baked picture with the reference, and work the bridge to Filament through many
sizes and rebuilds.

Switches for scripted pictures, besides the lab's own (`--technique`, `--compare`, `--save-view`, `--frames`, `--hidden`,
...): `--samples <n>`, `--probe-spacing <m>`, `--no-smooth`, `--bounced-only`, `--ambient-level <x>` or `<r>,<g>,<b>`, `--no-balls`.

## On a phone

`phone/` is an Android app (arm64, OpenGL ES, Android 10 or later, no permissions asked) that draws the same room from one
file baked on the PC, and measures what each kind of lighting costs:

- the engine's one ambient light (read from a cubemap of the sky), the cheapest one ambient light (nine numbers), baked light
  in two layers, and baked light with the layers added up beforehand;
- at the screen's size and at 60% of it, with and without the sun's shadow map (1024, one cascade), without MSAA;
- at 32 x 18 as well, where nearly all that is left is the processor's work.

Pictures are timed off screen in batches, from an idle graphics card to an idle one, in rounds that take every case once in a
new order. The app also checks that twice the pictures take twice the time, and takes the pictures that the PC compares with
the path-traced reference. Last it shows each kind of lighting on the screen and counts frames. When it is done, a tap
changes the lighting.

It needs the Windows build first (its tools, and `cook_room`), and an Android SDK with NDK 29.0.14033849, CMake 3.31.5,
platform 36, and a JDK or Android Studio.

```
cmd /c "tools\android.cmd cmake -G Ninja -B build-android -DCMAKE_BUILD_TYPE=Release -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29"
cmd /c "tools\android.cmd cmake --build build-android"
powershell -File tools\measure_phone.ps1 -Out docs\phone\<name>
```

The phone must have USB or wireless debugging on, be unlocked, and be left alone for the few minutes it takes. For the emulator, build with
`-DANDROID_ABI=x86_64`: Filament's window code crashes in its translation of arm64 programs. Its times mean nothing.

## Code

| Path | What it is |
|---|---|
| `src/bake/` | The baker: CPU only, no graphics API |
| `src/filament_room.*` | The bridge to Filament: a shared OpenGL context, drawing into the lab's texture |
| `src/techniques.cpp` | The three techniques, and baking in the background |
| `src/room.*`, `src/room_layout.*` | The test room: as the lab's objects, and as numbers |
| `src/cooked_room.*`, `src/cook_room.cpp` | The room with its baked light as one file, and the program that writes it |
| `src/room_view.*`, `src/phone_run.*` | The cooked room drawn by Filament alone, and the measuring: shared by the phone's app and `phone_rehearsal` |
| `phone/`, `tools/measure_phone.ps1` | The phone's app, and the script that runs it and brings back the results |
| `materials/`, `shaders/` | Filament materials; the lab's shaders, `reference.comp` among them |
| `rimgui/` | A copy of R_ImGUI's kit, with two additions: `LabConfig::place_camera` and `RenderTarget::version` |
