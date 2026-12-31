# Xenon 2 Megablast: Enhanced Recomp

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

<p align="center"><img src="docs/images/hero.webp" alt="Two players at once in levels 3 and 4, at 60 fps, in 16:9 with the enemies whole across the old edge of the screen, and the scenery going on behind the status panel"></p>

<p align="center"><a href="https://youtu.be/zcTQJYgDbc4"><img src="docs/images/trailer.webp" width="640" alt="Watch the trailer on YouTube"></a><br><a href="https://youtu.be/zcTQJYgDbc4">Watch the trailer on YouTube (2:37)</a></p>

A native Windows version of the Amiga game **Xenon 2 Megablast** (The Bitmap Brothers, 1989), made by static
recompilation, with **two real players at once**, very low input lag, a new menu and the Bomb the Bass *Megablast*
soundtrack if you own it, [recognised and synchronised with the game by itself](#megablast-recognised-and-in-sync).
It needs **your own copy of the Amiga disks** and a graphics card with Vulkan 1.1. This repository contains no data of
the game. There are also [Linux and macOS versions](#linux-and-macos-not-tested-yet), not tested yet.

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
launcher, the first start asks for it, and later you can drop it on the window while the menu is open. The MP3 is not included. File names and how to change the loop
points: [Music](#music).

## The original and this version

### Smooth motion

The game draws about 17 pictures a second, so on the Amiga the scroll, the enemies and the shots advance in jumps.
Interpolated, everything moves at every refresh of a 60 Hz screen. So do the doors and shutters of the shop.

<p align="center"><img src="docs/images/compare-motion.webp" alt="Level 2 side by side: on the left the scroll and the enemies move in jumps, on the right they move at 60 fps"></p>

### Enemies that turn smoothly

The enemies that turn have one drawing for every 45 degrees, so on the Amiga they snap from one to the next. With
**Smooth turning of the enemies** they have drawings for every angle in between, in the game's own pixels: heads, long
enemies, tongues, claws, cannons, turrets and the eyes of a guardian. The ones that shoot where they look have finished
turning when they fire. In the clip, the snakes of level 3.

<p align="center"><img src="docs/images/compare-turning.webp" alt="Snakes of level 3, enlarged: on the left their rings, heads and tails change position 45 degrees at a time, on the right they turn little by little along the curve"></p>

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
and the sprites go on moving behind its empty parts, at full brightness, or a little darker so the figures stand out
with **Semi-transparent status panel** ticked.

<p align="center"><img src="docs/images/compare-panel.png" alt="The bottom of a level, above with the status panel on black and below with the level going on behind it"></p>

## Bugs of the original game, fixed

Found in the 1989 code while working on this version. Causes and addresses: [`docs/bugs-found.md`](docs/bugs-found.md).

- **Selling or replacing a weapon damages the game's own code.** The weapon clean-up writes a zero over the game's
  "draw nothing" routine (`$3130`), where the record of the sold weapon used to hold a link. It could break the game
  while loading the next level. Fixed: those two writes are skipped.
- **A line of the credits shows twice** for three frames as it starts to shrink: its first smaller step is drawn over
  the full-size line without clearing it. Fixed with the smooth zoom.
- **The holes of level 4 hide too little, and too much.** The game hides an enemy coming out of a hole in the wall
  behind a few tiles of wall drawn in front of it. Those tiles are shorter than the enemy, so its tail shows over the
  rock beyond the hole; and they cover everything drawn before them, so an enemy flying close past loses part of its
  body under the wall. Here the enemy in the hole is cut at the hole, and its wall hides only that enemy. In the clip
  (half speed), on the Amiga: the orange pixels to the right of the red wings, and the lower enemy cut by the wall as
  it crosses.

<p align="center"><img src="docs/images/compare-hole.webp" alt="Enemies at a hole in the wall of level 4, enlarged and at half speed: on the Amiga the tail of the enemy in the hole shows over the rock, and the enemy flying past is cut by the wall; here neither happens"></p>

## Compared with xenon2-recomp 0.3.0

[xenon2-recomp](https://github.com/RetroRejuvenation/xenon2-recomp) is the port this project starts from (see
[Credit](#credit-where-this-comes-from)). Both were measured on the same PC (RTX 4060, 3840 x 2160 at 60 Hz), with
interpolation and 16:9 on and a screen capture of every refresh.

| | xenon2-recomp 0.3.0 | This version |
|---|---|---|
| Pictures repeated or moved by the wrong amount (level 1, no input, 1800 refreshes) | 8 % and 17 % | none |
| Key to ship on screen ([how it was measured](#latency)) | 127-138 ms | 37-40 ms |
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

How far the scroll of level 1 moves at each refresh, over six seconds; it should be the same every time:

<p align="center"><img src="docs/images/pacing.png" alt="Chart of how far the scroll moves at each refresh over six seconds: xenon2-recomp 0.3.0 jumps between 0 and 0.37 pixels, Enhanced Recomp stays at 0.32"></p>

The wide beams of level 5 at half speed, 0.3.0 above:

<p align="center"><img src="docs/images/compare-upstream-beams.webp" alt="Level 5 at half speed with the wide beams: above, in xenon2-recomp 0.3.0, the body of the beam jumps and separates from its ends; below it moves with them"></p>

## Credit: where this comes from

This project **starts from [xenon2-recomp](https://github.com/RetroRejuvenation/xenon2-recomp)** by RetroRejuvenation
and its contributors (GPL-3.0-or-later): the machine model of a PAL Amiga 500 (copper, blitter, Paula, CIAs), the
importer for the disk formats, the way the game's code is located and patched, the research notes in `docs/re-notes`
and the replay corpus are theirs, and are used here under the same licence. Everything the game does is thanks to
that work. `docs/PROVENANCE.md` records, file by file, what in that code came from other projects.

## What it does

### Recompiled, not interpreted

The game's 68000 code is translated to C++ and compiled **on your computer, the first time you start it, in a few
seconds** (about 15 on the PC it was tested on, disks included). The program that then runs is native code: **there is no CPU interpreter** in it. The translator, a Zig compiler and an embedded Python come in the `compiler` folder;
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
- Controls: first player, arrows and Z / Ctrl (X for turbo fire), or the first pad; second player, W A S D and Left Shift, or the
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
   the next picture, so every refresh gets one new picture: none repeated, none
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

### Latency

From the key going down to the first picture with the ship moved: **37 to 40 ms** (median of about 70 presses, keys
sent to the game and every refresh of a 4K monitor at 60 Hz captured, fullscreen). Nothing has to be set for it:

- With interpolation on, the display clocks the game: for each refresh the game is run up to the moment that picture
  will be seen, the stick is read just before, and the picture is shown on the very next refresh.
- The wait before reading the stick adapts by itself to how long a picture takes to draw, and only one picture is
  queued on the GPU. Without interpolation, the game waits first and reads the stick last.

These used to be options. Measured one by one, any other value changed nothing or lost refreshes, so in 1.0.0 they
became fixed. Two settings remain:

- **Keep the GPU clock up** (System tab): extra work for the GPU after each picture, so its power saving does not lower
  the clock until a picture misses its refresh (NVIDIA cards lower it until they are about half busy). It uses a little
  more power, and backs off by itself on a GPU that has no time to spare. On a slow computer that may not be enough: the
  first time, the game watches the intro with the option on and **turns it off by itself** if the GPU cannot keep up.
  It decides only once; after that, or after you change it, it stays as it is.
- **Audio buffer** (Audio tab, 45 ms): at 20 ms the ship answers in 35 to 56 ms, but the sound drops out.

### Music

The music files go in the **`music` folder**, next to `Xenon2.exe` (or in `recompdata/music`). The program
recognises them by their names:

| File | Where it plays |
|---|---|
| `01-Megablast.mp3` | The intro and the levels: the Bomb the Bass *Megablast* recording, if you own it (not included) |
| `02-Remix.mp3` | The title and the menu (included: [remix by Giulius](https://www.youtube.com/watch?v=YUMVBkzYhQM), made with Suno) |
| `03-Level1.mp3` | Level 1, in place of *Megablast* |
| `04-Level2.mp3` | Level 2 (included, made with Suno) |
| `05-Level3.mp3` | Level 3 (included, made with Suno) |
| `06-Level4.mp3` | Level 4 (included, made with Suno) |
| `07-Level5.mp3` | Level 5 (included, made with Suno) |

All of them are optional, and only *Megablast* has to come from you. A level plays its own file if it is there, *Megablast* if not, and the Amiga music if there
is neither. With **Level music** set to *Megablast all through* (Audio tab), every level plays *Megablast* even where it
has a file of its own. The names used up to 0.4.0 (`ost.mp3`, `ost2.mp3`) still work.

**Loop points and volume** are in `music/ost.txt`, a text file with one line per screen:

    # screen, file,          start, loop at, loop back to, volume
    level1,   03-Level1.mp3, 0,     0,       0,            100%

`start`, `loop at` and `loop back to` are positions in samples at 44100 Hz (seconds x 44100): the music starts at
`start` and, on reaching `loop at`, goes on from `loop back to`; a `loop at` of 0 is the end of the file. `volume` is
for that line alone: `100%` is the file as it is, `60%` is quieter, `150%` louder (0% to 400%). The file is read when
the game starts.

**Adding Megablast.** Copy the MP3 to the `music` folder as `01-Megablast.mp3`, or add it [as described
above](#megablast-recognised-and-in-sync) (also `--prepare --soundtrack=FILE`), so that it is recognised and lined up.
The reference it is compared with, `music/ost.ref`, holds two energy envelopes, not the music. The speed of the intro
with *Megablast* is in `music/introspeed.txt`.

The **Soundtrack** option is *Automatic* by default: the MP3s that are there, and the Amiga music for the rest.
Choosing *Amiga* keeps the Amiga music for good.

### And also

- **Profiles**: *Amiga Enhanced* (two players, interpolation, smooth turning, 16:9, font gradient, smooth low-res zoom,
  soundtrack, richer effects), *Amiga Original* (as the Amiga did it) and *Custom*. The first two have the CRT shader on.
  The profile you leave is the one that opens next time.
- **Video**: always square pixels, the only shape that keeps the game's circles round (the picture is never stretched
  to fit the screen); fullscreen **resolution selector** (16:9 modes at 60 Hz); eight output shaders (scanlines, CRT
  variants); the 16:9 sides by mirroring the edges; the logo zoom original, smooth, or smooth in low
  resolution.
- **Ships on top**: the ship and everything mounted on it are drawn over the guardians and the explosions. The Amiga
  draws the accessories first, so they slide underneath a boss; untick it to have that back.
- **Frosted glass menu**: the game behind the options menu is blurred (System tab).
- **Sound**: 16 effect voices, positional sound, room reverb, "protect music" (the tune keeps its voices), Amiga output
  filters; the MP3 music can go on while the menu is open.
- **Separate volumes for music and effects**: *Music volume* and *Effects volume*, each from 0 to 100 %, plus a
  *Master volume* for everything (Audio tab, under *Mix*).
- **Turbo fire** on its own button: A fires as on the Amiga, B fires at the rate set in the Gameplay tab (X on the
  keyboard).
- **Dive** on its own button: X on a gamepad uses one of the DIVEs bought in the shop, like the space bar on the
  keyboard.
- **Gameplay options**: original ship inertia, a god mode, **infinite money** and a choice of **starting level** (cheats,
  off by default).
- **Gamepads** with button mapping and an image of the pad; keys can be reassigned. The high-score name can be typed on
  the keyboard (Backspace goes back, Enter takes the letter shown).

## How to play

1. Get `Xenon2` from [RecompLauncher](https://recomplauncher.com) or from a release of this repository, and unzip it.
2. Put your Amiga disks of Xenon 2 in the **`originals` folder**, next to `Xenon2.exe` (the two disk images, or the LHA
   or ZIP that holds them), and run `Xenon2.exe`. They are imported by themselves. With the folder empty, the program
   asks you for them instead. Wait while the game is translated and compiled; then it asks for your MP3 of
   *Megablast* (**Skip** if you do not have it).
3. Play. The intro runs first; fire skips it. The first start is full screen at the largest 16:9 resolution your
   monitor has at 60 Hz; the menu lets you choose another.

> ***Keep the GPU clock up*** (Esc, System tab) is on by default: it gives the GPU extra work after each picture, so
> that its power saving does not slow it down. If your computer cannot keep up with it in the intro, the game turns it
> off by itself. If it still drops frames, turn it off yourself.

Menu: F1, Escape or Start. Game: F7 / F8 volume, F9 pause, F10 quit, F11 fullscreen, F12 restart.
The program is **portable**: everything it writes (the imported game, options, controls, saved games, high scores,
logs) goes in the `recompdata` folder next to `Xenon2.exe`, the same folder RecompLauncher uses. Nothing is stored in
your user profile. To move the game, move its folder.

If the game closes by itself, `recompdata/logs/crash.log` says where it failed and what came before (the options
changed, the display modes, the GPU and its driver). Send it with `session.log` and `errors.log` from the same folder;
RecompLauncher attaches the newest log to its crash report.

## Linux and macOS (not tested yet)

Each release also has a Linux version (`linux-x86_64.AppImage` and `.tar.xz`, glibc 2.35 or later, Vulkan 1.1) and a
macOS version for Apple silicon (`macos-arm64.zip`, macOS 13 or later, drawing with Metal). They are built from the same
code by GitHub Actions, which checks that they start and can compile the game, but **neither has been played on a real
PC or Mac yet**: reports are welcome.

- **Linux**: run the AppImage, or `AppRun` in the unpacked tarball, and drop your disks on the window (or put them in
  `originals`). Data goes in `recompdata` beside it, or in `~/.local/share/Xenon2-Enhanced-Recomp` when that folder
  cannot be written (an AppImage started on its own).
- **macOS**: the app is not signed by an Apple developer account, so run `xattr -cr Xenon2.app` once (or right-click >
  Open), then drop your disks on the window. Data goes in `~/Library/Application Support/Xenon2-Enhanced-Recomp`.
- On Linux the picture waits for the display's vertical blank where the system allows it, and on macOS through the
  display link; elsewhere a clock paces it, which can repeat a picture now and then.

## Which version of Xenon 2 works

The **Amiga PAL original two-disk release**, first pressing (SPS 0297), for example the usual WHDLoad `Xenon 2.lha`
with `Disk.1` and `Disk.2`. The test replays play levels 1 to 5, the shop, the ending and two players with it. The
disks can be ADF, IPF, DMS, ZIP, LHA or flux images (SCP, KryoFlux, HFE): what matters is the release, not the format.

## RecompLauncher

`recomplauncher.json` describes the inputs (two disks and the optional soundtrack), the preparation step
(`Xenon2.exe --prepare`), the settings that appear on the game's page, the saves and the exit codes. The data folder is
`recompdata` (or whatever `RECOMPLAUNCHER_DATA` says). Without the launcher the program works exactly as before, with its own picker.

## Building

The dependencies (Zig, SDL3 and an embeddable Python) go in `../deps`, or in the folder that the environment variable
`X2_DEPS` names. Then:

    python tools/build.py

The program and its tools are written to `./build`. `--program-only` builds just `Xenon2.exe`.

On Linux or macOS the same command builds that system's version, after `bash tools/fetch-deps.sh` (Zig, a standalone
Python and SDL3, checked by SHA-256); `tools/package-linux.sh` and `tools/package-mac.sh` make the release files, as
`.github/workflows` does.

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
