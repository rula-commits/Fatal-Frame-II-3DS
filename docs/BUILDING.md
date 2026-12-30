# Building

Tested from an empty folder on Ubuntu 24.04 (2026-12-29). It takes a few minutes and about 3 GB.

    sudo apt install git curl make cmake python3 python3-pil fonts-dejavu-core gcc g++ \
         gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib
    bash fetch.sh          # once: downloads the sources at fixed versions, applies the patch
    JOBS=4 bash build.sh   # makes out/fatalframe2.cia, and a .3dsx for testing only

The compiler is arm-none-eabi-gcc 13.2.1. Other versions have not been tried.

- After a change in `port/` or `game/`, run `build.sh` again: it compiles only what changed.
- Changed a header? Delete `obj/game2` and `obj/game2_lto` first.
- To save changes made in `game/`: `git -C game add -N . && git -C game diff > patches/ff2vita-3ds.patch`
- The program code must stay under 3 MB, so menus and SDL are compiled for size.
- Shaders are in `port/shaders/`, and their assembled form in `port/*_shbin.h` (made with picasso d522455). After changing one, run `bash port/make_shaders.sh /path/to/picasso`: the build does not do it by itself.
- `PACKV=-DPACK_VERIFY bash build.sh` makes a build that checks every moving shape and writes the result to `log.txt`.

[HISTORY.md](HISTORY.md) says what each test version changed. `tools/sim/` holds the author's helpers for the Azahar
emulator and its profiler. They are not needed to build.
