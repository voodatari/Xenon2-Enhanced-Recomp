// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "modern/turn_art.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iterator>
#include <memory>
#include <semaphore>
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

constexpr int kSmooth = 4; // how much larger the ones below are

// Four times larger, with every edge as a smooth line: the steps of the pixels are only right for the angle they were
// drawn at. Each place takes the colour there is most of around it. What would be lost that way (points, thin lines,
// dots) stays as it was.
TurnPicture smoothed(const TurnPicture& p) {
    constexpr int kAround = 2 * kSmooth, kReach = 7;
    constexpr float kEven = 0.8f * float(kSmooth);
    const TurnPicture large = doubled(doubled(p));
    TurnPicture was;
    const int w = was.width = large.width + 2 * kAround, h = was.height = large.height + 2 * kAround;
    was.px = large.px + float(kAround);
    was.py = large.py + float(kAround);
    was.angle = p.angle;
    was.ink.assign(size_t(w) * size_t(h), kNoInk);
    for (int y = 0; y < large.height; ++y)
        std::copy_n(&large.ink[size_t(y) * size_t(large.width)], large.width,
                    &was.ink[size_t(y + kAround) * size_t(w) + kAround]);
    float weights[2 * kReach + 1], sum = 0;
    for (int i = -kReach; i <= kReach; ++i)
        sum += weights[i + kReach] = std::exp(-float(i * i) / (2 * kEven * kEven));
    for (float& x : weights)
        x /= sum;
    std::vector<float> most(was.ink.size(), 0.0f), now(most.size()), next(most.size());
    TurnPicture out = was;
    for (int ink = 0; ink <= 16; ++ink) {
        const uint8_t own = ink == 16 ? kNoInk : uint8_t(ink);
        bool any = false;
        for (size_t i = 0; i < now.size(); ++i) {
            now[i] = was.ink[i] == own ? 1.0f : 0.0f;
            any = any || now[i] > 0;
        }
        if (!any)
            continue;
        std::fill(next.begin(), next.end(), 0.0f);
        for (int y = 0; y < h; ++y)
            for (int i = std::max(-kReach, -y); i <= std::min(kReach, h - 1 - y); ++i) {
                const float* from = &now[size_t(y + i) * size_t(w)];
                float* to = &next[size_t(y) * size_t(w)];
                for (int x = 0; x < w; ++x)
                    to[x] += weights[i + kReach] * from[x];
            }
        for (int y = 0; y < h; ++y)
            for (int x = kReach; x < w - kReach; ++x) {
                const size_t at = size_t(y) * size_t(w) + size_t(x);
                float v = 0;
                for (int i = -kReach; i <= kReach; ++i)
                    v += weights[i + kReach] * next[size_t(int(at) + i)];
                if (v > most[at]) {
                    most[at] = v;
                    out.ink[at] = own;
                }
            }
    }
    const TurnPicture lines = out;
    constexpr int kNear = 2, kBack = 4;
    for (int y = kBack; y < h - kBack; ++y)
        for (int x = kBack; x < w - kBack; ++x) {
            const uint8_t own = was.ink[size_t(y * w + x)];
            if (lines.ink[size_t(y * w + x)] == own)
                continue;
            bool lost = true;
            for (int j = -kNear; j <= kNear && lost; ++j)
                for (int i = -kNear; i <= kNear && lost; ++i)
                    lost = lines.ink[size_t((y + j) * w + x + i)] != own;
            for (int j = -kBack; j <= kBack && lost; ++j)
                for (int i = -kBack; i <= kBack; ++i)
                    if (const size_t at = size_t((y + j) * w + x + i); i * i + j * j <= kBack * kBack && was.ink[at] == own)
                        out.ink[at] = own;
        }
    return out;
}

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

// The turrets of level 5: the centre of the dome in the 32 x 32 picture, and how far it goes; the gun comes out of it.
constexpr float kDomeX = 15.5f, kDomeY = 14.5f, kDomeReach = 11.6f, kGunSide = 2.6f, kGunReach = 14.6f;

struct Dot {
    int x, y; // from the first one
    uint8_t ink;
};
struct Detail {
    float x, y;             // its centre, from the centre of the turn
    float first_x, first_y; // its first pixel, from its centre
    std::vector<Dot> dots;
    bool loose; // outside the rest of the picture
};

uint8_t ink_at(const TurnPicture& p, int x, int y) {
    return x < 0 || y < 0 || x >= p.width || y >= p.height ? kNoInk : p.ink[size_t(y) * size_t(p.width) + size_t(x)];
}

float light_of(uint16_t c) {
    return (0.3f * float(c >> 8 & 15) + 0.59f * float(c >> 4 & 15) + 0.11f * float(c & 15)) / 15;
}

// The glints: up to four pixels lighter than what is around them. And the loose dots around some enemies.
void take_details(TurnPicture& p, std::vector<Detail>& details, const std::array<float, 16>& lights) {
    constexpr float kLighter = 0.16f;
    const TurnPicture from = p;
    const int w = p.width, h = p.height;
    const auto light = [&](int x, int y) {
        const uint8_t ink = ink_at(from, x, y);
        return ink == kNoInk ? 0.0f : lights[ink & 15];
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
                    other += lights[ink & 15];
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

// A picture turned over along the way it looks to. All its pixels stay whole: that way is a multiple of 45 degrees.
TurnPicture turned_over(const TurnPicture& p) {
    if (p.ink.empty())
        return p;
    TurnPicture out;
    const int half = std::max(p.width, p.height) + 2;
    out.width = out.height = 2 * half;
    out.px = float(half) + p.px - std::floor(p.px);
    out.py = float(half) + p.py - std::floor(p.py);
    out.angle = p.angle;
    out.ink.resize(size_t(out.width) * size_t(out.height));
    const float c = std::cos(2 * p.angle * kDegrees), s = std::sin(2 * p.angle * kDegrees);
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            const float u = float(x) + 0.5f - out.px, v = float(y) + 0.5f - out.py;
            out.ink[size_t(y * out.width + x)] = p.at(u * c + v * s + 0.001f, u * s - v * c + 0.001f);
        }
    return out;
}

// A picture turned 90 degrees clockwise, pixel by pixel.
TurnPicture quarter(const TurnPicture& p) {
    TurnPicture out;
    out.width = p.height;
    out.height = p.width;
    out.px = float(p.height) - p.py;
    out.py = p.px;
    out.angle = p.angle + 90;
    out.ink.resize(p.ink.size());
    for (int y = 0; y < p.height; ++y)
        for (int x = 0; x < p.width; ++x)
            out.ink[size_t(x * out.width + p.height - 1 - y)] = p.ink[size_t(y * p.width + x)];
    return out;
}

} // namespace

TurnPicture joined(const TurnPicture& a, const TurnPicture& b) {
    TurnPicture out;
    const float left = std::floor(std::max(a.px, b.px)), top = std::floor(std::max(a.py, b.py));
    out.px = left + a.px - std::floor(a.px);
    out.py = top + a.py - std::floor(a.py);
    out.angle = a.angle;
    out.width = int(std::ceil(out.px + std::max(float(a.width) - a.px, float(b.width) - b.px)));
    out.height = int(std::ceil(out.py + std::max(float(a.height) - a.py, float(b.height) - b.py)));
    out.ink.resize(size_t(out.width) * size_t(out.height));
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            const float u = float(x) + 0.5f - out.px, v = float(y) + 0.5f - out.py;
            const uint8_t over = b.at(u, v);
            out.ink[size_t(y * out.width + x)] = over == kNoInk ? a.at(u, v) : over;
        }
    return out;
}

// The pictures of an enemy for each step of its turn. They are made in the background, the ones that are wanted first,
// and nothing waits for them: until one is ready the closest one that is takes its place.
class MadeArt {
public:
    virtual ~MadeArt() = default;
    bool ready() const { return ready_.load(std::memory_order_acquire); }

    std::shared_ptr<const TurnFrame> frame(float degrees, bool wait) {
        const int step = (int(std::lround(degrees * float(kTurnSteps) / 360.0f)) % kTurnSteps + kTurnSteps) % kTurnSteps;
        if (wait) {
            prepare_once();
            make(step);
        }
        wanted_ = step;
        const std::lock_guard lock(mutex_);
        for (int away = 0; away <= kTurnSteps / 32; ++away)
            for (const int at : {step + away, step - away})
                if (const auto& f = frames_[size_t(at + kTurnSteps) % size_t(kTurnSteps)])
                    return f;
        std::shared_ptr<const TurnFrame>& own = nearest_[size_t((step * 8 + kTurnSteps / 2) / kTurnSteps % 8)];
        if (!own) {
            const TurnPicture* p = nullptr;
            float far = 999;
            for (const TurnPicture& q : own_)
                if (const float d = std::fabs(std::remainder(q.angle - degrees, 360.0f)); !q.ink.empty() && d < far) {
                    far = d;
                    p = &q;
                }
            own = std::make_shared<TurnFrame>(as_it_is(*p));
        }
        return own;
    }

    static void start(const std::shared_ptr<MadeArt>& art) {
        std::thread([art] {
            static std::counting_semaphore<8> turns(std::clamp(int(std::thread::hardware_concurrency()) / 3, 1, 4));
            const auto work = [&](auto&& what) {
                turns.acquire();
                what();
                turns.release();
            };
            work([&] { art->prepare_once(); });
            while (art.use_count() > 1) {
                int next = -1;
                {
                    const std::lock_guard lock(art->mutex_);
                    for (int away = 0; away <= kTurnSteps / 2 && next < 0; ++away)
                        for (const int at : {art->wanted_ + away, art->wanted_ - away})
                            if (const int step = (at + kTurnSteps) % kTurnSteps; next < 0 && !art->frames_[size_t(step)])
                                next = step;
                }
                if (next < 0)
                    break;
                work([&] { art->make(next); });
            }
        }).detach();
    }

protected:
    MadeArt(const std::array<TurnPicture, 8>& pictures, int size, float cx, float cy)
        : size_(size), cx_(cx), cy_(cy), own_(pictures) {}
    virtual void prepare() = 0;
    virtual TurnFrame made(float degrees) = 0;

    TurnFrame as_it_is(const TurnPicture& p) const {
        TurnFrame out{size_, std::vector<uint8_t>(size_t(size_) * size_t(size_)), {}};
        for (size_t i = 0; i < out.ink.size(); ++i)
            out.ink[i] = p.at(float(int(i) % size_) + 0.5f - cx_, float(int(i) / size_) + 0.5f - cy_);
        return out;
    }

    int size_;
    float cx_, cy_;
    std::array<TurnPicture, 8> own_; // the game's

private:
    void prepare_once() {
        std::call_once(once_, [this] {
            prepare();
            ready_.store(true, std::memory_order_release);
        });
    }
    void make(int step) {
        {
            const std::lock_guard lock(mutex_);
            if (frames_[size_t(step)])
                return;
        }
        auto f = std::make_shared<TurnFrame>(made(float(step) * 360.0f / float(kTurnSteps)));
        const std::lock_guard lock(mutex_);
        if (!frames_[size_t(step)])
            frames_[size_t(step)] = std::move(f);
    }

    std::once_flag once_;
    std::atomic<bool> ready_{false};
    std::atomic<int> wanted_{0};
    std::mutex mutex_;
    std::array<std::shared_ptr<const TurnFrame>, kTurnSteps> frames_;
    std::array<std::shared_ptr<const TurnFrame>, 8> nearest_;
};

namespace {

using Soft = std::array<float, 4>; // a colour: light, two of hue, and how much there is

// Paints a picture that is between two of the game's. It is told what each pixel comes from, and chooses the pixels as
// whoever draws them would: every spot of 3 x 3 has to look like one that is there in the game's own pictures. A line
// stays a line, and an edge has the steps and the colours in between that its edges have.
class Painter {
public:
    Painter(int size, float cx, float cy, const TurnPalette& palette) : size_(size), cx_(cx), cy_(cy) {
        for (size_t i = 0; i < 16; ++i)
            colours_[i] = colour(palette[i]);
        for (size_t i = 0; i < 17; ++i)
            for (size_t j = 0; j < 17; ++j) {
                const Soft &p = colours_[i], &q = colours_[j];
                far_[i][j] = i == j                  ? 0.0f
                             : i == 16 || j == 16 ? kFarthest
                                                  : std::min(kFarthest, std::fabs(p[0] - q[0]) + std::fabs(p[1] - q[1]) +
                                                                            std::fabs(p[2] - q[2]));
            }
    }
    const std::array<Soft, 17>& colours() const { return colours_; }
    // Picture k, and the same without what is put on it later.
    void add(size_t k, const TurnPicture& whole, const TurnPicture& rest) {
        for (const uint8_t ink : whole.ink)
            if (ink != kNoInk)
                inks_ |= 1u << (ink & 15);
        pads_[k] = padded(whole);
        large_[k] = smoothed(rest);
    }

    // place(i, 0 or 1, u, v): where in the nearer picture, or in the other one, that place of the screen is, for pixel i.
    // round: its outline, or empty.
    template <class Where>
    std::vector<uint8_t> painted(size_t near, size_t other, const std::vector<uint8_t>& round, const Where& place) const {
        const int n = size_;
        const size_t count = size_t(n) * size_t(n);
        static constexpr float kWeights[9] = {0.5f, 0.8f, 0.5f, 0.8f, 1.5f, 0.8f, 0.5f, 0.8f, 0.5f};
        static constexpr float kAll = 6.7f, kKeep = 0.8f, kAway = 0.05f, kOther = 0.02f;
        // What the nearer picture has at each pixel, and the spots of both it may look like.
        constexpr size_t kSpots = 18;
        struct Spot {
            const uint8_t* at;
            int row;
            float cost;
        };
        const TurnPicture& from_large = large_[near];
        std::vector<std::array<float, 17>> wanted(count);
        std::vector<Spot> spots(count * kSpots);
        std::vector<uint8_t> now(count, 16), used(count);
        const size_t pictures[2] = {near, other};
        for (size_t i = 0; i < count; ++i) {
            const float u = float(int(i) % n) + 0.5f - cx_, v = float(int(i) / n) + 0.5f - cy_;
            Soft mean{};
            float ink = 0, all = 0;
            for (int y = 0; y < 6; ++y)
                for (int x = 0; x < 6; ++x) {
                    const float du = (float(x) - 2.5f) / 4, dv = (float(y) - 2.5f) / 4;
                    const float weight = std::exp(-(du * du + dv * dv) / (2 * kSoft * kSoft));
                    const Vec q = place(i, 0, u + du, v + dv);
                    const uint8_t at = from_large.at(kSmooth * q.x, kSmooth * q.y);
                    all += weight;
                    if (at == kNoInk)
                        continue;
                    ink += weight;
                    for (size_t c = 0; c < 3; ++c)
                        mean[c] += weight * colours_[at & 15][c];
                }
            wanted[i].fill(0);
            float least = 1e9f;
            for (size_t c = 0; c < 16; ++c) {
                float far = 0;
                for (size_t j = 0; j < 3 && ink > 0; ++j)
                    far += std::fabs(mean[j] / ink - colours_[c][j]);
                far = ink > 0 ? std::min(far, kFarthest) : kFarthest;
                if (!(inks_ >> c & 1))
                    far = kFarthest;
                wanted[i][c] = kKeep * (far * ink + kFarthest * (all - ink)) / all;
                if (far < least) {
                    least = far;
                    now[i] = uint8_t(c);
                }
            }
            wanted[i][16] = kKeep * kFarthest * ink / all;
            if (ink < 0.5f * all)
                now[i] = 16;
            bool any = ink > 0;
            for (size_t p = 0; p < 2; ++p) {
                const Vec q = place(i, p, u, v);
                const Padded& from = pads_[pictures[p]];
                const float x = q.x + from.px, y = q.y + from.py;
                const int left = int(std::floor(x)), top = int(std::floor(y));
                for (int j = 0; j < 9; ++j) {
                    const int sx = left + j % 3 - 1, sy = top + j / 3 - 1;
                    Spot& spot = spots[i * kSpots + p * 9 + size_t(j)];
                    spot = {from.at(sx, sy), from.width,
                            kAll * (kAway * std::hypot(float(sx) + 0.5f - x, float(sy) + 0.5f - y) + (p ? kOther : 0.0f))};
                    any = any || *spot.at != 16;
                }
            }
            used[i] = any;
        }
        const auto offset = [&](const Spot& s, int j) { return s.at[(j / 3 - 1) * s.row + j % 3 - 1]; };
        std::vector<std::array<float, 17>> votes(count);
        for (int round = 0; round < 6; ++round) {
            votes = wanted;
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x) {
                    const size_t i = size_t(y * n + x);
                    if (!used[i])
                        continue;
                    const float* row[9]; // the colours far from each pixel of the spot
                    for (int j = 0; j < 9; ++j) {
                        const int nx = x + j % 3 - 1, ny = y + j / 3 - 1;
                        row[j] = far_[nx < 0 || ny < 0 || nx >= n || ny >= n ? 16 : now[size_t(ny * n + nx)]].data();
                    }
                    const Spot* best = nullptr;
                    float least = 1e9f;
                    for (size_t s = 0; s < kSpots; ++s) {
                        const Spot& spot = spots[i * kSpots + s];
                        float cost = spot.cost;
                        for (int j = 0; j < 9 && cost < least; ++j)
                            cost += kWeights[j] * row[j][offset(spot, j)];
                        if (cost < least) {
                            least = cost;
                            best = &spot;
                        }
                    }
                    for (int j = 0; j < 9; ++j) {
                        const int nx = x + j % 3 - 1, ny = y + j / 3 - 1;
                        if (nx < 0 || ny < 0 || nx >= n || ny >= n)
                            continue;
                        const float* from = far_[offset(*best, j)].data();
                        std::array<float, 17>& to = votes[size_t(ny * n + nx)];
                        for (size_t c = 0; c < 17; ++c)
                            to[c] += from[c] * (kWeights[j] / kAll);
                    }
                }
            bool same = true;
            for (size_t i = 0; i < count; ++i) {
                const uint8_t ink = uint8_t(std::min_element(votes[i].begin(), votes[i].end()) - votes[i].begin());
                same = same && ink == now[i];
                now[i] = ink;
            }
            if (same)
                break;
        }
        if (round.empty())
            flatten(now);
        for (size_t i = 0; i < round.size(); ++i) {
            if (!round[i])
                now[i] = 16;
            else if (now[i] == 16) { // the nearest one, towards the centre
                const float u = cx_ - float(int(i) % n) - 0.5f, v = cy_ - float(int(i) / n) - 0.5f, r = std::hypot(u, v);
                for (int step = 1; step < 6 && now[i] == 16; ++step)
                    now[i] = now[size_t(int(cy_ - v + v / r * float(step)) * n + int(cx_ - u + u / r * float(step)))];
            }
        }
        for (uint8_t& ink : now)
            if (ink == 16)
                ink = kNoInk;
        return now;
    }

private:
    static constexpr float kFarthest = 0.9f; // between two colours, or a colour and nothing
    static constexpr float kSoft = 0.42f;    // how far a pixel takes its colour from
    static constexpr int kPad = 6;
    struct Padded { // with 16 for nothing, and that all around
        int width = 0, height = 0;
        float px = 0, py = 0;
        std::vector<uint8_t> ink;
        const uint8_t* at(int x, int y) const {
            x = std::clamp(x + kPad, 1, width - 2);
            y = std::clamp(y + kPad, 1, height - 2);
            return &ink[size_t(y) * size_t(width) + size_t(x)];
        }
    };

    static Soft colour(uint16_t c) {
        const float r = float(c >> 8 & 15) / 15, g = float(c >> 4 & 15) / 15, b = float(c & 15) / 15,
                    light = 0.3f * r + 0.59f * g + 0.11f * b;
        return {2 * light, 1.2f * (r - light), 1.2f * (b - light), 1.2f};
    }
    static Padded padded(const TurnPicture& p) {
        Padded out;
        out.width = p.width + 2 * kPad;
        out.height = p.height + 2 * kPad;
        out.px = p.px;
        out.py = p.py;
        out.ink.assign(size_t(out.width) * size_t(out.height), 16);
        for (int y = 0; y < p.height; ++y)
            for (int x = 0; x < p.width; ++x)
                if (const uint8_t ink = p.ink[size_t(y * p.width + x)]; ink != kNoInk)
                    out.ink[size_t((y + kPad) * out.width + x + kPad)] = ink & 15;
        return out;
    }
    // An edge has no bumps of one pixel, nor dents of one.
    void flatten(std::vector<uint8_t>& ink) const {
        const int n = size_;
        const std::vector<uint8_t> from = ink;
        const auto at = [&](int x, int y) { return x < 0 || y < 0 || x >= n || y >= n ? uint8_t(16) : from[size_t(y * n + x)]; };
        constexpr int kSides[4][2] = {{0, 1}, {1, 0}, {0, -1}, {-1, 0}};
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const bool own = at(x, y) != 16;
                for (const auto& s : kSides) { // the side the drawing is on, or the hole is open to
                    int same = 0, other = 0;
                    for (int j = -1; j <= 1; ++j) {
                        const int ax = s[1] * j, ay = s[0] * j;
                        same += (at(x + s[0] + ax, y + s[1] + ay) != 16) == own;
                        other += (at(x - s[0] + ax, y - s[1] + ay) != 16) != own;
                        other += j && (at(x + ax, y + ay) != 16) != own;
                    }
                    if (same == 3 && other == 5) {
                        ink[size_t(y * n + x)] = own ? uint8_t(16) : at(x - s[0], y - s[1]);
                        break;
                    }
                }
            }
    }

    int size_;
    float cx_, cy_;
    std::array<Soft, 17> colours_{};
    std::array<std::array<float, 17>, 17> far_{};
    uint32_t inks_ = 0; // those the pictures have
    std::array<Padded, 8> pads_;
    std::array<TurnPicture, 8> large_;
};

using Tint = std::array<float, 4>; // red, green, blue (0 to 1, times the last one) and how much of the pixel it covers

// The weights of the pixels at -1, 0, 1 and 2, t past the second one.
void catmull_rom(float t, float* w) {
    w[0] = ((-0.5f * t + 1) * t - 0.5f) * t;
    w[1] = (1.5f * t - 2.5f) * t * t + 1;
    w[2] = ((-1.5f * t + 2) * t + 0.5f) * t;
    w[3] = (0.5f * t - 0.5f) * t * t;
}

// Whoever drew the game's pictures put, on every step of a slanted line, a pixel of a colour in between, and gave each
// one its own light. The pictures between them are made the same way, with every tone there is and not only the sixteen:
// what the pixel covers of the nearer picture (Catmull-Rom, which neither blurs nor sharpens it), and its light on the
// way to that of the other one. The lines go over from one to the other near the middle.
class Toner {
public:
    Toner(const TurnPalette& palette, std::initializer_list<const std::array<TurnPicture, 8>*> all) {
        uint32_t inks = 0;
        for (const auto* pictures : all)
            for (const TurnPicture& p : *pictures)
                for (const uint8_t ink : p.ink)
                    if (ink != kNoInk)
                        inks |= 1u << (ink & 15);
        for (size_t i = 0; i < 16; ++i)
            tints_[i] = {float(palette[i] >> 8 & 15) / 15, float(palette[i] >> 4 & 15) / 15, float(palette[i] & 15) / 15};
        for (uint8_t a = 0; a < 16; ++a)
            for (uint8_t b = a; b < 16; ++b) {
                if (!(inks >> a & 1) || !(inks >> b & 1) || (a == b && inks != 1u << a))
                    continue;
                Mix m{a, b, {}, {}, 0};
                float length = 0;
                for (size_t c = 0; c < 3; ++c) {
                    m.from[c] = tints_[a][c];
                    m.by[c] = tints_[b][c] - tints_[a][c];
                    length += m.by[c] * m.by[c];
                }
                m.scale = length > 0 ? 1 / length : 0;
                mixes_.push_back(m);
            }
    }

    // What is at a place of a picture, from its corner. over: seen where the picture has nothing, `du`, `dv` further.
    Tint at(const TurnPicture& p, float x, float y, const TurnPicture* over = nullptr, float du = 0, float dv = 0) const {
        const float u = x - 0.5f, v = y - 0.5f;
        const int left = int(std::floor(u)), top = int(std::floor(v));
        Tint sum{};
        if (!over && (left < -2 || top < -2 || left > p.width || top > p.height))
            return sum;
        float across[4], down[4];
        catmull_rom(u - float(left), across);
        catmull_rom(v - float(top), down);
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i) {
                uint8_t ink = ink_at(p, left + i - 1, top + j - 1);
                if (ink == kNoInk && over)
                    ink = ink_at(*over, int(std::floor(float(left + i) - 0.5f + du)), int(std::floor(float(top + j) - 0.5f + dv)));
                if (ink == kNoInk)
                    continue;
                const float w = across[i] * down[j];
                for (size_t c = 0; c < 3; ++c)
                    sum[c] += w * tints_[ink & 15][c];
                sum[3] += w;
            }
        sum[3] = std::clamp(sum[3], 0.0f, 1.0f);
        for (size_t c = 0; c < 3; ++c)
            sum[c] = std::clamp(sum[c], 0.0f, sum[3]);
        return sum;
    }

    // That of an ink, all of the pixel.
    Tint of(uint8_t ink) const {
        const auto& t = tints_[ink & 15];
        return {t[0], t[1], t[2], 1};
    }

    // The nearer picture on its way to the other one, away of it, 0 to a half: only the light goes over to that one's
    // little by little. The lines are those of one picture: where they do not match, two at once look like none.
    static void towards(std::vector<Tint>& now, const std::vector<Tint>& other, int size, float away) {
        const std::vector<Tint> light = blurred(now, size), other_light = blurred(other, size);
        for (size_t i = 0; i < now.size(); ++i)
            if (light[i][3] > 0.02f && other_light[i][3] > 0.02f)
                for (size_t c = 0; c < 3; ++c)
                    now[i][c] += away * now[i][3] * (other_light[i][c] / other_light[i][3] - light[i][c] / light[i][3]);
    }
    TurnFrame frame(const std::vector<Tint>& from, int size) const {
        TurnFrame out{size, std::vector<uint8_t>(from.size(), kNoInk), std::vector<TurnTone>(from.size())};
        for (size_t i = 0; i < from.size(); ++i)
            if (from[i][3] > 0.04f) {
                out.tone[i] = tone_of(from[i]);
                if (from[i][3] >= 0.5f)
                    out.ink[i] = out.tone[i].mix < 128 ? out.tone[i].a : out.tone[i].b;
            }
        return out;
    }

    static std::vector<Tint> blurred(const std::vector<Tint>& from, int size) {
        constexpr int kReach = 5;
        float weights[2 * kReach + 1], sum = 0;
        for (int i = -kReach; i <= kReach; ++i)
            sum += weights[i + kReach] = std::exp(-float(i * i) / 8.0f);
        std::vector<Tint> now = from, next(from.size());
        for (const int step : {1, size}) {
            for (int y = 0; y < size; ++y)
                for (int x = 0; x < size; ++x) {
                    const int along = step == 1 ? x : y, at = y * size + x;
                    Tint t{};
                    for (int i = std::max(-kReach, -along); i <= std::min(kReach, size - 1 - along); ++i)
                        for (size_t c = 0; c < 4; ++c)
                            t[c] += weights[i + kReach] / sum * now[size_t(at + i * step)][c];
                    next[size_t(at)] = t;
                }
            now.swap(next);
        }
        return now;
    }

private:
    // Two of the picture's inks and how much of each, the closest to a colour: it follows the palette then.
    TurnTone tone_of(const Tint& t) const {
        const float r = t[0] / t[3], g = t[1] / t[3], b = t[2] / t[3];
        TurnTone best;
        float least = 1e9f;
        for (const Mix& m : mixes_) {
            const float x = r - m.from[0], y = g - m.from[1], z = b - m.from[2];
            const float along = std::clamp((x * m.by[0] + y * m.by[1] + z * m.by[2]) * m.scale, 0.0f, 1.0f);
            const float dx = x - along * m.by[0], dy = y - along * m.by[1], dz = z - along * m.by[2];
            if (const float far = dx * dx + dy * dy + dz * dz; far < least) {
                least = far;
                best = {m.a, m.b, uint8_t(std::lround(along * 255)), 0};
            }
        }
        best.cover = uint8_t(std::lround(t[3] * 255));
        return best;
    }

    struct Mix {
        uint8_t a, b;
        float from[3], by[3], scale;
    };
    std::array<std::array<float, 3>, 16> tints_{};
    std::vector<Mix> mixes_;
};

} // namespace

bool none(const std::array<TurnPicture, 8>& pictures) {
    return std::all_of(pictures.begin(), pictures.end(), [](const TurnPicture& p) { return p.ink.empty(); });
}

// The side of the square, with the centre of the turn in its middle, that holds the pictures at every angle.
int size_of(const std::array<TurnPicture, 8>& pictures) {
    float reach = 0;
    for (const TurnPicture& p : pictures)
        for (int y = 0; y < p.height; ++y)
            for (int x = 0; x < p.width; ++x)
                if (p.ink[size_t(y) * size_t(p.width) + size_t(x)] != kNoInk) {
                    const float dx = std::fabs(float(x) + 0.5f - p.px) + 0.5f, dy = std::fabs(float(y) + 0.5f - p.py) + 0.5f;
                    reach = std::max(reach, dx * dx + dy * dy);
                }
    return 2 * (int(std::ceil(std::sqrt(reach))) + 2);
}

// The pictures between the game's own ones, where these are the same drawing made again for each angle. First, how one
// of them fits the next: how much it turns, how far its centre is and how much larger it is, since they were not drawn
// to a ruler. In between, the nearer one is painted in its place.
class FittedArt : public MadeArt {
public:
    // Pictures 45 degrees apart; where the game has none, an empty one. exact: they are one picture turned by quarters,
    // which need no fitting. join: what they are a piece of, or nothing.
    FittedArt(const std::array<TurnPicture, 8>& pictures, const TurnJoin& join, int size, float cx,
              float cy, bool exact, bool soft, const TurnPalette& palette)
        : MadeArt(pictures, size, cx, cy), exact_(exact), painter_(size, cx, cy, palette), whole_(none(join.whole) ? pictures : join.whole),
          rest_(join.rest), whole_size_(size_of(whole_)), part_(!none(join.rest)), soft_(soft),
          toner_(palette, {&pictures, &join.rest}) {
        for (size_t i = 0; i < 16; ++i)
            lights_[i] = light_of(palette[i]);
        for (size_t k = 0; k < 8; ++k)
            for (size_t d = 1; d < 9 && next_[k] == 0; ++d)
                if (!own_[(k + d) % 8].ink.empty())
                    next_[k] = d;
    }

    // A picture of the game, and where in it a place of the screen is.
    struct Place {
        const TurnPicture* picture = nullptr;
        size_t index = 0;
        float a = 1, b = 0, c = 0, d = 1, x = 0, y = 0;
        Vec operator()(float u, float v) const { return {a * u + b * v + x, c * u + d * v + y}; }
    };
    // The nearer picture (and the other one it goes to, if it is wanted) at an angle.
    Place place(float degrees, Place* other = nullptr) {
        degrees = std::fmod(std::fmod(degrees, 360.0f) + 360.0f, 360.0f);
        size_t k = size_t(degrees / 45) % 8;
        while (own_[k].ink.empty())
            k = (k + 7) % 8;
        const float span = 45.0f * float(next_[k]);
        float past = std::fmod(degrees - 45.0f * float(k) + 360.0f, 360.0f);
        const size_t to = (k + next_[k]) % 8;
        if (next_[k] > 2 || (!exact_ && !ready())) { // the game has none near this angle: the closest one, turned
            const bool here = past < span / 2;
            const Place p = turned(here ? k : to, here ? past : past - span);
            if (other)
                *other = p;
            return p;
        }
        const float t = past / span;
        const Fit& f = fit(k);
        const float scale = std::pow(f.scale, t), turn = (span + f.turn) * t;
        // Screen to the first picture; and from there, all the way to the second one.
        const float c = std::cos(turn * kDegrees), s = std::sin(turn * kDegrees);
        Place a{&own_[k], k, c / scale, s / scale, -s / scale, c / scale, 0, 0};
        a.x = -(a.a * f.x + a.b * f.y) * t;
        a.y = -(a.c * f.x + a.d * f.y) * t;
        const float back = (span + f.turn) * kDegrees, cb = std::cos(back) * f.scale, sb = std::sin(back) * f.scale;
        Place b{&own_[to], to, cb * a.a - sb * a.c, cb * a.b - sb * a.d, sb * a.a + cb * a.c, sb * a.b + cb * a.d,
                cb * a.x - sb * a.y + f.x, sb * a.x + cb * a.y + f.y};
        if (t >= 0.5f)
            std::swap(a, b);
        if (other)
            *other = b;
        return a;
    }

protected:
    void prepare() override {
        find_round();
        for (size_t k = 0; k < 8; ++k) {
            if (own_[k].ink.empty())
                continue;
            if (!soft_) {
                TurnPicture rest = own_[k];
                take_details(rest, details_[k], lights_);
                painter_.add(k, own_[k], rest);
            }
            if (!exact_)
                light_[k] = softened(whole_[k], painter_.colours());
        }
        for (size_t k = 0; k < 8; ++k)
            if (!own_[k].ink.empty() && next_[k] <= 2)
                fit(k);
    }

private:
    static constexpr int kFine = 2;
    struct Fit {
        float x = 0, y = 0, turn = 0, scale = 1;
        bool known = false;
    };
    struct Blurred {
        int width = 0, height = 0;
        std::vector<Soft> at;
    };
    static Blurred softened(const TurnPicture& p, const std::array<Soft, 17>& colours) {
        constexpr int kReach = 5, kAround = 4;
        Blurred out;
        const int w = out.width = (p.width + 2 * kAround) * kFine, h = out.height = (p.height + 2 * kAround) * kFine;
        out.at.assign(size_t(w) * size_t(h), Soft{});
        for (int y = 0; y < p.height * kFine; ++y)
            for (int x = 0; x < p.width * kFine; ++x)
                if (const uint8_t ink = p.ink[size_t(y / kFine * p.width + x / kFine)]; ink != kNoInk)
                    out.at[size_t((y + kAround * kFine) * w + x + kAround * kFine)] = colours[ink & 15];
        float weights[2 * kReach + 1], sum = 0;
        for (int i = -kReach; i <= kReach; ++i)
            sum += weights[i + kReach] = std::exp(-float(i * i) / (2 * 1.8f * 1.8f));
        std::vector<Soft> to(out.at.size());
        for (const bool across : {false, true}) {
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    Soft s{};
                    for (int i = -kReach; i <= kReach; ++i) {
                        const int nx = across ? x + i : x, ny = across ? y : y + i;
                        if (nx >= 0 && ny >= 0 && nx < w && ny < h)
                            for (size_t c = 0; c < 4; ++c)
                                s[c] += weights[i + kReach] / sum * out.at[size_t(ny * w + nx)][c];
                    }
                    to[size_t(y * w + x)] = s;
                }
            out.at.swap(to);
        }
        return out;
    }
    const Soft& soft_at(size_t k, Vec q) const {
        const Blurred& b = light_[k];
        const int x = std::clamp(int((q.x + whole_[k].px + 4) * kFine), 0, b.width - 1),
                  y = std::clamp(int((q.y + whole_[k].py + 4) * kFine), 0, b.height - 1);
        return b.at[size_t(y) * size_t(b.width) + size_t(x)];
    }

    Place turned(size_t k, float degrees) const {
        const float c = std::cos(degrees * kDegrees), s = std::sin(degrees * kDegrees);
        return {&own_[k], k, c, s, -s, c, 0, 0};
    }

    // How picture k becomes the next one.
    const Fit& fit(size_t k) {
        Fit& known = fits_[k];
        if (known.known || exact_) {
            known.known = true;
            return known;
        }
        const size_t to = (k + next_[k]) % 8;
        const float span = 45.0f * float(next_[k]);
        const auto cost = [&](const Fit& f, int step) {
            const Turn turn(span + f.turn);
            float sum = 0;
            int count = 0;
            const float across = cx_ - float((size_ - whole_size_) / 2), down = cy_ - float((size_ - whole_size_) / 2);
            for (int y = step / 2; y < whole_size_; y += step)
                for (int x = step / 2; x < whole_size_; x += step) {
                    const float u = float(x) + 0.5f - across, v = float(y) + 0.5f - down;
                    const Soft &p = soft_at(k, turn((u - f.x) / f.scale, (v - f.y) / f.scale)), &q = soft_at(to, {u, v});
                    sum += std::fabs(p[0] - q[0]) + std::fabs(p[1] - q[1]) + std::fabs(p[2] - q[2]) + std::fabs(p[3] - q[3]);
                    ++count;
                }
            return sum / float(count) + 0.0004f * (std::fabs(f.x) + std::fabs(f.y)) + 0.0004f * std::fabs(f.turn);
        };
        Fit best;
        float least = cost(best, 2);
        for (int y = -6; y <= 6; ++y)
            for (int x = -6; x <= 6; ++x) {
                const Fit f{float(x), float(y), 0, 1, false};
                if (const float c = cost(f, 2); c < least) {
                    least = c;
                    best = f;
                }
            }
        least = cost(best, 1);
        float by[4] = {0.5f, 0.5f, 4, 0.04f};
        for (int round = 0; round < 12; ++round) {
            Fit now = best;
            float now_cost = least;
            for (int i = 0; i < 8; ++i) {
                Fit f = best;
                (i / 2 == 0 ? f.x : i / 2 == 1 ? f.y : i / 2 == 2 ? f.turn : f.scale) += i % 2 ? by[i / 2] : -by[i / 2];
                if (const float c = cost(f, 1); c < now_cost) {
                    now_cost = c;
                    now = f;
                }
            }
            if (now_cost < least) {
                least = now_cost;
                best = now;
            } else {
                for (float& b : by)
                    b /= 2;
            }
        }
        best.known = true;
        return known = best;
    }

    TurnFrame made(float degrees) override { return soft_ ? shaded(degrees) : painted(degrees); }

    TurnFrame shaded(float degrees) {
        Place places[2];
        places[0] = place(degrees, &places[1]);
        const float own = std::fabs(std::remainder(degrees - 45.0f * float(places[0].index), 360.0f));
        if (own < 0.01f)
            return as_it_is(*places[0].picture);
        std::vector<Tint> now = sampled(*places[0].picture, nullptr, places[0]);
        const size_t from = std::min(places[0].index, places[1].index), to = std::max(places[0].index, places[1].index);
        if (!exact_ && from != to) {
            const float span = 45.0f * float(std::min(to - from, 8 - (to - from))), away = std::min(own / span, 0.5f);
            const std::vector<Tint> other = sampled(*places[1].picture, nullptr, places[1]);
            toner_.towards(now, other, size_, away);
        }
        if (!round_.empty())
            keep_round(now);
        if (part_)
            close_joint(places[0], now);
        return toner_.frame(now, size_);
    }

    // over: what is seen where the picture has nothing.
    std::vector<Tint> sampled(const TurnPicture& p, const TurnPicture* over, const Place& where) const {
        std::vector<Tint> out(size_t(size_) * size_t(size_));
        for (int y = 0; y < size_; ++y)
            for (int x = 0; x < size_; ++x) {
                const Vec q = where(float(x) + 0.5f - cx_, float(y) + 0.5f - cy_);
                out[size_t(y * size_ + x)] = toner_.at(p, q.x + p.px, q.y + p.py, over, over ? over->px - p.px : 0, over ? over->py - p.py : 0);
            }
        return out;
    }
    // The outline that all its pictures have, as smooth as the rest.
    void keep_round(std::vector<Tint>& now) const {
        const std::vector<Tint> from = now;
        for (int y = 0; y < size_; ++y)
            for (int x = 0; x < size_; ++x) {
                const size_t i = size_t(y * size_ + x);
                const float cover = float(round_[i]) / 255;
                const float u = float(x) + 0.5f - cx_, v = float(y) + 0.5f - cy_, r = std::max(1.0f, std::hypot(u, v));
                Tint t = from[i];
                for (int in = 1; in < 5 && cover > 0 && t[3] < 0.7f; ++in) // the nearest one, towards the centre
                    t = from[size_t(int(cy_ + v - v / r * float(in)) * size_ + int(cx_ + u - u / r * float(in)))];
                for (size_t c = 0; c < 4; ++c)
                    now[i][c] = t[3] > 0 ? std::clamp(t[c] / t[3], 0.0f, 1.0f) * cover : 0;
            }
    }
    // A piece is drawn over the rest, and both are smooth on their side of the joint: what they leave open there.
    void close_joint(const Place& p, std::vector<Tint>& now) const {
        const TurnPicture& rest = rest_[p.index];
        const std::vector<Tint> under = sampled(rest, nullptr, p), both = sampled(*p.picture, &rest, p);
        for (size_t i = 0; i < now.size(); ++i) {
            const float open = 1 - under[i][3], cover = open > 0.01f ? 1 - (1 - both[i][3]) / open : 0;
            if (under[i][3] < 0.02f || cover < now[i][3] + 0.02f)
                continue;
            const Tint& t = now[i][3] > 0.2f ? now[i] : both[i];
            const Tint from = t;
            for (size_t c = 0; c < 4; ++c)
                now[i][c] = from[c] / from[3] * std::min(cover, 1.0f);
        }
    }

    TurnFrame painted(float degrees) {
        const int n = size_;
        const size_t count = size_t(n) * size_t(n);
        std::vector<uint8_t> out(count, kNoInk);
        Place places[2];
        places[0] = place(degrees, &places[1]);
        const float own = std::remainder(degrees - 45.0f * float(places[0].index), 360.0f);
        if (std::fabs(own) < 0.01f)
            return as_it_is(*places[0].picture);
        out = painter_.painted(places[0].index, places[1].index, round_, [&](size_t, size_t which, float u, float v) {
            return places[which](u, v);
        });
        // The glints, whole, where they are in the nearer picture.
        const Place& p = places[0];
        const float whole = p.a * p.d - p.b * p.c;
        for (const Detail& d : details_[p.index]) {
            const float x = d.x - p.x, y = d.y - p.y;
            const int x0 = int(std::floor((p.d * x - p.b * y) / whole + d.first_x + cx_)),
                      y0 = int(std::floor((p.a * y - p.c * x) / whole + d.first_y + cy_));
            for (const Dot& dot : d.dots)
                if (const int ax = x0 + dot.x, ay = y0 + dot.y; ax >= 0 && ay >= 0 && ax < n && ay < n)
                    if (uint8_t& to = out[size_t(ay * n + ax)]; d.loose || to != kNoInk)
                        to = dot.ink;
        }
        return {size_, std::move(out), {}};
    }

    // Something round (an eye) has the same outline at every angle, and it is that of the game's pictures.
    void find_round() {
        const size_t n = size_t(size_);
        std::vector<int> there(n * n);
        int pictures = 0, any = 0, most = 0;
        for (const TurnPicture& p : own_) {
            if (p.ink.empty())
                continue;
            ++pictures;
            for (size_t i = 0; i < n * n; ++i)
                there[i] += p.at(float(i % n) + 0.5f - cx_, float(i / n) + 0.5f - cy_) != kNoInk;
        }
        for (const int t : there) {
            any += t > 0;
            most += 2 * t > pictures;
        }
        if (exact_ || pictures < 3 || 100 * (any - most) > 4 * any)
            return;
        round_.resize(n * n);
        for (size_t i = 0; i < n * n; ++i)
            round_[i] = soft_ ? uint8_t(255 * there[i] / pictures) : 2 * there[i] > pictures;
    }

    bool exact_;
    Painter painter_;
    std::array<float, 16> lights_{};
    std::array<TurnPicture, 8> whole_, rest_;
    int whole_size_;
    bool part_; // of something else, whose other pictures are rest_
    bool soft_;
    Toner toner_;
    std::array<size_t, 8> next_{};
    std::array<std::vector<Detail>, 8> details_;
    std::vector<uint8_t> round_; // the outline of something round, or empty (soft: how much of each pixel is in it, of 255)
    std::array<Blurred, 8> light_;
    std::array<Fit, 8> fits_;
};

// Only one of its pictures, turned: nothing is mixed and nothing jumps from one drawing to another. Its edges and its
// lines, which have the steps of their own angle, are made smooth in a larger one first, and each pixel takes what there
// is of that in it, as light as the game's pictures are at each side for that angle: the light stays.
class OneArt : public MadeArt {
public:
    OneArt(const std::array<TurnPicture, 8>& pictures, size_t base, int size, float cx, float cy, const TurnPalette& palette)
        : MadeArt(pictures, size, cx, cy), base_(base), toner_(palette, {&pictures}) {}

    TurnPose pose(float degrees, const std::shared_ptr<MadeArt>& self) const {
        const Turn turn(degrees - own_[base_].angle);
        TurnPose pose;
        pose.picture = std::shared_ptr<const TurnPicture>(self, &own_[base_]);
        const Vec x = turn(1, 0), y = turn(0, 1);
        pose.place = {x.x, y.x, x.y, y.y, 0, 0};
        pose.soft = true;
        return pose;
    }

protected:
    void prepare() override {
        large_ = smoothed(own_[base_]);
        for (size_t k = 0; k < 8; ++k) {
            const TurnFrame f = as_it_is(own_[k]);
            std::vector<Tint> t(f.ink.size(), Tint{});
            for (size_t i = 0; i < t.size(); ++i)
                if (f.ink[i] != kNoInk)
                    t[i] = toner_.of(f.ink[i]);
            light_[k] = light(Toner::blurred(t, size_));
        }
    }
    TurnFrame made(float degrees) override {
        const Turn turn(degrees - own_[base_].angle);
        std::vector<Tint> now(size_t(size_) * size_t(size_));
        for (size_t i = 0; i < now.size(); ++i) {
            const float u = float(int(i) % size_) + 0.5f - cx_, v = float(int(i) / size_) + 0.5f - cy_;
            Tint sum{};
            float all = 0;
            for (int j = 0; j < kSide * kSide; ++j) {
                const float x = (float(j % kSide) + 0.5f) / kSide * 2 - 1, y = (float(j / kSide) + 0.5f) / kSide * 2 - 1;
                const float weight = std::exp(-(x * x + y * y) / (2 * kWide * kWide));
                const Vec q = turn(u + x, v + y);
                const uint8_t ink = large_.at(q.x * kSmooth, q.y * kSmooth);
                all += weight;
                if (ink == kNoInk)
                    continue;
                const Tint t = toner_.of(ink);
                for (size_t c = 0; c < 4; ++c)
                    sum[c] += weight * t[c];
            }
            for (size_t c = 0; c < 4; ++c)
                now[i][c] = sum[c] / all;
        }
        const float at = std::fmod(degrees + 360.0f, 360.0f) / 45;
        const size_t k = size_t(at) % 8;
        const float past = at - std::floor(at);
        const std::vector<float> own = light(Toner::blurred(now, size_));
        const std::vector<float>&a = light_[k], &b = light_[(k + 1) % 8];
        for (size_t i = 0; i < now.size(); ++i) {
            if (own[i] <= 0 || a[i] <= 0 || b[i] <= 0)
                continue;
            const float more = std::clamp((a[i] + past * (b[i] - a[i])) / own[i], 0.6f, 1.6f);
            for (size_t c = 0; c < 3; ++c)
                now[i][c] = std::min(more * now[i][c], now[i][3]);
        }
        return toner_.frame(now, size_);
    }

private:
    static constexpr int kSide = 10;       // places of a pixel, and of its half neighbours, on each side
    static constexpr float kWide = 0.36f;  // of a pixel

    static std::vector<float> light(const std::vector<Tint>& from) {
        std::vector<float> out(from.size());
        for (size_t i = 0; i < out.size(); ++i)
            if (const Tint& t = from[i]; t[3] > 0.02f)
                out[i] = (0.3f * t[0] + 0.59f * t[1] + 0.11f * t[2]) / t[3];
        return out;
    }

    size_t base_;
    Toner toner_;
    TurnPicture large_;
    std::array<std::vector<float>, 8> light_;
};

// A ball that is the same in all its pictures, light and all, with a dark slot from its middle to the side it looks to.
// The slot has a light line on the side that looks down, and at its end where that does. The ball stays, the slot turns,
// and the line is always there: it goes over to the other side when that is the one below.
class SlotArt : public MadeArt {
public:
    SlotArt(const std::array<TurnPicture, 8>& pictures, size_t base, int size, float cx, float cy, const TurnPalette& palette)
        : MadeArt(pictures, size, cx, cy), base_(base) {
        ball_ = slot_ = own_[base];
        std::array<int, 16> count{};
        for (size_t i = 0; i < ball_.ink.size(); ++i) {
            std::array<int, 16> seen{};
            for (const TurnPicture& p : own_)
                if (p.ink.size() == ball_.ink.size() && p.ink[i] != kNoInk)
                    ++seen[p.ink[i] & 15];
            const auto most = std::max_element(seen.begin(), seen.end());
            ball_.ink[i] = *most ? uint8_t(most - seen.begin()) : kNoInk;
            count[size_t(most - seen.begin())] += *most > 0;
        }
        std::vector<uint8_t> inks; // from dark to light
        for (uint8_t i = 0; i < 16; ++i)
            if (count[i])
                inks.push_back(i);
        std::sort(inks.begin(), inks.end(), [&](uint8_t a, uint8_t b) { return light_of(palette[a]) < light_of(palette[b]); });
        if (inks.empty())
            return;
        dark_ = inks.front();
        lit_ = inks[inks.size() - std::min(inks.size(), size_t(2))];
        // How large it is: dark in three of the four pictures that are the same one turned by quarters.
        left_ = 99;
        right_ = end_ = -99;
        for (int y = 0; y < slot_.height; ++y)
            for (int x = 0; x < slot_.width; ++x) {
                const float u = float(x) + 0.5f - slot_.px, v = float(y) + 0.5f - slot_.py; // looking up
                int dark = 0;
                for (int q = 0; q < 4; ++q) {
                    const Vec at = Turn(-90.0f * float(q))(u, v);
                    dark += own_[size_t(2 * q)].at(at.x + 0.001f, at.y + 0.001f) == dark_;
                }
                if (dark < 3 || v > 0)
                    continue;
                left_ = std::min(left_, u - 0.5f);
                right_ = std::max(right_, u + 0.5f);
                end_ = std::max(end_, v + 0.5f);
            }
        const Turn up(own_[base].angle);
        for (int y = 0; y < slot_.height; ++y)
            for (int x = 0; x < slot_.width; ++x) {
                const Vec q = up(float(x) + 0.5f - slot_.px, float(y) + 0.5f - slot_.py);
                const bool in = q.x > left_ && q.x < right_ && q.y < end_, near = q.x > left_ - 1 && q.x < right_ && q.y < end_;
                slot_.ink[size_t(y * slot_.width + x)] = in ? dark_ : near ? lit_ : kNoInk;
            }
    }

    TurnPose pose(float degrees, const std::shared_ptr<MadeArt>& self) const {
        const Turn turn(degrees - own_[base_].angle);
        TurnPose pose;
        pose.picture = std::shared_ptr<const TurnPicture>(self, &slot_);
        pose.under = &ball_;
        const Vec x = turn(1, 0), y = turn(0, 1);
        pose.place = {x.x, y.x, x.y, y.y, 0, 0};
        pose.soft = true;
        return pose;
    }

protected:
    void prepare() override {}
    TurnFrame made(float degrees) override {
        constexpr float kDownX = 0.38f, kDownY = 0.92f, kLine = 0.95f; // which way is down, and how wide the line is
        const Turn turn(degrees);
        const float side = turn.c * kDownX + turn.s * kDownY, back = turn.c * kDownY - turn.s * kDownX;
        const float on_right = std::clamp(0.5f + 5 * side, 0.0f, 1.0f), on_end = std::clamp(3 * back, 0.0f, 1.0f);
        const auto within = [](float x, float from, float to) { // with an edge a bit sharper than a pixel
            return std::clamp(1.4f * std::min(x - from, to - x) + 0.5f, 0.0f, 1.0f);
        };
        TurnFrame out = as_it_is(ball_);
        out.tone.resize(out.ink.size());
        for (size_t i = 0; i < out.ink.size(); ++i) {
            if (out.ink[i] == kNoInk)
                continue;
            const Vec q = turn(float(int(i) % size_) + 0.5f - cx_, float(int(i) / size_) + 0.5f - cy_);
            const float along = within(q.y, -99, end_), slot = within(q.x, left_, right_) * along;
            const float line = std::max({on_right * within(q.x, right_, right_ + kLine) * along,
                                         (1 - on_right) * within(q.x, left_ - kLine, left_) * along,
                                         on_end * within(q.y, end_, end_ + kLine) *
                                             within(q.x, left_ - kLine * (1 - on_right), right_ + kLine * on_right)});
            TurnTone& t = out.tone[i];
            const float rest = 1 - std::min(1.0f, slot + line);
            if (slot >= line) // the pixel has two inks
                t = {line > rest ? lit_ : out.ink[i], dark_, uint8_t(std::lround(slot * 255)), 255};
            else
                t = {slot > rest ? dark_ : out.ink[i], lit_, uint8_t(std::lround(line * 255)), 255};
            out.ink[i] = t.mix < 128 ? t.a : t.b;
        }
        return out;
    }

private:
    size_t base_;
    uint8_t dark_ = 0, lit_ = 0;
    float left_ = 0, right_ = 0, end_ = 0; // the slot, looking up
    TurnPicture ball_, slot_;
};

// A turret of the walls of level 5: a dome with a cross of four arms, one of them the gun, and an arrow in the middle;
// orange behind and grey ahead between them. The game's eight pictures are not the same turret turned: the arms change.
// Here all of it comes from the picture it starts with, in the inks of the original. The light stays, so what is between
// the arms does not turn, only its edges do; the arms do, a shade lighter or darker for the side they go to.
class TurretArt : public MadeArt {
public:
    // domes: without the plate. whole: the game's pictures.
    TurretArt(const std::array<TurnPicture, 8>& domes, const std::array<TurnPicture, 8>& whole, size_t base, int size,
              float cx, float cy)
        : MadeArt(whole, size, cx, cy), dome_(domes[base]), base_(base) {}

protected:
    void prepare() override {
        const float angle = dome_.angle;
        const Vec behind = Turn(-angle)(0, 2.5f); // what the arrow is over
        arrow_ = own_[base_].at(0, 0);
        const uint8_t hub = own_[base_].at(behind.x, behind.y);
        for (size_t i = 0; i < dome_.ink.size(); ++i)
            if (const Vec p = place(int(i)); dome_.ink[i] == arrow_ && std::hypot(p.x, p.y) < 4)
                dome_.ink[i] = hub;
        large_ = enlarged(dome_);
        const int side = own_[0].width;
        for (const Part part : {kOrange, kGrey}) {
            std::vector<uint8_t>& inks = still_[part];
            inks.assign(size_t(side) * size_t(side), kNoInk);
            for (const size_t turn : {0, 4, 2, 6, 1, 3, 5, 7}) { // its own picture first; the slanted ones last
                const size_t k = (base_ + turn) % 8;
                for (int i = 0; i < side * side; ++i) {
                    const uint8_t ink = own_[k].ink[size_t(i)];
                    if (inks[size_t(i)] == kNoInk && can_be(ink, part) && inside(k, place(i), part, turn % 2) &&
                        !(turn % 2 && (ink == 7 || ink == 8))) // the edges of their arms
                        inks[size_t(i)] = ink;
                }
            }
            const std::vector<uint8_t> from = inks; // where it is never seen, as the closest place where it is
            for (int i = 0; i < side * side; ++i) {
                int near = 9999;
                for (int j = 0; from[size_t(i)] == kNoInk && j < side * side; ++j)
                    if (const int dx = i % side - j % side, dy = i / side - j / side;
                        from[size_t(j)] != kNoInk && dx * dx + dy * dy < near) {
                        near = dx * dx + dy * dy;
                        inks[size_t(i)] = from[size_t(j)];
                    }
            }
        }
    }
    TurnFrame made(float degrees) override {
        const float past = std::remainder(degrees - dome_.angle, 360.0f);
        if (std::fabs(past) < 0.01f)
            return as_it_is(own_[base_]);
        TurnFrame out{size_, std::vector<uint8_t>(size_t(size_) * size_t(size_), kNoInk), {}};
        const Turn turn(past), up(degrees);
        for (size_t i = 0; i < out.ink.size(); ++i) {
            const Vec p = place(int(i));
            std::array<int, 4> parts{};
            int arrow = 0;
            Votes votes;
            for (int j = 0; j < kSide * kSide; ++j) {
                const float x = (float(j % kSide) + 0.5f) / kSide - 0.5f, y = (float(j / kSide) + 0.5f) / kSide - 0.5f;
                const Vec at{p.x + x, p.y + y};
                Part part = part_at(degrees, at);
                if (part == kArm) {
                    const Vec q = turn(at.x, at.y);
                    if (const uint8_t ink = large_.at(q.x * float(kLarge), q.y * float(kLarge)); ink != kNoInk)
                        votes.add(ink, std::exp(-(x * x + y * y) / (2 * 0.3f * 0.3f)));
                    else
                        part = kPlate;
                }
                ++parts[part];
                const Vec q = up(at.x, at.y); // the arrow has rows of 5, 3 and 1 pixels
                arrow += q.y < 1.5f && q.y > -1.5f && std::fabs(q.x) < q.y + 1.5f;
            }
            const auto part = Part(std::max_element(parts.begin(), parts.end()) - parts.begin());
            if (arrow > kSide * kSide / 2)
                out.ink[i] = arrow_;
            else if (part == kArm)
                out.ink[i] = lit(votes.most(0), turn(p.x, p.y), p);
            else if (part != kPlate)
                out.ink[i] = still_[part][i];
        }
        return out;
    }

private:
    enum Part { kPlate, kOrange, kGrey, kArm };
    static constexpr int kSide = 8; // places of a pixel on each side
    static constexpr float kArmSide = 3.5f;

    Vec place(int i) const { return {float(i % size_) + 0.5f - cx_, float(i / size_) + 0.5f - cy_}; }
    static Part part_at(float degrees, Vec p) {
        const Vec q = Turn(degrees)(p.x, p.y); // looking up
        if (std::hypot(p.x, p.y) >= kDomeReach)
            return std::fabs(q.x) < kArmSide - 0.5f && q.y < 0 && q.y > -kGunReach ? kArm : kPlate;
        return std::fabs(q.x) < kArmSide || std::fabs(q.y) < kArmSide ? kArm : q.y > 0 ? kOrange : kGrey;
    }
    // Whether picture k has that part there, and around it too.
    static bool inside(size_t k, Vec p, Part part, bool around) {
        const float angle = 45.0f * float(k);
        for (int i = 0; around && i < 9; ++i)
            if (const Part near = part_at(angle, {p.x + float(i % 3 - 1), p.y + float(i / 3 - 1)}); near != part && near != kPlate)
                return false;
        return part_at(angle, p) == part;
    }
    static bool can_be(uint8_t ink, Part part) { return part == kOrange ? ink >= 11 || ink == 7 : ink < 11; }

    // An ink of the arms that goes from one place to another: the light comes from the top left.
    static uint8_t lit(uint8_t ink, Vec from, Vec to) {
        static constexpr uint8_t kGreys[] = {10, 9, 4, 5, 6, 8, 7};
        const auto* at = std::find(std::begin(kGreys), std::end(kGreys), ink);
        if (at == std::end(kGreys))
            return ink;
        const float more = 0.04f * (from.x - to.x) + 0.06f * (from.y - to.y);
        const bool glint = ink == 7 && std::hypot(to.x, to.y) < kDomeReach && std::hypot(from.x - to.x, from.y - to.y) > 3;
        const int level = int(at - std::begin(kGreys)) + int(std::lround(more)) - glint;
        return kGreys[std::clamp(level, 0, 6 - int(glint))];
    }

    TurnPicture dome_, large_;
    size_t base_;
    uint8_t arrow_ = 0;
    std::array<std::vector<uint8_t>, 3> still_; // the ink of each place between the arms, by part
};

// A star: its middle turned, and its rays, which are one pixel wide, drawn as lines of the same inks. The same after
// half a turn.
class StarArt : public MadeArt {
public:
    StarArt(const std::array<TurnPicture, 8>& pictures, size_t base, int size, float cx, float cy)
        : MadeArt(pictures, size, cx, cy), base_(base) {
        TurnPicture middle = own_[base];
        const int hx = int(middle.px), hy = int(middle.py);
        for (int side = 0; side < 4; ++side) {
            const int dx = kSides[side][0], dy = kSides[side][1];
            for (int r = 1; r < 32; ++r) {
                const int x = hx + dx * r, y = hy + dy * r;
                const uint8_t ink = ink_at(own_[base], x, y);
                if (ink == kNoInk)
                    break;
                const bool thin = ink_at(own_[base], x + dy, y + dx) == kNoInk && ink_at(own_[base], x - dy, y - dx) == kNoInk;
                rays_[size_t(side)].push_back(ink);
                if (!thin)
                    first_[size_t(side)] = r + 1;
                else
                    middle.ink[size_t(y * middle.width + x)] = kNoInk;
            }
        }
        middle_ = enlarged(middle);
    }

    TurnPose pose(float degrees, const std::shared_ptr<MadeArt>& self) const {
        const Turn turn(degrees - own_[base_].angle);
        TurnPose pose;
        pose.picture = std::shared_ptr<const TurnPicture>(self, &own_[base_]);
        const Vec x = turn(1, 0), y = turn(0, 1);
        pose.place = {x.x, y.x, x.y, y.y, 0, 0};
        pose.soft = true;
        return pose;
    }

protected:
    void prepare() override {}
    TurnFrame made(float degrees) override {
        const float by = degrees - own_[base_].angle, half = std::remainder(by, 180.0f);
        if (std::fabs(half) < 0.1f)
            return as_it_is(own_[base_]);
        if (const TurnPicture& p = own_[(base_ + 2) % 8]; std::fabs(half) > 89.9f && !p.ink.empty())
            return as_it_is(p);
        const Turn turn(by), back(-by);
        TurnFrame out{size_, std::vector<uint8_t>(size_t(size_) * size_t(size_), kNoInk), {}};
        for (int y = 0; y < size_; ++y)
            for (int x = 0; x < size_; ++x) {
                Votes votes;
                for (const Sample& s : samples()) {
                    const Vec q = turn(float(x) + 0.5f - cx_ + s.x, float(y) + 0.5f - cy_ + s.y);
                    votes.add(middle_.at(q.x * float(kLarge), q.y * float(kLarge)), s.weight);
                }
                out.ink[size_t(y * size_ + x)] = votes.most();
            }
        for (size_t side = 0; side < 4; ++side) {
            const Vec way = back(float(kSides[side][0]), float(kSides[side][1]));
            const float along = std::max(std::fabs(way.x), std::fabs(way.y));
            for (int i = 1; i < size_ / 2; ++i) { // a pixel in each row or column of it, whichever are more
                const float r = float(i) / along;
                const int at = int(std::lround(r));
                if (at < first_[side] - 1)
                    continue;
                if (at > int(rays_[side].size()))
                    break;
                const int x = int(std::floor(cx_ + way.x * r)), y = int(std::floor(cy_ + way.y * r));
                if (x < 0 || y < 0 || x >= size_ || y >= size_)
                    break;
                if (uint8_t& ink = out.ink[size_t(y * size_ + x)]; ink == kNoInk || at >= first_[side])
                    ink = rays_[side][size_t(at - 1)];
            }
        }
        return out;
    }

private:
    static constexpr int kSides[4][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
    size_t base_;
    TurnPicture middle_;
    std::array<std::vector<uint8_t>, 4> rays_; // inks from the centre on
    std::array<int, 4> first_{1, 1, 1, 1};     // where only the ray is left
};

// The balls with a bar of level 5 go end over end: picture 0 has the bar on top, and it comes towards the player. The
// light stays, so each place of the ball has one ink of the grey and another one of the red band, and which of them it
// shows depends on where the band is.
class TumbleArt : public MadeArt {
public:
    TumbleArt(const std::array<TurnPicture, 8>& pictures, int size, float cx, float cy) : MadeArt(pictures, size, cx, cy) {
        // The inks of the ball in the game's pictures, and how far the band is there from where it should be.
        for (int i = 0; i < kBall * kBall; ++i) {
            std::array<int, 16> greys{}, reds{};
            for (size_t k = 0; k < 8; ++k) {
                const int x = i % kBall - 4, y = i / kBall + int(kMiddle[k]) - kBall / 2;
                const uint8_t ink = own(k, x, y);
                const bool hidden = k >= 1 && k <= 3 && ((float(y) >= kTop[k] && float(y) < kBottom[k]) || x == 0 || x == 1);
                known_[k][size_t(i)] = hidden ? kNoInk : ink;
                if (hidden || ink == kNoInk)
                    continue;
                if (ink != kGlint)
                    ++(red(ink) ? reds : greys)[ink & 15];
                const float in = band(i, 45.0f * float(k));
                if (ink != kGlint)
                    off_[k][size_t(i)] = red(ink) ? std::max(0.0f, 0.02f - in) : std::min(0.0f, -0.02f - in);
            }
            const auto most = [&](const std::array<int, 16>& all) {
                const auto at = std::max_element(all.begin(), all.end());
                return *at ? uint8_t(at - all.begin()) : kNoInk;
            };
            grey_[size_t(i)] = most(greys);
            red_[size_t(i)] = most(reds);
        }
        for (auto* inks : {&grey_, &red_}) { // what is never seen is as what is next to it
            const auto from = *inks;
            for (int i = 0; i < kBall * kBall; ++i) {
                int near = 999;
                for (int j = 0; from[size_t(i)] == kNoInk && j < kBall * kBall; ++j)
                    if (const int dx = i % kBall - j % kBall, dy = i / kBall - j / kBall;
                        from[size_t(j)] != kNoInk && dx * dx + dy * dy < near) {
                        near = dx * dx + dy * dy;
                        (*inks)[size_t(i)] = from[size_t(j)];
                    }
            }
        }
    }

protected:
    void prepare() override {}
    TurnFrame made(float degrees) override {
        const float key = std::fmod(degrees / 45.0f + 8, 8.0f);
        const size_t nearest = size_t(std::lround(key)) % 8;
        if (std::fabs(std::remainder(key - float(nearest), 8.0f)) < 0.01f)
            return as_it_is(own_[nearest]);
        TurnFrame out{size_, std::vector<uint8_t>(size_t(size_) * size_t(size_), kNoInk), {}};
        const auto put = [&](int x, int y, uint8_t ink) {
            x += int(cx_);
            y += int(cy_);
            if (x >= 0 && y >= 0 && x < size_ && y < size_ && ink != kNoInk)
                out.ink[size_t(y * size_ + x)] = ink;
        };
        const float above = between(kTop, key);
        const int middle = whole(between(kMiddle, key)), top = whole(above);
        const int bottom = top + std::max(2, whole(between(kBottom, key) - above));
        const bool front = degrees > 0 && degrees < 180;
        const auto ball = [&] {
            const size_t a = size_t(key) % 8, b = (a + 1) % 8;
            const float t = key - std::floor(key);
            for (int i = 0; i < kBall * kBall; ++i) {
                if (own(0, i % kBall - 4, i / kBall + int(kMiddle[0]) - kBall / 2) == kNoInk)
                    continue;
                const bool in = band(i, degrees) + (1 - t) * off_[a][size_t(i)] + t * off_[b][size_t(i)] > 0;
                const uint8_t near = known_[nearest][size_t(i)];
                const bool same = near != kNoInk && (near == kGlint || red(near) == in);
                put(i % kBall - 4, i / kBall + middle - kBall / 2, same ? near : in ? red_[size_t(i)] : grey_[size_t(i)]);
            }
        };
        const auto bar = [&] {
            const float pole = float(middle) - std::cos(degrees * kDegrees) * float(kBall / 2);
            const int bar_middle = (top + bottom) / 2, end = whole(pole);
            for (int y = std::min(bar_middle, end); y < std::max(bar_middle, end); ++y)
                for (int x = 0; x < 2; ++x)
                    put(x, y, own(0, x, int(kBottom[0]) + 1));
            const size_t k = nearest > 4 ? 8 - nearest : nearest; // behind the ball it is the same one
            for (int y = top; y < bottom; ++y)
                for (int x = -8; x <= 9; ++x)
                    put(x, y, own(k, x, int(kTop[k] + (float(y - top) + 0.5f) / float(bottom - top) * (kBottom[k] - kTop[k]) + 16) - 16));
        };
        if (!front)
            bar();
        ball();
        if (front)
            bar();
        return out;
    }

private:
    static constexpr int kBall = 10; // its width
    static constexpr uint8_t kGlint = 7;
    // The middle of the ball and the edges of the bar in each picture, from the object's position.
    using Keys = std::array<float, 8>;
    static constexpr Keys kMiddle{4, 3, 1, -1, -2, -1, 1, 3}, kTop{-7, -4, 0, 3, 5, 3, 0, -4}, kBottom{-3, -1, 2, 6, 9, 6, 2, -1};

    static bool red(uint8_t ink) { return ink >= 11 && ink <= 15; }
    static int whole(float v) { return int(std::floor(v + 0.5f)); }
    static float between(const Keys& v, float key) {
        const size_t k = size_t(key) % 8;
        const float t = key - std::floor(key), a = v[(k + 7) % 8], b = v[k], c = v[(k + 1) % 8], d = v[(k + 2) % 8];
        return b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
    }
    uint8_t own(size_t k, int x, int y) const { return own_[k].at(float(x), float(y)); }
    // More than 0 in the band, which goes around the ball half way between the bar and the other end.
    static float band(int i, float degrees) {
        const float x = (float(i % kBall) + 0.5f) / 5 - 1, y = (float(i / kBall) + 0.5f) / 5 - 1;
        const float z = std::sqrt(std::max(0.0f, 1 - x * x - y * y));
        return 0.4f - std::fabs(z * std::sin(degrees * kDegrees) - y * std::cos(degrees * kDegrees));
    }

    using Inks = std::array<uint8_t, size_t(kBall * kBall)>;
    std::array<Inks, 8> known_{};
    std::array<std::array<float, size_t(kBall * kBall)>, 8> off_{};
    Inks grey_{}, red_{};
};

// The pictures between the game's own ones, as whoever drew them would have made them: the shapes turn, the light on
// them stays, and every pixel is one of the original's. For each pixel, the movement that best explains how one picture
// becomes the next one is found among some that turn with the enemy and some that stay on the screen; the pixel is then
// copied from the nearer picture. What is too small for that is moved on its own: glints and loose dots, which are
// matched one to one, and the thin arms that join two parts.
class BetweenArt : public MadeArt {
public:
    BetweenArt(const std::array<TurnPicture, 8>& pictures, int size, float cx, float cy, bool soft, const TurnPalette& palette)
        : MadeArt(pictures, size, cx, cy), soft_(soft), toner_(palette, {&pictures}) {
        for (size_t i = 0; i < 16; ++i) {
            const float r = float(palette[i] >> 8 & 15) / 15, g = float(palette[i] >> 4 & 15) / 15,
                        b = float(palette[i] & 15) / 15, light = 0.3f * r + 0.59f * g + 0.11f * b;
            light_[i] = light;
            colours_[i] = {2 * light, 1.2f * (r - light), 1.2f * (b - light), 1};
        }
    }

protected:
    void prepare() override {
        for (size_t k = 0; k < 8; ++k)
            pictures_[k] = taken_apart(own_[k]);
    }

private:
    struct Parts {
        TurnPicture whole, large, arms; // as it is; without its small parts, and its arms, eight times larger
        std::vector<Detail> details;
        std::vector<Soft> soft; // its colours blurred a little, kFine places for each pixel
        int soft_width = 0, soft_height = 0;
    };
    static constexpr int kFine = 4, kPad = 4;

    Parts taken_apart(const TurnPicture& p) const {
        Parts parts;
        parts.whole = p;
        TurnPicture rest = p;
        take_details(rest, parts.details, light_);
        TurnPicture arms = rest;
        if (take_arms(rest, arms))
            parts.arms = enlarged(arms);
        parts.large = enlarged(rest);
        soften(rest, parts);
        return parts;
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

    TurnFrame made(float angle) override {
        const size_t k = size_t(angle / 45) % 8;
        const Parts &a = pictures_[k], &b = pictures_[(k + 1) % 8];
        const float to_a = std::remainder(angle - a.whole.angle, 360.0f), to_b = std::remainder(angle - b.whole.angle, 360.0f);
        if (std::fabs(to_a) < 0.01f || std::fabs(to_b) < 0.01f)
            return as_it_is(std::fabs(to_a) < 0.01f ? a.whole : b.whole);
        if (to_a < 0 || to_b > 0) // the game has only one of them: that one, turned
            return {size_, only(std::fabs(to_a) < std::fabs(to_b) ? a : b, std::fabs(to_a) < std::fabs(to_b) ? to_a : to_b), {}};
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
    TurnFrame between(const Parts& a, const Parts& b, float to_a, float to_b) const {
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
        if (soft_)
            return toned(a.whole, b.whole, turn_a, turn_b, t, [&](size_t i) { return movements[which[i]]; });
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
        tidy(out, as_it_is(a.whole).ink, as_it_is(b.whole).ink, first);
        put_details(out, a, b, to_a, to_b, t);
        return {size_, std::move(out), {}};
    }

    // The same with every tone there is. A pixel takes a little of what the movements of those around it bring to it:
    // where two different ones meet nothing breaks.
    template <class Which>
    TurnFrame toned(const TurnPicture& a, const TurnPicture& b, const Turn& turn_a, const Turn& turn_b, float t,
                    const Which& movement) const {
        const Turn still(0);
        const auto brought = [&](const TurnPicture& p, const Turn& turn, float part) {
            std::vector<Tint> out(size_t(size_) * size_t(size_));
            for (int y = 0; y < size_; ++y)
                for (int x = 0; x < size_; ++x) {
                    Tint& to = out[size_t(y * size_ + x)];
                    float all = 0;
                    for (int j = 0; j < 9; ++j) {
                        static constexpr float kShare[9] = {1, 2, 1, 2, 4, 2, 1, 2, 1};
                        const int nx = x + j % 3 - 1, ny = y + j / 3 - 1;
                        if (nx < 0 || ny < 0 || nx >= size_ || ny >= size_)
                            continue;
                        const auto move = movement(size_t(ny * size_ + nx));
                        const Vec q = (move.turns ? turn : still)(float(x) + 0.5f - cx_ - part * move.dx,
                                                                  float(y) + 0.5f - cy_ - part * move.dy);
                        const Tint tint = toner_.at(p, q.x + p.px, q.y + p.py);
                        for (size_t c = 0; c < 4; ++c)
                            to[c] += kShare[j] * tint[c];
                        all += kShare[j];
                    }
                    for (float& c : to)
                        c /= all;
                }
            return out;
        };
        const std::vector<Tint> on_a = brought(a, turn_a, t), on_b = brought(b, turn_b, t - 1);
        std::vector<Tint> now = t < 0.5f ? on_a : on_b;
        Toner::towards(now, t < 0.5f ? on_b : on_a, size_, std::min(t, 1 - t));
        return toner_.frame(now, size_);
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

    bool soft_;
    Toner toner_;
    std::array<float, 16> light_{};
    std::array<Soft, 16> colours_{};
    std::array<Parts, 8> pictures_;
};

TurnArt::TurnArt(std::array<TurnPicture, 8> pictures, int base, float fx, float fy, TurnDrawing drawing, uint8_t over,
                 bool soft, TurnJoin join)
    : pictures_(std::move(pictures)), join_(std::move(join)), base_(base), fx_(fx), fy_(fy), drawing_(drawing), soft_(soft) {
    for (size_t k = 0; k < 8; ++k)
        if (over >> k & 1) {
            pictures_[k] = turned_over(pictures_[k]);
            join_.whole[k] = turned_over(join_.whole[k]);
            join_.rest[k] = turned_over(join_.rest[k]);
        }
    size_ = size_of(pictures_);
    for (const TurnPicture& p : pictures_)
        count_ += !p.ink.empty();
    if (drawing_ == TurnDrawing::Lit)
        take_light_out();
}

// The plate it stands on and the shadow there do not turn: only the dome and its gun do.
std::shared_ptr<TurnArt> TurnArt::turret(const std::array<std::vector<uint8_t>, 8>& pictures, int base) {
    std::array<TurnPicture, 8> domes;
    TurnJoin whole;
    TurnPicture plate{32, 32, kDomeX, kDomeY, 0, std::vector<uint8_t>(32 * 32, kNoInk)};
    const auto inside = [](size_t i) {
        return std::hypot(float(i % 32) + 0.5f - kDomeX, float(i / 32) + 0.5f - kDomeY) < kDomeReach;
    };
    const auto of_dome = [&](size_t k, size_t i) {
        const Vec p = Turn(45.0f * float(k))(float(i % 32) + 0.5f - kDomeX, float(i / 32) + 0.5f - kDomeY);
        return inside(i) || (std::fabs(p.x) < kGunSide && p.y < 0 && p.y > -kGunReach);
    };
    for (size_t i = 0; i < 32 * 32; ++i) { // what most of the pictures have there, without a dome or orange over it
        int inks[16] = {};
        for (size_t k = 0; k < 8; ++k)
            if (const uint8_t ink = pictures[k][i]; !of_dome(k, i) && ink != kNoInk)
                inks[ink & 15] += ink < 11 || ink > 15 ? 8 : 1;
        if (const auto* most = std::max_element(inks, inks + 16); *most)
            plate.ink[i] = uint8_t(most - inks);
    }
    for (int pass = 0; pass < 16; ++pass) { // and under the dome, what is next to it
        const std::vector<uint8_t> from = plate.ink;
        for (size_t i = 0; i < 32 * 32; ++i)
            for (const size_t j : {i + 1, i + 32, i - 1, i - 32})
                if (plate.ink[i] == kNoInk && j < from.size() && from[j] != kNoInk)
                    plate.ink[i] = from[j];
    }
    for (size_t k = 0; k < 8; ++k) {
        domes[k] = plate;
        domes[k].ink.assign(32 * 32, kNoInk);
        domes[k].angle = 45.0f * float(k);
        whole.whole[k] = domes[k];
        whole.whole[k].ink = pictures[k];
        for (size_t i = 0; i < 32 * 32; ++i)
            if (const uint8_t ink = pictures[k][i]; of_dome(k, i) && (inside(i) || (ink > 3 && ink != plate.ink[i])))
                domes[k].ink[i] = ink;
    }
    auto art = std::make_shared<TurnArt>(std::move(domes), base, kDomeX - 16, kDomeY - 16, TurnDrawing::Mounted, uint8_t(0),
                                         true, std::move(whole));
    art->size_ = 32;
    art->under_ = std::move(plate);
    return art;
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
    for (Slot& slot : slots_) { // the one there is stays until the new one is ready
        if (slot.now && slot.now->ready())
            slot.before = std::move(slot.now);
        slot.now.reset();
    }
}

bool TurnArt::single(TurnWay way) const {
    return count_ < 2 || way == TurnWay::Single || (way == TurnWay::Enemy && drawing_ == TurnDrawing::Turned);
}

// How the enemies are drawn that have a way of their own, or Single.
TurnArt::Kind TurnArt::own_kind(TurnWay way) const {
    if (drawing_ == TurnDrawing::Tumbled)
        return Kind::Tumbled;
    if (way != TurnWay::Enemy)
        return Kind::Single;
    return drawing_ == TurnDrawing::Shaded    ? Kind::Shaded
           : drawing_ == TurnDrawing::Slotted ? Kind::Slotted
           : drawing_ == TurnDrawing::Starred ? Kind::Starred
           : drawing_ == TurnDrawing::Mounted ? Kind::Mounted
                                              : Kind::Single;
}

std::shared_ptr<MadeArt> TurnArt::made(Kind kind, bool mirrored) const {
    Slot& slot = slots_[size_t(kind) * 2 + mirrored];
    if (!slot.now) {
        const auto wanted = [&](const std::array<TurnPicture, 8>& all) {
            if (kind != Kind::Single)
                return all;
            std::array<TurnPicture, 8> one; // the base picture, and it turned by quarters
            one[size_t(base_)] = all[size_t(base_)];
            for (int k = 2; k < 8; k += 2)
                one[size_t((base_ + k) % 8)] = quarter(one[size_t((base_ + k - 2) % 8)]);
            return one;
        };
        std::array<TurnPicture, 8> from = wanted(pictures_);
        TurnJoin join;
        if (drawing_ != TurnDrawing::Mounted)
            join = {wanted(join_.whole), wanted(join_.rest)};
        if (mirrored)
            for (auto* pictures : {&from, &join.whole, &join.rest})
                for (TurnPicture& p : *pictures)
                    p = turned_over(p);
        if (kind == Kind::Slotted)
            slot.now = std::make_shared<SlotArt>(from, size_t(base_), size_, centre_x(), centre_y(), palette_);
        else if (kind == Kind::Starred)
            slot.now = std::make_shared<StarArt>(from, size_t(base_), size_, centre_x(), centre_y());
        else if (kind == Kind::Mounted)
            slot.now = std::make_shared<TurretArt>(from, join_.whole, size_t(base_), size_, centre_x(), centre_y());
        else if (kind == Kind::Tumbled)
            slot.now = std::make_shared<TumbleArt>(from, size_, centre_x(), centre_y());
        else if (kind == Kind::Shaded)
            slot.now = std::make_shared<OneArt>(from, size_t(base_), size_, centre_x(), centre_y(), palette_);
        else if (kind == Kind::Between)
            slot.now = std::make_shared<BetweenArt>(from, size_, centre_x(), centre_y(), soft_, palette_);
        else
            slot.now = std::make_shared<FittedArt>(from, join, size_, centre_x(), centre_y(), kind == Kind::Single, soft_, palette_);
        MadeArt::start(slot.now);
    }
    if (slot.before && slot.now->ready())
        slot.before.reset();
    return slot.before ? slot.before : slot.now;
}

std::shared_ptr<const TurnFrame> TurnArt::frame(float degrees, TurnWay way, bool mirrored) const {
    std::shared_ptr<MadeArt> art;
    {
        const std::lock_guard lock(mutex_);
        if (drawing_ == TurnDrawing::Lit && way == TurnWay::Single) {
            const int step = (int(std::lround(degrees * float(kTurnSteps) / 360.0f)) % kTurnSteps + kTurnSteps) % kTurnSteps;
            auto& known = lit_frames_[size_t(step)];
            if (!known) {
                auto f = std::make_shared<TurnFrame>();
                f->size = size_;
                f->ink = relit(float(step) * 360.0f / float(kTurnSteps));
                known = std::move(f);
            }
            return known;
        }
        const bool cleaned = drawing_ == TurnDrawing::Turned || drawing_ == TurnDrawing::Cleaned;
        const Kind own = own_kind(way);
        art = made(own != Kind::Single ? own : single(way) ? Kind::Single : cleaned ? Kind::Fitted : Kind::Between, mirrored);
    }
    std::shared_ptr<const TurnFrame> f = art->frame(degrees, wait);
    if (under_.ink.empty())
        return f;
    auto whole = std::make_shared<TurnFrame>(*f);
    for (size_t i = 0; i < whole->ink.size(); ++i) {
        const uint8_t under = under_.ink[i];
        if (whole->ink[i] == kNoInk)
            whole->ink[i] = under;
        if (whole->tone.empty() || under == kNoInk)
            continue;
        if (TurnTone& t = whole->tone[i]; t.cover < 128) // the pixel has two inks: the plate and what covers it more
            t = {under, t.mix < 128 ? t.a : t.b, t.cover, 255};
        else if (t.cover < 255)
            t = {t.mix < 128 ? t.a : t.b, under, uint8_t(255 - t.cover), 255};
    }
    return whole;
}

TurnPose TurnArt::pose(float degrees, TurnWay way, bool mirrored) const {
    TurnPose pose;
    if (drawing_ == TurnDrawing::Lit && way == TurnWay::Single)
        return pose;
    Kind kind;
    std::shared_ptr<MadeArt> art;
    {
        const std::lock_guard lock(mutex_);
        kind = own_kind(way);
        if (kind == Kind::Single && !single(way))
            kind = Kind::Fitted;
        art = made(kind, mirrored);
    }
    if (wait)
        art->frame(degrees, wait);
    if (kind == Kind::Tumbled || kind == Kind::Mounted)
        return pose;
    if (kind == Kind::Starred)
        return std::static_pointer_cast<StarArt>(art)->pose(degrees, art);
    if (kind == Kind::Slotted)
        return std::static_pointer_cast<SlotArt>(art)->pose(degrees, art);
    if (kind == Kind::Shaded) {
        return std::static_pointer_cast<OneArt>(art)->pose(degrees, art);
    }
    const FittedArt::Place p = static_cast<FittedArt&>(*art).place(degrees);
    pose.picture = std::shared_ptr<const TurnPicture>(art, p.picture);
    pose.under = under_.ink.empty() ? nullptr : &under_;
    pose.place = {p.a, p.b, p.c, p.d, p.x, p.y};
    pose.soft = soft_;
    return pose;
}

// p (eight times larger) turned from its own angle to this one.
std::vector<uint8_t> TurnArt::turned(const TurnPicture& p, float degrees) const {
    std::vector<uint8_t> out(size_t(size_) * size_t(size_), kNoInk);
    const Turn turn(degrees - p.angle);
    const bool whole = std::fabs(std::remainder(degrees - p.angle, 90.0f)) < 0.01f; // the picture as it is
    for (int y = 0; y < size_; ++y)
        for (int x = 0; x < size_; ++x) {
            Votes votes;
            for (const Sample& s : samples()) {
                const Vec q = turn(float(x) + 0.5f + (whole ? 0 : s.x) - centre_x(), float(y) + 0.5f + (whole ? 0 : s.y) - centre_y());
                votes.add(p.at(kLarge * q.x, kLarge * q.y), s.weight);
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
    std::vector<uint8_t> body = turned(large_unlit_, degrees), out(n * n, kNoInk);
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
