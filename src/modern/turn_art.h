// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// The pictures of an enemy that turns, at any angle, in the original's own pixels. They
// are made once for each angle, from the pictures in the player's own game:
//   from one of its pictures, turned (FittedArt). Where its light and its shadow are drawn in it (Lit), they are taken
//   out and drawn again for each angle: the light always comes from the same side.
//   from all of them, each kept at its own angle, with others made between each two: FittedArt where they are the same
//   drawing made for each angle, BetweenArt where they are different drawings, with the light where it is.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace x2::modern {

constexpr int kTurnSteps = 128;         // angles in a whole turn
constexpr uint8_t kNoInk = 0xFF;        // transparent
using TurnPalette = std::array<uint16_t, 16>; // 0RGB

// A picture as the game has it.
struct TurnPicture {
    int width = 0, height = 0;
    float px = 0, py = 0; // the centre of the turn, from its corner
    float angle = 0;      // the angle it is drawn for, degrees clockwise
    std::vector<uint8_t> ink;
    uint8_t at(float u, float v) const { // from the centre
        const int x = int(u + px + 64.0f) - 64, y = int(v + py + 64.0f) - 64;
        return x < 0 || y < 0 || x >= width || y >= height ? kNoInk : ink[size_t(y) * size_t(width) + size_t(x)];
    }
};

// Both in one, turned about the same place: b is drawn over a.
TurnPicture joined(const TurnPicture& a, const TurnPicture& b);

// A tone between two inks, and how much of the pixel it covers; what is under it shows through the rest.
struct TurnTone {
    uint8_t a = 0, b = 0, mix = 0, cover = 0; // mix: how much of b
};

// A picture made for an angle: size x size, the centre of the turn at size / 2 + the fraction of the art.
struct TurnFrame {
    int size = 0;
    std::vector<uint8_t> ink;
    std::vector<TurnTone> tone; // or empty: the inks are all there is
};

// How the game made its pictures for each angle.
enum class TurnDrawing : uint8_t {
    Turned,  // the same one turned
    Cleaned, // the same one turned, and then gone over by hand: lines, outline and glints
    Redrawn, // each one is a drawing, with the light where it is
    Lit,     // the same, and its light and its shadow can be taken out of one of them
    Shaded,  // each one is a drawing: one of them is turned, with the light that the others have at that angle
    Slotted, // the same ball in all of them, light and all, with a dark slot on the side it looks to: only that turns
    Starred, // a star that turns, too small for smooth edges: only the original's inks, and its thin rays as whole lines
    Tumbled, // a ball with a band and a bar on a post, end over end towards the player
    Mounted, // a turret of the walls (TurnArt::turret): the light stays, its arms, gun and arrow turn
};
// What is drawn at the angles the game has no picture for.
enum class TurnWay : uint8_t {
    Enemy,   // what suits each enemy: single for Turned, between for the others
    Single,  // one of its pictures, turned
    Between, // all of them, and others made between each two
};

// A picture at an angle without going through the original's pixels: where in it each place of the screen is.
struct TurnPose {
    std::shared_ptr<const TurnPicture> picture; // null: there is only the frame
    const TurnPicture* under = nullptr;         // what does not turn with it
    struct Place {
        float a = 1, b = 0, c = 0, d = 1, x = 0, y = 0;
        uint8_t in(const TurnPicture& p, float u, float v) const { return p.at(a * u + b * v + x, c * u + d * v + y); }
    } place;
    bool soft = false; // with smooth edges
    uint8_t at(float u, float v) const { // from the centre of the turn, in the original's pixels
        const uint8_t ink = place.in(*picture, u, v);
        return ink == kNoInk && under ? under->at(u, v) : ink;
    }
};

// What the pictures of a piece go with: all of it, to turn as one, and what the piece is drawn over.
struct TurnJoin {
    std::array<TurnPicture, 8> whole, rest;
};

class MadeArt;

class TurnArt {
public:
    // Eight pictures 45 degrees apart from orientation 0 (an empty one: the game has none), or just one, at `base`.
    // fx, fy: where in a pixel the centre of the turn is. over: bit k, picture k is turned over: the game has it as in a
    // mirror.
    // soft: the pictures that are made have tones between the inks, and smooth edges.
    // join: what it is a piece of, turned about the same place.
    TurnArt(std::array<TurnPicture, 8> pictures, int base, float fx, float fy, TurnDrawing drawing, uint8_t over, bool soft,
            TurnJoin join = {});
    // A turret of the walls of level 5: its eight 32 x 32 pictures hold the plate it stands on and its shadow too.
    // base: the one that is turned.
    static std::shared_ptr<TurnArt> turret(const std::array<std::vector<uint8_t>, 8>& pictures, int base);

    // The pictures are made in the background, with the closest one that is ready in their place meanwhile. true: every
    // one is waited for, for the runs whose frames are compared.
    static inline bool wait = false;

    int size() const { return size_; }
    float centre_x() const { return float(size_ / 2) + fx_; }
    float centre_y() const { return float(size_ / 2) + fy_; }

    // The colours it is drawn with, to tell its details apart. Darker ones than those it has (a fade) change nothing.
    void palette(const TurnPalette& p);
    // Its picture in the original's pixels. mirrored: as in a mirror, along the way it looks to.
    std::shared_ptr<const TurnFrame> frame(float degrees, TurnWay way, bool mirrored) const;
    TurnPose pose(float degrees, TurnWay way, bool mirrored) const;

private:
    bool single(TurnWay way) const;
    enum class Kind { Single, Fitted, Between, Shaded, Slotted, Starred, Tumbled, Mounted };
    Kind own_kind(TurnWay way) const;
    std::shared_ptr<MadeArt> made(Kind kind, bool mirrored) const;
    std::vector<uint8_t> turned(const TurnPicture& p, float degrees) const;
    std::vector<uint8_t> relit(float degrees) const;
    void take_light_out();

    std::array<TurnPicture, 8> pictures_;
    TurnJoin join_;
    int count_ = 0, base_ = 0, size_ = 0;
    float fx_ = 0, fy_ = 0;
    TurnDrawing drawing_ = TurnDrawing::Turned;
    bool soft_ = false;
    TurnPicture under_;                     // of a turret: its plate
    std::vector<uint8_t> unlit_;            // the base picture without its shadow, size x size
    TurnPicture large_unlit_;               // eight times larger with its edges smoothed
    std::vector<float> light_, relief_;     // how light each place of the screen is, and the base picture over that
    mutable std::mutex mutex_;
    TurnPalette palette_{};
    struct Slot {
        std::shared_ptr<MadeArt> now, before; // before: with the last palette
    };
    mutable std::array<Slot, 16> slots_; // each kind, as it is and mirrored
    mutable std::array<std::shared_ptr<const TurnFrame>, kTurnSteps> lit_frames_;
};

} // namespace x2::modern
