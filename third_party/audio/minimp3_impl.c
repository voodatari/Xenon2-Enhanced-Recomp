/* minimp3 (lieff/minimp3, CC0) compiled once for the background soundtrack (runtime/audio/ost_music.*). Memory API only:
 * mp3dec_load_buf decodes a whole file from memory and drops the encoder delay and padding recorded in a Xing/LAME tag, so
 * sample positions match those an audio editor shows. */
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_STDIO
#include "minimp3_ex.h"
