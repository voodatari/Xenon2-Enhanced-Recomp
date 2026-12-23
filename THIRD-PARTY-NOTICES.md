# Third-party notices

This program is a modified version of [xenon2-recomp](https://github.com/RetroRejuvenation/xenon2-recomp) by
RetroRejuvenation and its contributors, licensed GPL-3.0-or-later (see `LICENSE`). Where code was
derived from an external source, `docs/PROVENANCE.md` records it file by file; that document was written for the
upstream project, whose CPU emulator (Musashi) is no longer part of this version.

| Component | Where | Licence |
|---|---|---|
| SDL 3 (Sam Lantinga and contributors) | linked; `SDL3.dll` in the package | zlib (`packaging/licenses/SDL3-LICENSE.txt`) |
| puff inflate (Mark Adler) | `third_party/puff/` | zlib (`packaging/licenses/puff-LICENSE.txt`) |
| minimp3 (lieff) | `third_party/audio/` | CC0 1.0 |
| stb_truetype (Sean Barrett) and the menu drawing code | `third_party/stb_truetype.h`, `port/` | see `packaging/licenses/ui2d-notices.md` |
| IPF reader, ported from MAME (Olivier Galibert) | `src/import/ipf.cpp` | BSD-3-Clause AND GPL-3.0-or-later (notice in the file) |
| LHA decoder, format constants after lhasa (Simon Howard) | `src/import/lha.cpp` | ISC |
| Zig, embeddable Python | `compiler/` in the package: they build the game code on the player's computer | their own licences, inside those folders |

Output shaders (`shaders/`): `crt-pi.glsl` (davej, GPL v2 or later); `fakelottes*.glsl` (hunterk, Rogalian),
`fake-CRT-Geom.glsl` and `crt-nes-mini.glsl`, from libretro/glsl-shaders.

`music/02-Remix.mp3` is a remix by Giulius made with Suno (https://www.youtube.com/watch?v=YUMVBkzYhQM).
`music/04-Level2.mp3` to `music/07-Level5.mp3` (the music of levels 2 to 5) were made with Suno for this port.
`music/01-Megablast.mp3` is not distributed: `music/ost.ref` only holds two energy envelopes of
it, to recognise the player's own copy.

`packaging/icon.png`, `packaging/ship.png` and `packaging/xenon2.ico` (the icon of the program) are the first player's ship of
Xenon 2 Megablast, taken from a screenshot of the game; the pictures and animations in `docs/images` are captures of it. They are the
only pieces of the game's graphics in this repository, belong to their owners, and are here only to identify the program.

The program contains no data of Xenon 2 Megablast. It runs only from disk images you own.
