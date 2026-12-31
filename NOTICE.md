# Notices

This port is a changed version of **FF2Vita v1.0** (PKpro4, AGPL-3.0, commit a8ecefd), itself a changed version of
**MioPan** (the Mikompilation team, AGPL-3.0). The changes were made in December 2026: `patches/ff2vita-3ds.patch`
holds the changes to its files, and `port/` holds the new ones. The whole is under the AGPL-3.0 (`LICENSE`).

| Part | From | License |
| --- | --- | --- |
| `port/map_3ds.cpp` | after MioPan's minimap (d376e0d) | AGPL-3.0 |
| `port/renderqueue_3ds.c` | citro3d, altered | zlib (`licenses/citro3d.txt`) |
| `port/crt0_3ds.s`, `port/3ds_hi.ld` | devkitarm-crtls, altered | MPL-2.0, https://mozilla.org/MPL/2.0/ |
| `newlib/`, `inc/` | newlib and libsysbase (devkitPro), partly altered | their own, stated in the files |
| `gen/` | libctru's console font | zlib |
| shadows in `port/gfx_3ds.cpp`, `port/shaders/shadow.v.pica` | written after CitroGX's method (EstebanPdN), its book and source | MIT (`licenses/CitroGX.txt`) |
| `port/fonts/`, `port/panel_font.h` | IM Fell English SC (Igino Marini), Alegreya (Juan Pablo del Peral) | SIL OFL 1.1 (`licenses/OFL-*.txt`) |
| `cia/` | parts follow OpenSK-New3DS | MIT (`licenses/OpenSK-New3DS.txt`) |

Built into the released programs: libctru (zlib), citro3d (zlib), SDL 3 (zlib), cglm (MIT), newlib (BSD-style),
and FFmpeg's MPEG-2 decoder, tag n7.1 (LGPL-2.1 or later, `licenses/FFmpeg-LGPL-2.1.txt`). `fetch.sh` names the exact
version of each, and `port/build_ffmpeg.sh` holds the FFmpeg settings, so anyone can rebuild or replace them.

The icon and banner are plain lettering in DejaVu Serif. No pictures, sounds, or text files from the game are here.
