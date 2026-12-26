# Plan: a small room where everything can be used

Status: approved 27 December 2026, with the three decisions as proposed. Slices 0 and 1 are done; what they found is under "Found".

## Why

The games this renderer is for have small levels in which nearly everything reacts: lamps switch, doors and drawers open,
things are picked up, pushed and broken. The lab's light so far is baked for a world that stands still, with a few balls that
move. This plan finds out, on a phone, how much of a room can change while its light stays right, and at what cost. Only
what works here goes on to the engine.

## The room

Two rooms joined by a door, about 6 x 8 m of floor (some 500 square feet), 0.25 m between probes (0.5 was planned; see "Found"), built like the test room:

- a window with sun, as now, and a **ceiling lamp and a table lamp**, each with its switch;
- a **door** between the rooms, on a hinge; the back room gets nearly all its light through it;
- a **chest with three drawers**, with things inside;
- **200 loose things** (boxes, balls, bottles as cylinders) on the floor, the table and the shelves; 500 as a second setting;
- a **crate that breaks** into 12 pieces, and a **thin wall panel** that can be knocked out.

On the phone: drag to look, tap a thing to use it (switch, open, push, break). No walking about, sound, menus or game rules.

## What the light has to do

| Change | What goes wrong today | What is proposed |
|---|---|---|
| A lamp is switched, dimmed or coloured | The baker knows only the sun and the sky | **A layer for each lamp.** Light adds up, so a lamp's bounced light is baked once at strength 1 and added at any strength and colour; a switch fills the same texture anew, as a moving sun does. Its direct light: see below |
| A door opens | The light that came through it, or did not, stays | **Two bakes, shut and open**, mixed by how far it is open. Right at both ends but for the grid's own error, a guess between; the guess is measured against path-traced pictures of the door half open. The door itself gets a light of its own in each bake, as the district's small things do: one place in its middle cannot tell a bright room on one side from a dark one on the other |
| The door is shut | The floor on both sides of it faces the same way, so a pixel on the dark side reads the bright side's light | **A grid for each room,** and every surface belongs to one. It also limits what a door changes to the rooms it joins |
| A loose thing is moved | If it was baked, its shadow stays behind | **Loose things are left out of the bake.** Each takes its light from the probes it sees, only when it moved or the light changed, kept in the table of `materials/table.mat` so that things are still drawn together. What it sees is asked of each state's own still room (door shut, door open) and mixed. The 2 microseconds measured so far were for a room of boxes with two layers; this is more work and is timed anew |
| Its soft shadow on what is near | Only eight things can cast one, and only balls are right: a box would darken itself, or leave a gap where it stands | **A small grid of cells, each naming the few things nearest to it**, with whose they are, so that a thing leaves out its own; a pixel reads only its own cell. Boxes need a formula of their own or several balls |
| A drawer opens | As a loose thing; the inside is dark or lit wrongly | The drawer and what is in it take the probes' light by what they can see. How wrong the inside looks is looked at, and not promised to be solved |
| A wall panel is knocked out | The bake is of another room | First as the door: a second bake, made on the PC. Then an experiment: **a whole bake of the room on the phone** in the background, with fewer paths: seconds or minutes? Baking only what is near the hole needs a new part of the baker, and is only worth writing if that answer is not good enough |

**A lamp's direct light** is the choice that costs most. Live and without a shadow map it shines through walls and the shut
door. Live with one, a bulb needs six shadow pictures, and the sun's single one already costs 1.8 ms here. So slice 1 compares,
in pictures and on the phone: the direct light baked into the lamp's layer, with only the soft shadows under things (cheap, and
blurred to the grid's half metre), and a spot lamp with one shadow map (sharp, dear). The first is expected to win for
the ceiling lamp, the second for at most one lamp at a time.

**Memory.** 4 layers (sky, sun, two lamps) by 4 states (door, panel) make 16. A layer of the present room is 0.28 MB as pixels
read it, but the loose things need the probes as they are too, and as the code keeps both now it is 2.5 MB: some 40 MB in
all. Packed in half floats it is about 15 MB. Packing is part of slice 2. A level with many doors keeps a door's states only
for the rooms it joins.

## Physics

The things need physics that can carry 200 to 500 bodies on a phone, with hinges and slides. The engine already uses Box3D
(MIT licence) for this. The lab would build it from the same local checkout as the engine does, as it does Filament, and for
this program only: the baker and the renderer stay free of it. Nothing new is downloaded. (Decision 1.)

## Slices

Each is a commit in the lab with its tests; none is pushed or carried to the engine without being asked for.

| # | Slice | Done when |
|---|---|---|
| 0 | **Heat test:** the 90 m district on the phone's screen for 20 minutes | done: 59.9 frames a second to the end, no slowing down (README, "On a phone") |
| 1 | **Lamps in the baker:** a layer a lamp, for boxes and meshes; lamps in the path-traced reference too, with the same fall-off as Filament's; the fit weighed for a lamp's own light, not the sun's; the two ways of direct light, **timed on the phone** | a case worked out by hand is met; both lamps on is the sum of each alone; pictures by lamp light only are within 0.03 of the reference (the sun's are at 0.024). **Done:** 0.022 baked, 0.013 live |
| 2 | **The door:** a grid a room, two states, mixed; layers packed | shut and open are within 0.03; the error at a quarter, half and three quarters open is written down; behind the shut door the floor is as dark as the reference's, within 0.02 |
| 3 | **Loose things:** 200 and 500, lit from the probes through the table, with the grid of soft shadows, **timed on the phone** | things' light is within 0.04 of the reference (the balls in the district are at 0.033); a box standing on the floor has no gap in its shadow and none on itself; the pictures of 8 balls are as now |
| 4 | **It can be used:** physics, door, drawers, switches, the breaking crate; taps on the phone | a recorded run of taps gives the same end state twice on the PC; every kind of use works on the phone |
| 5 | **Breaking the wall:** two bakes, then a whole bake on the phone | the time of a bake on the phone is known, and a yes or no to baking during play |
| 6 | **Measured on the phone,** with 20 minutes of heat | the table below is filled in |

Slices 1 to 3 need no physics. After slice 3 the pictures show whether the look is worth going on for.

## Found

**Slice 1, lamps** (README, "Lamps" and "On a phone"). Numbers are whole frames on the phone, at 60% size.

- **Lamps are baked, direct light and all.** A frame by lamp light takes 7.1 ms, and the pictures are within 0.022. That needs 0.25 m between probes:
  at 0.5 m they are at 0.043. The finer grid costs nothing to draw.
- A live lamp with shadows adds 4 to 5 ms as a cone and 7 to 8 as a bulb; two bulbs miss 60 frames a second by themselves (21 ms). One cone is what there may be room for,
  at night, for something like a torch.
- Expected the other way round: the ceiling lamp, not the table's, is the one that suffers from being baked.
- **What it asks of the next slices.** A layer of the home is now 1.4 MB as pixels read it and 2.9 as `LightLayers` keeps it (whole
  floats): 16 layers are 46 MB, or 23 in half floats, so slice 2's packing is needed. Switching takes 13 ms of the processor, 26 at the worst;
  it held on the screen with nothing else to do, but beside physics it must be made cheaper or spread over threads. And a baked lamp's shadow is
  blurred, so slice 3's soft shadows carry more of the look.
- **The goal for a frame, set anew: 14 ms stays,** now for the whole frame. The dearest view so far, the living room by day, takes 9.4, which leaves 4.6 for 200 things and
  their shadows.

## What it must reach on the Redmi A4 5G

At 60% size with the sun's shadows, 200 things, ten of them moving:

| | Goal |
|---|---|
| A frame, everything in it | 14 ms or less, of the 16.7 there are at 60 a second. The home without loose things takes 9.4 by day, 7.1 by lamp light |
| Physics, a step | 2 ms or less |
| Switching a lamp | seen in the next frame, and no frame longer than 33 ms |
| The door swinging, 200 things there | no frame longer than 33 ms |
| 20 minutes | 58 frames a second or more in the last minute |

If the first cannot be reached, 30 frames a second is what is left to try, or shadows for fewer things; the numbers decide.

## Not in it

Fire and flicker, mirrors and shiny surfaces, water, cloth, people, textures, night, larger levels, and drawing this in the
engine. Light that a moved thing throws back (a red box carried to a white wall) is not there either: moved things take
light and give soft shadows, no more.

## Decisions

1. Box3D in the lab, built from the engine's local copy. **Proposed: yes.** The other way is to write a small stand-in, which
   would say nothing about what physics costs on the phone.
2. The aim. **Proposed: 60 frames a second at 60% size,** as measured so far; the other is 30 at a larger size.
3. The furniture. **Proposed: a plain living room and store room,** which suits a mystery, a horror game or a life sim alike.
   If the kind of game is known, its own things would be better.
