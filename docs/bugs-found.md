# Bugs found along the way

Bugs that are not ours in origin: one in Xenon 2 Megablast itself and three in the port this project started from.
They are written down with their cause, so that anyone working on the game or on another port can use them.

## In Xenon 2 Megablast (1989)

### Selling or replacing a weapon can destroy one of the game's own routines

- **Symptom.** Sell or replace a weapon in the shop and finish the level: while the next level loads, the game
  overwrites part of its own code. In this port it showed up as *"A part of the game still needs translating"* when
  level 2 loaded, and translating again could never help. We reproduced it here; the code involved is the original,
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

## In xenon2-recomp, the port we started from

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
