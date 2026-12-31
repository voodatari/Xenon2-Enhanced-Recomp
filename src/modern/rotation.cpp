// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "modern/rotation.h"

#include <cmath>
#include <iterator>
#include <unordered_map>

namespace x2::modern {

namespace {

// The addresses of the sprites in the level modules of the disk builds, by orientation. Only addresses: the pictures
// are read from the player's own disks in memory.
const TurnSet kSets[] = {
    // Level 1, the ball with a mouth
    {1, TurnSource::Aim, 6, 0, 1.0f, 1.0f, 1, 8,
     {{0x5A184, 0x5A0D4, 0x5A024, 0x59F74, 0x59EC4, 0x5A394, 0x5A2E4, 0x5A234}},
     TurnDrawing::Turned, 0, 0, true},
    // Level 1, its tongue
    {1, TurnSource::Chain, 2, 0, 0.5f, 0.5f, 1, 8, {{0, 0, 0x59E28}}, TurnDrawing::Turned, 0, 0, true},
    // Level 1, the long enemies: head
    {1, TurnSource::Heading, 0, 0, 0.5f, 0.5f, 1, 8,
     {{0x5AD20, 0x5AD80, 0x5AAA4, 0x5AB04, 0x5AB78, 0x5ABD8, 0x5AC4C, 0x5ACAC}},
     TurnDrawing::Shaded, 0, 0, true},
    // Level 1, body
    {1, TurnSource::Heading, 0, 0, 0.5f, 0.5f, 1, 4,
     {{0x5A9E4, 0x5AA44, 0x5A924, 0x5A984}},
     TurnDrawing::Shaded, 0, 0, true},
    // Level 2, the long enemies: head
    {2, TurnSource::Heading, 1, 0, 1.0f, 1.0f, 1, 8,
     {{0x5A500, 0x5A450, 0x5A3A0, 0x5A870, 0x5A7C0, 0x5A710, 0x5A660, 0x5A5B0}}},
    // Level 2, body
    {2, TurnSource::Heading, 1, 0, 1.0f, 1.0f, 1, 4,
     {{0x5AFA6, 0x5B056, 0x5AE50, 0x5AEF6}},
     TurnDrawing::Redrawn},
    // Level 2, tail
    {2, TurnSource::Heading, 3, 0, 1.0f, 1.0f, 1, 8,
     {{0x5AD0E, 0x5AC68, 0x5ABB8, 0x5AB12, 0x5AA76, 0x5A9D0, 0x5A920, 0x5ADAA}},
     TurnDrawing::Redrawn},
    // Level 2, the fish
    {2, TurnSource::Step, 7, 0, 0.5f, 0.5f, 3, 8,
     {{0x59656, 0x59802, 0x599EA, 0x59BDC, 0x59D92, 0x59F3E, 0x5A126, 0x5A318},
      {0x595CE, 0x59770, 0x5993A, 0x59B4A, 0x59D0A, 0x59EAC, 0x5A076, 0x5A286},
      {0x59528, 0x596C0, 0x5988A, 0x59A9A, 0x59C64, 0x59DFC, 0x59FC6, 0x5A1D6}},
     TurnDrawing::Redrawn, 0, 0, false, {}, 0.4f}, // it takes a new direction every 16 steps
    // Level 2, the ladybirds
    {2, TurnSource::Step, 4, 0, 1.5f, 1.5f, 2, 8,
     {{0x5B5D6, 0x5BF4E, 0x5BDEE, 0x5BC8E, 0x5BB42, 0x5B9E2, 0x5B882, 0x5B722},
      {0x5B67C, 0x5BFFE, 0x5BE9E, 0x5BD3E, 0x5BBE8, 0x5BA92, 0x5B932, 0x5B7D2}},
     TurnDrawing::Lit},
    // Level 3, the long enemies: head
    {3, TurnSource::Heading, 2, 0, 1.0f, 1.0f, 1, 8,
     {{0x5EB3C, 0x5EBEC, 0x5E71C, 0x5E7CC, 0x5E87C, 0x5E92C, 0x5E9DC, 0x5EA8C}},
     TurnDrawing::Turned, 0, 0, true},
    // Level 3, body. In the arena the game shows its pictures as in a mirror: only its heading tells where it goes
    {3, TurnSource::Heading, 3, 0, 1.0f, 1.0f, 1, 4,
     {{0x5E096, 0x5DFE6, 0x5DF36, 0x5DE86}},
     TurnDrawing::Shaded, 0, 0, true, {}, 0, true},
    // Level 3, tail
    {3, TurnSource::Heading, 2, 0, 1.0f, 0.5f, 1, 8,
     {{0x5E53E, 0x5E5EE, 0x5E146, 0x5E1E2, 0x5E292, 0x5E342, 0x5E3F2, 0x5E48E}},
     TurnDrawing::Turned, 0, 0, true},
    // Level 3, the snakes of the arena: head, by how open the jaw is
    {3, TurnSource::Heading, 0, 0, 0.5f, 0.5f, 3, 8,
     {{0x627DA, 0, 0x6317A, 0, 0x61436, 0, 0x61DC2, 0},
      {0x62A6A, 0, 0x6340A, 0, 0x616B2, 0, 0x62052, 0},
      {0x62CE6, 0x62EEA, 0x6369A, 0x6392A, 0x6192E, 0x61B32, 0x622E2, 0x62572}},
     TurnDrawing::Cleaned, 0, 0, true},
    // Level 3, neck
    {3, TurnSource::Heading, 6, 0, 0.5f, 0.5f, 1, 8,
     {{0x64546, 0x6475E, 0x649EE, 0x64C7E, 0x63B92, 0x63DAA, 0x6403A, 0x642CA}},
     TurnDrawing::Cleaned, 0, 0, true},
    // Level 3, the claws: open, closed
    {3, TurnSource::HeadingFloor, 2, 0, 0.5f, 0.5f, 2, 8,
     {{0x59534, 0x59950, 0x59D94, 0x5A214, 0x5835C, 0x58778, 0x58BBC, 0x5903C},
      {0x59760, 0x59B7C, 0x59FC0, 0x5A440, 0x58588, 0x589A4, 0x58DE8, 0x592B8}},
     TurnDrawing::Cleaned, 0, 0xE3, true},
    // Level 3, the links of the claws' arms
    {3, TurnSource::Chain, 2, 0, 0.5f, 0.5f, 1, 8, {{0, 0, 0x5EC9C}}, TurnDrawing::Turned, 0x55C52, 0, true},
    // Level 3, the shots of the guardian with the claws
    {3, TurnSource::Frames, 0, 0, 0.5f, 0.5f, 1, 4,
     {{0x6609E, 0x6622C, 0x661E0, 0x6614E}},
     TurnDrawing::Turned, 0, 0, true},
    // Level 4, the flies
    {4, TurnSource::Heading, 0, 0x3C, 0.5f, 0.5f, 4, 8,
     {{0x5DCE2, 0x5DE8A, 0x5E0DC, 0x5E34C, 0x5D4DA, 0x5D682, 0x5D87A, 0x5DAEA},
      {0x5DD74, 0x5DF3A, 0x5E178, 0x5E3FC, 0x5D56C, 0x5D700, 0x5D916, 0x5DB68},
      {0x5DDDE, 0x5DFE0, 0x5E214, 0x5E4A2, 0x5D5D6, 0x5D77E, 0x5D9B2, 0x5DBE6},
      {0x5DE2A, 0x5E05E, 0x5E2B0, 0x5E520, 0x5D622, 0x5D7FC, 0x5DA4E, 0x5DC64}}},
    // Level 4, the flower: neck
    {4, TurnSource::Heading, 2, 0, -0.5f, 0.5f, 1, 4,
     {{0x5953A, 0x59322, 0x590E2, 0x5972A}},
     TurnDrawing::Turned, 0, 0, true},
    // Level 4, head
    {4, TurnSource::Aim, 4, 0, 1.0f, 1.0f, 1, 8,
     {{0x62DDE, 0x6306E, 0x632FE, 0x6358E, 0x6239E, 0x6262E, 0x628BE, 0x62B4E}},
     TurnDrawing::Turned, 0, 0, true, {0x6239E, 0x6381E}},
    // Level 4, the long heads around it
    {4, TurnSource::Aim, 4, 0, 0.5f, 0.5f, 2, 8,
     {{0x66456, 0x6694E, 0x66DE2, 0x6714A, 0x652A6, 0x6579E, 0x65C5A, 0x65FC2},
      {0x666BE, 0x66B8E, 0x66F96, 0x6738A, 0x6550E, 0x659F2, 0x65E0E, 0x66202}},
     TurnDrawing::Turned, 0, 0, true},
    // Level 4, its mouths
    {4, TurnSource::Aim, 4, 0, 1.0f, 1.0f, 3, 8,
     {{0x64036, 0x6421E, 0x6442E, 0x6463E, 0x6381E, 0x63A06, 0x63C16, 0x63E26},
      {0x640E6, 0x642CE, 0x644DE, 0x646EE, 0x638CE, 0x63AB6, 0x63CC6, 0x63ED6},
      {0x6418C, 0x6437E, 0x6458E, 0x6479E, 0x63974, 0x63B66, 0x63D76, 0x63F86}},
     TurnDrawing::Turned, 0, 0, true, {0x6239E, 0x6381E}},
    // Level 5, the balls
    {5, TurnSource::Heading, 6, 0, 1.0f, 1.0f, 2, 8,
     {{0x5C4AA, 0x5C60A, 0x5C76A, 0x5C8CA, 0x5CA2A, 0x5CB8A, 0x5C1EA, 0x5C34A},
      {0x5C55A, 0x5C6BA, 0x5C81A, 0x5C97A, 0x5CADA, 0x5CC3A, 0x5C29A, 0x5C3FA}},
     TurnDrawing::Shaded, 0, 0, true, {}, 0.7f}, // its way has corners of 45 degrees
    // Level 5, the balls with a jet
    {5, TurnSource::Step, 2, 0, 0.5f, 0.5f, 2, 8,
     {{0x5F382, 0x5F4D8, 0x5F5FC, 0x5F6E4, 0x5F808, 0x5F95E, 0x5FA82, 0x5FB6A},
      {0x5F432, 0x5F574, 0x5F670, 0x5F780, 0x5F8B8, 0x5F9FA, 0x5FAF6, 0x5FC06}},
     TurnDrawing::Shaded, 0, 0, true, {}, 0.5f},
    // Level 5, the balls with a jet and a plate, of the last boss
    {5, TurnSource::Step, 4, 0, 0.5f, 0.5f, 2, 8,
     {{0x600AE, 0x6020E, 0x6036E, 0x604CE, 0x6062E, 0x6078E, 0x608EE, 0x60A4E},
      {0x6015E, 0x602BE, 0x6041E, 0x6057E, 0x606DE, 0x6083E, 0x6099E, 0x60AFE}},
     TurnDrawing::Turned, 0, 0, true, {}, 0.5f},
    // Level 5, the stars
    {5, TurnSource::Frames, 0, 0, 0.5f, 0.5f, 1, 4,
     {{0x5D7CE, 0x5D874, 0x5D906, 0x5D984}},
     TurnDrawing::Starred},
    // Level 5, the balls with a bar
    {5, TurnSource::Frames, 0, 0, 0.5f, 0.5f, 1, 8,
     {{0x62132, 0x621E2, 0x6226A, 0x622DE, 0x62366, 0x62416, 0x6249E, 0x62512}},
     TurnDrawing::Tumbled},
    // Level 5, the cannons
    {5, TurnSource::Aim, 4, 0, 8.0f, 8.0f, 1, 8,
     {{0x5DA16, 0x5DAC6, 0x5DB76, 0x5DC26, 0x5DCD6, 0x5DD86, 0x5DE36, 0x5DEE6}},
     TurnDrawing::Slotted, 0, 0, true},
    // Level 5, the dishes
    {5, TurnSource::Spin, 0, 0, 1.0f, 1.0f, 1, 8,
     {{0x5ACC2, 0x5AD72, 0x5AE18, 0x5AEC8, 0x5AF6E, 0x5B01E, 0x5B0C4, 0x5B174}},
     TurnDrawing::Redrawn},
};

} // namespace

int turn_level(uint32_t header_long) {
    constexpr uint32_t kHeaders[] = {0x60000D82, 0x60000F78, 0x600020E8, 0x60002460, 0x60002756};
    for (size_t i = 0; i < std::size(kHeaders); ++i)
        if (kHeaders[i] == header_long)
            return int(i) + 1;
    return 0;
}

TurnSprite turn_sprite(int level, uint32_t gfx) {
    static const auto index = [] {
        std::unordered_map<uint32_t, TurnSprite> m;
        for (const TurnSet& s : kSets)
            for (int p = 0; p < s.phases; ++p)
                for (int k = 0; k < s.orientations; ++k)
                    if (s.sprites[p][k])
                        m[uint32_t(s.level) << 24 | s.sprites[p][k]] = {&s, k, p, s.sprites[p][s.base]};
        return m;
    }();
    const auto it = index.find(uint32_t(level) << 24 | gfx);
    return it == index.end() ? TurnSprite{} : it->second;
}

float turn_between(float a, float b) {
    return std::remainder(b - a, 360.0f);
}

const TurnShot* turn_shot(int level, uint32_t update) {
    static constexpr TurnShot kShots[] = {
        {1, 0x56278, 0x5631B, false}, // the ball with a mouth
        {4, 0x56586, 0x54E73, true},  // the flower: head
        {4, 0x565FA, 0x54E73, false}, // its mouths
        {4, 0x568F2, 0x54E5B, false}, // the long heads around it
        {4, 0x55D3C, 0x54E55, false}, // the eyes of the guardian
        {5, 0x565E2, 0x54E57, false}, // the cannons
        {5, 0x5715E, 0x54E65, false}, // the turrets in the walls
    };
    for (const TurnShot& s : kShots)
        if (s.level == level && s.update == update)
            return &s;
    return nullptr;
}

void Turner::arrive(float to, int in_steps) {
    const float left = turn_between(to, angle());
    target = to;
    offset = in_steps > 1 && steps ? left * (1.0f - 1.0f / float(in_steps)) : 0.0f;
    speed = 0;
    ++steps;
}

bool Turner::follow(float to, float jump, float rate) {
    const float moved = steps ? turn_between(target, to) : 0.0f;
    const bool jumped = std::fabs(moved) > jump, starts = jumped && steps == 1;
    target = to;
    ++steps;
    if (jumped && !starts)
        offset = std::remainder(offset - moved, 360.0f);
    // What is left of the jump goes to 0 critically damped.
    const float k = speed + rate * offset, decay = std::exp(-rate);
    offset = (offset + k) * decay;
    speed = (speed - rate * k) * decay;
    return starts;
}

} // namespace x2::modern
