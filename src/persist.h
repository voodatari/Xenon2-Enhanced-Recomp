// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// Per-user persistence: the game's high-score table. The game keeps its table inside the program image: ten score longs
// at $891E-$8945 and ten 15-byte text lines (" 1. 1000000 BS1") at $8946-$89DB. Nothing initialises it at run time; it
// comes from the image the boot code copies to $400. The only writer is the insertion and name entry at $8A16, which
// ends at $8B1A (bsr $8C88) once the third letter is accepted. So the runtime restores a saved table straight after
// boot_game() (and after a host reset, which reloads the image) and saves it when $8B1A runs.
//
// File format (highscores.bin, all big-endian):
//   "X2HS"  u32 version (1)  u64 FNV-1a 64 of the pristine game image  u32 payload length (190)
//   payload (the 190 bytes of $891E-$89DB)  u32 CRC-32 of everything before it
// A file with another version, another image hash, a bad length or CRC, or text outside the font's
// characters is ignored with a message; the game then keeps its built-in table. Writes go to a temporary
// file that is renamed over the old one.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace x2 {

class Machine;

constexpr uint32_t kHiscoreAddr = 0x891E;
constexpr uint32_t kHiscoreSize = 0x89DC - 0x891E; // 10 score longs + 10 lines of 15 characters
constexpr uint32_t kHiscoreSavedPc = 0x8B1A;       // name entry finished (bsr $8C88 / rts)
constexpr uint32_t kHiscoreVersion = 1;

using HiscoreTable = std::array<uint8_t, kHiscoreSize>;

uint64_t fnv1a64(const uint8_t* data, size_t n);
uint32_t crc32(const uint8_t* data, size_t n);

std::vector<uint8_t> encode_hiscores(const HiscoreTable& t, uint64_t image_hash);
// Returns false with a reason when the bytes are not a valid file for this image.
bool decode_hiscores(const std::vector<uint8_t>& file, uint64_t image_hash, HiscoreTable& out, std::string& why);

bool load_hiscore_file(const std::string& path, uint64_t image_hash, HiscoreTable& out, std::string& why);
bool save_hiscore_file(const std::string& path, uint64_t image_hash, const HiscoreTable& t, std::string& why);

// `addr` is where the build keeps the table (boot.h BuildInfo::hiscore_addr); the canonical layout by default.
HiscoreTable read_hiscores(const Machine& m, uint32_t addr = kHiscoreAddr);
void write_hiscores(Machine& m, const HiscoreTable& t, uint32_t addr = kHiscoreAddr);

} // namespace x2
