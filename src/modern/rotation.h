// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// Smooth rotation of the enemies that turn. The game has a picture of each of them for every 45 degrees (heads, bodies
// of the long enemies, claws, cannons, the eyes of the level 4 guardian). Here they are drawn at any angle, from the one
// they come on with or from all of them (modern/turn_art.h). The angle comes from:
//   heading  the enemy follows a path: its heading is in its record (+$2C, 256 steps, 0 = right, clockwise)
//   aim      it looks at the ship: the angle to it, inside the 45 degrees of the picture the game chose
//   step     the game turns it 45 degrees at a time and keeps no finer angle: it turns there with some inertia
//   chain    a link of a tongue or of an arm: only one picture, turned with its own heading
//   spin     it turns on itself: the pictures of its animation, and the time left of the current one
//   frames   the same, with another picture in every step
// Animation frames (jaws, wings) are kept: each has its own picture at the same orientation.
#pragma once
#include <array>
#include <cstdint>

#include "modern/turn_art.h"

namespace x2::modern {

enum class TurnSource : uint8_t { Heading, HeadingFloor, Aim, Step, Spin, Chain, Frames };

struct TurnSet {
    uint8_t level;
    TurnSource source;
    uint8_t base;            // the orientation of the picture that is turned
    uint8_t mirrored;        // bit k: the game shows orientation k as in a mirror (flies: the wing always on top)
    float px, py;            // the centre of the turn, from the object's position
    uint8_t phases;          // animation frames
    uint8_t orientations;    // 8, or 4 where the opposite one looks the same
    uint32_t sprites[4][8];  // by orientation, clockwise, 45 degrees apart; 0 = none
    TurnDrawing drawing = TurnDrawing::Turned;
    uint32_t leads = 0;      // the update routine of the first link, whose heading is the next record's
    uint8_t over = 0;        // bit k: picture k is as in a mirror, and it is not shown so: the light would change sides
    bool soft = false;       // the pictures that are made have tones between the inks and smooth edges
    std::array<uint32_t, 2> pieces{}; // sprites of the sets it is made of, in the order they are drawn: they turn as one
    float rate = 0;          // how fast it turns after a change of direction, per step; 0: as its source does
    bool any_picture = false; // the heading is right even where the game's picture is of another one
};

struct TurnSprite {
    const TurnSet* set = nullptr;
    int orientation = 0, phase = 0;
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
    // The same, to be there in this many steps.
    void arrive(float to, int in_steps);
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

// The turrets in the walls of level 5 are scenery: each writes the four tiles of the direction it looks to in the map.
constexpr uint32_t kTurretUpdate = 0x5715E, kTurretUpdateLong = 0x30380CEA; // its update routine and its first long
constexpr uint32_t kTurretTable = 0x5711E;                                  // 8 directions, 4 tiles each
constexpr uint32_t kLevelMap = 0x41474; // how far before the map in use the one of the level is, as it was loaded

// The pieces of the long enemies of level 2, which come out of holes in the walls and go into others: their update
// routine and its first long.
constexpr uint32_t kHoleEnemy = 0x566CE, kHoleEnemyLong = 0x0C688000;

// The enemies that shoot where they look add a number to a byte of their record (+$5E) in every step and shoot when it
// passes 255. The turn is over by then: they shoot in one of the 8 directions, so that is where they have to look.
struct TurnShot {
    uint8_t level;
    uint32_t update, rate; // their update routine, and where that number is
    bool next;             // the byte is that of the next record: a mouth, for its head
};
const TurnShot* turn_shot(int level, uint32_t update);
constexpr int kAimSteps = 6, kHoldSteps = 3; // steps to look there before the shot, and after it

} // namespace x2::modern
