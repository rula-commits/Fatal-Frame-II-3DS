# Fatal Frame II on New Nintendo 3DS (unofficial)

A native port of the PlayStation 2 game *Fatal Frame II: Crimson Butterfly* to the New Nintendo 3DS.
It is a fan project, made for use with your own disc. **No game data is included, and none will be provided.**

**Status: early test version.** The opening forest, the way into the village, and the first house have been
played on a real console. Nobody has finished the game on it yet. Expect glitches and crashes, and save often.

## What works
- The game on the top screen, and the floor map or the settings on the bottom screen
- Sound, music, English voices, and the movies
- Saving and loading, at the lanterns or anywhere with SAVE on the bottom screen
- Optional Japanese voices with English subtitles, from your own Japanese disc
- Aiming the Camera Obscura by turning the console or dragging on the touch screen

## What you need
- A **New** Nintendo 3DS, 3DS XL, or 2DS XL with custom firmware. The older models are too slow and have too little memory.
- About 2.5 GB free on the SD card
- `IMG_BD.BIN` copied from your own **US** disc (SLUS-20766)
- `dspfirm.cdc`, for sound. The DSP1 homebrew app makes it on your own console.

## Install
1. Copy `IMG_BD.BIN` to a folder called `fatalframe2` in the root of the SD card.
2. Check that `3ds/dspfirm.cdc` is on the card. Without it the game is silent.
3. Download the `.cia` from the [Releases page](https://github.com/rula-commits/Fatal-Frame-II-3DS/releases), install it with FBI, and start "FF2 3DS" from the HOME Menu.

There is no Homebrew Launcher version (`.3dsx`): it gets too little memory. Please use the `.cia`.

For Japanese voices, put `IMG_BD.BIN` and `SLPS_253.03` from your own Japanese disc in `fatalframe2/japan/`,
then tap VOICES on the bottom screen. This needs another 2.5 GB or so.

## Controls
| Button | Action |
| --- | --- |
| Circle Pad or D-Pad | Walk |
| Y (hold) | Run |
| B | Confirm, take a photo |
| A | Raise or lower the camera |
| X | Menu, close the map |
| SELECT, START | Map, pause |
| Touch: CAMERA | Camera page: the original angles, behind Mio, or through her eyes; all three with zoom (also on the 3D slider), height, and dragging to look around |
| Camera page: FREEZE | Photo view: the game stops and the camera moves freely. Circle pad moves, C-stick or a drag looks, L and R go down and up, A saves the picture to `fatalframe2/photos`, B goes on. Works with the Camera Obscura raised |
| Touch: TITLE, QUIT | On the settings page. Tap twice: unsaved progress is lost |
| L, R, ZL, ZR, C-Stick | As on the PS2 |
| START + SELECT | Quit |

The bottom screen has switches for the picture width, texture sharpness, brightness, motion aiming, and voices.
WIDE on AUTO shows 800 columns where the console can keep up, and 400 where that makes the game smoother.

## Known problems
- Most of the game after the first house has not been tested on a console, including photos and ghost fights.
- The picture rate moves between 10 and 30 a second, depending on the place and the console's load. The game itself runs at its normal speed.
- Characters' cast shadows are not drawn.
- Rooms were made for fixed angles: from any other place some walls or ceilings can be missing or black.
- Only the US version's data is supported. European discs have not been tried.

## Reporting a problem
Send `fatalframe2/log.txt` (or `log_previous.txt`, if you have started the game again since) from the SD card, a photo of the screen, and what you did just before.
**Never attach game files.** That includes the `picture1.bin` files the game can save, which hold game textures. Requests for them will be deleted.

## Build it yourself
See [docs/BUILDING.md](docs/BUILDING.md). In short, on Ubuntu 24.04: `bash fetch.sh && bash build.sh`.

## Credits
- [FF2Vita](https://github.com/PKpro4/FF2Vita) by PKpro4, the PS Vita port this one is made from
- [MioPan](https://github.com/Mikompilation/MioPan) by the Mikompilation team, the decompilation under both
- [MikuPan-PSVita](https://github.com/Anezium/MikuPan-PSVita) by Anezium, used by FF2Vita
- [fatalframe-3ds](https://github.com/kairi99/fatalframe-3ds) by kairi99, the port of the first game, for the two-screen idea and the drawing on a second core
- [OpenSK-New3DS](https://github.com/ponuno/OpenSK-New3DS) by ponuno, for the `.cia` packing
- libctru, citro3d, and picasso by devkitPro and fincs; SDL 3; cglm; FFmpeg

Large parts of this port were written with Claude, an AI assistant, and tested by hand on a console.

## License
GNU Affero General Public License 3.0, like FF2Vita and MioPan: see [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md).

*Fatal Frame* and *Project Zero* belong to KOEI TECMO GAMES. This project is not made, approved, or supported by
KOEI TECMO, Nintendo, or Sony.
