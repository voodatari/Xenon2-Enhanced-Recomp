# third_party/audio: the MP3 decoder

`minimp3.h` and `minimp3_ex.h`, by lieff, **unmodified**, CC0 1.0 (the dedication is in each file's header).
Commit `601b520ca4cb72937a11bfb8e257d27d0205d895` of https://github.com/lieff/minimp3.

`minimp3_impl.c` defines `MINIMP3_IMPLEMENTATION` and `MINIMP3_NO_STDIO`. `src/soundtrack.cpp` uses it to read the
player's soundtrack; `mp3dec_load_buf` removes the encoder delay and padding recorded in a Xing/LAME tag, which is
what makes sample positions match the ones an audio editor shows.
