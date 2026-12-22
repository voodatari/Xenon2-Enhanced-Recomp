# Xenon 2 Megablast: Enhanced Recomp

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

<p align="center"><img src="docs/images/hero.webp" alt="Two players at once in levels 3 and 4, at 60 fps, in 16:9 with the enemies whole across the old edge of the screen, and the scenery going on behind the status panel"></p>

A native Windows version of the Amiga game **Xenon 2 Megablast** (The Bitmap Brothers, 1989), made by static
recompilation, with **two real players at once**, very low input lag, a new menu and the Bomb the Bass *Megablast*
soundtrack if you own it, [recognised and synchronised with the game by itself](#megablast-recognised-and-in-sync).
It needs **your own copy of the Amiga disks** and a graphics card with Vulkan 1.1. This repository contains no data of
the game.

<p align="center"><img src="docs/images/menu.png" alt="The options menu"></p>

## Megablast, recognised and in sync

Give the program your MP3 of *Megablast*, the Bomb the Bass track, and it does the rest:

- **It recognises the song**, whatever the file is called, by comparing its audio with a reference (which is not the
  music). A file that is not that recording is refused.
- **It lines the song up.** If your copy starts a little earlier or later, it measures the difference and trims or pads
  the start, so that every point below falls in its place.
- **It times the intro to it.** The song starts with the intro, and the first part of the intro runs a little faster so
  that the Xenon 2 logo and the two side logos appear with the music.
- **It loops the song where it should.** In the levels the music comes in at 0:22 and, on reaching 3:35, goes back to
  0:22 without a break, for as long as the level lasts.

There is nothing to edit or configure. In RecompLauncher, add the MP3 as the **Extra** of the game page; without the
launcher, drop it on the window while the menu is open. The MP3 is not included. File names and how to change the loop
points: [Music](#music).

## The original and this version

Each clip is the same scene, captured with this program: as the Amiga draws it, and with the enhancements on. They are
animated WebP at 60 fps, in real time (the text fade is shown at half speed).

### Smooth motion

The game draws about 17 pictures a second, so on the Amiga the scroll, the enemies and the shots advance in jumps.
Interpolated, everything moves at every refresh of a 60 Hz screen.

<p align="center"><img src="docs/images/compare-motion.webp" alt="Level 2 side by side: on the left the scroll and the enemies move in jumps, on the right they move at 60 fps"></p>

### 16:9, with nothing cut off

On a 16:9 screen the original leaves a black bar on each side. Here the scenery fills them, and the enemies fly across
them whole: look at the edges.

<p align="center"><img src="docs/images/compare-widescreen.webp" alt="Level 3, above with black bars at the sides and below in 16:9, with scenery and enemies over the new side areas"></p>

### Two players at once

On the Amiga, two players take turns. Here they fly together.

<p align="center"><img src="docs/images/compare-two-players.webp" alt="Level 1 side by side: on the left one ship while the second player waits, on the right both ships flying and shooting"></p>

### Credits and stars

The logo and the text zoom continuously instead of in sixteen steps, and the menus get a denser starfield of their own.

<p align="center"><img src="docs/images/compare-title.webp" alt="The credits side by side: on the left the zooms advance in steps over a few dots, on the right they are smooth over a starfield with depth and streaks"></p>

### Letters with more colours

The game's font shades its letters from top to bottom with a handful of colours, in visible bands. Here the same
gradient has a colour for every line.

<p align="center"><img src="docs/images/compare-letters.png" alt="The same letters enlarged: on the Amiga the colour changes in bands, here it changes smoothly"></p>

### Texts that fade

In the menus and the credits the Amiga makes lines of text appear and disappear from one picture to the next. With
**Fade texts** they take a third of a second.

<p align="center"><img src="docs/images/compare-fade.webp" alt="The main menu side by side at half speed: on the left the text appears and disappears at once, on the right it fades in and out"></p>

### Levels that fade in and out

The Amiga cuts from a level to the shop or to the loading screen at once, and brings a level in with a very short fade.
With **Fade levels in and out** the level comes up from black in half a second and goes dark in a little under half
a second when it is left.

### The scroll goes on behind the score

At the bottom the Amiga keeps eight black lines for the status panel. With **Scroll behind the status panel** the level
and the sprites go on moving behind its empty parts, a little darker so the figures stay easy to read, or at full
brightness with **Semi-transparent status panel** unticked.

<p align="center"><img src="docs/images/compare-panel.png" alt="The bottom of a level, above with the status panel on black and below with the level going on behind it"></p>

## Bugs of the original game, fixed

Found in the 1989 code while working on this version. Causes and addresses: [`docs/bugs-found.md`](docs/bugs-found.md).

- **Selling or replacing a weapon damages the game's own code.** The weapon clean-up writes a zero over the game's
  "draw nothing" routine (`$3130`), where the record of the sold weapon used to hold a link. It could break the game
  while loading the next level. Fixed: those two writes are skipped.
- **A line of the credits shows twice** for three frames as it starts to shrink: its first smaller step is drawn over
  the full-size line without clearing it. Fixed with the smooth zoom.
- **The back of an enemy shows over the rock beside its hole.** In level 4 the enemies that come out of the holes in
  the walls are longer than the piece of wall the game draws in front of them, so their tail appears over the rock, on
  the far side of the hole. Here the enemy is not drawn beyond the hole, so it seems to come out of it. In the clip
  (half speed), look at the orange pixels to the right of the red wings on the Amiga.

<p align="center"><img src="docs/images/compare-hole.webp" alt="An enemy coming out of a hole in the wall of level 4, enlarged and at half speed: on the Amiga its tail shows over the rock beside the hole, here it does not"></p>

Not a bug: at the top of the last guardian's scene the background and the stars go on scrolling while the foreground
has stopped. The guardian's own code does it on purpose, so it is left as in the original.

## Compared with xenon2-recomp 0.3.0

[xenon2-recomp](https://github.com/RetroRejuvenation/xenon2-recomp) is the port this project starts from (see
[Credit](#credit-where-this-comes-from)). Both were measured on the same PC (RTX 4060, 3840 x 2160 at 60 Hz), with
interpolation and 16:9 on and a screen capture of every refresh.

**Smoothness.** In level 1, with no input, the scroll should move by the same amount at every refresh. In 0.3.0, 8 %
of the pictures repeat the one before and 17 % move by the wrong amount, a stutter several times a second. Here none
does, in 1800 refreshes:

<p align="center"><img src="docs/images/pacing.png" alt="Chart of how far the scroll moves at each refresh over six seconds: xenon2-recomp 0.3.0 jumps between 0 and 0.37 pixels, Enhanced Recomp stays at 0.32"></p>

**Latency.** From the key going down to the first picture with the ship moved, measured on screen: **127 to 138 ms**
in 0.3.0 and **37 to 40 ms** here (medians; see [Latency](#latency)).

**Wide beams.** In 0.3.0 the body of a wide beam is not interpolated: it jumps 32 pixels at a time and comes away
from its two ends. Level 5, at half speed, 0.3.0 above:

<p align="center"><img src="docs/images/compare-upstream-beams.webp" alt="Level 5 at half speed with the wide beams: above, in xenon2-recomp 0.3.0, the body of the beam jumps and separates from its ends; below it moves with them"></p>

| | xenon2-recomp 0.3.0 | This version |
|---|---|---|
| Pictures repeated or moved by the wrong amount (level 1) | 8 % and 17 % | none |
| Key to ship on screen | 127-138 ms | 37-40 ms |
| Body of the wide beams | jumps 32 px at a time | moves with its ends |
| Background stars\* | step back a little at every step of the game | move forward only |
| Level 4 wall cannons\* | their tiles slide out with the sprite and jump back | stay in the wall |
| Enemies turning round on a ledge | jump as they turn | turn in place |
| Sprites in the 16:9 area | cut at the edge of the old 320-pixel screen | whole across it |
| Shop | as the Amiga draws it, about 17 pictures a second | doors and shutters interpolated |
| Two players | in turns | at once |
| Status panel | on black | optionally with the level behind it |
| *Megablast* MP3 | through an asset pack made by hand | recognised, lined up and looped by itself |
| Game code | Musashi interpreter (translated only in a build made with `X2_RECOMP`) | translated and compiled on your PC, no interpreter |

\* Found in upstream commit `187f799`, the one this project started from, and not checked again in 0.3.0. The rest
was seen in 0.3.0.

0.3.0 also has things this version does not: it plays the CDTV release, takes asset packs (graphics, sound, music),
widens the picture up to 32:9 and has an HD status panel.

## Credit: where this comes from

This project **starts from [xenon2-recomp](https://github.com/RetroRejuvenation/xenon2-recomp)** by RetroRejuvenation
and its contributors (GPL-3.0-or-later): the machine model of a PAL Amiga 500 (copper, blitter, Paula, CIAs), the
importer for the disk formats, the way the game's code is located and patched, the research notes in `docs/re-notes`
and the replay corpus are theirs, and are used here under the same licence. Everything the game does is thanks to
that work. `docs/PROVENANCE.md` records, file by file, what in that code came from other projects.

What this version changes, and why:

- **No hiccups, no judder.** Scroll and ships advance by the same amount at every refresh of the monitor, with the
  presentation clock of a native port of *Gods* (see [No hiccups, no judder](#no-hiccups-no-judder)).
- **A smooth shop.** The original port interpolates gameplay only and shows the shop as the Amiga draws it, about 17
  pictures a second, with the doors jumping 4 pixels at a time. Here the shopkeeper's doors and the shutters of the
  item cells are interpolated along their path, like the ships in gameplay. What has no path (the face, the items'
  animations, the text) changes when the game changes it.
- **16:9 with nothing cut off.** When the picture is extended to fill a 16:9 screen, enemies and shots are drawn over
  the new side areas too: they fly in and out across them instead of being cut at the edge of the original 320-pixel
  screen, as in the original port.
- **Circles are circles.** The picture is always shown with square pixels (a 1:1 pixel aspect ratio), the only one that
  keeps the game's circles round instead of turning them into ovals. It is never stretched to fit the screen.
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
nothing has to be installed. The translated code is made from your disks, stays in the `recompdata` folder and is never
shared or published.

### Two real players at once

Choose "2 PLAYER GAME" and both ships fly together in the same level (option **Two players at once**, on in the
*Amiga Enhanced* profile). The second ship is drawn with a darker body and cyan accents, and so are its companions,
accessories and missiles; its bullets and explosions keep the game's colours.

- Each player has their own energy, ships, score, money, weapons and shop (first player's shop, then the second's;
  what each buys goes to that player, and each can only sell their own weapons).
- A lost ship comes back at once, blinking and immune for two seconds, without a new world or banner, so the other
  player never stops. The game starts with "READY PLAYER 1 AND 2".
- **With two players the items come out twice. It is on purpose.** The game hands out its power-ups for one ship, so
  every carrier (the capsule that releases a power-up) has a twin 2 seconds later, 20 pixels lower, that belongs to the
  other player. You will see each capsule and its item twice: one is for each of you.
- Controls: first player, arrows and Z / X / Ctrl, or the first pad; second player, W A S D and Left Shift, or the
  second pad. Both sets of keys can be changed in the Controls tab.

How it is built: [`docs/re-notes/two-ships.md`](docs/re-notes/two-ships.md).

### No hiccups, no judder

With interpolation on, the game scrolls as one continuous movement: no frame repeated every now and then, no
speeding up and slowing down, no small jumps. The presentation clock comes from the routines of a native port of
**Gods** (also by the Bitmap Brothers). How it is done:

1. **The problem.** The Amiga draws to a 50 Hz PAL rhythm and your monitor refreshes at 60, 120 or 144 Hz. Show the
   last finished frame at each refresh and some frames stay on screen longer than others: that is judder. Pace the
   game with the sound card instead and you get the other half, because audio devices ask for samples in bursts: the
   scroll speeds up and slows down.
2. **Each picture waits for the monitor.** The program waits for the display's real vertical blank before it prepares
   the next picture (with low input latency on, the default), so every refresh gets one new picture: none repeated, none
   skipped. A timer is not enough for this, however good: it drifts against the screen (a "60 Hz" screen is rarely
   60.000) and every time it does, a picture is shown twice.
3. **One virtual clock, locked to those blanks.** It advances by the refresh period measured from them and leans only
   slowly (5 % of the error) towards each new one. A thread that wakes up 2 ms late does not move the picture 2 ms.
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
- **One frame in flight** on the GPU, and a small audio buffer (adjustable).
- **Interpolated motion** at the monitor's refresh rate (the game's logic keeps its own PAL speed), so movement is
  smooth at 60, 120 or 144 Hz.
- **Keep the GPU clock up**: extra work for the GPU after each picture, so its power saving does not lower the clock
  until a picture misses its refresh (NVIDIA cards lower it until they are about half busy). It uses a little more
  power, and backs off by itself on a GPU that has no time to spare.

Measured on screen with a 4K monitor at 60 Hz, fullscreen: keys sent to the game and every refresh captured, from the
key going down to the first picture with the ship moved. Each line changes one setting of a configuration with low
input latency on, automatic frame delay, late joystick reading off and a 45 ms audio buffer (medians of about 70
presses):

| Setting | Key to ship | Notes |
|---|---|---|
| **That configuration** | **37-40 ms** | no refresh missed, no sound dropout |
| Late joystick reading on | 39 ms | no gain with low input latency on |
| Frame delay off | 39 ms | a longer tail (mean 49 ms) |
| Fixed frame delay of 4 ms | 36 ms | misses a few refreshes |
| Fixed frame delay of 10 ms | 38 ms | the picture drops to 30 per second |
| Audio buffer of 20 ms | 35-56 ms | sound dropouts in every run |
| Low input latency off | 160 ms | 96 ms with late joystick reading on |
| Interpolation off | 168 ms | the game's own pictures, about 17 a second |

The automatic frame delay is the best choice that never loses a refresh or a sample; the rest of the settings change
the result by less than the measurement does.

### Music

The music files go in the **`music` folder**, next to `Xenon2.exe` (or in `recompdata/music`). The program
recognises them by their names:

| File | Where it plays |
|---|---|
| `01-Megablast.mp3` | The intro and the levels: the Bomb the Bass *Megablast* recording, if you own it (not included) |
| `02-Remix.mp3` | The title and the menu (included, made for this project) |
| `03-Level1.mp3` | Level 1, in place of *Megablast* |
| `04-Level2.mp3` | Level 2 |
| `05-Level3.mp3` | Level 3 |
| `06-Level4.mp3` | Level 4 |
| `07-Level5.mp3` | Level 5 |

All of them are optional. A level plays its own file if it is there, *Megablast* if not, and the Amiga music if there
is neither. With **Level music** set to *Megablast all through* (Sound tab), every level plays *Megablast* even where it
has a file of its own. The names used up to 0.4.0 (`ost.mp3`, `ost2.mp3`) still work.

**Loop points and volume** are in `music/ost.txt`, a text file with one line per screen:

    # screen, file,          start, loop at, loop back to, volume
    level1,   03-Level1.mp3, 0,     0,       0,            100%

`start`, `loop at` and `loop back to` are positions in samples at 44100 Hz (seconds x 44100): the music starts at
`start` and, on reaching `loop at`, goes on from `loop back to`; a `loop at` of 0 is the end of the file. `volume` is
for that line alone: `100%` is the file as it is, `60%` is quieter, `150%` louder (0% to 400%). The file is read when
the game starts.

**Adding Megablast.** You can copy the MP3 to the `music` folder as `01-Megablast.mp3`, or let the program do it: in
RecompLauncher it is the **Extra** of the game page; otherwise drop the MP3 on the window while the menu is open, or use
`--prepare --soundtrack=FILE`. Added this way the program **recognises the recording by itself**, whatever the file is
called: it compares it with a reference of two energy envelopes (`music/ost.ref`, not the music), finds how much the
recording is shifted, and copies it as it is or cuts it to line up with the loop points. Anything that is not that
recording is refused with a message.

The **Soundtrack** option is *Automatic* by default: the MP3s that are there, and the Amiga music for the rest. With
*Megablast*, the first part of the intro runs a little faster (`music/introspeed.txt`) so that its logos meet the music.
Choosing *Amiga* by hand keeps the Amiga music for good.

### And also

- **Profiles**: *Amiga Enhanced* (two players, interpolation, 16:9, font gradient, smooth low-res zoom, soundtrack, richer
  effects), *Amiga Original* (as the Amiga did it) and *Custom*. The profile you leave is the one that opens next time.
- **Video**: 16:9 extension of the scenery (repeat or mirror edges), fullscreen **resolution selector** (16:9 modes at
  60 Hz), eight output shaders (scanlines, CRT variants), smooth font gradient with more colours, zoom of the logos
  (original, smooth, or smooth in low resolution), an **enhanced starfield** for the menus and banners (also in low
  resolution), and the shop's doors and shutters interpolated along their path.
- **Ships on top**: the ship and everything mounted on it are drawn over the guardians and the explosions. The Amiga
  draws the accessories first, so they slide underneath a boss; untick it to have that back.
- **Frosted glass menu**: the game behind the options menu is blurred (System tab).
- **Sound**: 16 effect voices, positional sound, room reverb, "protect music" (the tune keeps its voices), Amiga output
  filters, separate volumes.
- **Gameplay options**: autofire, original ship inertia, extra credits, a god mode, **infinite money** and a choice of
  **starting level** (cheats, off by default).
- **Gamepads** with button mapping and an image of the pad; keys can be reassigned.
- **Disk formats** the importer reads: ADF, IPF, DMS, ZIP, LHA and flux images (SCP, KryoFlux, HFE). The format is not
  the version: see [Which versions of Xenon 2 work](#which-versions-of-xenon-2-work).

## Bugs found along the way

Besides the bugs of the original game [above](#bugs-of-the-original-game-fixed), [`docs/bugs-found.md`](docs/bugs-found.md)
records those of xenon2-recomp (background stars stepping back, the body of the wide beams, the level 4 wall cannons)
and those of the enhancements themselves (16:9, smooth zoom, scroll behind the panel), with causes and fixes.

## How to play

1. Get `Xenon2` from [RecompLauncher](https://recomplauncher.com) or from a release of this repository, and unzip it.
2. Put your Amiga disks of Xenon 2 in the **`originals` folder**, next to `Xenon2.exe` (the two disk images, or the LHA
   or ZIP that holds them), and run `Xenon2.exe`. They are imported by themselves. With the folder empty, the program
   asks you for them instead. Wait while the game is translated and compiled.
3. Play. The intro runs first; fire skips it. The first start is full screen at the largest 16:9 resolution your
   monitor has at 60 Hz; the menu lets you choose another.

Menu: F1, Escape or Start. Game: F7 / F8 volume, F9 pause, F10 quit, F11 fullscreen, F12 restart.
The program is **portable**: everything it writes (the imported game, options, controls, saved games, high scores,
logs) goes in the `recompdata` folder next to `Xenon2.exe`, the same folder RecompLauncher uses. Nothing is stored in
your user profile. To move the game, move its folder.

## Which versions of Xenon 2 work

This program recompiles the game, so what matters is which release your disks are. Checked with real copies:

| Version | Result |
|---|---|
| **Amiga PAL, original two-disk release**, first pressing (SPS 0297), for example the usual WHDLoad `Xenon 2.lha` (`Disk.1` + `Disk.2`) | **Works.** Imported and compiled in about 15 seconds; the test replays cover levels 1 to 5, the shop, the ending and two players |
| Amiga NTSC WHDLoad `Xenon 2.lha` | **Does not work.** Its disk 1 belongs to the *Bombuzal + Xenon 2* compilation and its disk 2 to a build that is not recognised; the import is refused |
| Amiga CDTV (also distributed as the "CD32" WHDLoad install) | **Does not work.** It is a different executable; the import is refused |
| "Xenon 2 Audio" WHDLoad | Not the game |
| Atari ST, DOS, Mega Drive and other machines | Do not work: this is the Amiga game's code |

The importer, inherited from xenon2-recomp, also recognises other Amiga releases (the second pressing SPS 2874, the
Bitmap Brothers "4 Others" compilation, The Power Pack and several cracked copies). **They have not been tested with
this recompiled version**, so they are not promised. If in doubt, use the PAL original.

## RecompLauncher

`recomplauncher.json` describes the inputs (two disks and the optional soundtrack), the preparation step
(`Xenon2.exe --prepare`), the settings that appear on the game's page, the saves and the exit codes. The data folder is
`recompdata` (or whatever `RECOMPLAUNCHER_DATA` says). Without the launcher the program works exactly as before, with its own picker.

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
| [`docs/bugs-found.md`](docs/bugs-found.md) | Bugs of the original game, of the original port and of the enhancements, with their causes |
| [`CHANGELOG.md`](CHANGELOG.md) | What changed |
| [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md) | Components and licences |

## Legal

No game data is in this repository, the program or its releases: no disks, code, graphics or music of Xenon 2 Megablast,
and no code translated from it. It works only from disk images you own, and translates them on your computer for your
own use; do not share what it generates. The icon is the first player's ship, taken from the game's own graphics.
Xenon 2 Megablast belongs to its authors and publishers; this project is not affiliated with them.

Free software under the **GNU General Public License, version 3 or later** ([`LICENSE`](LICENSE)). Third-party
components keep their own licences.
