# Fatal Frame II on New Nintendo 3DS (unofficial)

A native port of the PlayStation 2 game *Fatal Frame II: Crimson Butterfly* to the New Nintendo 3DS.
It is a fan project, made for use with your own disc. **No game data is included, and none will be provided.**

**Status: early test version.** The game has been played on a real console from the start into chapter 2, with a
ghost fight. Nobody has finished it on a console yet. Expect glitches and crashes, and save often.
The newest build, test 65, has run in an emulator but not on a console yet. Test 64, the same but for one option that is gone, has run on a console for six and a half minutes, in one hall and on the path outdoors where the game begins. Tests 62 and 63 do not start on a console. Test 60, one step earlier, ran for four minutes in the same hall.

## What works
- The game on the top screen, and a drawn menu with the floor map on the bottom screen
- Shadows of Mio and Mayu (new)
- Sound, music, English voices, and the movies
- Saving and loading, at the lanterns or anywhere with Save the Game on the bottom screen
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
then choose Voices under Options on the bottom screen. This needs another 2.5 GB or so.

## Controls
| Button | Action |
| --- | --- |
| Circle Pad | Walk, also with the Camera Obscura raised |
| D-Pad | Walk; aim with the Camera Obscura raised |
| C-Stick, tilting the console, dragging on the touch screen | Aim the Camera Obscura |
| Y (hold) | Run |
| B | Confirm, take a photo |
| A | Raise or lower the camera |
| X | Menu, close the map |
| SELECT, START | Map, pause |
| Touch: Map | The floor map, where the game has one |
| Touch: Camera | The original angles, behind Mio, or through her eyes; all three with zoom (also on the 3D slider), height, and dragging to look around |
| Camera, Freeze | Photo view: the game stops and the camera moves freely. Circle pad moves, C-stick or a drag looks, L and R go down and up, A saves the picture to `fatalframe2/photos`, B goes on. Works with the Camera Obscura raised |
| Touch: Options | Picture width, textures, shadows, brightness, tilting to aim, voices |
| Touch: Game | Save, controls, report a glitch, speed test, title screen, quit |
| L, R, ZL, ZR | As on the PS2 |
| START + SELECT | Quit |

Picture on Auto shows 800 columns where the console can keep up, and 400 where that makes the game smoother. It tries the other width to find out, so a change of scene or of a setting can take it a second or two.

## Known problems
- Chapter 3 and later have not been played on a console.
- In some rooms a black rectangle stands where a door should be. The cause is not known; it was not seen again in test 43.
- The picture rate moves between 10 and 30 a second. A heavy hall with candles runs at 29 to 30 with shadows on, at 400 columns (test 61 on a console). At 800 it does not hold 30 there, so Auto goes to 400 after some three seconds. Outdoors, the test 41 and 42 logs show 16 to 30, slowest in the largest view. The game itself runs at its normal speed.
- Furniture casts no shadows. If the game stops while the first shadows are drawn, the next start leaves them off.
- Test 41 stopped once while a ghost had hold of the player. A likely cause is fixed, but not proven. If the picture stops for more than ten seconds, hold START+SELECT to leave, and send `stuck.txt` and `log.txt` from the `fatalframe2` folder.
- Rooms were made for fixed angles: from any other place some walls or ceilings can be missing or black.
- Only the US version's data is supported. European discs have not been tried.

## Reporting a problem
Send `fatalframe2/log.txt` (or `log_previous.txt`, if you have started the game again since) from the SD card, a photo of the screen, and what you did just before.
For something wrong on the screen, stand in front of it, tap Game, then Report a Glitch, and send `report_001.txt` too. It holds no game data.
**Never attach game files.** That includes the `picture1.bin` files the game can save, which hold game textures. Requests for them will be deleted.

## Build it yourself
See [docs/BUILDING.md](docs/BUILDING.md). In short, on Ubuntu 24.04: `bash fetch.sh && bash build.sh`.

## Credits
- [FF2Vita](https://github.com/PKpro4/FF2Vita) by PKpro4, the PS Vita port this one is made from
- [MioPan](https://github.com/Mikompilation/MioPan) by the Mikompilation team, the decompilation under both
- [MikuPan-PSVita](https://github.com/Anezium/MikuPan-PSVita) by Anezium, used by FF2Vita
- [fatalframe-3ds](https://github.com/kairi99/fatalframe-3ds) by kairi99, the port of the first game, for the two-screen idea and the drawing on a second core
- [CitroGX](https://github.com/EstebanPdN/CitroGX) by EstebanPdN, for the way shadows are drawn, and the software PICA200 used to test them
- The menu's letters: IM Fell English SC by Igino Marini, and Alegreya by Juan Pablo del Peral
- [OpenSK-New3DS](https://github.com/ponuno/OpenSK-New3DS) by ponuno, for the `.cia` packing
- libctru, citro3d, and picasso by devkitPro and fincs; SDL 3; cglm; FFmpeg

Large parts of this port were written with Claude, an AI assistant, and tested by hand on a console.

## License
GNU Affero General Public License 3.0, like FF2Vita and MioPan: see [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md).

*Fatal Frame* and *Project Zero* belong to KOEI TECMO GAMES. This project is not made, approved, or supported by
KOEI TECMO, Nintendo, or Sony.
