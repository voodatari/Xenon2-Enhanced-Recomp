// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "modern/turn_art.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <thread>
#include <utility>

namespace x2::modern {

namespace {

constexpr int kLarge = 8; // how much larger the pictures that are turned are
constexpr float kDegrees = 3.14159265f / 180.0f;

struct Vec {
    float x, y;
};
// A place on the screen, from the centre, in a picture that is turned `degrees` clockwise.
struct Turn {
    float c, s;
    explicit Turn(float degrees) : c(std::cos(degrees * kDegrees)), s(std::sin(degrees * kDegrees)) {}
    Vec operator()(float u, float v) const { return {u * c + v * s, v * c - u * s}; }
};

// Twice as large, with the steps of its slanted edges rounded (EPX): no colour that was not there.
TurnPicture doubled(const TurnPicture& p) {
    TurnPicture d;
    d.width = 2 * p.width;
    d.height = 2 * p.height;
    d.px = 2 * p.px;
    d.py = 2 * p.py;
    d.angle = p.angle;
    d.ink.resize(size_t(d.width) * size_t(d.height));
    const auto at = [&](int x, int y) {
        return x < 0 || y < 0 || x >= p.width || y >= p.height ? kNoInk : p.ink[size_t(y) * size_t(p.width) + size_t(x)];
    };
    for (int y = 0; y < p.height; ++y)
        for (int x = 0; x < p.width; ++x) {
            const uint8_t c = at(x, y), up = at(x, y - 1), right = at(x + 1, y), left = at(x - 1, y), down = at(x, y + 1);
            uint8_t* to = &d.ink[size_t(2 * y) * size_t(d.width) + size_t(2 * x)];
            to[0] = left == up && left != down && up != right ? up : c;
            to[1] = up == right && up != left && right != down ? right : c;
            to[d.width] = down == left && down != right && left != up ? left : c;
            to[d.width + 1] = right == down && right != up && down != left ? down : c;
        }
    return d;
}

TurnPicture enlarged(const TurnPicture& p) { return doubled(doubled(doubled(p))); }

// Which colour a pixel takes from a large picture: sixteen places of the pixel, those near its centre count more.
// An edge stays where it is, and a detail of one pixel is not lost between its neighbours.
struct Votes {
    float inks[16] = {};
    float ink = 0, all = 0;
    void add(uint8_t i, float weight) {
        all += weight;
        if (i != kNoInk) {
            inks[i & 15] += weight;
            ink += weight;
        }
    }
    uint8_t most(float least = 0.5f) const { // as much of the pixel has to be covered
        return ink < least * all ? kNoInk : uint8_t(std::max_element(inks, inks + 16) - inks);
    }
};
struct Sample {
    float x, y, weight;
};
const std::array<Sample, 16>& samples() {
    static const std::array<Sample, 16> all = [] {
        std::array<Sample, 16> s{};
        for (int i = 0; i < 16; ++i) {
            const float x = (float(i % 4) - 1.5f) / 4, y = (float(i / 4) - 1.5f) / 4;
            s[size_t(i)] = {x, y, std::exp(-(x * x + y * y) / (2 * 0.27f * 0.27f))};
        }
        return s;
    }();
    return all;
}

// The colours of an enemy from dark to light, for what its light is drawn with.
constexpr uint8_t kRamp[] = {11, 12, 13, 15, 3, 14, 7};
constexpr uint8_t kShadowInk = 10;

int ramp_of(uint8_t ink) {
    const auto* at = std::find(std::begin(kRamp), std::end(kRamp), ink);
    return at == std::end(kRamp) ? -1 : int(at - std::begin(kRamp));
}

void smooth(std::vector<float>& v, int n) { // 1 2 1 on both axes
    std::vector<float> t(v.size());
    const auto pass = [&](const std::vector<float>& from, std::vector<float>& to, int step, bool across) {
        for (int i = 0; i < n * n; ++i) {
            const int along = across ? i % n : i / n;
            to[size_t(i)] = (2 * from[size_t(i)] + (along ? from[size_t(i - step)] : 0.0f) +
                             (along < n - 1 ? from[size_t(i + step)] : 0.0f)) /
                            4;
        }
    };
    pass(v, t, 1, true);
    pass(t, v, n, false);
}

// The turrets of level 5: the centre of the dome in the 32 x 32 picture.
constexpr float kDomeX = 15.5f, kDomeY = 14.5f;

} // namespace

// The turrets of level 5, drawn again part by part. Each part (the bars, the two metal and the two orange panels, the
// gun, the triangle) comes whole and clean from the nearest of the four straight pictures, and only gets lighter or
// darker, by what the game's eight pictures show for the way it looks to. The plate, the shadow and the hub do not turn.
class TurretArt {
public:
    explicit TurretArt(const std::array<TurnPicture, 8>& pictures) : pictures_(pictures) {
        for (size_t k = 0; k < 8; ++k)
            large_[k] = enlarged(pictures_[k]);
        for (size_t k = 0; k < 8; ++k) { // the light of each part in each picture
            float sum[kParts] = {}, count[kParts] = {};
            for (int i = 0; i < 120 * 120; ++i) {
                const Vec at{float(i % 120) / 4 - 14.875f, float(i / 120) / 4 - 14.875f};
                const Part part = part_at(at);
                if (const int level = level_at(large_[k], kLarge, k, at, part); level >= 0) {
                    sum[part] += float(level);
                    count[part] += 1;
                }
            }
            for (int p = 0; p < kParts; ++p)
                light_[size_t(p)][k] = count[p] > 0 ? sum[p] / count[p] : 0;
        }
        const auto median = [](std::vector<float> v) {
            std::sort(v.begin(), v.end());
            return v[v.size() / 2];
        };
        for (size_t c = 0; c < 4; ++c) {
            const auto level = [&](float x, float y, Part part) {
                return float(std::max(level_at(pictures_[2 * c], 1, 2 * c, {x, y}, part), 0));
            };
            for (const Part part : {Back, Left, Right}) // the bars are the same all along
                for (size_t j = 0; j < 6; ++j) {
                    const float q = float(j) - 2.5f;
                    std::vector<float> along;
                    for (float a = 4.5f; a < 10; a += 1)
                        along.push_back(part == Back ? level(q, a, part) : level(part == Left ? -a : a, q, part));
                    bars_[c][part][j] = median(along);
                }
            std::vector<float> over[5];
            for (size_t i = 0; i < kGunLong; ++i) { // the gun: its light along it and across it
                std::vector<float> row;
                for (size_t j = 0; j < 5; ++j)
                    row.push_back(level(float(j) - 2, -3.5f - float(i), Gun));
                gun_along_[c][i] = median(row);
                for (size_t j = 0; j < 5; ++j)
                    over[j].push_back(row[j] - gun_along_[c][i]);
            }
            for (size_t j = 0; j < 5; ++j)
                gun_across_[c][j] = median(over[j]);
        }
    }

    std::vector<uint8_t> drawn(float degrees) const {
        std::vector<uint8_t> out(32 * 32);
        const Turn turn(degrees);
        const size_t c = size_t(std::lround(degrees / 90)) % 4; // the straight picture it comes from
        std::array<size_t, 8> nearest{};
        for (size_t k = 0; k < 8; ++k)
            nearest[k] = k;
        const auto off = [&](size_t k) { return std::fabs(std::remainder(45.0f * float(k) - degrees, 360.0f)); };
        std::sort(nearest.begin(), nearest.end(), [&](size_t p, size_t q) { return off(p) < off(q); });
        for (size_t i = 0; i < out.size(); ++i) {
            const float u = float(i % 32) + 0.5f - kDomeX, v = float(i / 32) + 0.5f - kDomeY;
            float parts[kParts] = {};
            for (const Sample& s : samples())
                parts[part_at(turn(u + s.x, v + s.y))] += s.weight;
            const Part part = Part(std::max_element(parts, parts + kParts) - parts);
            if (part == Plate || part == Hub) { // from the nearest picture that has nothing else there
                size_t from = nearest[0];
                for (const size_t k : nearest)
                    if (part_at(Turn(45.0f * float(k))(u, v)) != (part == Plate ? Gun : Triangle) &&
                        (pictures_[k].ink[i] < 11 || pictures_[k].ink[i] > 15)) { // the plate has no orange
                        from = k;
                        break;
                    }
                out[i] = pictures_[from].ink[i];
                continue;
            }
            const Vec at = turn(u, v);
            const float now = light(part, degrees), there = light_[part][2 * c];
            float level;
            if (part == Back || part == Left || part == Right) {
                level = bars_[c][part][size_t(std::clamp(int((part == Back ? at.x : at.y) + kBar), 0, 5))];
            } else if (part == Gun) {
                level = gun_along_[c][size_t(std::clamp(int(-at.y - kBar), 0, int(kGunLong) - 1))] +
                        gun_across_[c][size_t(std::clamp(int(at.x + 2.5f), 0, 4))];
            } else {
                float levels[kLevels] = {}, any = 0;
                for (const Sample& s : samples()) {
                    const Vec q = turn(u + s.x, v + s.y);
                    if (part_at(q) != part)
                        continue;
                    if (const int l = level_at(large_[2 * c], kLarge, 2 * c, q, part); l >= 0) {
                        levels[l] += s.weight;
                        any += s.weight;
                    }
                }
                level = any > 0 ? float(std::max_element(levels, levels + kLevels) - levels) : there;
            }
            // The highlights stay as they are, and nothing else becomes one.
            if (const float top = orange(part) ? 4.0f : 5.0f; level <= top)
                level = std::min(level + now - there, top);
            out[i] = (orange(part) ? kOrange : kMetal)[std::clamp(int(std::lround(level)), 0, kLevels - 1)];
        }
        return out;
    }

private:
    enum Part { Plate, Hub, Triangle, Back, Left, Right, Gun, FrontLeft, FrontRight, BackLeft, BackRight, kParts };
    static constexpr int kLevels = 7;
    static constexpr uint8_t kMetal[kLevels] = {10, 9, 4, 5, 6, 8, 7}, kOrange[kLevels] = {10, 11, 12, 13, 15, 14, 7};
    static constexpr float kBar = 3.0f, kReach = 11.4f; // half the width of the bars, and the dome
    static constexpr size_t kGunLong = 12;

    static bool orange(Part p) { return p == Triangle || p == BackLeft || p == BackRight; }
    static Part part_at(Vec p) { // with the gun up
        if (p.y > -1.6f && p.y < 1.4f && std::fabs(p.x) < (p.y + 1.6f) * 0.9f + 0.35f)
            return Triangle;
        if (std::fabs(p.x) < kBar - 0.4f && p.y <= -kBar && p.y > -14.6f)
            return Gun;
        if (std::fabs(p.x) < kBar && std::fabs(p.y) < kBar)
            return Hub;
        if (p.x * p.x + p.y * p.y >= kReach * kReach)
            return Plate;
        if (std::fabs(p.x) < kBar)
            return p.y > 0 ? Back : Plate;
        if (std::fabs(p.y) < kBar)
            return p.x < 0 ? Left : Right;
        return p.y < 0 ? (p.x < 0 ? FrontLeft : FrontRight) : (p.x < 0 ? BackLeft : BackRight);
    }
    // How light picture k (scale times larger) is at a place of the turret, in the colours of that part; -1: others.
    static int level_at(const TurnPicture& p, int scale, size_t k, Vec at, Part part) {
        const Vec q = Turn(-45.0f * float(k))(at.x, at.y);
        const uint8_t* ramp = orange(part) ? kOrange : kMetal;
        const uint8_t* found = std::find(ramp, ramp + kLevels, p.at(float(scale) * q.x, float(scale) * q.y));
        return found == ramp + kLevels ? -1 : int(found - ramp);
    }
    float light(Part part, float degrees) const {
        const float at = degrees / 45;
        const size_t k = size_t(at);
        const float t = at - float(k);
        return light_[part][k % 8] * (1 - t) + light_[part][(k + 1) % 8] * t;
    }

    std::array<TurnPicture, 8> pictures_, large_;
    float light_[kParts][8] = {};
    float bars_[4][kParts][6] = {};
    float gun_along_[4][kGunLong] = {}, gun_across_[4][5] = {};
};

// The pictures between the game's own ones, as whoever drew them would have made them: the shapes turn, the light on
// them stays, and every pixel is one of the original's. For each pixel, the movement that best explains how one picture
// becomes the next one is found among some that turn with the enemy and some that stay on the screen; the pixel is then
// copied from the nearer picture. What is too small for that is moved on its own: glints and loose dots, which are
// matched one to one, and the thin arms that join two parts.
class BetweenArt {
public:
    static constexpr int kSteps = 32; // three between two of the game's: more would only make its pixels swarm

    BetweenArt(const std::array<TurnPicture, 8>& pictures, int size, float cx, float cy, bool turret,
               const TurnPalette& palette)
        : size_(size), cx_(cx), cy_(cy) {
        if (turret) {
            turret_ = std::make_unique<TurretArt>(pictures);
            for (size_t k = 0; k < 8; ++k)
                pictures_[k].whole = pictures[k];
            return;
        }
        for (size_t i = 0; i < 16; ++i) {
            const float r = float(palette[i] >> 8 & 15) / 15, g = float(palette[i] >> 4 & 15) / 15,
                        b = float(palette[i] & 15) / 15, light = 0.3f * r + 0.59f * g + 0.11f * b;
            light_[i] = light;
            colours_[i] = {2 * light, 1.2f * (r - light), 1.2f * (b - light), 1};
        }
        for (size_t k = 0; k < 8; ++k)
            pictures_[k] = taken_apart(pictures[k]);
    }

    std::shared_ptr<const TurnFrame> frame(float degrees) {
        return frame((int(std::lround(degrees * float(kSteps) / 360.0f)) % kSteps + kSteps) % kSteps);
    }
    std::shared_ptr<const TurnFrame> frame(int step) {
        {
            const std::lock_guard lock(mutex_);
            if (frames_[size_t(step)])
                return frames_[size_t(step)];
        }
        auto f = std::make_shared<TurnFrame>();
        f->size = size_;
        f->ink = made(step);
        const std::lock_guard lock(mutex_);
        return frames_[size_t(step)] = std::move(f);
    }

    // All of them, before they are needed.
    static void make_all(const std::shared_ptr<BetweenArt>& art) {
        std::thread([art] {
            for (int step = 0; step < kSteps && art.use_count() > 1; ++step)
                art->frame(step);
        }).detach();
    }

private:
    using Soft = std::array<float, 4>; // light, two of colour, and how much there is
    struct Dot {
        int x, y; // from the first one
        uint8_t ink;
    };
    struct Detail {
        float x, y;           // its centre, from the centre of the turn
        float first_x, first_y; // its first pixel, from its centre
        std::vector<Dot> dots;
        bool loose; // outside the rest of the picture
    };
    struct Parts {
        TurnPicture whole, large, arms; // as it is; without its small parts, and its arms, eight times larger
        std::vector<Detail> details;
        std::vector<Soft> soft; // its colours blurred a little, kFine places for each pixel
        int soft_width = 0, soft_height = 0;
    };
    static constexpr int kFine = 4, kPad = 4;

    static uint8_t ink_at(const TurnPicture& p, int x, int y) {
        return x < 0 || y < 0 || x >= p.width || y >= p.height ? kNoInk : p.ink[size_t(y) * size_t(p.width) + size_t(x)];
    }

    Parts taken_apart(const TurnPicture& p) const {
        Parts parts;
        parts.whole = p;
        TurnPicture rest = p;
        take_details(rest, parts.details);
        TurnPicture arms = rest;
        if (take_arms(rest, arms))
            parts.arms = enlarged(arms);
        parts.large = enlarged(rest);
        soften(rest, parts);
        return parts;
    }

    // The glints: up to four pixels lighter than what is around them. And the loose dots around some enemies.
    void take_details(TurnPicture& p, std::vector<Detail>& details) const {
        constexpr float kLighter = 0.16f;
        const TurnPicture from = p;
        const int w = p.width, h = p.height;
        const auto light = [&](int x, int y) {
            const uint8_t ink = ink_at(from, x, y);
            return ink == kNoInk ? 0.0f : light_[ink & 15];
        };
        const auto low = [&](int x, int y) {
            float v = 9;
            for (int i = 0; i < 9; ++i)
                v = std::min(v, light(x + i % 3 - 1, y + i / 3 - 1));
            return v;
        };
        std::vector<uint8_t> state(size_t(w) * size_t(h)); // 1: over its surroundings, 2: seen
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                float open = 0;
                for (int i = 0; i < 9; ++i)
                    open = std::max(open, low(x + i % 3 - 1, y + i / 3 - 1));
                state[size_t(y * w + x)] = ink_at(from, x, y) != kNoInk && light(x, y) - open > kLighter;
            }
        for (int start = 0; start < w * h; ++start) {
            if (state[size_t(start)] != 1)
                continue;
            std::vector<int> group{start};
            state[size_t(start)] = 2;
            for (size_t g = 0; g < group.size(); ++g)
                for (int i = 0; i < 9; ++i) {
                    const int x = group[g] % w + i % 3 - 1, y = group[g] / w + i / 3 - 1;
                    if (x >= 0 && y >= 0 && x < w && y < h && state[size_t(y * w + x)] == 1) {
                        state[size_t(y * w + x)] = 2;
                        group.push_back(y * w + x);
                    }
                }
            std::sort(group.begin(), group.end());
            int left = w, right = 0, top = h, bottom = 0;
            float sum_x = 0, sum_y = 0, own = 0;
            for (const int at : group) {
                left = std::min(left, at % w);
                right = std::max(right, at % w);
                top = std::min(top, at / w);
                bottom = std::max(bottom, at / w);
                sum_x += float(at % w) + 0.5f;
                sum_y += float(at / w) + 0.5f;
                own += light(at % w, at / w);
            }
            const float n = float(group.size());
            if (group.size() > 4 || right - left > 2 || bottom - top > 2)
                continue;
            int around[16] = {}, inked = 0, open = 0;
            float other = 0;
            for (int y = top - 1; y <= bottom + 1; ++y)
                for (int x = left - 1; x <= right + 1; ++x) {
                    if (x < 0 || y < 0 || x >= w || y >= h || std::binary_search(group.begin(), group.end(), y * w + x) ||
                        std::none_of(group.begin(), group.end(),
                                     [&](int at) { return std::abs(at % w - x) <= 1 && std::abs(at / w - y) <= 1; }))
                        continue;
                    const uint8_t ink = ink_at(from, x, y);
                    if (ink == kNoInk) {
                        ++open;
                    } else {
                        ++around[ink & 15];
                        ++inked;
                        other += light_[ink & 15];
                    }
                }
            const bool loose = (group.size() == 1 && inked <= 3) || (group.size() == 2 && inked <= 1);
            if (!loose && (open > 1 || !inked || other / float(inked + open) > own / n - kLighter))
                continue;
            Detail d{sum_x / n - p.px, sum_y / n - p.py, 0, 0, {}, loose};
            d.first_x = float(group[0] % w) + 0.5f - sum_x / n;
            d.first_y = float(group[0] / w) + 0.5f - sum_y / n;
            const uint8_t under = loose ? kNoInk : uint8_t(std::max_element(around, around + 16) - around);
            for (const int at : group) {
                d.dots.push_back({at % w - group[0] % w, at / w - group[0] / w, from.ink[size_t(at)]});
                p.ink[size_t(at)] = under;
            }
            details.push_back(std::move(d));
        }
    }

    // Its thin parts that touch two thick ones (where a square of 3 x 3 fits).
    static bool take_arms(TurnPicture& p, TurnPicture& arms) {
        const int w = p.width, h = p.height;
        const size_t count = size_t(w) * size_t(h);
        std::vector<int> thick(count), thin(count); // 1, then the number of each piece
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                bool fits = true;
                for (int i = 0; i < 9; ++i)
                    fits = fits && ink_at(p, x + i % 3 - 1, y + i / 3 - 1) != kNoInk;
                for (int i = 0; fits && i < 9; ++i)
                    thick[size_t((y + i / 3 - 1) * w + x + i % 3 - 1)] = 1;
            }
        for (size_t i = 0; i < count; ++i)
            thin[i] = p.ink[i] != kNoInk && !thick[i];
        const auto number = [&](std::vector<int>& of) {
            int n = 1;
            for (int start = 0; start < w * h; ++start) {
                if (of[size_t(start)] != 1)
                    continue;
                std::vector<int> group{start};
                of[size_t(start)] = ++n;
                while (!group.empty()) {
                    const int at = group.back();
                    group.pop_back();
                    for (int i = 0; i < 9; ++i) {
                        const int x = at % w + i % 3 - 1, y = at / w + i / 3 - 1;
                        if (x >= 0 && y >= 0 && x < w && y < h && of[size_t(y * w + x)] == 1) {
                            of[size_t(y * w + x)] = n;
                            group.push_back(y * w + x);
                        }
                    }
                }
            }
            return n;
        };
        number(thick);
        std::vector<int> touches(size_t(number(thin)) + 1); // the thick piece, or -1: more than one
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (const int piece = thin[size_t(y * w + x)])
                    for (int i = 0; i < 9; ++i) {
                        const int nx = x + i % 3 - 1, ny = y + i / 3 - 1;
                        const int other = nx < 0 || ny < 0 || nx >= w || ny >= h ? 0 : thick[size_t(ny * w + nx)];
                        if (int& t = touches[size_t(piece)]; other && t != other)
                            t = t ? -1 : other;
                    }
        bool any = false;
        for (size_t i = 0; i < count; ++i) {
            const bool arm = thin[i] && touches[size_t(thin[i])] < 0;
            any = any || arm;
            (arm ? p : arms).ink[i] = kNoInk;
        }
        return any;
    }

    void soften(const TurnPicture& p, Parts& parts) const {
        const int w = parts.soft_width = (p.width + 2 * kPad) * kFine, h = parts.soft_height = (p.height + 2 * kPad) * kFine;
        parts.soft.assign(size_t(w) * size_t(h), Soft{});
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (const uint8_t ink = ink_at(p, x / kFine - kPad, y / kFine - kPad); ink != kNoInk)
                    parts.soft[size_t(y * w + x)] = colours_[ink & 15];
        constexpr int kReach = 6;
        float weights[2 * kReach + 1], sum = 0;
        for (int i = -kReach; i <= kReach; ++i)
            sum += weights[i + kReach] = std::exp(-float(i * i) / (2 * 2.2f * 2.2f));
        std::vector<Soft> to(parts.soft.size());
        for (const bool across : {false, true}) {
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    Soft s{};
                    for (int i = -kReach; i <= kReach; ++i) {
                        const int nx = across ? x + i : x, ny = across ? y : y + i;
                        if (nx >= 0 && ny >= 0 && nx < w && ny < h)
                            for (size_t c = 0; c < 4; ++c)
                                s[c] += weights[i + kReach] / sum * parts.soft[size_t(ny * w + nx)][c];
                    }
                    to[size_t(y * w + x)] = s;
                }
            parts.soft.swap(to);
        }
    }
    static const Soft& soft_at(const Parts& p, Vec q) {
        const int x = std::clamp(int((q.x + p.whole.px + kPad) * kFine), 0, p.soft_width - 1),
                  y = std::clamp(int((q.y + p.whole.py + kPad) * kFine), 0, p.soft_height - 1);
        return p.soft[size_t(y) * size_t(p.soft_width) + size_t(x)];
    }

    std::vector<uint8_t> as_it_is(const Parts& p) const {
        std::vector<uint8_t> out(size_t(size_) * size_t(size_));
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = p.whole.at(float(int(i) % size_) + 0.5f - cx_, float(int(i) / size_) + 0.5f - cy_);
        return out;
    }

    std::vector<uint8_t> made(int step) const {
        const float angle = float(step) * 360.0f / float(kSteps);
        const size_t k = size_t(step * 8 / kSteps);
        const Parts &a = pictures_[k], &b = pictures_[(k + 1) % 8];
        const float to_a = std::remainder(angle - a.whole.angle, 360.0f), to_b = std::remainder(angle - b.whole.angle, 360.0f);
        if (std::fabs(to_a) < 0.01f || std::fabs(to_b) < 0.01f)
            return as_it_is(std::fabs(to_a) < 0.01f ? a : b);
        if (turret_)
            return turret_->drawn(angle);
        if (to_a < 0 || to_b > 0) // the game has only one of them: that one, turned
            return only(std::fabs(to_a) < std::fabs(to_b) ? a : b, std::fabs(to_a) < std::fabs(to_b) ? to_a : to_b);
        return between(a, b, to_a, to_b);
    }
    std::vector<uint8_t> only(const Parts& p, float degrees) const {
        std::vector<uint8_t> out(size_t(size_) * size_t(size_));
        const TurnPicture large = enlarged(p.whole);
        const Turn turn(degrees);
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = taken(large, i, turn, 0, 0).most();
        return out;
    }

    // What a pixel of the screen takes from a large picture that is turned and then moved.
    Votes taken(const TurnPicture& large, size_t i, const Turn& turn, float dx, float dy) const {
        const float u = float(int(i) % size_) + 0.5f - cx_ - dx, v = float(int(i) / size_) + 0.5f - cy_ - dy;
        Votes votes;
        for (const Sample& s : samples()) {
            const Vec q = turn(u + s.x, v + s.y);
            votes.add(large.at(kLarge * q.x, kLarge * q.y), s.weight);
        }
        return votes;
    }

    // to_a, to_b: how much each is turned here, one forwards and the other backwards.
    std::vector<uint8_t> between(const Parts& a, const Parts& b, float to_a, float to_b) const {
        const float t = to_a / (to_a - to_b);
        const bool first = t < 0.5f;
        const Parts& near = first ? a : b;
        const size_t n = size_t(size_), count = n * n;
        struct Movement {
            float dx, dy;
            bool turns;
        };
        std::vector<Movement> movements;
        for (int i = 0; i < 49; ++i)
            movements.push_back({float(i % 7 - 3) / 2, float(i / 7 - 3) / 2, true});
        for (int i = 0; i < 9; ++i)
            movements.push_back({float(i % 3 - 1) / 2, float(i / 3 - 1) / 2, false});
        const Turn still(0), turn_a(to_a), turn_b(to_b);
        std::vector<float> best(count, 1e9f), cost(count);
        std::vector<uint8_t> which(count);
        for (size_t m = 0; m < movements.size(); ++m) {
            const Movement& move = movements[m];
            const Turn &ta = move.turns ? turn_a : still, &tb = move.turns ? turn_b : still;
            for (size_t i = 0; i < count; ++i) {
                const float u = float(i % n) + 0.5f - cx_, v = float(i / n) + 0.5f - cy_;
                const Soft &p = soft_at(a, ta(u - t * move.dx, v - t * move.dy)),
                           &q = soft_at(b, tb(u + (1 - t) * move.dx, v + (1 - t) * move.dy));
                cost[i] = std::min(0.9f, std::fabs(p[0] - q[0]) + std::fabs(p[1] - q[1]) + std::fabs(p[2] - q[2]) +
                                             1.2f * std::fabs(p[3] - q[3]));
            }
            blur(cost);
            // The least movement that is as good, and turning before staying: only the light stays.
            const float more = 0.018f * std::sqrt(move.dx * move.dx + move.dy * move.dy) +
                               (move.turns ? 0.0f : 0.02f);
            for (size_t i = 0; i < count; ++i)
                if (cost[i] + more < best[i]) {
                    best[i] = cost[i] + more;
                    which[i] = uint8_t(m);
                }
        }
        std::vector<uint8_t> out(count);
        const float part = first ? t : t - 1;
        const Turn& turn = first ? turn_a : turn_b;
        for (size_t i = 0; i < count; ++i) {
            const Movement& move = movements[which[i]];
            out[i] = taken(near.large, i, move.turns ? turn : still, part * move.dx, part * move.dy).most();
        }
        if (!near.arms.ink.empty())
            for (size_t i = 0; i < count; ++i)
                if (const uint8_t ink = taken(near.arms, i, turn, 0, 0).most(0.22f); ink != kNoInk)
                    out[i] = ink;
        tidy(out, as_it_is(a), as_it_is(b), first);
        put_details(out, a, b, to_a, to_b, t);
        return out;
    }

    void blur(std::vector<float>& v) const {
        static const std::array<float, 7> weights = [] {
            std::array<float, 7> w{};
            float sum = 0;
            for (int i = 0; i < 7; ++i)
                sum += w[size_t(i)] = std::exp(-float((i - 3) * (i - 3)) / (2 * 0.9f * 0.9f));
            for (float& x : w)
                x /= sum;
            return w;
        }();
        const int n = size_;
        std::vector<float> line(size_t(n) + 6);
        for (const int step : {1, n})
            for (int l = 0; l < n; ++l) {
                float* at = &v[size_t(step == 1 ? l * n : l)];
                for (int i = -3; i < n + 3; ++i)
                    line[size_t(i + 3)] = at[std::clamp(i, 0, n - 1) * step];
                for (int i = 0; i < n; ++i) {
                    float sum = 0;
                    for (size_t j = 0; j < 7; ++j)
                        sum += weights[j] * line[size_t(i) + j];
                    at[i * step] = sum;
                }
            }
    }

    // The outline stays where both pictures have it in the same place; no loose pixels and no holes of one.
    void tidy(std::vector<uint8_t>& out, const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, bool first) const {
        const int n = size_;
        const std::vector<uint8_t>& near = first ? a : b;
        const auto all_around = [&](int i, auto&& test) {
            for (int j = 0; j < 9; ++j) {
                const int x = i % n + j % 3 - 1, y = i / n + j / 3 - 1;
                if (x >= 0 && y >= 0 && x < n && y < n && !test(size_t(y * n + x)))
                    return false;
            }
            return true;
        };
        for (int i = 0; i < n * n; ++i) {
            const size_t at = size_t(i);
            if ((near[at] == kNoInk || out[at] == kNoInk) &&
                all_around(i, [&](size_t j) { return (a[j] == kNoInk) == (b[j] == kNoInk); }))
                out[at] = near[at];
        }
        const std::vector<uint8_t> from = out;
        const auto ink = [&](int x, int y) { return x < 0 || y < 0 || x >= n || y >= n ? kNoInk : from[size_t(y * n + x)]; };
        for (int i = 0; i < n * n; ++i) {
            const int x = i % n, y = i / n;
            if (from[size_t(i)] != kNoInk) {
                int there = 0;
                for (int j = 0; j < 9; ++j)
                    there += ink(x + j % 3 - 1, y + j / 3 - 1) != kNoInk;
                if (there <= 1)
                    out[size_t(i)] = kNoInk;
            } else {
                const uint8_t sides[] = {ink(x, y - 1), ink(x, y + 1), ink(x - 1, y), ink(x + 1, y)};
                if (std::none_of(std::begin(sides), std::end(sides), [](uint8_t s) { return s == kNoInk; })) {
                    Votes votes;
                    for (const uint8_t s : sides)
                        votes.add(s, 1);
                    out[size_t(i)] = votes.most();
                }
            }
        }
    }

    void put_details(std::vector<uint8_t>& out, const Parts& a, const Parts& b, float to_a, float to_b, float t) const {
        constexpr float kFar = 4.5f; // pixels from where it should be to the same one in the next picture
        struct Pair {
            float far;
            size_t a, b;
        };
        std::vector<Pair> pairs;
        const Turn whole(to_b - to_a), on_a(-to_a), on_b(-to_b);
        for (size_t i = 0; i < a.details.size(); ++i)
            for (size_t j = 0; j < b.details.size(); ++j) {
                const Detail &p = a.details[i], &q = b.details[j];
                const Vec to = whole(p.x, p.y);
                const float far = std::min(std::hypot(to.x - q.x, to.y - q.y), std::hypot(p.x - q.x, p.y - q.y) + 0.7f);
                if (far < kFar)
                    pairs.push_back({far, i, j});
            }
        std::sort(pairs.begin(), pairs.end(), [](const Pair& p, const Pair& q) { return p.far < q.far; });
        std::vector<uint8_t> used_a(a.details.size()), used_b(b.details.size());
        const auto put = [&](Vec at, const Detail& d) {
            const int x0 = int(std::floor(at.x + d.first_x + cx_)), y0 = int(std::floor(at.y + d.first_y + cy_));
            for (const Dot& dot : d.dots) {
                const int x = x0 + dot.x, y = y0 + dot.y;
                if (x < 0 || y < 0 || x >= size_ || y >= size_)
                    continue;
                if (uint8_t& ink = out[size_t(y) * size_t(size_) + size_t(x)]; d.loose || ink != kNoInk)
                    ink = dot.ink;
            }
        };
        for (const Pair& pair : pairs) {
            if (used_a[pair.a] || used_b[pair.b])
                continue;
            used_a[pair.a] = used_b[pair.b] = 1;
            const Detail &p = a.details[pair.a], &q = b.details[pair.b];
            const Vec from = on_a(p.x, p.y), to = on_b(q.x, q.y);
            put({from.x + t * (to.x - from.x), from.y + t * (to.y - from.y)}, t < 0.5f ? p : q);
        }
        for (size_t i = 0; t < 0.5f && i < a.details.size(); ++i)
            if (!used_a[i])
                put(on_a(a.details[i].x, a.details[i].y), a.details[i]);
        for (size_t i = 0; t >= 0.5f && i < b.details.size(); ++i)
            if (!used_b[i])
                put(on_b(b.details[i].x, b.details[i].y), b.details[i]);
    }

    int size_;
    float cx_, cy_;
    std::unique_ptr<TurretArt> turret_; // drawn in its own way
    std::array<float, 16> light_{};
    std::array<Soft, 16> colours_{};
    std::array<Parts, 8> pictures_;
    std::mutex mutex_;
    std::array<std::shared_ptr<const TurnFrame>, kSteps> frames_;
};

TurnArt::TurnArt(std::array<TurnPicture, 8> pictures, int base, float fx, float fy, bool redrawn, bool lit)
    : pictures_(std::move(pictures)), base_(base), fx_(fx), fy_(fy), redrawn_(redrawn), lit_(lit) {
    float reach = 0;
    for (const TurnPicture& p : pictures_)
        for (int y = 0; y < p.height; ++y)
            for (int x = 0; x < p.width; ++x)
                if (p.ink[size_t(y) * size_t(p.width) + size_t(x)] != kNoInk) {
                    const float dx = std::fabs(float(x) + 0.5f - p.px) + 0.5f, dy = std::fabs(float(y) + 0.5f - p.py) + 0.5f;
                    reach = std::max(reach, dx * dx + dy * dy);
                }
    size_ = 2 * (int(std::ceil(std::sqrt(reach))) + 2);
    finish();
    if (lit_)
        take_light_out();
}

std::shared_ptr<TurnArt> TurnArt::turret(const std::array<std::vector<uint8_t>, 8>& pictures) {
    std::shared_ptr<TurnArt> art(new TurnArt);
    art->turret_ = true;
    art->size_ = 32;
    art->fx_ = kDomeX - 16;
    art->fy_ = kDomeY - 16;
    for (int k = 0; k < 8; ++k)
        art->pictures_[size_t(k)] = {32, 32, kDomeX, kDomeY, 45.0f * float(k), pictures[size_t(k)]};
    art->finish();
    return art;
}

void TurnArt::finish() {
    for (const TurnPicture& p : pictures_)
        count_ += !p.ink.empty();
    if (count_ > 1) // where the game has none, the one before it (or after) turned further
        for (int k = 0; k < 8; ++k)
            if (pictures_[size_t(k)].ink.empty())
                for (int d : {7, 1, 6, 2, 5, 3, 4})
                    if (const TurnPicture& near = pictures_[size_t((k + d) % 8)]; !near.ink.empty()) {
                        pictures_[size_t(k)] = near;
                        break;
                    }
    large_ = enlarged(pictures_[size_t(base_)]);
}

void TurnArt::palette(const TurnPalette& p) {
    const auto light = [](const TurnPalette& q) {
        int sum = 0;
        for (const uint16_t c : q)
            sum += (c >> 8 & 15) + (c >> 4 & 15) + (c & 15);
        return sum;
    };
    const std::lock_guard lock(mutex_);
    if (light(p) <= light(palette_))
        return;
    palette_ = p;
    between_.reset();
}

std::shared_ptr<const TurnFrame> TurnArt::frame(float degrees, bool between, bool mirrored) const {
    const int step = (int(std::lround(degrees * float(kTurnSteps) / 360.0f)) % kTurnSteps + kTurnSteps) % kTurnSteps;
    std::shared_ptr<BetweenArt> art;
    {
        const std::lock_guard lock(mutex_);
        if (turret_ || (between && redrawn_ && count_ > 1)) {
            if (!between_) {
                between_ = std::make_shared<BetweenArt>(pictures_, size_, centre_x(), centre_y(), turret_, palette_);
                BetweenArt::make_all(between_);
            }
            art = between_;
        } else {
            auto& known = frames_[step | (mirrored ? 1024 : 0)];
            if (!known) {
                auto f = std::make_shared<TurnFrame>();
                const float angle = float(step) * 360.0f / float(kTurnSteps);
                f->size = size_;
                f->ink = lit_ ? relit(angle) : turned(large_, angle, mirrored);
                known = std::move(f);
            }
            return known;
        }
    }
    return art->frame(degrees);
}

// p (eight times larger) turned from its own angle to this one.
std::vector<uint8_t> TurnArt::turned(const TurnPicture& p, float degrees, bool mirrored) const {
    std::vector<uint8_t> out(size_t(size_) * size_t(size_), kNoInk);
    const Turn turn(degrees - p.angle);
    const float quarters = std::remainder(degrees - p.angle, 90.0f);
    for (int y = 0; y < size_; ++y)
        for (int x = 0; x < size_; ++x) {
            Votes votes;
            for (const Sample& s : samples()) {
                const bool whole = std::fabs(quarters) < 0.01f; // the picture as it is
                const Vec q = turn(float(x) + 0.5f + (whole ? 0 : s.x) - centre_x(), float(y) + 0.5f + (whole ? 0 : s.y) - centre_y());
                votes.add(p.at(kLarge * q.x, mirrored ? -kLarge * q.y : kLarge * q.y), s.weight);
            }
            out[size_t(y) * size_t(size_) + size_t(x)] = votes.most();
        }
    return out;
}

// Its eight pictures have the light in the same place of the screen: their average is the light, and what the base
// picture has over it is its own relief. Its shadow is what does not turn with it.
void TurnArt::take_light_out() {
    const size_t n = size_t(size_);
    const auto place = [&](size_t i) { return Vec{float(i % n) + 0.5f - centre_x(), float(i / n) + 0.5f - centre_y()}; };
    std::vector<float> sum(n * n), seen(n * n);
    const TurnPicture& base = pictures_[size_t(base_)];
    unlit_.resize(n * n);
    std::vector<int> dark(n * n);
    for (size_t i = 0; i < n * n; ++i) {
        const Vec p = place(i);
        unlit_[i] = base.at(p.x, p.y);
        for (const TurnPicture& picture : pictures_) {
            if (const int level = ramp_of(picture.at(p.x, p.y)); level >= 0) {
                sum[i] += float(level);
                seen[i] += 1;
            }
            const Vec q = Turn(base.angle - picture.angle)(p.x, p.y);
            const uint8_t ink = picture.at(q.x, q.y);
            dark[i] += ink != kNoInk && ramp_of(ink) < 0;
        }
    }
    smooth(sum, size_);
    smooth(seen, size_);
    for (int pass = 0; pass < 30; ++pass) { // the light goes on past the edges
        std::vector<float> s = sum, w = seen;
        smooth(s, size_);
        smooth(w, size_);
        for (size_t i = 0; i < n * n; ++i)
            if (seen[i] < 0.001f) {
                sum[i] = s[i];
                seen[i] = w[i];
            }
    }
    light_.resize(n * n);
    relief_.resize(n * n);
    for (size_t i = 0; i < n * n; ++i)
        light_[i] = seen[i] > 0 ? sum[i] / seen[i] : 0;
    for (int pass = 0; pass < 6; ++pass) { // from the outside inwards
        std::vector<size_t> out;
        for (size_t i = 0; i < n * n; ++i) {
            const auto open = [&](bool there, size_t j) { return there && unlit_[j] == kNoInk; };
            if (unlit_[i] == kShadowInk && dark[i] < 4 &&
                (open(i % n > 0, i - 1) || open(i % n < n - 1, i + 1) || open(i >= n, i - n) || open(i + n < n * n, i + n)))
                out.push_back(i);
        }
        for (const size_t i : out)
            unlit_[i] = kNoInk;
    }
    for (size_t i = 0; i < n * n; ++i)
        if (const int level = ramp_of(unlit_[i]); level >= 0)
            relief_[i] = float(level) - light_[i];
    large_unlit_ = enlarged({size_, size_, centre_x(), centre_y(), base.angle, unlit_});
}

std::vector<uint8_t> TurnArt::relit(float degrees) const {
    const size_t n = size_t(size_);
    std::vector<uint8_t> body = turned(large_unlit_, degrees, false), out(n * n, kNoInk);
    const Turn turn(degrees - pictures_[size_t(base_)].angle);
    for (size_t i = 0; i < n * n; ++i) {
        if (ramp_of(body[i]) < 0)
            continue;
        const Vec q = turn(float(i % n) + 0.5f - centre_x(), float(i / n) + 0.5f - centre_y());
        const int x = std::clamp(int(q.x + centre_x()), 0, size_ - 1), y = std::clamp(int(q.y + centre_y()), 0, size_ - 1);
        const float level = light_[i] + relief_[size_t(y) * n + size_t(x)];
        body[i] = kRamp[size_t(std::clamp(int(std::lround(level)), 0, int(std::size(kRamp)) - 1))];
    }
    for (size_t i = 0; i < n * n; ++i) // its shadow, one pixel to the right and down as the game draws it
        if (body[i] != kNoInk)
            out[i] = body[i];
        else if (i % n > 0 && i >= n && body[i - n - 1] != kNoInk)
            out[i] = kShadowInk;
    return out;
}

} // namespace x2::modern
