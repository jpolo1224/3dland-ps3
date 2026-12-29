# Super Mario 3D Land for PlayStation 3

**[Join our Discord](https://discord.gg/RJD3N5F3x9)** for help, news and feedback.

Super Mario 3D Land as a PS3 game: one picture in 16:9 on the television, a 60 FPS mode, HD textures and two players on one console.

This is a native port based on [3DNewLand](https://github.com/gminustwo/3DNewLand), the PC version. You need your own copy of the game. Nothing from it is in this repository.

## What you need

- A PlayStation 3 that can run homebrew, or [ARMSX3](https://github.com/ARMSX2/ARMSX3) on Android.
- Your own Super Mario 3D Land, **US version, revision 1**, as a decrypted `.3ds` or `.cci` file.

## Setting it up

1. Install `3dland.pkg`.
2. Copy your game file to a USB drive. Any folder will do.
3. Plug the drive in and start the game. It finds the file and copies it to the console, once.

In ARMSX3 the USB drive is the folder `config/dev_usb000` in ARMSX3's own folder.

## HD textures

The game reads texture packs made for the 3DS emulators, as they come: a `.zip` with pictures named `tex1_...png`.

1. Make a folder named `3dland` on the USB drive and put the `.zip` in it.
2. Start the game and say yes when it asks.

Pictures are converted for the PS3 while you play and kept for the next time, so new ones show up after a moment the first time. A 1080p version of a pack is the best fit.

## Controls

| PS3 | Game |
| --- | --- |
| Left stick, D-pad | Move |
| Cross, Circle | Jump, and OK and back in menus |
| Square, Triangle | Dash |
| L1, L2, R1, R2 | Crouch |
| Right stick | Turn the camera |
| Select | In a course: the stocked item. On a world map: the list of courses |
| Start | Pause |
| Select + Start | Options |

In the list of courses, L1 and R1 change the world, the stick picks a course and Cross goes there. When you choose a file, Left goes to its notebook, to copy or erase it.

The buttons can be changed in the options, along with the resolution (720p or 1080p, with 720p the best choice on a PS3), 30 or 60 frames a second, 16:9 or 4:3, anti-aliasing, the camera, the colours, where the pieces of the HUD go, vibration and cheats. 3DS mode shows both screens.

## Two players

Turn on **Two players** in the options and connect a second controller. From the next course on, Mario and Luigi play together. Whoever is hit or left behind floats after the other and jumps to come back.

## Building it

The game's code is translated and linked on your own computer from your own copy, and never leaves it. GitHub compiles only the code in this repository.

- `tools/translate.sh` translates the game's code, `tools/check.sh` compares the result with the original
- `tools/ci.sh` fetches our own code from GitHub and links both
- `tools/pkg.sh` makes the package

The translator (`tools/arm2ppc.py`), the kernel and services (`ps3/src/kernel.c`, `services.c`, `fs.c`, `gsp.c`, `dsp.c`) and the graphics (`gpu.c`, `vp.c`, `fp.c`, `tex.c`) are kept apart from what is about this game alone (`single.c`, `buttons.c`, `mods.c`), as a base for other 3DS games.

## Thank you

To gminustwo and everyone behind 3DNewLand, whose runtime, findings and tools this is built on, to the Citra and Azahar teams, and to the PS3 homebrew community behind PSL1GHT.

License: GPL-3.0 (see `LICENSE`; other parts in `ps3/licenses`). This is a free fan project, not affiliated with or endorsed by Nintendo or Sony.
