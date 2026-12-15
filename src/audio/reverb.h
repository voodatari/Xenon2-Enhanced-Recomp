// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// A large stone room for the sound effects, as in our Gods port: pre-delay, early reflections and the Freeverb tail
// (Jezar at Dreampoint, public domain: 8 damped comb filters and 4 all-passes per side, with the original tunings). One
// frame in, one out.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace x2::audio {

struct RoomSettings {
    int level = 100, size = 85, damping = 35, predelay = 32;
    int early = 100, lowcut = 140, highcut = 6500, music = 0;
    bool operator==(const RoomSettings&) const = default;
};

class StoneRoom {
public:
    void configure(int rate, RoomSettings settings) {
        static constexpr int kComb[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617},
                             kAll[4] = {556, 441, 341, 225};
        for (int ch = 0; ch < 2; ++ch) {
            for (int k = 0; k < 8; ++k)
                comb_[ch][k] = {std::vector<float>(size_t(kComb[k] + ch * 23)), 0, 0};
            for (int k = 0; k < 4; ++k)
                all_[ch][k] = {std::vector<float>(size_t(kAll[k] + ch * 23)), 0, 0};
            pre_[ch].assign(kPre, 0.0f);
            hp_[ch] = lp_[ch] = 0;
        }
        pi_ = 0;
        update(rate, settings);
    }
    void update(int rate, RoomSettings settings) {
        constexpr double pi = 3.14159265358979323846;
        khp_ = float(1.0 - std::exp(-2.0 * pi * settings.lowcut / rate));
        klp_ = float(1.0 - std::exp(-2.0 * pi * settings.highcut / rate));
        predelay_ = std::min(settings.predelay * rate / 1000, kPre - 1);
        feedback_ = (settings.size / 100.0f) * 0.28f + 0.7f;
        damping_ = (settings.damping / 100.0f) * 0.4f;
        level_ = settings.level / 100.0f;
        early_ = settings.early / 100.0f;
    }

    // `in`: what the effects send, `out`: the reverberated part to add to the mix (both in the mix's own units).
    void process(const float in[2], float out[2]) {
        static constexpr int kEarly = 8;
        static constexpr int kEarlyAt[kEarly] = {389, 617, 883, 1171, 1499, 1873, 2209, 2647};
        static constexpr float kEarlyGain[kEarly] = {0.46f, 0.40f, 0.36f, 0.31f, 0.27f, 0.23f, 0.20f, 0.17f};
        constexpr float ig = 0.015f, wet = 0.55f, early = 0.30f;
        for (int ch = 0; ch < 2; ++ch) {
            const float v = in[ch] * 0.75f + in[ch ^ 1] * 0.25f; // a little of the other side: the room diffuses
            lp_[ch] += klp_ * (v - lp_[ch]);
            hp_[ch] += khp_ * (lp_[ch] - hp_[ch]);
            pre_[ch][size_t(pi_)] = lp_[ch] - hp_[ch];
        }
        int p = pi_ - predelay_;
        if (p < 0)
            p += kPre;
        for (int ch = 0; ch < 2; ++ch) {
            float e = 0, acc = 0;
            const float inp = pre_[ch][size_t(p)] * ig;
            for (int k = 0; k < kEarly; ++k) {
                int q = p - kEarlyAt[k] - ch * 37;
                while (q < 0)
                    q += kPre;
                e += pre_[(k & 1) ? ch ^ 1 : ch][size_t(q)] * kEarlyGain[k] * early_;
            }
            for (Line& c : comb_[ch]) {
                const float o = c.b[c.i];
                c.store = o * (1.0f - damping_) + c.store * damping_;
                c.b[c.i] = inp + e * ig * 0.5f + c.store * feedback_;
                if (++c.i >= c.b.size())
                    c.i = 0;
                acc += o;
            }
            for (Line& a : all_[ch]) {
                const float bo = a.b[a.i];
                a.b[a.i] = acc + bo * 0.5f;
                acc = bo - acc;
                if (++a.i >= a.b.size())
                    a.i = 0;
            }
            out[ch] = (acc * wet + e * early) * level_;
        }
        if (++pi_ >= kPre)
            pi_ = 0;
    }

private:
    static constexpr int kPre = 16384; // pre-delay (up to 150 ms) and early reflections (60 ms)
    struct Line {
        std::vector<float> b;
        size_t i = 0;
        float store = 0;
    };
    Line comb_[2][8], all_[2][4];
    std::vector<float> pre_[2];
    float hp_[2] = {}, lp_[2] = {}, khp_ = 0, klp_ = 0;
    float feedback_ = 0, damping_ = 0, level_ = 1, early_ = 1;
    int pi_ = 0, predelay_ = 0;
};

} // namespace x2::audio
