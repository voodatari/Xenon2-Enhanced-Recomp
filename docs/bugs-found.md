# Bugs found along the way

Bugs found and fixed while working on this port, with their cause and where they come from, so that anyone working on
the game or on another port can use them:

- [in Xenon 2 Megablast itself](#in-xenon-2-megablast-1989): they are in the original 1989 code;
- [in xenon2-recomp](#in-xenon2-recomp-the-port-this-project-started-from), the port this project started from;
- [in the enhancements](#in-the-enhancements-not-in-the-original-game): interpolation, 16:9 or the smooth zoom caused
  them, and the original game does not have them.

## In Xenon 2 Megablast (1989)

### Selling or replacing a weapon can destroy one of the game's own routines

- **Symptom.** Sell or replace a weapon in the shop and finish the level: while the next level loads, the game
  overwrites part of its own code. In this port it showed up as *"A part of the game still needs translating"* when
  level 2 loaded, and translating again could never help. It has been reproduced here; the code involved is the original,
  unmodified, so the same write takes place on an Amiga, where what follows depends on what runs next.
- **Cause.** A weapon record keeps at offset `+$A` a link to another record. When a weapon is sold or replaced, `$5C3E`
  turns its record into a dying object and stores `$3130` there, the address of the "draw nothing" routine (a single
  `rts`). The two routines that remove weapons still treat that field as a link and clear the word it points to:

      $5C70  movea.l $a(a1),a2
      $5C74  clr.w   (a2)        ; a2 = $3130: the rts becomes $0000

      $5CD2  movea.l $a(a1),a2
      $5CD6  clr.w   (a2)        ; the same, from the clearing of objects for a new level

  From that moment every object that "draws nothing" runs into whatever follows `$3130`.
- **Fix here.** A trap on those two instructions skips the `clr.w` when `a2` is `$3130` (`src/main.cpp`). Nothing else
  changes. These are the only two places with the pattern in the game image and the level modules.

### A credits line shows twice as it starts to shrink

- **Symptom.** When "DESIGNED BY" or "PROGRAMMING" starts to zoom out, for about three frames the full-size line is on
  the screen with a smaller copy of itself drawn on top.
- **Cause.** The first smaller step is drawn into a buffer that still holds the full-size line, and that line is not
  cleared first. The same frames come out with the logo zoom set to Original, which runs the game's own routine.
  (Checked in this recompilation; it has not been filmed on a real Amiga.)
- **Fix here.** With the smooth zoom modes, the row is cleared before that step is drawn (`Presenter::draw_menu_zoom`).
  The Original zoom mode leaves it as it is.

The steps of those zooms also take uneven times, from two to seven frames each. That is the original's timing and not
really a bug, but it shows once the zoom is smooth, so the smooth modes even it out.

### The back of an enemy shows over the rock beside its hole

- **Symptom.** In level 4, an enemy coming out of a hole in a wall (or going back in) shows the end of its body over
  the rock on the far side of the hole, for the first frames.
- **Cause.** The game hides the enemy behind a few tiles of wall that it draws in front of it, but the sprite is longer
  than those tiles reach, so its back is drawn over the rock beyond them.
- **Fix here.** While the enemy is in the hole, its sprite is not drawn past that column of wall, on the wall's side,
  above and under the status panel (`Interpolator`, commit `22f5722`). With interpolation off it is as the original.

### An enemy flying past a hole goes under its wall

- **Symptom.** In level 4, when another enemy flies close past an enemy in a hole, the part of it that crosses the hole
  disappears under the wall for a few frames, as if it were inside the rock.
- **Cause.** The tiles of wall that hide the enemy in the hole are drawn after every object drawn before them, so they
  cover those objects too, not only their own enemy.
- **Fix here.** The enemy in the hole and its tiles of wall are drawn before the other objects, so the wall hides only
  that enemy (`Interpolator::build`, commit `8c2deae`). With interpolation off it is as the original.

### The flames of level 4 go over the enemies

- **Symptom.** In the second half of level 4, the flames that come out of the walls are drawn over enemies, items and
  the ship. Version 1.0.3 did the same, except when a flame had a scenery tile on the grid while scrolling.
- **Cause.** The flames (types `$10C` and `$110`, drawn by `$56B8E`) are put in the last of the five object lists, whose
  head is at `$C10`, through `$3480`. The game draws the lists in order, so nothing can be in front of that one.
- **Fix here.** With interpolation on, the flames are drawn before the other objects (`Interpolator::build`).

![Flames of level 4 on the Amiga, in 1.0.3 and now](images/fix-level4-flames.png)

## In xenon2-recomp, the port this project started from

Found in the motion interpolation, checked against upstream commit `187f799`. They only show with interpolation on;
the emulated game is not affected.

### The background stars step backwards

A star's position has a whole line and a fraction, but it is drawn on the whole line. The interpolator moved the drawn
star by `f * (next - current)` without adding the fraction of the current step, so at the end of each step the star
fell back to its rounded line and then advanced again. **Fix:** start from the real position,
`fraction + f * (next - current)` (`Interpolator::build` and `place_side_stars`).

### The wide beams jump 32 pixels at a time

The game blits the two ends of a wide beam and fills the body between them with CPU writes. The interpolator moves
blits with their object, but replays CPU writes that are not stars in place, so the body of the beam did not
interpolate at all. **Fix:** measure the movement of each end and draw the body as one fill between them
(`measure_beams`, `draw_body`).

Two cases at the ship were still wrong after that fix:
- **When fired**, the beam's first step is only its upper end, with no body written. That end rose on its own, with
  a gap down to the ship, for about eight pictures. **Fix:** a player's beam without body writes gets its fill after
  its ends, so it grows out of the ship.
- **When the beam leaves the ship**, its lower end is taken from the next step. It was moved back to this step in
  height but not sideways, so with the ship moving sideways it showed as a loose piece beside the beam. **Fix:** move
  it back on both axes (`Interpolator::build`).

### The wall cannons of level 4 slide and jump back

The interpolator moved every blit of an object by the movement of the object's record. Not all the pieces of an object
move with it: the big wall cannons slide their sprite out of the wall while the tiles that hide it stay in place, so
those tiles slid with the sprite and jumped back at each step. **Fix:** match each piece with itself in the next step
and move it as it really moved (`measure_parts`).

### The sparks of Super Nashwan Power jump

The small sparks that fly out of the ship are not sprites. `$61E6` keeps up to 80 of them in a table at `$42D5C`
(position and speed) and draws each one with CPU writes (`$6260` to `$631C`), so, like the body of the beams, they were
replayed in place and moved only once per game step. **Fix:** the table is captured with each step, and each spark is
drawn whole at its position plus its speed for the time shown (`Interpolator::draw_spark`).

![Paths of the sparks in 1.0.3 and now](images/fix-sparks.png)

## In the enhancements (not in the original game)

The latest ones. None of them happens with interpolation and the smooth zoom off.

### Holes in the walls shake while an enemy comes out

The pieces of wall the game draws in front of an enemy in a hole were moved with the enemy, like the rest of its
sprite, so the edge of the hole shook. Where the game cuts those pieces at the end of the playfield they also change
size and routine at each step, so they were never paired at all. **Fix:** the pieces of wall are paired in both steps
and stay with the scenery, on their own layer below the objects, which the view under the status panel remembers too
(commits `b91985a`, `c6496ed`).

### Holes flicker at the top of the screen and when the scroll turns back

In level 4, with the ship pulling the scroll back while enemies come out of the holes, two pieces of wall were still
taken for parts of the enemy:
- **The one that starts above the screen.** Its place was only known for tiles that start on it, so the back of the
  enemy showed over the rock beside the hole. The nest of level 1 had a loose line at its edge for the same reason.
- **The last one the enemy draws, when the scroll changes direction in that step.** It was looked for in the step before
  with the scroll of the step after, so it was not found, and the wall slid out with the enemy for a few pictures.

**Fix:** tiles above the screen are placed from their address (`place_of`), and the step before is compared with its own
scroll (`Interpolator::measure_walls`).

![The holes in 1.0.3 and now](images/fix-hole-wall.png)

### The snakes of level 3 go over the wall of the last arena

While the arena of the level 3 guardian scrolls in, the snakes came out of the right-hand hole in front of its pillar
instead of behind it; once the scroll stopped they were right. The arena's wall is an object of its own (`$56F60`), in
the last list, so that the game draws it over the snakes. The fix for the holes of level 4 (`8c2deae`) took its tiles
for the wall of an enemy in a hole and drew them before the other objects. **Fix:** tiles of the last list are never
taken for that wall (`Interpolator::build`).

![The snake at the pillar in 1.0.3 and now](images/fix-level3-wall.png)

### Sprites break or vanish at the status panel

With **Scroll behind the status panel**, the part of a sprite behind the panel was drawn two pixels to the right of
the part above it, some small shots vanished there, and sprites that the game removes as they reach the panel vanished
instead of going on down. **Fix:** the two parts are joined, and sprites removed at the panel keep their movement
until they are out of the picture (commits `b1b07cd`, `981b37e`, `f2c9329`).

### The snake is cut at the 16:9 seam

The segments of the level 3 snake were cut where they crossed the edge of the original picture, and where it went into
the holes of the side walls it showed outside them in the new area. **Fix:** the segments are drawn whole, and sprites
inside the side walls stay inside them beyond the edge (commits `df3c64a`, `114f974`).

### Sprites stutter at the right edge of the original picture, in 16:9

For a few frames a sprite crossing x = 320 was drawn twice, a few pixels apart: the game's own copy, clipped at 320, and
the whole copy the port draws over the border. **Fix:** while the port draws a sprite whole, the game's clipped pieces
of it are skipped (`Interpolator::find_owned`).

### Sprites vanish inside the 16:9 border

The game deletes an object once it is outside its 320 pixels and soon gives its slot to another one, often a new shot.
The port stopped drawing the old sprite at that moment, while it was still visible in the border. **Fix:** a deleted
sprite keeps its last movement until it is off the wide screen, whatever its slot is used for next
(`continue_edge_bobs`).

### The logo jumps to full size in the credits

The smooth zoom is shown a few frames behind the game. When the game put the finished logo on the screen, the smooth one
was still at about 14.5 of 16 steps and was replaced by it. **Fix:** every zoom has its own timeline and finishes its
movement (`Presenter::finish_menu_zooms`).

### Zooms freeze as they appear and vanish before reaching zero

The smooth zoom took its first and last sizes from the game's first and last steps, neither of which is zero: it sat at
the first one for a few frames, and disappeared while still visible. **Fix:** the timeline starts and ends at size zero
(`Presenter::zoom_track`).
