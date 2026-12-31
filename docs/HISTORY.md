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

## Icon and banner of your own
`FF2_ICON=square.png FF2_BANNER=wide.png` with `cia/make_cia.py` puts your own pictures on the icon and the top screen.
Do not release one made from the game's art.
