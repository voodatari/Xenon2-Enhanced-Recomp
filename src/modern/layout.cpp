// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "modern/layout.h"

namespace x2::modern {

const CaptureLayout kDiskLayout{
    "disk",
    0x406,
    0x40A,
    {0xA88, 0xAEA, 0xB4C, 0xBAE, 0xC10},
    0x3678,
    {0x436, 0xCD0, 0xCCE, 0xCD6, 0xCD8, 0xCDC, 0xCEA, 0xCE8},
    0x42FDC,
    0x1832,
    0x185A,
    0x1884,
    0x18A0,
    0x1EA2,
    0x233A,
    0x23EE,
    {0x2370, 0x2398, 0x23C2},
    false,
    0x64A0,
    0x663A,
    0x6522,
    0x6638,
    0x56A10,
    0x56AD8,
    0x56B20,
    0x42D5C,
    0x6260,
    0x62A6,
    0x6322,
};

// Mapped from the disk build by instruction shape (tools/modern/map_cdtv.py), every value voted by 3 to 38 aligned
// instruction pairs; the draw/show pointers sit at $408/$40C (disk $406/$40A), the object lists and the variable block
// at the disk addresses + 6, and the star table in hunk 1 at $85380 (disk $42FDC).
const CaptureLayout kCdtvLayout{
    "cdtv",
    0x408,
    0x40C,
    {0xA8E, 0xAF0, 0xB52, 0xBB4, 0xC16},
    0x3674E,
    {0x43C, 0xCD6, 0xCD4, 0xCDC, 0xCDE, 0xCE2, 0xCF0, 0xCEE},
    0x85380,
    0x34712,
    0x3473C,
    0x34766,
    0x34784,
    0x34DC6,
    0x35260,
    0x35318,
    {0x3529A, 0x352C2, 0x352EC},
    true,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
};

const AudioLayout& audio_layout_for(const std::string& build) {
    static const AudioLayout disk{0x1B26A, 0x1B6D0, 0x1B5D2, 0x19F9E, 0x19FAC, 0x2090};
    // The 1762 compilation (SPS 1762) has the same driver moved down by $5DE, and its tick pointer cell at $209E.
    static const AudioLayout disk_1762{0x1AC8C, 0x1B0F2, 0x1AFF4, 0x199C0, 0x199CE, 0x209E};
    // The PDos release lays its driver out differently and its effect code could not be measured: none is identified.
    static const AudioLayout pdos{kUnknownAddr, kUnknownAddr, kUnknownAddr, kUnknownAddr, kUnknownAddr, kUnknownAddr};
    if (build == "compilation-1762")
        return disk_1762;
    if (build == "pdos-v5")
        return pdos;
    return disk;
}

} // namespace x2::modern
