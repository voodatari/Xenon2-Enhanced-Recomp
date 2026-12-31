# Changelog

All notable changes to this project are recorded here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); this project uses
[Semantic Versioning](https://semver.org/spec/v2.0.0.html).

This project contains no game data. See `README.md` for the legal position.

## [1.0.6] - 2026-12-31

- **Dive on the gamepad**: X uses a DIVE, as the space bar does on the keyboard. A and Y still fire. It can be given to
  another button in the Controls tab (*Gamepad dive*); a button you had chosen for something else is left as it was.
- **Keep the GPU clock up** turns itself off on a computer that cannot keep up with it: the first time, the intro is
  watched with the option on. The notice before the first game says so.
- **Smooth turning**: the enemies that are turned stay in step with the rest of the picture while it scrolls. They
  were placed at whole pixels and shook by one against what they stand on, such as the small turrets on the last boss.
- **Level 5**: the balls with a jet and a plate that the last boss sends out turn to any angle too.

## [1.0.5] - 2026-12-29

- **Smooth turning of the enemies** (Video tab and RecompLauncher): heads, long enemies, tongues, claws and their arms,
  cannons, the turrets in the walls of level 5 and the eyes of the level 4 guardian turn to any angle instead of 45
  degrees at a time, in the original's own pixels. The ones that shoot where they look have finished turning by then.
  Each enemy turns the way that suits its drawing. The stars, the balls with a bar and the bars of the claws' guardian,
  which spin, have pictures in between too. On in **Amiga Enhanced**, off in **Amiga Original**.
- **Level 1**: no more line under the first boss when it goes down while the scroll is pulled back.
- **Level 2**: the snakes come out of their holes and go into them little by little, also without smooth turning, and
  their heads no longer shake as they go back in. The red worms of the guardian go through the middle of their tubes;
  in the original they show under the lower edge.
- **Level 4**: the flies come out from inside the balls on the walls; their wings showed behind them. The
  explosion of a ball goes on down with its wall; in the original it stays where it was. A new ball appears with that
  explosion backwards instead of all at once. The eyes of the guardian no longer jerk while it comes in from the top.
- **Level 5**: the spinning shots keep turning past the sides of the original picture.
- The **Amiga Original** profile no longer turns the CRT shader off.
- **Gamepads work the first time the game is started**: the screens before the game took the notice that one was
  connected, and it did nothing until the game was started again.

## [1.0.4] - 2026-12-28

- **The sparks of Super Nashwan Power are interpolated**: they moved once per game step.
- **Level 3**: the snakes no longer go over the pillar of the last arena while it scrolls in.
- **Level 4**: enemies, items and ships are always in front of the flames. On the Amiga the flames go over them.
- **Holes in the walls** no longer flicker at the top of the screen, or when pulling the scroll back as an enemy leaves.
- **A notice before the first game**: if the game drops frames, turn off *Keep the GPU clock up* (System tab). It is in
  the README too.

## [1.0.3] - 2026-12-24

- **No more flicker when a ship is lost**: for one frame GET READY's starfield could show before the level faded
  out.
- The menu shows the version in its bottom right corner.
- **Fixed a crash when switching to a larger resolution** (and with the menu open while the window changes size): the
  frosted glass read the screen back from SDL's buffer before it had taken the new size. It now reads its own copy of
  the picture. Full screen mode changes also leave full screen first and wait for each step.
- **Logs**: `logs/session.log` and `logs/errors.log` are now written also when RecompLauncher or a terminal reads the
  output, and a crash writes `logs/crash.log` (the fault, the module and offset, the calls that led there and the last
  lines printed). The logs name the GPU and its driver, the options changed in the menu and SDL's own warnings.
- **Turbo fire on B** (X on the keyboard), with no delay; A always fires normally. The autofire switch is gone; its rate
  stays, for B.
- **High-score name from the keyboard**: letters, digits and the full stop type it, Backspace goes back, Enter takes
  the letter shown. While a letter is chosen it changes at once, without the menus' text fade. A key pressed during the
  entry no longer reaches the game afterwards (a P paused it).
- **Music in the menu** (Sound tab, on by default): the MP3 music goes on while the menu is open.
- The 16:9 sides: *Repeat edges* is gone; the option is off or mirrored (*edge* in an old options file reads as
  mirrored).
- The starting credits option is gone: it set the credits again at every continue, so they stopped going down. Infinite
  energy and the other cheats stay.
- The high-score table is written to disk away from the game loop.

## [1.0.2] - 2026-12-23

- The base of the wide beams: a beam just fired grows out of the ship instead of its tip rising alone, and when it
  leaves the ship while the ship moves sideways no loose piece is left beside it. The comparison with 0.3.0 is
  captured again.
- The frosted glass menu blurs the game behind it a little less.
- The title and menu music is credited to its author, Giulius (made with Suno). Linux and macOS are still not tested.

## [1.0.1] - 2026-12-23

- **Linux and macOS versions**, not tested yet on a real PC or Mac: an AppImage and a tarball for Linux x86-64 (glibc
  2.35, Vulkan) and an app for Apple silicon (macOS 13, Metal), built from the same code by GitHub Actions. The Windows
  program is unchanged.
- Windows: the program keeps the linker's small debug record (it was stripped), in case that stops Windows Defender
  flagging it by mistake.

## [1.0.0] - 2026-12-22

- The program uses its official name, Xenon 2 Megablast: Enhanced Recomp, everywhere. Saves made before still load;
  the game is translated again once (`cache/v5`).
- The music of levels 2 to 5 (`04-Level2.mp3` to `07-Level5.mp3`) is included.
- Without RecompLauncher, a first start asks for the Megablast MP3 once the game is compiled (with a **Skip** button),
  recognises it and then starts the game.
- RecompLauncher: the page shows the name Enhanced Recomp, the keys of both players, help for the timing and
  audio buffer settings, and a message for exit code 7.
- Documentation: the comparisons are captured again with this version, the first picture shows most enhancements at
  once, and new sections cover the bugs of the original game fixed here and a measured comparison with xenon2-recomp
  0.3.0 (smoothness, latency, wide beams). The Latency section gives the measured latency.
- The latency options that changed nothing are gone (Low input latency, Frame delay, Late joystick reading and the GPU
  queue): each is fixed at the value that measured best. **Keep the GPU clock up** and the audio buffer remain.
- **Level music** (Sound, with the MP3 soundtrack): from level 2 each level plays its own MP3 where there is one, or
  Megablast all through.
- **Fade levels in and out** (Video, on by default): a level fades in when it starts, also back from the shop or after a
  lost ship, and fades out when it is left for the shop or the loading screen, where the game cuts at once.
- The ship's accessories are no longer cut at the edge of the 16:9 area, and the ship shows on the line above the status
  panel when it flies over it.
- Level 3 snake in the 16:9 area: it is no longer cut where it crosses the edge of the original screen, and where it
  goes into the holes of the walls at the sides it stays inside the wall beyond the edge too.
- The scroll behind the status panel no longer goes black when the ship pulls the scroll back for a while.
  It also stays right after a late picture that skips several steps, which used to forget it and show black again.
- Enemies and shots going down behind the status panel no longer break at its edge: the part behind the panel joins
  the part above it, and small shots no longer vanish there.
  Shots and enemies that the game removes as they reach the panel go on down out of the picture instead of
  vanishing.
- The holes in the walls that enemies come out of no longer shake when an enemy comes out or leaves.
- No part of those holes shakes any more, and an enemy coming out of one stays hidden behind the wall, also under the status panel.
- The back of an enemy in one of those holes no longer shows over the rock beside it (the original game shows it): it seems to come out of the hole.
- An enemy flying past one of those holes no longer goes under the wall of the enemy in it (the original game does it).
- Shots that leave the original screen at the side no longer stop for a moment and jump as they cross its edge.
- `music/ost.txt` has the loop points of the level MP3s (levels 2 to 5).
- The stars move smoothly during the bosses (they stood still and jumped a line or two every few pictures).
- **Keep the GPU clock up** (Timing, on by default): the GPU gets extra work after each picture, so its power saving no
  longer lowers the clock until pictures miss their refresh. This was the stutter seen during bosses on NVIDIA cards.
- The scroll behind the status panel is shown at full brightness by default; **Semi-transparent status panel** (off in
  the profiles) darkens it as before. It no longer trembles at the line where it starts.
- Texts fade in a third of a second. The countdown of CONTINUE GAME does not fade.
- Fire with the three logos of the intro on screen gives the intro's own exit again: the side logos zoom out and
  LOADING comes up. Before the logos it still skips the intro.
- The menu changes tab several times faster, and the frosted glass no longer costs GPU time while the menu is open.
- The scroll behind the status panel no longer goes black for a moment after closing the menu.
- Zooms of the intro: a logo or a letter that starts to shrink moves from its first frame (it stood still and then
  jumped), and a side logo no longer vanishes for two frames before shrinking.
- GET READY: the starfield starts as soon as the game cuts to it after a ship is lost (the last picture of the game
  froze first), and the level no longer flashes for two frames before it fades in.
- With low latency the picture no longer freezes for a moment when the game has a lot to draw (mostly seen in the first
  seconds of a level), and the ship no longer moves in jerks while firing many weapons with autofire.
- Interpolation: enemies that turn round on a ledge no longer jump as they turn.
- A dropout in the sound makes the audio buffer a little longer for the rest of the session.
- With low latency the ship no longer jerks back by a pixel several times a second while moving and firing, and its
  lead towards the stick changes smoothly.
- Gamepad: a diagonal held with the left stick no longer flickers (the ship stopped for a frame on one axis now and
  then). The stick gives eight directions by its angle, like a joystick.
- When the system holds the display up for longer than a refresh, the game and the sound keep running, so the sound
  no longer drops out. `session.log` reports any refresh that could not be shown in time.
- Without low latency, after a few slow pictures the game could settle at about 59.1 pictures a second on a 60 Hz
  display and show one picture twice every second. The refresh period is now measured only from the display's real
  vertical blanks.
- Fire while a line of the credits is zooming no longer shows that line with the wrong colours for a frame.
- Starfield: it keeps going through the black frames between LOADING and READY and until the level fades in, and the
  game's own one-pixel stars no longer show through for a frame.

- **The program is portable.** Everything it writes (imported game, options, saved games, high scores, logs) goes in the
  `recompdata` folder next to `Xenon2.exe`, or in the folder RecompLauncher gives it. Nothing is stored in the user
  profile any more. Coming from 0.4.0: copy what is in `%APPDATA%\VooD\Xenon2-Astra` to `recompdata` to keep your
  saved games.
- New option **Scroll behind the status panel**: the level and the sprites go on behind the empty parts of the panel.
- New option **Fade texts**: lines of text in the menus and the credits fade in and out.
- New option **Ships on top**: the ship's accessories are drawn over the guardians and the explosions, like the ship.
- New option **Frosted glass menu**: the game behind the options menu is blurred.
- New defaults for the *Amiga Enhanced* profile.
- 16:9: a sprite crossing the right edge of the original picture was drawn twice for a few frames (a stutter), and some
  vanished inside the border; they are drawn once and keep their last movement until they are off the screen.
- Credits, smooth logo zoom: each zoom starts from nothing and finishes its own movement (the logo jumped to full size,
  and zooms froze as they appeared or vanished before reaching zero), and the game's uneven steps are evened out. A line
  that starts to shrink no longer shows a full-size copy of itself (the game draws its first smaller step on top of it).
- Two ships: the first player's ship is drawn over the second player's, and a new option **Ships collide** (off by
  default) makes them solid to each other.
- With low latency, what is mounted on the first player's ship moves with it (it lagged a pixel behind the live stick).
- Interpolation: enemies that come out of the walls are smooth from their first frame, the tank's beam is interpolated
  whole, sprites are no longer cut off in the 16:9 borders, and two jumps were fixed (the last guardian appearing, and
  the background at the top of the last guardian).
- Shop: it is drawn at the same resolution whether something moves or not (it turned softer each time its doors
  stopped), and the shop of the ending is interpolated too.
- The dot left on the screen after the shop is centred.
- A fire press that skips the intro stops at the credits; the next one goes to the menu.
- Loading a save starts the MP3 of its level, from the point its loop returns to.
- The recomp's menus are drawn at the screen's resolution (their text was blurred).
- Options: **Enhanced starfield** has three positions (off, on, on in low resolution), the logo zoom modes are named
  Original / Smooth / Smooth low-res, and the pixel grid and the second player's shot tint options are gone.
- Shop: the shopkeeper's doors and the cells' shutters are interpolated along their path, instead of blending one
  picture of the game into the next. They are not shown ahead of the emulation, which made them jerk with low latency.
- Two ships: the shop's sell screen only lists the weapons of the player who is shopping.
- Two ships: the second player's "Super Nashwan Power" bought in the shop is theirs (it was lost on the way back to the
  level, which left that player with no weapons); each player's weapons are put aside and given back separately.
- Two ships: each player's accessories are drawn in the same plane as their ship (the first player's were drawn over
  the second player's ship).
- The "Z" pick-up flashes the screen again: the interpolated picture draws each of its frames with the game's colours,
  and with two ships the flash is no longer skipped when the second player takes it.
- On Windows the pictures are paced by the display's vertical blank (with low latency). They were paced by a clock that
  drifted against the refresh, which repeated a picture now and then: a small judder in the scroll.
- The first start uses the largest 16:9 full screen mode at 60 Hz.
- Disks left in an `originals` folder next to the program (or in the data folder) are imported by themselves.
- The music files are now `01-Megablast.mp3` and `02-Remix.mp3` (the old names still work).
- Each level can have its own music: `03-Level1.mp3` to `07-Level5.mp3` in the `music` folder, with their start and loop
  points in `music/ost.txt`.
- Every line of `music/ost.txt` has its own volume, as a percentage.
- Documentation: which versions of the game work, the music folder, 16:9 sprites and square pixels.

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
