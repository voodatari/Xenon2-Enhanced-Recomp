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

### The last guardian keeps scrolling the background at the top of its scene

- **Symptom.** Fly to the top of the last guardian's scene: the foreground stops, but the background and the stars keep
  scrolling on their own, until the ship goes back down.
- **Cause.** The guardian's code checks the scroll position `$CD0` and, when it is zero (the top), calls the background
  and star routines itself with the speed in `$CDA`:

      $55D84  tst.w   $cd0.w
              bne     $55D9E
              ...
              move.w  $cda,d0
              jsr     $ed8        ; scroll the background
              move.w  $cda,d0
              jsr     $ede        ; scroll the stars

  It may have been meant as an effect, but it reads as a fault: every other layer has stopped, and the background no
  longer matches the position of the scene.
- **Fix here.** With interpolation on, a trap at `$55D84` skips to `$55D9E`, so both scrolls stop and resume together
  (`Presenter::configure`). With interpolation off it behaves as the original.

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

### The wall cannons of level 4 slide and jump back

The interpolator moved every blit of an object by the movement of the object's record. Not all the pieces of an object
move with it: the big wall cannons slide their sprite out of the wall while the tiles that hide it stay in place, so
those tiles slid with the sprite and jumped back at each step. **Fix:** match each piece with itself in the next step
and move it as it really moved (`measure_parts`).

## In the enhancements (not in the original game)

The latest ones. None of them happens with interpolation and the smooth zoom off.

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
