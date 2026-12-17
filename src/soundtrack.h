// SPDX-License-Identifier: GPL-3.0-or-later
// The MP3 soundtrack, described by music/ost.txt:
//
//   screen, filename, startsample, loopentrysample, loopreturnsample[, volume]
//
// volume: a percentage (100% is the file as it is, 0% to 400%) or, without the sign, a gain in dB.
// screen: intro, title, level, level1..level5, boss1..boss5 or shop. Positions are samples at 44100 Hz (an MP3 at
// another rate is converted). Playback starts at startsample; on reaching loopentrysample it continues at
// loopreturnsample. loopentrysample 0 is the end of the file. The intro plays once. A level without a line of its
// own uses "level"; a screen without any line keeps the Amiga music.
#pragma once
#include "audio/stream_source.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace x2::audio {

struct MusicChoice {
    enum Kind { Original, Silent, Track };
    Kind kind = Original;
    std::shared_ptr<const StreamSpec> spec;
    std::string slot;
};

struct Soundtrack {
    std::map<std::string, std::shared_ptr<const StreamSpec>> tracks;
    bool has(const std::string& slot) const { return tracks.count(slot) != 0; }
    // The first of `names` that has a track; Original if none.
    MusicChoice choose(const std::vector<std::string>& names) const;
};

// Who asked the CDTV release for music (cdtv/cdtv_music.h).
enum class CdtvRole { Title, Level, Other };
std::vector<std::string> disk_slot_names(int slot); // 0 = title, 1-5 = level
std::vector<std::string> cdtv_slot_names(CdtvRole role, int level, int track);

// The ost.txt of each folder, a later folder's lines replacing an earlier one's per screen. The files they name are
// looked for in every folder, the latest first. Null when nothing is playable. `lines` receives what to report.
std::shared_ptr<const Soundtrack> load_soundtrack(const std::vector<std::string>& dirs,
                                                  std::vector<std::string>& lines);

// The player's own copy of the game's soundtrack (--prepare --soundtrack=, or a file dropped on the menu). It is
// compared with the fingerprint in `ref_path` (music/ost.ref): the same recording is put in dest_dir so that the
// positions of ost.txt fall where they were chosen, as 01-Megablast.mp3 (no offset) or cut to line up as
// 01-Megablast.wav; anything else
// is refused. `msg` says what was done or why not.
bool import_soundtrack(const std::string& src, const std::string& ref_path, const std::string& dest_dir,
                       std::string& msg);

} // namespace x2::audio
