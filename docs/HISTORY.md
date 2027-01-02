# What each test version changed

Since test 12 the drawing runs on the New 3DS's third core: `port/draw_core_3ds.c`
(command queue and thread), `port/linlock_3ds.c` (locks libctru's graphics memory),
and the record/run split in `port/gfx_3ds.cpp`.
Test 13 adds `port/stream_3ds.h`: character meshes are written once, straight into
the frame's vertex memory, from `miopan_graph3d.cpp`.
Test 14 skips work nothing on screen needs: shape animation on undrawn steps (mime.c),
torch flames and particles, which are not drawn yet (effect_torch.c, effect_oth.c),
and tree posing on undrawn steps (MapObjReg.c).
Test 15 makes less repeated character math (motion.c, gfx_3ds.cpp), lets a room
shape free textures when graphics memory runs out (renderer_3ds.cpp), logs
whether a thread runs on the fourth core, and adds the `.cia` build.

Test 16 adds a wide picture switch (bottom screen): the top screen is shown 800
columns wide instead of 400 (`present_3ds.c`, `gfx_3ds.cpp`, `main_3ds.cpp`). It is
off at start. The Azahar emulator does not emulate wide mode.

Test 17 writes the log from its own thread and no longer lets one slow picture
halve the rate (ChooseBeat in `main_3ds.cpp`), keeps room colours between pictures
(DrawSeedUnit in `miopan_graph3d.cpp`), and times single shapes in one picture of
sixteen only (`stubs_3ds.cpp`).

Test 18 packs moving shapes on the drawing core (PackMesh and the two fences in
`miopan_graph3d.cpp`). `PACKV=-DPACK_VERIFY bash build.sh`, after touching that file,
makes a build that checks every shape against the game core's own copy.

The released builds since test 18 are `obj/ff2_lto.elf`: run `bash build_lto.sh` after `build_port.sh`,
and give that file to pack3dsx.py or make_cia.py.

Test 19 keeps textures whole with mipmaps when there is memory (GfxTexCreate and BindTex
in `gfx_3ds.cpp`, .cia only), starts wide, and stops the vblank thread on quitting
(MioPan_VblankShutdown in `libgraph.cpp`).

Test 20: textures use one mip level at a time, never past the quarter-size one;
SHARP has three settings (off, on, max). Textures of rooms left behind are
released (KeepBoundTextures, PortKeepBegin). Copies of the PS2 screen and movie
pages are not sampled as textures. Brightening ends in a curve that keeps white
from clipping. `jump.txt` ("event N", "chapter N", or "list") drives MioPan's
event browser for testing. The W fix in sceVu0ScaleVectorXYZ is MioPan 9a6a893
(github.com/Mikompilation/MioPan, AGPL-3.0).

Test 21: the floor map on the bottom screen (port/map_3ds.cpp, after MioPan's
minimap, d376e0d, AGPL-3.0). Saving: this C++ library cannot list or remove
folders, so port/dirlist_3ds.cpp does both. Bent vertices are blended a list at
a time and written straight to where they are packed from. `jump.txt` also takes
"mc" (a save-file round trip) and "save" (the save point's menu).

Test 22: sound, through SDL's 3DS driver. It needs sdmc:/3ds/dspfirm.cdc from
your own console. The voice mixer runs on the fourth core. The sky's clouds and
horizon strip are drawn. Matrix, hit-test, and sorting helpers are shorter.
`audio_to_file.txt` beside the log records the sound to audio.raw instead.

Test 23 plays the movies and can speak Japanese. `port/build_ffmpeg.sh` builds
FFmpeg's MPEG-2 decoder (tag n7.1, LGPL-2.1 or later, github.com/FFmpeg/FFmpeg) before
`build.sh`; it decodes at half size on the drawing core, and the console's Y2R converter
makes the texture (`port/movie_3ds.cpp`). The film follows its own sound. With the
player's own copy of the Japanese disc's IMG_BD.BIN and SLPS_253.03 in
`fatalframe2/japan/`, voices and cutscenes are read straight from there (`OpenDirect()` in
`io/miopan_undub.cpp`) and the English captions are timed to them. The code must stay
under 3 MB, so menus and SDL are built for size.

Test 24 draws 3D shapes one-sided (`PORT_CULL` in `port/gfx_3ds.cpp`), as the PS2's vector
unit did, keeps the mist from picture to picture, and aims the Camera Obscura by turning
the console or dragging on the touch screen (`VitaMotionRead` and `VitaTouchDragTake` in
`port/main_3ds.cpp`).

Test 25 adds copies of the screen, which photos, the pause background, and room fades
need. `GfxShotLive` copies the picture being drawn with the graphics chip, `GfxShotLast`
makes a still of the newest finished picture, and `CaptureGsBlock`, `CaptureScreen`,
`ReadbackScreen`, and `DrawCapturedScreen` in `port/renderer_3ds.cpp` choose between them.
Define `SHOT_TEST` or `READ_TEST` at the top of that file to check them.

Test 26 saves main-core time: lights kept between pieces of a room (BuildFragmentLightState),
room lookups kept for a step (RegDat.c), box tests by centre and size (gra3dBoundingBox.c),
map motions skipped on undrawn steps (MapAnim.c), shorter bone blending (motion.c), and a
drawing core that looks again before it sleeps (draw_core_3ds.c).

Test 27 draws what had been left out: torch flames, candles, particles, and world billboards
(ClipTriangles, VitaDrawParticles, and VitaDrawFlames in `port/renderer_3ds.cpp`), and the pieces
that bend the scene behind them, now with depth. See-through dots of leaves no longer hide what is
drawn after them (ApplyAlphaTest in `port/gfx_3ds.cpp`). AUTO picks the picture width (ChooseWidth in
`port/main_3ds.cpp`). Either core packs a moving shape, whichever is free first (PackSlotRun in
`miopan_graph3d.cpp`).

Test 28 mends the camera and menu buttons: they ask how hard a button is pressed, and the
function answering that was replaced with `--wrap`, which link-time building skips, so the answer
was always nought. `sdk/libpad.cpp` now answers directly, for the sticks too. Film grain of type 8
no longer smears into vertical lines: its position starts far below nought, and ARM turns a
negative float into unsigned 0 where the PS2 wraps (SubDither4 in effect_scr.c). Holding the big
number for a second saves two pictures with all their shapes and textures (GfxSavePicture in
`port/gfx_3ds.cpp`), the second with nothing left out as off the screen. Those files hold game
data: never publish them. The log says why the camera or menu was refused.

Test 29 adds SAVE on the bottom screen (PortSaveHere in `port/map_3ds.cpp`): it opens the game's
own save menu, and refuses in a ghost fight, with the camera up, or while an event runs. Photos
now show the scene: the photo step sets no camera, and ours was forgotten between pictures
(GfxResumeCamera), and the grey wash round a developed photo no longer covers it (DispPhotoFrame1).
The page that carries one picture into the next (0x3aa0) is copied before the scene is
brightened. It used to come from the finished picture, so with every step the brightness grew
into a pale haze, and only pure black pieces stayed dark.

Test 30 fixes the film grain. The game draws it with the blend (screen - grain) * amount +
screen, which brightens a little; ours had no case for that and mixed the grain in instead, so
every scene came out darker and flatter. Now the amount multiplies the screen (Multiplies() in
`port/gfx_3ds.cpp`); the small amount the PS2 also takes off is left out. Saved pictures of a
hallway with a black door frame, redrawn on a PC, show the frame is there and simply unlit: no
shape is missing. 
Test 31 lit the surfaces no lamp reaches: they are lit with exactly nothing (the first house has
its lamp on the floor, so the tops of crates get none), and our brightness setting multiplies, so it
lifted everything but those. From the third setting on every surface gets a little light
(PortFillLight). It also blamed the black door frames and a missing wall on the original game. That
was wrong: see test 32.

Photos: the PS2 shows a developed photo twice as bright, and ours was brightened already
(PortPhotoScale). Passive ghosts are drawn at 18 of 128 and a photo leaves out the ripple round
them, so photos looked empty. In photos they now get the opacity the game gives a ghost it
points out (EnemyDrawOne in enemy.c). This one is a change from the PS2.

## Test 32: the walls round doorways, hidden ghosts, and obstacles on the map
The second model of a room's file is called `shadow_s`, and early on we left it out as "shadows are
not drawn yet" (MapDrawShadowOne in MapDraw.c). It holds real things that also cast shadows: door
frames, the wall over sliding doors, a cabinet, a hanging cloth. Without them you looked through a
doorway's frame into black. They are drawn again; the cast shadows themselves still are not.

The game asks the graphics chip whether a ghost's head is hidden. Ours always answered "in sight",
so the camera reacted to the Door Woman, and scored a photo, through the wall of the next room. The
answer now comes from the depth picture (GfxPointHidden in `port/gfx_3ds.cpp`). Passive ghosts are
drawn at three times the PS2's opacity in the viewfinder (EnemyDrawOne in enemy.c), a change from
the PS2.

The map on the bottom screen is twice as large and shows what stands in Mio's way, from the
rectangles the game checks her steps against (Collect in `port/map_3ds.cpp`), for rooms she has been
in since the game started.

## Tests 34 and 35: half mist on everything
(Test 33 blamed the game's own mist for pale rooms and thinned it. That was wrong and is undone.)

The console showed rooms under a pale haze with a few black pieces near Mio's head, and the
simulator did not. A saved picture of the place asked for no mist at all on any surface. Both mesh
shaders wrote the mist's texture coordinate twice: a filler of 0.5, then the value. The PICA200
keeps the first write to an output and drops the later one (3dbrew, Shader Instruction Set), so
almost everything had half mist. Emulators keep the last. The black pieces were the only ones
right. Now each output component is written once.

Test 34 was meant to have this, but the assembled shaders (`port/*_shbin.h`) had not been made
again, so it did not. `port/make_shaders.sh` makes them and stops on a component written twice.

Test 35 on the console: the haze is gone.

## Test 36: TITLE and QUIT on the bottom screen
Beside the number on the settings page. The first tap asks, a second within five seconds does it.
TITLE goes the way of the game's own reset buttons (CheckSoftReset in main.c) and waits while the
game has that locked. QUIT is START+SELECT.

## Test 37: the camera page
MioPan has a camera behind Mio and one at her eyes, off by default. The bottom screen now has a page
for them (`port/main_3ds.cpp`, "the camera page"): three view buttons, a zoom of 0.75 to 3 times by
the angle of view, a pad to look round with, and a button that brings the view behind her or level.
The choice is kept in `camera.txt`. Zoom on the original angles, and a frozen photo view, are next.

## Test 38: height, the 3D slider, and leaving safely
The camera page has a height slider (450 down to 700 up, stopped by floor and ceiling), and the 3D
slider zooms from 1 to 3 times while it is moved.

A crash was reported on leaving. libctru's way out (`__libctru_exit`) unmaps the heap before the
process ends, and its GSP thread, woken by every refresh of the screen, has its stack there. We now
wait for the chip, end the services, tell the HOME Menu, and end the process with nothing unmapped.
Threads that did not stop in time are no longer freed. The log of the session before is kept as
`log_previous.txt`.

## Test 39: the original angles zoom, turn, and rise
`OriginalCameraCtrl` (third_person_camera.c) runs after the game has placed its own camera, and
`ThirdPersonCameraRestore` takes the change off before the game's camera runs again. Events, doors,
and the raised Camera Obscura are left alone.

- **Zoom and height** keep Mio at the place in the picture the angle gave her. Both stay across cuts.
- **Turn:** up to 70 degrees across and 35 up or down, given up when the game cuts (the camera moved
  over 250 units or turned over 14 degrees in one step).
- **Where a turn stops:** the game's cameras stand inside or behind walls that are drawn from the
  other side only, so an ordinary ray hits those first. `MioPan_ScenerySeen` counts drawn sides only.
  A turn stops before a wall nearer than 900 units, or where there is no wall at all.
- **Emulator:** Azahar shows only the left half of the 800-wide picture. Turn WIDE off to judge a view.

## Test 40: the photo view
`StoryFrozenStep` (ingame.c) replaces the whole step of `one_Story_Normal` while the view is on: only
the effects and the drawing run, without the display, with sounds and streams paused as in the menu.
The camera (`FrozenCamera*`, third_person_camera.c) starts from the one that was up, which is put
back at the end. It goes through walls, up to 4000 units from Mio.

It also works with the Camera Obscura raised, since some ghosts show only then. The whole touch
screen aims at that moment, so only FREEZE on the camera page is let through; open the page first.

`SavePhoto` (main_3ds.cpp) writes the newest finished picture as a BMP: 640x480 when the wide picture
is on (each line twice), else 320x240.

## Test 41: a drawn menu, shadows, a glitch note, and a demo
Played before it, on a console: test 40, from the start into chapter 2, with a ghost fight.

- **Menu:** `port/panel_3ds.cpp` draws the bottom screen as old paper with four tabs. It knows nothing of the
  console, so `tools/panel_test` draws the same pages on a PC. Buttons act when the finger is lifted. The picture
  settings are kept in `picture.txt`. TITLE and QUIT ask in a box.
- **Shadows:** the game always worked out a light, a camera, and the pieces for each character's shadow; the
  port left at once (MhCtlDrawShadow). The renderer's half follows CitroGX, chapter 25: the outline into a 128x128 map in the
  chip's memory, then the room's pieces it can reach once more, only where the depth is equal
  ("shadows" in `port/gfx_3ds.cpp`, `port/shaders/shadow.v.pica`). Two changes from the PS2: furniture casts none
  (every object against every piece is too much here), and Mio has one also where she carries the light herself.
- **Trial:** the shadows had not run with the game when this was built. `shadows_first_try.txt` lies on the
  card until 300 are drawn; a start that finds it turns them off.
- **Bench:** `tools/pica_test` runs `gfx_3ds.cpp` and citro3d on CitroGX's software PICA200. It found two faults in the
  new code that the console would have shown: lights overwritten after a shadow (characters drawn solid black), and the map
  read while it was still being drawn to.
- **Glitch note:** Game page, REPORT. One picture's rooms, doors, and things as words in `report_001.txt`: drawn, left out, how
  bright, and where on the screen. Held a second it saves the whole picture too (`pictureN.bin`: game data, not to be shared).
- **Unlit surfaces:** now a little light at brightness 1 and 2 as well (PortFillLight).
- **App number:** 0x0FF23 for every build from now on, with or without an icon of your own, so that one replaces
  the other. Tests up to 40 with the plain icon were 0x0FF22 and stay on the console beside it until deleted.
- **Demo:** `demo.txt` (see `docs/demo.txt`) works the menu by itself, for a video.

Open: a black rectangle where a door should be, at the end of a corridor. As flat and dark in the photo as the bars beside the
picture, so probably nothing is drawn there. Wrong guesses ruled out by reading: the light's camera left behind by the shadow pass
(the pass was off), a mirrored placement (doors have none), and the shape cache.

## Test 42: a freeze during a ghost's grab
Played before it, on a console: test 41, 7 min 41 s, shadows on. Just after a ghost took hold for the third time everything stopped but
the sound: no more steps, no more lines in the log.

- **Found by reading, not proven to be this freeze:** the shadow's map got a size worked out from the character's box, and
  `g3dLogi2` never comes back for a box over about 8,500 units or an endless one (`CalcShadowHeight` in `gra3dShadow.c`). The size was
  written over straight after, so it is now left out. Until test 41 none of this ran.
- **Guards:** no shadow from a box, light, or matrix that is not finite or is far too big (`PortShadowSane`, `Fits`). The graphics chip
  stops for good on such a number. The log says "shadow left out" when it happens.
- **Watchdog:** no step for ten seconds writes `stuck.txt`: what the game, the drawing core, and the chip were at. From then on
  START+SELECT, held half a second, leaves the game.
- **Measured in that log:** at 400 columns with shadows, 17.8 to 20.1 ms of chip time and 29.9 pictures a second in steady places. At
  800 columns with shadows the chip needed 33 to 38 ms where AUTO gave the width up.

## Test 43: walking with the camera raised, and the filament back
- **Sticks:** with the Camera Obscura raised the circle pad walks, at the game's own pace, and the C-stick aims. The PS2 game has it the
  other way round. The game's own setting for this (Options, from the title) now changes nothing.
- **The filament went missing with shadows on.** The shadow pass sets a 256x256 clipping window, and the call that puts the old one
  back had been left out with the rest of the PS2's shadow picture. Whatever the game drew later in the step was cut off outside the top left.
  The item messages too: in a test 42 log one waited unseen for 24 seconds, which looked like a freeze.
- **Banner:** with `FF2_ICON` set and no `FF2_BANNER`, the top screen's picture is made from the icon's.

## Test 44: a steady menu
Played before it, on a console: test 43. The player reported that all worked, but for some flicker on the bottom screen, and that no
black rectangle was seen. Nothing was changed on purpose for the rectangle, so it is not counted as cured.

- **Flicker on the bottom screen:** the menu was drawn straight onto the picture on show, paper first and writing after, each time
  the speed figure changed. It is now drawn out of sight, and only the columns that differ are copied over.

## Test 45: saving a photo
A film of the demo on a console (test 43 or 44, its log not seen) shows the game stopped for the last ten seconds, from the moment Save Photo
was let go. The log came later (see test 46): the photo was saved, after 17.8 seconds.

- **Saving is a thread of its own** now, in pieces of 32 KB, and the log names each step. The game goes on meanwhile.
- **The demo** walked the photo view's camera through a wall in a narrow passage. It now goes a short way, straight on.

## Test 46: cheaper shadows, quicker photos
From the log of test 44: a photo of 921,600 bytes took 17.8 seconds. The C library hands its 1 KB buffer to the card each time it is full, and each
time costs about 20 ms. With a 64 KB buffer that is 15 times instead of 900.

- **Shadows:** each piece of a room is split once into groups of 16 triangles with a box round each (`Groups` in `port/gfx_3ds.cpp`), and only
  groups the shadow can fall into are drawn again. On the bench: 848 of 4,168 triangles, and not one dot of the picture different. A character
  less than eleven lines tall casts none. The log now counts the triangles. Not measured on a console yet.
- **Doors:** every few seconds one picture is looked through for doors near her and on the screen of which nothing is drawn, or without
  light. The log then has a line that begins with LOOK. This is for the black rectangle.
- **Demo:** the shadows are shown from behind her, with the camera raised.

## Test 47: shadows as dark as on the PS2
Found by running test 46 in the Azahar emulator with a small part of the game's data, which its owner collected on the console.

- **Shadows were half as dark as they should be,** and could hardly be seen. The game's figure is an alpha of the PS2's graphics chip, where 128
  is all of it: `_CalcColor` halves a full light to 127 for that reason. The code taken over divided it by 255. In the first house: 0.25 before, 0.49 now.
- Seen in the emulator: the shadows lie under the feet, where the overhead light puts them; the menu, the demo, and saving a photo work.

## Test 48: fewer draws
One picture of the slow hall in the first house was taken apart in the emulator: 569 draws and 32,780 corner points, the very numbers of the test 44
console log (49.9 ms of chip time at 800, 14.5 pictures a second). Three quarters of the points are the two sisters, not the room. 310 of the draws
followed one with nothing changed in between. CitroGX (chapter 10) puts a draw at up to 58 microseconds, whatever is in it.

- **Joined draws** (`GFX_JOIN`): shapes are written one behind the other, so a draw that follows with the same state only raises the number of
  indices in the command before it (`Joins` in `port/gfx_3ds.cpp`). Nothing is put in another order. Outlines for the shadows are joined too.
- **Unseen parts** (`GFX_CULL`): the groups of 16 triangles of test 46 are asked for the picture as well. In that hall few are out of sight.
- **Short lighting** (`GFX_LIGHT`, `mesh_quick.v.pica`): the three far lamps are worked out side by side, 19 steps instead of 39, and near lamps
  without a colour are passed over one by one.
- **Speed Test** on the Game page tries each by itself for three seconds, at 800 and at 400, and writes the figures to `speed.txt` and `log.txt`.
- **In the emulator, that hall with shadows:** 605 draws before, 302 joined; the drawing core 24.1 ms before and 20.8 joined. Leaving out unseen
  parts alone made it 25.8, for 323 triangles of 24,586. The game core needs 38.6 ms for a step with a picture (33.5 without shadows), over the
  33.4 that 30 pictures allow, so it holds this hall at 15 whatever the chip does. The chip's gain is not measured: the emulator cannot.
- `build_port.sh` stops at an error now. It went on before, and an old file was linked.
- The bench draws a room in pieces, two figures, all kinds of lamps, and a shadow in every one of the ways, and no dot of the picture differs.

## Test 49: less work for the game core
The emulator was made to note, some 27,000 times a second, which function was running. In the slow hall of test 48:

- **Shadow receivers:** a quicker path was there, written for the Vita, and switched off (`g_vitaOpt7`). It passes over room blocks out of the shadow's
  reach before anything is worked out for them. The same 22 pieces and 409 triangles are darkened as before.
- **Boxes against planes** (`Sides` in `port/renderer_3ds.cpp`): from the middle and half the size, with the planes kept while the shape's place is
  the same, instead of eight corners each time.
- **Lamps:** their numbers are taken over once, and again only when the game has written them (`port_lights_count`).
- **Points of moving shapes** are written by the drawing core more often. The game core used to wait for them at the end of every model, and mostly
  did them itself. Now it waits only before a face, cloth, or texture place of the same model is changed (`PortPackFenceWrite`), and at the end of the picture.
- **Textures sent again** are compared by every fourth line from 4 KB on (it was 32 KB). The menu asks for the Japanese disc once a second.
- **Checked** by running old and new side by side in the hall: 800,000 answers about boxes and lamps, and 145,000 shapes, none different.
- **In the emulator, standing in that hall with shadows:** the game core 38.6 ms before and 30.8 now, and 29.9 pictures a second instead of 15.
  In other views of the same place it was between 14 and 29. Not measured on a console, where memory is slower.

## Test 50: what the console said about tests 48 and 49
The speed test of test 49 on a console, standing in the slow hall (chip time a picture, at 15 pictures a second):

| | 800 columns | 400 columns |
| --- | --- | --- |
| as in test 47 | 39.7 | 25.1 |
| joined draws | 39.2 | |
| short lighting | 39.1 | |
| both, and unseen parts left out | 39.0 | 23.9 |
| the same without shadows | 33.9 | 12.1 (at 26 pictures a second) |

- **Joining draws was not worth what was hoped.** Half the draws are gone, for half a millisecond: a draw costs the chip little here. The
  drawing core saves about one millisecond.
- **Leaving out unseen parts** cost the drawing core 1.5 ms and saved the chip nothing. It is off now.
- **The game core** needs 31.5 ms at 400 columns. The rule for going to 30 pictures asked
  for 31.4. It asks for 32.4 now.
- **The speed test** now leaves out parts of the picture one at a time, at an even 15 pictures a second, to find what makes 800 columns dear.

## Icon and banner of your own
`FF2_ICON=square.png` (and `FF2_BANNER=wide.png`, if the top screen is to have a picture of its own) with `cia/make_cia.py` puts your own pictures on the icon and the top screen.
Do not release one made from the game's art.

## Test 51: "the file unpacks wrong" (issue 1)
A player in chapter 2 was stopped by this screen on going back through a gate. It is not the game's: it is a check of this port, from its
first tests, that looks for damaged motion data.

- The check notes where every big file was unpacked. The note stayed when another file was loaded over that memory. Files under 256 KB
  leave no note of their own, so a small one could be measured by a big one that was no longer there, and be called damaged.
- A small test program with the old and the new check shows it: the old one stops with this message on good data, the new one goes on.
  Both still repair data that is truly damaged.
- Now a load takes away the notes of the memory it goes to. Data that is whole by its own lengths is never called damaged. An empty list
  of motions is no damage either.
- The player's own case has not been repeated here: the files of that place were not at hand.

## Test 52: the game core gets help
Test 50 on a console, in the slow hall at 400 columns: the chip needs 22 ms, the drawing core 22, the game core 31 on average and up to 48,
of 33.4. It changed between 15 and 18 pictures. So this test is about the game core. (Times below are from an emulator with the graphics
chip left out; "before" is the same build with the new work switched off.)

- **One late picture every second was the menu's.** A page of the bottom screen took the game core about 35 ms, and a page with a number
  that changes every second was drawn every second. All drawing there has its own thread now, on the fourth core, and a page is only drawn
  for what it shows. The slowest picture in the hall went from 66 ms to 34.
- **The fourth core shapes the bodies** (`port/shape_core_3ds.c`), beside the sound. The bones are copied when the job is sent. Packing the
  shapes for the chip is done by whichever of the drawing core and the fourth core is free, and by the game core only when it would wait.
- **Waiting threads sleep** (`port/semwait_3ds.c`). SDL's timed wait looked again and again; the sound stream's threads took the game core's
  time that way.
- The game core in the hall at 400 columns: 30.0 ms before, 26.8 now.
- **Auto** judged 400 columns by the time the processor needs at 800, and so stayed at 800. It allows for the difference now.
- Checked on a full tour: 375,000 shapes packed again and compared, none different; 330,000 lists of points unchanged between sending and
  shaping.
- What the graphics chip does with this can only be seen on a console: at 800 columns the hall needs 39 ms of it, so 30 pictures are for 400.

## Test 53: Auto tries 400 columns
Test 52 on a console, in the slow hall, on Auto: 30 pictures without shadows, 15 with them. The chip took 57 ms there, at 800 columns.

- Auto worked out what 400 columns would cost as 62 of a hundred of what 800 does. From 57 ms that is too much for 30 pictures, so it
  stayed. But 400 had taken 22 to 24 ms there in the log of test 50: the two do not go together like that.
- Now it tries: when the processors could keep up, it goes to 400 for about 30 pictures and measures. A quicker rhythm: it stays. None: it
  goes back, and waits three times as long before the next try. The way back to 800 uses the difference it found.
- Tested in an emulator with made-up times for the chip: 57 and 22 ms, 57 and 50 ms.
- `cia/make_cia.py`: a banner picture of your own (FF2_BANNER) may be upright; its panel then stands on end.

## Test 54: one picture left out, not half of them
Test 53 on a console, in the slow hall with shadows: Auto went to 400 columns and the chip took 26 ms, but it was 15 pictures still, and
15 to 18 with 400 chosen by hand. 30 without shadows.

An emulator with its processor at 80% and a chip made to take 25 ms does the same: 16 pictures, and six changes of rhythm in ten seconds.
So this could be tried without a console:

- **The rhythm went from 30 straight to 15** when a picture took the game core 33.5 ms, of 33.4 there are. Now it stays at a picture every
  step up to a quarter over that, and leaves one out whenever the game is half a step late. The game keeps its speed.
- **The chip waited for the screen**: it began a picture only when the one before had been shown. One finished picture may wait now while
  the next is written (four buffers, not three). The slowest picture went from 68 ms to 42.

| processor | test 53 | test 54 |
| --- | --- | --- |
| 80% | 16 | 28 |
| 75% | 15 | 26 |

## Test 55: Auto expects the worst of 800
Test 54 on a console, in the slow hall with shadows: 28.1 pictures on Auto, 27.4 at 400 (test 53: 15 to 18). Without shadows, on Auto, it
fell to 15.

- **Without shadows** Auto went from 400 to 800 to use the time won, found 800 too much there, and took seconds at 15 to go back. 800 has
  taken from 1.65 to 2.8 times what 400 did. Now the worst of that is expected until it is known for the place, and a try that fails ends
  after some eight pictures.
- **A try that had failed in one place made the next one wait**, once for more than twelve seconds at 15. What was found is forgotten now
  when a setting changes or the chip's time says that it is another scene.
- **The line to the screen counts by number**, not by adding one: a picture given up after a stall no longer upsets it. No fault was seen
  from this; it was found while looking for another. The log says when a picture waited a quarter second.
- Tested in the slowed emulator with made-up chip times (57 and 25 ms with shadows, 34 and 13 without): 28 with, 29.9 without, 2 seconds
  or less after switching. Also with the screen standing still for 0.4 s now and then, and with lost signals from the chip.
- Found on the way: the title's Load Game page takes the game core some 260 ms a step in the emulator. It sends all its pictures again
  several times a step and reads the save folder each time. It was so before too (test 52). Not changed yet.

## Test 56: quick menus, and time won in the rooms
All measured in an emulator.

- **The title's Load Game page** made 3.8 steps a second and makes 28 now. It sends all its pictures five times a step, and every block of
  graphics memory was asked each time whether it was as before. Now each page of 8 KB keeps the number of the change that last touched it,
  and a picture sent again is known by that. The item, memo, radio and loading pages send theirs the same way.
- **The save folder** was read from the card in every step of that page. The list is kept until something is written there.
- **In the hall with the candles** the same shortcut saves the game core 2 ms a picture, and the colours of the rooms half a millisecond
  more: a quarter of them is looked at in each picture, another quarter each time. 26.5 ms before, 24.0 now. With the processor at 80%
  and a made-up chip time of 25 ms: 29.6 to 29.9 pictures a second with shadows, where test 54 had 28.
- Checked: 140,000 pictures sent again and 5,000 looked up on a full tour, none taken for the same by mistake; folders and files made, written over
  and deleted, and every list compared with a fresh one. Saving through the game's own page could not be tried in the emulator: some of
  its files are missing from the copy used there.

## Test 57: what do textures cost?
Nothing in the game's picture is changed. Before trying ETC1, a smaller format for textures, the speed test now says how much it could save.

- **The speed test draws the rooms without their solid textures,** the ones ETC1 could take, at 800 and at 400, twice each, in turn with
  the whole picture. The difference in the chip's time is more than ETC1 can save, since ETC1 still has to be read.
- It also tries no textures at all, no shadows, no people, and no rooms. It takes about a minute. Results of several places are kept one
  after another in `speed.txt`, each with the room's number.
- Without textures as many shapes are joined as with them. In test 50 they were not, which made "no textures" look 0.5 ms dearer.
- **A correction.** An earlier README said that the test 44 log showed large outdoor places at 15. That log only has the hall with the
  candles. Outdoors, in the logs of tests 41 and 42, it was 16 to 30, slowest in the largest view.

**Result on a console, hall with the candles, shadows on.** ETC1 could save at most 1.0 ms of 33.4 at 800 and 0.5 of 17.6 at 400, so it is
not used. A converter exists (`port/etc1_3ds.cpp`, tried by `tools/etc1_test`), but no build has it. Other places were not measured.

- At 800 the chip took 33.4 ms with shadows and 17.0 without (measured once). In test 50 it was 38.9 and 33.8. Not explained yet.
- At 400 one and the same picture took the chip 17.6 ms at every second step and 24.5 at every step. Perhaps the processor's cores and the
  chip get in each other's way at the memory; not proven.
- 27.7 pictures a second at 400 with shadows, as in test 54 (27.4): what tests 55 and 56 won in the emulator does not show in this rate.

## Test 58: what do shadows cost?
Nothing in the game's picture is changed; the speed test has other parts. It takes about a minute and a half.

- **The two halves of a shadow one by one:** the outline not drawn into the map, the shadow not laid on the room, and laid but not painted.
- **The same picture at every second, every third, and every step,** and for how much of the chip's time the game's core worked too. If the
  chip is quicker while the processor rests, they are in each other's way at the memory.
- The whole picture and the one without shadows three times at 800, as their times varied from test to test.
- Tried in the emulator's hall, all nineteen parts. It has no real chip times.

**Result on a console, hall with the candles.** Nearly all of it is laying the shadow on the room. Chip time at every second step:

| | 800 | 400 |
| --- | --- | --- |
| everything (three times at 800) | 34.5, 34.4, 33.4 | 18.0 |
| no shadows (three times at 800) | 17.0, 16.9, 16.8 | 9.3 |
| outlines not drawn into the map | 33.7 | 17.8 |
| laid, but not painted | 29.4 | not tried |
| not laid | 16.9 | 9.8 |

- The chip and the processor do slow each other down: the same picture at 400 took 18.0 ms with 2.8 of it beside the game core, and 25.1 with
  24.8 of it beside.
- 28.9 pictures a second at 400 with shadows, 29.9 without.

## Test 59: lighter shadows
- **A shadow is laid only where it can fall.** The pieces of floor and wall under it were drawn again whole: in the hall 117,000 dots at 800,
  of which the shadow's own square is 20,000. The chip took time for all of them, even with painting shut off. Now each triangle is cut to
  that square first, on the drawing core (about 1 ms more there in the emulator).
- A cut piece's depth is not the same to the last bit, so it is brought a little nearer, and the stencil lets each dot be darkened once.
- **The picture is the same.** On the bench 17 of 576,000 numbers differ, by 2 at most. In the emulator's hall, with the game standing still,
  shadows on or off changes 314 dots, the old way or the new 17, no more than the candle does.
- The speed test compares both ways, and tries the old one without reading the outline or the edge, to find why each dot was so dear.
- It starts "rate free" from the quickest rhythm. Before, it could wait through the whole trial (17 pictures a second in test 58).

**On a console test 59 stopped in step 8 of its speed test** (data abort on core 2, in `C3D_TexBind`): "edge not read" gave texture unit 1 no
texture, and citro3d looks into what it is given for every unit but 0. The emulator let the read pass. Playing does not get there.

**What it measured before that,** hall with the candles at 800, every second step, twice each: everything 17.3 and 17.2 ms, shadows the old way
34.1 and 33.0, no shadows 17.1 and 17.0. So shadows cost the chip 0.2 ms where they cost 16.5. That is more than the smaller area alone explains.
Without reading the outline the old way took 33.3, so reading it was not the reason. AUTO stayed at 800 in the five seconds before the test;
in tests 57 and 58 it had gone to 400 within two. 400 columns and the free rate were not reached.

## Test 60: the speed test finishes
- That step is gone; nothing else in the picture changed since test 59.
- `speed.txt` is written after every step, so that a stop does not take the results with it.

**Result on a console, hall with the candles, every second step:** shadows take the chip 0.2 ms at 800 (the old way 17.1) and 0.4 at 400
(the old way 8.6). At 400 with shadows the hall runs at 29.8 pictures a second (28.9 in test 58).

**But AUTO got stuck at 800 with 15.6.** The chip takes 17.3 ms there at every second step, which leaves room for every step; at every step
it then took more than 31, and after some four pictures the rhythm went back, six times in ten seconds. AUTO saw only the 17.3 and never
tried 400.

## Test 61: a steadier AUTO
- **A quicker rhythm that does not last counts.** After two in a row at 800, AUTO tries 400, and stays there until the scene changes.
- In the emulator, with a made-up chip that is slower at every step: test 60 gave 15.5 with six changes in ten seconds, as the console did,
  and this one 29.4 with none. It settled some three seconds after a scene became heavy, and went back to 800 when it became light.
- **The speed test measures at every step, whatever it costs,** to find what makes the chip so slow beside a busy processor at 800. What ETC1
  could save was measured at every second step only (test 57); this time it is asked at every step.
- The log says why each change of rhythm was made, and how long the copy to the screen's memory took.
- On the console, in the candle hall: AUTO went to 400 some three seconds after the hall appeared, and held 29.6 to 29.8 pictures a second.
- At every step at 800 the chip takes 35.5 ms and the game core 38.6 (32.6 at 400), 25.5 pictures a second. Without the rooms 17.6 and 32.8, and 30.0.
  Without any texture 32.3 and 37.4, and 26.4; ETC1 in rooms could save 1.6 at most. So it is the rooms' dots, not their textures.

## Test 62: the nearest walls first
- **Why:** at 800 the rooms take half the chip's time (test 61). One picture of the candle hall, counted dot by dot on a PC: room shapes cover
  each dot 2.35 times, 1.63 of them painted, for the game draws its rooms in no order.
- **Options, Hidden walls: Skip.** At 800 columns the solid pieces of a room wait until something else is drawn. Then they go nearest first, one set of lamps
  after another, roughly by distance and then by texture; see-through pieces follow in their old order. 1.15 layers are painted then.
- **The chip's early depth test** is on for the solid pieces. A dot turned down by the ordinary depth test costs 85% of a painted one (CitroGX,
  chapter 8); the early one drops it before its texture is read. CitroGX keeps it off and we had never used it. Emulators do not imitate it, so
  how it behaves at 800 columns is only seen on a console. It is off until chosen.
- The same walls in the emulator: no dot differs by more than 7 of 255 with the game frozen (the left half of an 800 picture), and from three more
  angles at 400 only what moves does.
- It costs the drawing core 1 to 2 ms, which at 400 columns took 1.5 pictures a second in the emulator. So it is for 800 only.
- Comparing the lamps with memcmp() cost 2 ms by itself: it goes byte by byte here.

## Test 63: no silent stops, a better report, and a millisecond
- **Why:** a player's game stopped in chapter 4, in a heavy room, with the filament lit blue for a ghost (issue 1). That place could not be
  played here, so the cause is not known. Reading the code for anything that stops the game without a word found four kinds, and each now writes
  "GAME ERROR" to the log and goes on:
  - the game's own checks (events, doors, ghosts) ended in an empty endless loop (`PrintAssertReal`);
  - 248 checks in the 3D code left with exit() in the middle of a step, with the other threads at work (`g3ddbgAssert`);
  - a ghost's script that never asks to wait kept the game for good (`EneAlgCtrl`, `EneBlinkCtrl`): it waits a step after 5,000 orders;
  - 42 loops that bring an angle back into range never end on an infinite one (`PortAngle`).
- **stuck.txt lists the game's calls** now, read off its stack. `tools/where.py` with the same build's `ff2_lto.elf` names them. Tried on a build made to
  hang: it named the function.
- **Ghosts' grabs with shadows:** ghosts cast none, so only Mio's body and a lamp can go wrong. 6,000 shadows from wild boxes and lamps, endless and broken
  numbers among them, in an emulator: no stop, and not one unusable number of 7.5 million sent to the chip. The cutting code has a guard more.
- **The game core: 1.0 ms less a step** in the hall (23.6 to 22.6 in the emulator). The tables for meshes and textures divided to find a box, and this
  processor has no division (`port/fastmap_3ds.h`); and a record with a shared pointer was copied for every piece of a room.
- **The build stops when a file does not compile.** Before, the last good copy of that file went in without a word.

## Test 64: the app starts again
- **Tests 62 and 63 died as they started on a console.** The game clears its PS2 memory from 0x400000 on, and the code with its tables had grown 8 and
  12 KB past that address. Those pages are write-protected on a console; an emulator lets the write pass. Tests 59 to 61 ended exactly there.
- **The linker now refuses such a program** (`port/3ds_hi.ld`). It looked at the code only before, not at the tables after it.
- **SDL is built with SDL_LEAN_AND_MEAN:** its ways to copy pictures, used by nothing here, took most of the 220 KB won. 208 KB are free now.
- Otherwise the same as test 63.
- **On a console it starts,** and ran for nearly four minutes in the candle hall. No "GAME ERROR". AUTO went to 400 in three seconds and held 29.4 to 29.9.
- **The chip's early depth test leaves holes:** black blocks a few dots wide all over the picture, most where two pieces meet. It seems to keep one depth for a
  whole block, so the second piece in it is turned down. And it won nothing: at every step at 800 the chip took 35.9 ms with it, without it, and sorted only.
  At 400 sorting saved the chip 1.0 ms and cost the drawing core 2.8. So hidden dots are not what makes 800 slow here.
- **The millisecond of test 63 did not show on a console:** the game core needs 32.7 ms at 400 at every step, and 32.6 in test 61.
- **The first outdoor place measured** (test 64, 2 min 40 s): the path at the start of a new game, area 65, room file ry13. At 400 columns 29.9 pictures a
  second standing still, chip 23.1 ms, and 27.8 to 28.6 while walking, chip 26 to 27. At every step at 800 the chip takes 41.6 ms: 23.3 pictures.
  AUTO went to 400 about a second and a half after the place appeared. No "GAME ERROR".
- **ETC1 would win nothing there:** without the rooms' solid textures the chip took 42.6 ms, and 41.6 with them. Most textures of that place are see-through,
  25 solid and 45 not. In the hall it was 1.6 to 2.9 of 36. So it is not built.
- Skipping hidden walls won nothing there at 800 either (41.6 and 41.6). At 400 it took the chip from 23.6 to 19.7, with the holes, and the rate stayed at 30.

## Test 65: Hidden walls out again
- The option, the sorting, and the early depth test are gone. The guards of test 63 stay.
- The Speed Test is shorter: half a minute, at every step at 800 and 400, with what ETC1 in rooms could save at most. For rooms not measured yet.
- **Random play in the emulator** (eight runs, about 35 minutes; a script walks, searches, aims, takes photos and changes the options). The game data there has
  gaps, so only the hall, its stairs and the corridor above could be played, without a hostile ghost. Every stop or error found came from a file missing there.
- **Found by it, not changed yet:** a music or voice file that cannot be read stops the game for good. Its header is then empty, and `StreamStart`
  (`iop_stream.c`) asks for memory of size 0 again and again. A damaged IMG_BD.BIN would do this; the 18 stereo music headers looked at are all the same size, so good data should not.
