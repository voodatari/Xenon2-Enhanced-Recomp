// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "persist.h"

#include "machine.h"

#include <cerrno>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace x2 {

namespace {

constexpr char kMagic[4] = {'X', '2', 'H', 'S'};
constexpr size_t kHeaderSize = 4 + 4 + 8 + 4;
// Characters the name entry offers ($86FC) plus the space the table lines use.
constexpr const char* kTableChars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ.:0123456789 ";

void put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 3; i >= 0; --i)
        v.push_back(uint8_t(x >> (8 * i)));
}
uint32_t get32(const uint8_t* p) {
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

} // namespace

uint64_t fnv1a64(const uint8_t* data, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; ++i) {
        h ^= data[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

uint32_t crc32(const uint8_t* data, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= data[i];
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

std::vector<uint8_t> encode_hiscores(const HiscoreTable& t, uint64_t image_hash) {
    std::vector<uint8_t> v(kMagic, kMagic + 4);
    put32(v, kHiscoreVersion);
    put32(v, uint32_t(image_hash >> 32));
    put32(v, uint32_t(image_hash));
    put32(v, kHiscoreSize);
    v.insert(v.end(), t.begin(), t.end());
    put32(v, crc32(v.data(), v.size()));
    return v;
}

bool decode_hiscores(const std::vector<uint8_t>& f, uint64_t image_hash, HiscoreTable& out, std::string& why) {
    if (f.size() < kHeaderSize + 4 || std::memcmp(f.data(), kMagic, 4) != 0) {
        why = "not a high-score file";
        return false;
    }
    if (uint32_t v = get32(&f[4]); v != kHiscoreVersion) {
        why = "version " + std::to_string(v) + " is not supported";
        return false;
    }
    uint64_t h = uint64_t(get32(&f[8])) << 32 | get32(&f[12]);
    if (h != image_hash) {
        why = "saved for a different game image";
        return false;
    }
    if (get32(&f[16]) != kHiscoreSize || f.size() != kHeaderSize + kHiscoreSize + 4) {
        why = "wrong size";
        return false;
    }
    if (crc32(f.data(), f.size() - 4) != get32(&f[f.size() - 4])) {
        why = "CRC mismatch";
        return false;
    }
    std::memcpy(out.data(), &f[kHeaderSize], kHiscoreSize);
    for (uint32_t i = 40; i < kHiscoreSize; ++i)
        if (!out[i] || !std::strchr(kTableChars, out[i])) {
            why = "invalid character in the table";
            return false;
        }
    return true;
}

bool load_hiscore_file(const std::string& path, uint64_t image_hash, HiscoreTable& out, std::string& why) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        why = "no saved table";
        return false;
    }
    std::vector<uint8_t> data(kHeaderSize + kHiscoreSize + 8);
    size_t n = std::fread(data.data(), 1, data.size(), f);
    std::fclose(f);
    data.resize(n);
    return decode_hiscores(data, image_hash, out, why);
}

bool save_hiscore_file(const std::string& path, uint64_t image_hash, const HiscoreTable& t, std::string& why) {
    std::vector<uint8_t> data = encode_hiscores(t, image_hash);
    std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) {
        why = std::string("cannot write ") + tmp + ": " + std::strerror(errno);
        return false;
    }
    bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = std::fclose(f) == 0 && ok;
    std::error_code ec;
    if (ok)
        std::filesystem::rename(tmp, path, ec);
    if (!ok || ec) {
        why = "cannot write " + path + (ec ? ": " + ec.message() : std::string());
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

HiscoreTable read_hiscores(const Machine& m, uint32_t addr) {
    HiscoreTable t;
    std::memcpy(t.data(), &m.chip[addr], kHiscoreSize);
    return t;
}

void write_hiscores(Machine& m, const HiscoreTable& t, uint32_t addr) {
    std::memcpy(&m.chip[addr], t.data(), kHiscoreSize);
}

} // namespace x2
