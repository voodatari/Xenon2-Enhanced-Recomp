# Two ships at once

The disk game only has alternating turns: the second player waits while the first one plays. The option **Two ships**
(Gameplay tab or the RecompLauncher settings, `two_players` in `options.json`, `--two-players` on the command line) makes "2 PLAYER GAME" start one
game in which both players fly in the same level. Only the canonical retail disk build supports it (the traps are checked
by their bytes; any other build starts without them and says why on stderr).

Controls: the first player is the usual stick (arrows + Z/X/Ctrl, first pad); the second is joystick port 1 (WASD + Left
Shift, or the second pad).

## How it works

`src/twoplayer.cpp`. The game runs one ship and one set of player variables. The second player's copy of the variables
(`kVars`: the weapons, score, money, energy, ships, inventory, timers, the ship's trail, the stick latch...) lives in
`vars_`, and each time the game's code runs something that belongs to the second player the two sets are exchanged for
the length of that call (`enter()` / `leave()`):

- Object records are owned by the player whose code allocated them (`$2434` tags each new record with the context it was
  asked for in), in every list; the update loop's call (`$3662`) switches in the second player's variables for its objects.
  The second ship is a second record inserted after the first in the ships list (`$A88`), with four companions copied from
  the first's. Its contents (except the list links) are also swapped with the record at `$3F01C`, because the game's code
  refers to the first ship by that absolute address; the handler runs with A0 = `$3F01C`.
- Interrupts are masked (`int_mask = 7`) while a swap is in place, so nothing can run between the swap and its undoing.
- Enemies and pick-ups test the ship through `$5550` (box) and `$556C` (point). Replacements run the game's test for the
  first ship and, when it fails, look at the second ship; on a hit the context is switched in the middle of the enemy's
  handler (`enter()`), so the damage, money and power-ups go to the second player.
- The game's own routines are called "as chains" from a trap: the trap pushes its own address as the return address and
  sets the PC to the routine; when it returns the trap fires again and starts the next one, until the list is done and the
  trapped instruction runs. Used for the second player's gun (`$4AFC`), panel (`$176E`, `$16BE`, `$6766`), per-step timers
  (`$6372`), weapons from the inventory (`$6D74`) and the shop (`$8FF2`, in a "long" context that keeps the interrupts and
  the live stick).
- Input: the main loop gives the second player's stick to `TwoPlayer::frame_start`, which writes the stick byte and the
  game's own fire-edge latch (`$2136`) into the variables that are not in place. In the second player's shop the main loop
  routes that stick to port 2, which is what the game reads.

## Rules

- Each player has their own energy, ships, score, money, weapons and (one after the other) shop.
- A lost ship comes back at once beside the other one, with the energy full, blinking and immune for two seconds
  (100 frames: `immune_until_`; the draw call of its ship, companions and accessories is skipped half of the time, and
  the hit tests ($5550, $556C) and the damage routine ($5D6E) ignore it). Nothing stops: no new world, no checkpoint,
  no "GET READY" banner. The first player's respawn is the trap at $7B08 (the game's own flow there would run $6EC6);
  with the second player out the game's own flow stays, as in a one-player game.
- A player with no ships left is out: the ship and companions draw nothing and the other one goes on. The enemies aim at
  the ship that is left. When both are out the game's own game over and "continue" screen follow; continuing brings both back.
- The second ship is drawn with a darker body (x0.68) and the warm accents (hue < 70 or > 330, saturation > 0.28) turned to
  cyan (`second_ship_tint`, applied to each palette colour of `Layer::Object2` in the interpolator, so every part agrees).
  What gets the tint is decided at the draw call (`tinted_`): everything the second player's code made that sits in the
  ships', weapons' or bullets' lists (the ship, companions, accessories, missiles and shots). Not tinted: the pick-ups
  (`$4634`), the carriers' copies (kill handler `$367E`) and the weapon blasts and explosions (`kBlasts`: draw routines
  `$57B6` and `$57BC`), which keep the game's colours. With the modernisation layer off there is no tint.
- The scroll: a ship's update routine zeroes the scroll speed ($CDA) while it explodes ($5F0E); the trap there keeps the
  speed of the level while the other player is alive. With the first ship out its update does not run, so the speed
  is set from $CCC where it would have been.
- The only player left (the other is out) that loses a ship gets the game's banner ($6E38: "GET READY PLAYER n", the
  digit from $428, which belongs to the player's variables) as a long chain at $7AE4, where the game tests the ship's
  loss, with the stick of port 1 answering (`shop_p2_`). The world is not reset. Immunity starts after the banner.
- Carriers come in pairs. A carrier is the object that releases a power-up when it is shot: a record in list 1 whose
  kill handler (+$A) is $367E (seen as type $64, update $96B6; $367E allocates the pick-up with A1 = the killed carrier).
  `+$30` is not a usable marker (it holds garbage in bullets). The first time one is updated its record is copied
  (`note_carrier`); 100 frames later (`spawn_twins`, at $7906) a copy is linked at the end of the same list, 20 pixels
  lower (at most y $B0), owned by the other player (owner 1 - owner: records the second player owns run in the second
  player's variables, so the pick-up that $367E allocates from them is that player's to take). The released pick-ups
  ($4634) are not doubled. 
- Save states are refused while a two-ship game runs (the second player's variables are not part of them).

## Limits

- Enemy bullets in the pellet list (`$42D5C`) and some kills are credited to the first player.
- Pick-ups released by the second player's kills belong to the second player.
- After the second player is out, the first player's loss follows the original: the level restarts from its checkpoint
  with "GET READY PLAYER 1" (a one-player game).
- A death removes the newest weapon of the player who died (the game's $5D00 walks the shared weapon list: the trap at
  $5D48 limits it to that player's weapons, so the other player keeps their main gun).

## The banner and the shop

- The game-start banner (`$7874`) and the respawn banner (`$6E48`) print a 20-character field at `$8836` (the digit is at
  `$8848`). With both players in the game the field is replaced by `READY PLAYER 1 AND 2`; otherwise the game's own
  ` GET READY PLAYER n ` stays.
- The shop opens for player 1 and then for player 2 (`shop_p2_`): the second player's variables are in place for the whole
  shop (a "long" context), the stick is port 1's, and what is bought lands in that player's variables. Player 2's shop
  follows player 1's with no loading screen between them: the trap at `$9060` (the shop module has returned, inside the
  loader `$8FF2`, before it reloads the level) runs the disc check (`$8F9A`), reads the shop module in again (the entry
  `$8FD2`, with the track and count of `$91FE`/`$9200`; the real `$921A` is the disc shim and is only reached by a call
  from game code) and runs it (`$9056`) as a chain; the loader's single reload of the level follows, and the trap at
  `$7C2C` then only redraws player 2's panel (`$176E`). When player 1 is out the old chain `{$8FF2, $176E}` still runs
  from `$7C2C`. Checked with a scripted game and finite money: player 1's purchases took 400 from their money and
  none from the other's; player 2's took 200 from theirs and none from the first's.

## Pick-ups that wait for the frame counter

The "Z" pick-up (`$4926`) flashes the palette for 30 frames, each time waiting for the counter at `$41C` (`$496E`).
With the interrupts masked, as in the second player's short contexts, the counter never changes and the game hung. The
trap at `$496E` advances the counter and skips the branch in that case, so the effect (it kills everything on screen)
runs at once, without the flash.

## Test switches (environment variables, never set by the game)

`X2_SHOT_MODERN` (screenshots of the presented picture instead of the faithful frame; needs `--modern interp`) and
`X2_SHOT_SEQ=first:last:steps:prefix` (the presented pictures of a range of frames, `steps` per frame).
`FRAME joy2 DIRS [N]` in `--input-script` files drives the second stick.
