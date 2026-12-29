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
