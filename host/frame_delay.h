// Adaptive input sampling from GODS host/gods_host.c, in nanoseconds.
#pragma once
#include <algorithm>
#include <cstdint>

namespace x2::startup {
class FrameDelay {
    double work = 0, penalty = 0;
    uint64_t previous = 0, start = 0;
    int mode = 0;

public:
    // Called before event polling, once per display refresh. No wait during catch-up.
    uint64_t wait(int setting, double period, uint64_t now) {
        if (setting != mode || !setting) {
            mode = setting;
            work = penalty = 0;
            start = previous = 0;
        }
        if (!setting || !previous || now < previous || now - previous >= period)
            return 0;
        double target = setting == 1 ? period - 1.6 * work - 2.5e6 - penalty : (setting - 1) * 2e6;
        double remaining = std::min(target, period * .8) - double(now - previous);
        return remaining > 500000 ? uint64_t(remaining) : 0;
    }
    void sampled(uint64_t now) { start = now; }
    void ready(uint64_t now) {
        if (start && now >= start) {
            double elapsed = double(now - start);
            work = std::max(elapsed, .99 * work + .01 * elapsed);
        }
        start = 0;
    }
    void presented(uint64_t now, double period) {
        double elapsed = double(now - previous);
        if (previous && elapsed > 1.4 * period && elapsed < 4 * period)
            penalty = std::min(period, penalty + 1.5e6);
        penalty *= .9995;
        previous = now;
    }
};
} // namespace x2::startup
