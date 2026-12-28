// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "modern/turn_art.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace x2::modern {

namespace {

constexpr int kSub = 4; // samples per pixel on each axis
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

struct Colour {
    float r, g, b;
};
Colour colour_of(uint16_t c) {
    return {float(c >> 8 & 15) * 17, float(c >> 4 & 15) * 17, float(c & 15) * 17};
}

// The turrets of level 5: the centre and the reach of the dome in the 32 x 32 picture, and its gun.
constexpr float kDomeX = 15.5f, kDomeY = 14.5f, kDome = 10.6f, kGun = 2.9f, kGunLength = 13.6f;
bool in_turret(float u, float v, float degrees, float more) {
    const Vec p = Turn(degrees)(u, v);
    return u * u + v * v < (kDome + more) * (kDome + more) ||
           (std::fabs(p.x) < kGun + more && p.y < 0 && p.y > -kGunLength - more);
}

} // namespace

TurnArt::TurnArt(std::array<TurnPicture, 8> pictures, int base, float fx, float fy, bool lit)
    : pictures_(std::move(pictures)), base_(base), fx_(fx), fy_(fy), lit_(lit) {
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
    // The plate: at each place, the colour most of the pictures that show it have there.
    art->plate_.resize(32 * 32);
    for (int i = 0; i < 32 * 32; ++i) {
        const float u = float(i % 32) + 0.5f - kDomeX, v = float(i / 32) + 0.5f - kDomeY;
        int seen[16] = {}, any[16] = {};
        for (int k = 0; k < 8; ++k) {
            ++any[pictures[size_t(k)][size_t(i)] & 15];
            if (!in_turret(u, v, 45.0f * float(k), 0.8f))
                ++seen[pictures[size_t(k)][size_t(i)] & 15];
        }
        const int* most = std::max_element(seen, seen + 16);
        art->plate_[size_t(i)] = uint8_t(*most ? most - seen : std::max_element(any, any + 16) - any);
    }
    for (int k = 0; k < 8; ++k) {
        TurnPicture& p = art->pictures_[size_t(k)];
        p.width = p.height = 32;
        p.px = kDomeX;
        p.py = kDomeY;
        p.angle = 45.0f * float(k);
        p.ink = pictures[size_t(k)];
        for (int i = 0; i < 32 * 32; ++i)
            if (!in_turret(float(i % 32) + 0.5f - kDomeX, float(i / 32) + 0.5f - kDomeY, p.angle, 0))
                p.ink[size_t(i)] = kNoInk;
    }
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
    for (int k = 0; k < 8; ++k)
        if (!pictures_[size_t(k)].ink.empty())
            large_[size_t(k)] = doubled(doubled(pictures_[size_t(k)]));
}

void TurnArt::palette(const TurnPalette& p) {
    const std::lock_guard lock(mutex_);
    if (p == palette_)
        return;
    palette_ = p;
    frames_.clear();
    for (auto& f : flows_)
        f.reset();
}

std::shared_ptr<const TurnFrame> TurnArt::frame(float degrees, bool between, bool mirrored) const {
    const int step = (int(std::lround(degrees * float(kTurnSteps) / 360.0f)) % kTurnSteps + kTurnSteps) % kTurnSteps;
    between = turret_ || (between && can_blend());
    if (between)
        mirrored = false; // the game's pictures are mirrored already
    const std::lock_guard lock(mutex_);
    auto& known = frames_[step | (between ? 1024 : 0) | (mirrored ? 2048 : 0)];
    if (!known) {
        auto f = std::make_shared<TurnFrame>();
        const float angle = float(step) * 360.0f / float(kTurnSteps);
        f->size = size_;
        f->ink = between ? blended(step) : lit_ ? relit(angle) : turned(large_[size_t(base_)], angle, mirrored);
        if (turret_)
            f->ink = on_plate(std::move(f->ink), angle);
        known = std::move(f);
    }
    return known;
}

// p (four times larger) turned from its own angle to this one: at each pixel the colour that covers most of it.
std::vector<uint8_t> TurnArt::turned(const TurnPicture& p, float degrees, bool mirrored) const {
    std::vector<uint8_t> out(size_t(size_) * size_t(size_), kNoInk);
    const Turn turn(degrees - p.angle);
    for (int y = 0; y < size_; ++y)
        for (int x = 0; x < size_; ++x) {
            int covers[16] = {}, inked = 0;
            for (int i = 0; i < kSub * kSub; ++i) {
                const Vec q = turn(float(x) + (float(i % kSub) + 0.5f) / kSub - centre_x(),
                                   float(y) + (float(i / kSub) + 0.5f) / kSub - centre_y());
                if (const uint8_t ink = p.at(4 * q.x, mirrored ? -4 * q.y : 4 * q.y); ink != kNoInk) {
                    ++covers[ink & 15];
                    ++inked;
                }
            }
            if (2 * inked >= kSub * kSub)
                out[size_t(y) * size_t(size_) + size_t(x)] = uint8_t(std::max_element(covers, covers + 16) - covers);
        }
    return out;
}

// Both pictures are turned to the angle halfway; around each pixel, the small shift that best takes one to the other.
const TurnArt::Flow& TurnArt::flow(int k) const {
    auto& known = flows_[size_t(k)];
    if (known)
        return *known;
    known = std::make_unique<Flow>();
    constexpr int kReach = 2;
    const size_t n = size_t(size_), count = n * n;
    const float half = 45.0f * float(k) + 22.5f;
    const auto average = [&](const TurnPicture& p) {
        std::vector<Colour> to(count);
        const Turn turn(half - p.angle);
        for (size_t i = 0; i < count; ++i) {
            Colour sum{};
            for (int j = 0; j < kSub * kSub; ++j) {
                const Vec q = turn(float(i % n) + (float(j % kSub) + 0.5f) / kSub - centre_x(),
                                   float(i / n) + (float(j / kSub) + 0.5f) / kSub - centre_y());
                const uint8_t ink = p.at(q.x, q.y);
                const Colour c = ink == kNoInk ? Colour{-160, -160, -160} : colour_of(palette_[ink & 15]);
                sum = {sum.r + c.r, sum.g + c.g, sum.b + c.b};
            }
            to[i] = {sum.r / (kSub * kSub), sum.g / (kSub * kSub), sum.b / (kSub * kSub)};
        }
        return to;
    };
    const std::vector<Colour> a = average(pictures_[size_t(k)]), b = average(pictures_[size_t((k + 1) % 8)]);
    std::vector<float> best(count, 1e9f);
    known->x.assign(count, 0);
    known->y.assign(count, 0);
    std::vector<float> cost(count);
    for (int dy = -kReach; dy <= kReach; ++dy)
        for (int dx = -kReach; dx <= kReach; ++dx) {
            for (size_t i = 0; i < count; ++i) {
                const int x = std::clamp(int(i % n) + dx, 0, size_ - 1), y = std::clamp(int(i / n) + dy, 0, size_ - 1);
                const Colour &p = a[i], &q = b[size_t(y) * n + size_t(x)];
                cost[i] = std::fabs(p.r - q.r) + std::fabs(p.g - q.g) + std::fabs(p.b - q.b);
            }
            for (int pass = 0; pass < 4; ++pass)
                smooth(cost, size_);
            const float far = 6.0f * std::sqrt(float(dx * dx + dy * dy)); // the nearest one that is as good
            for (size_t i = 0; i < count; ++i)
                if (cost[i] + far < best[i]) {
                    best[i] = cost[i] + far;
                    known->x[i] = float(dx);
                    known->y[i] = float(dy);
                }
        }
    for (int pass = 0; pass < 4; ++pass) {
        smooth(known->x, size_);
        smooth(known->y, size_);
    }
    return *known;
}

std::vector<uint8_t> TurnArt::blended(int step) const {
    constexpr int kBetween = kTurnSteps / 8;
    const int k = step / kBetween;
    const size_t n = size_t(size_);
    std::vector<uint8_t> out(n * n, kNoInk);
    const TurnPicture &a = large_[size_t(k)], &b = large_[size_t((k + 1) % 8)];
    const float t = float(step % kBetween) / kBetween, angle = 45.0f * (float(k) + t);
    if (step % kBetween == 0 && std::fabs(std::remainder(pictures_[size_t(k)].angle - angle, 360.0f)) < 0.1f) {
        for (size_t i = 0; i < out.size(); ++i) // the game's own
            out[i] = pictures_[size_t(k)].at(float(i % n) + 0.5f - centre_x(), float(i / n) + 0.5f - centre_y());
        return out;
    }
    const Flow& f = flow(k);
    // The shapes go from one to the other evenly; the colours are mixed only around the middle, which keeps them clean.
    const float mix = std::clamp((t - 0.5f) * 2.2f + 0.5f, 0.001f, 0.999f);
    const Turn turn_a(angle - a.angle), turn_b(angle - b.angle), carried(-(45.0f * t - 22.5f));
    Colour colours[16];
    bool used[16] = {};
    for (int i = 0; i < 16; ++i)
        colours[i] = colour_of(palette_[size_t(i)]);
    for (const TurnPicture* p : {&pictures_[size_t(k)], &pictures_[size_t((k + 1) % 8)]})
        for (const uint8_t ink : p->ink)
            if (ink != kNoInk)
                used[ink & 15] = true;
    for (size_t i = 0; i < out.size(); ++i) {
        const Vec d = carried(f.x[i], f.y[i]);
        float covered = 0, weight = 0;
        Colour sum{};
        for (int j = 0; j < kSub * kSub; ++j) {
            const float u = float(i % n) + (float(j % kSub) + 0.5f) / kSub - centre_x(),
                        v = float(i / n) + (float(j / kSub) + 0.5f) / kSub - centre_y();
            const Vec p = turn_a(u - t * d.x, v - t * d.y), q = turn_b(u + (1 - t) * d.x, v + (1 - t) * d.y);
            const uint8_t ink_a = a.at(4 * p.x, 4 * p.y), ink_b = b.at(4 * q.x, 4 * q.y);
            if (ink_a != kNoInk) {
                const Colour& c = colours[ink_a & 15];
                covered += 1 - t;
                weight += 1 - mix;
                sum = {sum.r + (1 - mix) * c.r, sum.g + (1 - mix) * c.g, sum.b + (1 - mix) * c.b};
            }
            if (ink_b != kNoInk) {
                const Colour& c = colours[ink_b & 15];
                covered += t;
                weight += mix;
                sum = {sum.r + mix * c.r, sum.g + mix * c.g, sum.b + mix * c.b};
            }
        }
        if (2 * covered < kSub * kSub)
            continue;
        float nearest = 1e9f;
        for (int ink = 0; ink < 16; ++ink)
            if (used[ink]) {
                const float r = sum.r / weight - colours[ink].r, g = sum.g / weight - colours[ink].g,
                            l = sum.b / weight - colours[ink].b, d2 = r * r + g * g + l * l;
                if (d2 < nearest) {
                    nearest = d2;
                    out[i] = uint8_t(ink);
                }
            }
    }
    return out;
}

// The dome on its plate, with the shadow of its gun. The plate has the shadow of the dome.
std::vector<uint8_t> TurnArt::on_plate(std::vector<uint8_t> dome, float degrees) const {
    std::vector<uint8_t> out = plate_;
    const Turn turn(degrees);
    for (int i = 0; i < 32 * 32; ++i) {
        const float u = float(i % 32) + 0.5f - kDomeX - 3, v = float(i / 32) + 0.5f - kDomeY - 3;
        const Vec gun = turn(u, v);
        if (std::fabs(gun.x) < 2.6f && gun.y < 0 && gun.y > -13.2f && u * u + v * v > kDome * kDome)
            out[size_t(i)] = kShadowInk;
    }
    for (int i = 0; i < 32 * 32; ++i)
        if (dome[size_t(i)] != kNoInk)
            out[size_t(i)] = dome[size_t(i)];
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
    large_unlit_ = doubled(doubled({size_, size_, centre_x(), centre_y(), base.angle, unlit_}));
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
