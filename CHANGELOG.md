# Changelog

All notable changes to this project are recorded here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); this project uses
[Semantic Versioning](https://semver.org/spec/v2.0.0.html).

This project contains no game data. See `README.md` for the legal position.

## [Unreleased]

## [0.4.0] - 2026-12-16

First release of this fork. Bugs of the original game and of the port it started from are described in
`docs/bugs-found.md`.

- The game's code is translated and compiled on the player's computer with a bundled Zig and Python; no interpreter is shipped.
- The original intro of disk 1 runs before the game; a fire press skips it.
- New menu with a Profiles tab (Amiga Enhanced, Amiga Original, Custom), titled sections, adjustable background opacity,
  and it reopens where it was closed.
- One `music/ost.txt` text file for the soundtrack.
- The Megablast soundtrack (Bomb the Bass) is an optional **Extra** in RecompLauncher. Soundtrack is now **Automatic** by default:
  the Amiga music, with the intro at its own speed, until the MP3 is added; from then on the MP3, with the intro timed to it.
  Only a hand-picked "Amiga" keeps the Amiga music after the MP3 is added. A wrong or unreadable MP3 no longer stops the
  setup. The old value `mp3` in `options.json` reads as Automatic.
- **Two ships** (Gameplay tab, and in the RecompLauncher settings): "2 PLAYER GAME" starts one game with both players flying at once, the second ship with a
  darker body and cyan accents instead of the orange ones (the same rule for its companions, accessories and shots), each with their own energy, ships, score, weapons and shop (`docs/re-notes/two-ships.md`).
- The menu font's gradient is drawn in steps of one pixel (the half colours between the game's colours) in the modernised
  menu scenes; option **Smooth font gradient** (Video tab and RecompLauncher), off in the Amiga Original profile.
- Zoom has three modes: the original routine, the smooth one and a native one that never computes below the 320x200 grid.
- Sub-pixel interpolation of the scroll and sprites (no 1,1,1,1,2 judder); the interpolated refresh follows the monitor.
  The clock that picks the emulated time of each refresh corrects its drift gently (at most 1 % of speed, filtered), so
  the scroll no longer speeds up and slows down with the bursts in which the audio device asks for frames.
- Two ships: a lost ship (either player) comes back at once, blinking and immune for two seconds, with no new world or
  banner, so the other player never stops; the second player's weapon accessories and missiles are tinted like its ship.
- Two ships: when one player dies the other keeps the main gun (the death routine took weapons from the shared list).
- Two ships: the scroll no longer stops while one player's ship explodes or is out (the death routine zeroed the scroll's
  speed); when only one player is left and loses a ship, the game's own "GET READY PLAYER n" banner is shown for that
  player (no new world), answered with their fire button.
- Two ships: every carrier (the object you shoot to release a power-up) has a twin that appears 2 seconds later,
  20 pixels lower (a carrier is 16 high), run on the other player's side, so the power-up it releases is the other player's and both can have one. The
  released power-ups themselves are not doubled.
- Two ships: the second player's shop opens right after the first player's, with no starfield or loading text between them.
- Two ships: collecting the "Z" pick-up (it destroys every enemy) no longer hangs the game when the second player takes it.
- Fixed a bug of the original game that could stop it with "A part of the game still needs translating": removing the
  weapons for a new level cleared the word behind a sold or replaced weapon's link, which is the game's "draw nothing"
  routine (seen when loading level 2 after the shop).
- Two ships: the second player's shop also follows the first one's directly in the shop after a boss.
- With interpolation on, the shop's animations are blended between the game's pictures (it draws about 17 a second).
- Controls tab: the keys of both players (player 1 on Amiga port 2, player 2 on port 1) can be set; each pair of
  sections lists its own up, down, left, right and fire.
- New assist **Infinite money** (Gameplay tab and RecompLauncher): the money of both players stays full (99999). A cheat, off by default.
- Latency (audio buffer, late joystick reading, low latency, GPU wait, frame delay), fullscreen and the new fullscreen
  resolution are no longer part of the profiles: choosing a profile never changes them. The defaults of a first run are the
  ones with the least latency (audio buffer 20 ms, low latency, GPU wait, late reading and the automatic frame delay on; measured with low latency on, the automatic delay was the steadiest).
- **Fullscreen resolution** (Video tab): lists every 16:9 mode the screen offers at 60 Hz, or Automatic (the desktop's).
- Amiga Enhanced now holds: two real players at once (the Amiga Original profile keeps the alternating turns), smooth
  motion, the font gradient with more colours, the zoom on the original pixel grid (exact on every refresh) and the MP3 music.
  The profile in force when the game closes is the one loaded at the next start; a first run is Amiga Enhanced.
- **Own starfield** (formerly "enhanced starfield"; Video tab and RecompLauncher; on in Amiga Enhanced, off in Amiga Original): the menus and
  banners draw 240 stars with their own speeds, tints and streaks instead of the game's 48, on the same perspective.
  Reviewed frame by frame: the game's stars never jumped except when they were replaced at the edge.
  With the zoom on the original grid the stars are drawn on that 320-pixel grid too (whole pixels, nothing below them).
- The interpolated presentation uses the clock of the Gods port: one virtual clock locked to the monitor's refresh moves the
  emulation and the time shown, so the picture advances by the same amount at every refresh (speed varies by 0.1 %).
- Reverb has two settings, off and on; on includes the ship's own shots (the former "shots" setting reads as on).
- The intro runs at a native 60 fps with its own zoom and starfield; its speed factor (`music/introspeed.txt`) keeps it in step with the music.
- Cheats: a starting level for the next new game (Gameplay > Assists).
- Experimental: "Pixel grid in gameplay" (Video > Motion) keeps the interpolated motion in whole pixels of the original
  picture, as the Native zoom does.
- Interpolation: no more flickering black lines across big objects made of tiles (the boss of level 1) while they move
  up or down.
- Interpolation: the player's wide beams move smoothly. The game blits their two ends and fills the body with CPU
  writes, which were replayed in place, so the body jumped 32 pixels once per step.
- Interpolation: the stars no longer fall back a fraction of a pixel at every step. They are now placed at their
  sub-pixel position instead of on the line the game rounded them to.
- Interpolation: the pieces of an object that do not move with its record are moved as they move. In level 4 the big
  wall cannons slide their sprite out of the wall while the tiles that hide it stay in place, and scroll one pixel per
  step without the record showing it; the tiles no longer slide and jump back, and the cannon scrolls smoothly
  (`docs/re-notes/modernisation-design.md`).
- Removed: asset packs, the launcher window, 4:3 aspect, surround, HD status panel, output filters, integer scaling,
  CRT curvature, window scale, keyboard grab, the open-data-folder option.

## Before this fork

The history of the project this one started from (`xenon2-recomp` 0.1.0 to 0.3.0: the Musashi runtime, asset packs, the
launcher window, the CDTV release and the security audit) is in the upstream repository's `CHANGELOG.md`,
https://github.com/RetroRejuvenation/xenon2-recomp. See `README.md` for what changed here.
