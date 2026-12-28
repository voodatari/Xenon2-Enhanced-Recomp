// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// The pictures of an enemy that turns, at any angle, in the original's own pixels and colours. Two ways:
//   single   one of its pictures is turned. Where its light and its shadow are drawn in it (lit), they are taken out
//            and drawn again for each angle: the light always comes from the same side.
//   between  for the enemies the game has drawn again for each direction, with their light where it is: every picture is
//            kept at its own angle, and the ones in between are made from the two next to it (BetweenArt). No colours
//            are mixed: each pixel is copied from the nearer picture, from where that part of the drawing was.
// They are made once for each angle, from the pictures in the player's own game.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace x2::modern {

constexpr int kTurnSteps = 64;          // angles in a whole turn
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

// A picture made for an angle: size x size, the centre of the turn at size / 2 + the fraction of the art.
struct TurnFrame {
    int size = 0;
    std::vector<uint8_t> ink;
};

class BetweenArt;

class TurnArt {
public:
    // Eight pictures 45 degrees apart from orientation 0 (an empty one: the game has none), or just one, at `base`.
    // fx, fy: where in a pixel the centre of the turn is.
    // redrawn: each picture is a drawing of its own, not the same one turned.
    TurnArt(std::array<TurnPicture, 8> pictures, int base, float fx, float fy, bool redrawn, bool lit);
    // A turret of the walls of level 5: its eight 32 x 32 pictures hold the plate it stands on and its shadow too.
    static std::shared_ptr<TurnArt> turret(const std::array<std::vector<uint8_t>, 8>& pictures);

    int size() const { return size_; }
    float centre_x() const { return float(size_ / 2) + fx_; }
    float centre_y() const { return float(size_ / 2) + fy_; }
    bool always() const { return lit_ || turret_; } // never drawn by just turning its picture

    // The colours it is drawn with, to tell its details apart. Darker ones than those it has (a fade) change nothing.
    void palette(const TurnPalette& p);
    std::shared_ptr<const TurnFrame> frame(float degrees, bool between, bool mirrored) const;

private:
    TurnArt() = default;
    void finish();
    std::vector<uint8_t> turned(const TurnPicture& p, float degrees, bool mirrored) const;
    std::vector<uint8_t> relit(float degrees) const;
    void take_light_out();

    std::array<TurnPicture, 8> pictures_;
    TurnPicture large_; // the base one, eight times larger with its edges smoothed
    int count_ = 0, base_ = 0, size_ = 0;
    float fx_ = 0, fy_ = 0;
    bool redrawn_ = false, lit_ = false, turret_ = false;
    std::vector<uint8_t> unlit_;            // the base picture without its shadow, size x size
    TurnPicture large_unlit_;
    std::vector<float> light_, relief_;     // how light each place of the screen is, and the base picture over that
    mutable std::mutex mutex_;
    TurnPalette palette_{};
    mutable std::shared_ptr<BetweenArt> between_;
    mutable std::unordered_map<int, std::shared_ptr<const TurnFrame>> frames_;
};

} // namespace x2::modern
