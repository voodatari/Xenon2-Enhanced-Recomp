# Xenon 2 Megablast: Enhanced Recomp

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

![Two players at once: the first ship in its own colours, the second with a darker body and cyan accents](docs/images/two-ships.png)

A native Windows version of the Amiga game **Xenon 2 Megablast** (The Bitmap Brothers, 1989), made by static
recompilation, with **two real players at once**, the least input lag we could get, a new menu and the
Bomb the Bass *Megablast* soundtrack if you own it. It needs **your own copy of the Amiga disks** and a graphics
card with Vulkan 1.1. This repository contains no data of the game.

| | |
|:---:|:---:|
| ![Level 1, extended to 16:9](docs/images/gameplay.png) | ![The boss of level 1](docs/images/boss.png) |
| Level 1, with the scenery extended to 16:9 | The boss of level 1 |
| ![The shop](docs/images/shop.png) | ![The title sequence](docs/images/title.png) |
| The shop | The title sequence, with the own starfield |

![The options menu](docs/images/menu.png)

## Credit: where this comes from

This project **starts from [xenon2-recomp](https://github.com/RetroRejuvenation/xenon2-recomp)** by RetroRejuvenation
and its contributors (GPL-3.0-or-later): the machine model of a PAL Amiga 500 (copper, blitter, Paula, CIAs), the
importer for the disk formats, the way the game's code is located and patched, the research notes in `docs/re-notes`
and the replay corpus are theirs, and are used here under the same licence. Everything the game does is thanks to
that work. `docs/PROVENANCE.md` records, file by file, what in that code came from other projects.

What this version changes, and why:

- **No hiccups, no judder.** Scroll and ships advance by the same amount at every refresh of the monitor, with the
  presentation clock brought over from our port of *Gods* (see [No hiccups, no judder](#no-hiccups-no-judder)).
- **A smooth shop.** The original port interpolates gameplay only and shows the shop as the Amiga draws it, about 17
  pictures a second. Here its animations (the items, the shopkeeper, the cursor, the text) are blended at the
  monitor's refresh rate.
- **Less latency.** Input is read as late as possible and the picture is shown on the next refresh of the monitor
  (see [Latency](#latency)).
- **A better interface.** A new menu (keyboard, mouse and gamepad), profiles, a resolution selector, shaders,
  controls for two players, and a menu that opens where you left it.
- **Easier for the player.** First start is: pick your disks and wait. No installer, no tools to download; it works
  from RecompLauncher too. A second player, 16:9 scenery, smooth motion and the original soundtrack are one tick away.

## What it does

### Recompiled, not interpreted

The game's 68000 code is translated to C++ and compiled **on your computer, the first time you start it, in a few
seconds** (about 15 on the PC it was tested on, disks included). The program that then runs is native code: **there is no CPU interpreter** in it (the Musashi interpreter
of the original project is gone). The translator, a Zig compiler and an embedded Python come in the `compiler` folder;
nothing has to be installed. The translated code is made from your disks, stays in your data folder and is never
shared or published.

### Two real players at once

Choose "2 PLAYER GAME" and both ships fly together in the same level (option **Two players at once**, on in the
*Amiga Enhanced* profile). The second ship is drawn with a darker body and cyan accents, and so are its companions,
accessories and shots; its explosions keep the game's colours.

- Each player has their own energy, ships, score, money, weapons and shop (first player's shop, then the second's;
  what each buys goes to that player).
- A lost ship comes back at once, blinking and immune for two seconds, without a new world or banner, so the other
  player never stops. The game starts with "READY PLAYER 1 AND 2".
- Every carrier (the capsule that releases a power-up) has a twin 2 seconds later, 20 pixels lower, that belongs to
  the other player, so both can get one.
- Controls: first player, arrows and Z / X / Ctrl, or the first pad; second player, W A S D and Left Shift, or the
  second pad. Both sets of keys can be changed in the Controls tab.

How it is built: [`docs/re-notes/two-ships.md`](docs/re-notes/two-ships.md).

### No hiccups, no judder

With interpolation on, the game scrolls as one continuous movement: no frame repeated every now and then, no
speeding up and slowing down, no small jumps. The presentation clock comes from the routines we wrote for our native
port of **Gods** (also by the Bitmap Brothers). How it is done:

1. **The problem.** The Amiga draws to a 50 Hz PAL rhythm and your monitor refreshes at 60, 120 or 144 Hz. Show the
   last finished frame at each refresh and some frames stay on screen longer than others: that is judder. Pace the
   game with the sound card instead and you get the other half, because audio devices ask for samples in bursts: the
   scroll speeds up and slows down.
2. **The monitor is measured.** The program times the real vertical syncs and takes the median interval, so it knows
   the true refresh period (a "60 Hz" screen is rarely 60.000) and when the next picture will actually be seen.
3. **One virtual clock, locked to that.** It advances in exact multiples of the measured period and leans only slowly
   (5 % of the error) towards the system clock. A thread that wakes up 2 ms late does not move the picture 2 ms.
4. **That clock drives both things at once:** how many frames of the game are emulated, and which instant of the game
   is drawn. The time shown is a straight line, so every refresh moves the picture by the same amount.
5. **The picture is drawn for that exact instant.** Scroll, sprites, stars, beams and the pieces of big objects are
   placed between two steps of the game, with sub-pixel positions. The game's logic is untouched and runs at its own
   speed.
6. **Sound follows, it does not lead.** The audio queue is kept at its target by bending the speed by at most 0.2 %,
   which nobody can see or hear, instead of letting the sound card decide when a frame runs.
7. **A real stall is not "caught up".** If the system freezes for more than six refreshes (a window drag, a disk hitch),
   the clock starts again from there; there is no burst of fast-forward afterwards.

With **Low input latency** on (the default), the display itself clocks the emulation on the same measured grid: for
each refresh the game is run up to the moment that picture will be seen, reading the stick just before.

### Latency

Everything that costs input lag can be switched, and a first run starts with the choices that cost least (they are
not part of the profiles, so changing profile never changes them):

- **Low input latency**: the input is synchronised with the display and the ship's response is shown on the very next
  refresh.
- **Frame delay** (automatic): waits before reading the stick, adapting to the time a refresh takes to render and to
  missed refreshes.
- **Late joystick reading**: the game waits first and reads the stick last, up to 40 ms sooner.
- **One frame in flight** on the GPU, and a small audio buffer (20 ms, adjustable).
- **Interpolated motion** at the monitor's refresh rate (the game's logic keeps its own PAL speed), so movement is
  smooth at 60, 120 or 144 Hz.

### The Megablast soundtrack

If you own the Bomb the Bass *Megablast* recording, add it (in RecompLauncher it is the **Extra** of the game page;
otherwise drop the MP3 on the window while the menu is open, or use `--prepare --soundtrack=FILE`). The program
**recognises it by itself**: it compares the file with a reference of two energy envelopes (`music/ost.ref`, not the
music), finds how much the recording is shifted, and copies it as it is or cuts it to line up with the loop points in
`music/ost.txt`. Anything that is not that recording is refused with a message, and setup goes on without it.

The **Soundtrack** option is *Automatic* by default: the Amiga music, with the intro at its own speed, until the MP3
is added; from then on the MP3, and the first part of the intro runs a little faster (`music/introspeed.txt`) so
that its logos meet the music. Choosing *Amiga* by hand keeps the Amiga music for good. `music/ost2.mp3` (the shop and
title tune, made for this project) is included.

### And also

- **Profiles**: *Amiga Enhanced* (two players, interpolation, 16:9, font gradient, pixel-grid zoom, soundtrack, richer
  effects), *Amiga Original* (as the Amiga did it) and *Custom*. The profile you leave is the one that opens next time.
- **Video**: 16:9 extension of the scenery (repeat or mirror edges), fullscreen **resolution selector** (16:9 modes at
  60 Hz), eight output shaders (scanlines, CRT variants), smooth font gradient with more colours, zoom of the logos
  exact on the original pixel grid, an **own starfield** for the menus and banners that follows that grid, and the
  shop's animations blended at the monitor's rate.
- **Sound**: 16 effect voices, positional sound, room reverb, "protect music" (the tune keeps its voices), Amiga output
  filters, separate volumes.
- **Gameplay options**: autofire, original ship inertia, extra credits, a god mode, **infinite money** and a choice of
  **starting level** (cheats, off by default).
- **Gamepads** with button mapping and an image of the pad; keys can be reassigned.
- **Disk formats**: ADF, IPF, DMS, ZIP, LHA, flux images (SCP, KryoFlux, HFE) and several single-disk releases. The
  importer also reads the **CDTV release**; this program plays the disk version, the CDTV code is kept for later.

## Bugs found along the way

- **In Xenon 2 itself (1989):** selling or replacing a weapon leaves a pointer to the game's "draw nothing" routine
  where a link to another record used to be, and the weapon clean-up then writes a zero over that routine. It could
  break the game while loading the next level. Fixed here.
- **In xenon2-recomp, the port we started from** (all three in its interpolation): the background stars stepped
  backwards a little at every step, the body of the wide beams was not interpolated and jumped 32 pixels at a time, and
  the tiles of the level 4 wall cannons slid and jumped back. Fixed here.

Causes, addresses and fixes: [`docs/bugs-found.md`](docs/bugs-found.md).

## How to play

1. Get `Xenon2` from [RecompLauncher](https://recomplauncher.com) or from a release of this repository, and unzip it.
2. Run `Xenon2.exe`, pick disk 1 (or a complete archive, and disk 2 if it is a separate image) and, if you have it, the
   *Megablast* MP3. Wait while the game is translated and compiled.
3. Play. The intro runs first; fire skips it.

Menu: F1, Escape or Start. Game: F7 / F8 volume, F9 pause, F10 quit, F11 fullscreen, F12 restart.
Options are saved in `options.json` in the data folder (`%APPDATA%\VooD\Xenon2-Astra`, or the folder RecompLauncher
gives it).

## RecompLauncher

`recomplauncher.json` describes the inputs (two disks and the optional soundtrack), the preparation step
(`Xenon2.exe --prepare`), the settings that appear on the game's page, the saves and the exit codes. The data folder is
whatever `RECOMPLAUNCHER_DATA` says. Without the launcher the program works exactly as before, with its own picker.

## Building

The dependencies (Zig, SDL3 and an embeddable Python) go in `../deps`, or in the folder that the environment variable
`X2_DEPS` names. Then:

    python tools/build.py

The program and its tools are written to `./build`. `--program-only` builds just `Xenon2.exe`.

The style of the C and C++ code is in `.clang-format`.

## Tests

`tests/replays` holds input scripts that play the game through its code paths; `tests/run_replays.py` runs them and
compares the picture and audio hashes (`.hashes`) with the ones recorded. They need your own disks, so they are not part
of any automatic check. See `tests/replays/README.md`.

## Documentation

| | |
|---|---|
| [`docs/re-notes/`](docs/re-notes/README.md) | Notes on the game (disk layout, code, sound, timing) and on how this program reproduces it |
| [`docs/re-notes/two-ships.md`](docs/re-notes/two-ships.md) | How the second player is made |
| [`docs/PROVENANCE.md`](docs/PROVENANCE.md) | What the code came from, file by file |
| [`docs/bugs-found.md`](docs/bugs-found.md) | Bugs of the original game and of the original port, with their causes |
| [`CHANGELOG.md`](CHANGELOG.md) | What changed |
| [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md) | Components and licences |

## Legal

No game data is in this repository, the program or its releases: no disks, code, graphics or music of Xenon 2 Megablast,
and no code translated from it. It works only from disk images you own, and translates them on your computer for your
own use; do not share what it generates. The icon is the first player's ship, taken from the game's own graphics.
Xenon 2 Megablast belongs to its authors and publishers; this project is not affiliated with them.

Free software under the **GNU General Public License, version 3 or later** ([`LICENSE`](LICENSE)). Third-party
components keep their own licences.
