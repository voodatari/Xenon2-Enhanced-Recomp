// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// Smooth rotation of the enemies that turn. The game has a picture of each of them for every 45 degrees (heads, bodies
// of the long enemies, claws, cannons, the eyes of the level 4 guardian). Here one of those pictures, the one the enemy
// comes on with, is turned to any angle:
//   heading  the enemy follows a path: its heading is in its record (+$2C, 256 steps, 0 = right, clockwise)
//   aim      it looks at the ship: the angle to it, inside the 45 degrees of the picture the game chose
//   step     the game turns it 45 degrees at a time and keeps no finer angle: it turns there with some inertia
//   spin     it turns on itself: the pictures of its animation, and the time left of the current one
// Animation frames (jaws, wings) are kept: each has its own picture at the same orientation.
#pragma once
#include <array>
#include <cstdint>

namespace x2::modern {

enum class TurnSource : uint8_t { Heading, HeadingFloor, Aim, Step, Spin };

struct TurnSet {
    uint8_t level;
    TurnSource source;
    uint8_t base;            // the orientation of the picture that is turned
    uint8_t mirrored;        // bit k: the game shows orientation k as in a mirror (flies: the wing always on top)
    float px, py;            // the centre of the turn, from the object's position
    uint8_t phases;          // animation frames
    uint8_t orientations;    // 8, or 4 where the opposite one looks the same
    uint32_t sprites[4][8];  // by orientation, clockwise, 45 degrees apart; 0 = none
};

struct TurnSprite {
    const TurnSet* set = nullptr;
    int orientation = 0;
    uint32_t base = 0; // the sprite that is turned
};

// The level module in memory (1 to 5) by a long of its header that differs in each and never changes; 0 = another one.
int turn_level(uint32_t header_long);
constexpr uint32_t kTurnHeader = 0x54E10;
// The set a sprite of that level belongs to, or set = null.
TurnSprite turn_sprite(int level, uint32_t gfx);

// An angle that follows its target exactly while this moves smoothly, and takes a jump of it as a turn with inertia.
// Degrees; one call per logic step.
struct Turner {
    float target = 0, offset = 0, speed = 0;
    int steps = 0;
    // jump: a larger change than this is taken as a turn; rate: how fast it is, per step. An enemy starts with its
    // record not filled in yet: a jump in its second step is its real angle, taken at once (true is returned).
    bool follow(float to, float jump, float rate);
    float angle() const { return target + offset; }
};

// Difference b - a of two angles by the short way, -180 to 180.
float turn_between(float a, float b);

// The eyes of the level 4 guardian: 32 x 32 pixels of foreground tiles, one picture for each side they look to.
constexpr uint32_t kEyeDraw = 0x55B6A, kEyeDrawLong = 0x43F90005; // their draw routine and its first long
constexpr int kEyeBase = 4;                                      // down, as they come on
constexpr std::array<uint32_t, 2> kEyeTables{0x55BA0, 0x55BC4};  // left, right: 8 directions and closed
// The direction each picture of an eye looks to, for the game's direction 0 to 7.
constexpr std::array<std::array<uint8_t, 8>, 2> kEyeLooks{{{6, 3, 3, 3, 4, 5, 6, 6}, {2, 2, 2, 3, 4, 5, 5, 5}}};

} // namespace x2::modern
