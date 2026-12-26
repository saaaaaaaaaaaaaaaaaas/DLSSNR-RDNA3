#pragma once
#include <algorithm>
#include <cstdint>
#include <numeric>

namespace nr {
// Driven by real NR evaluations only, never by Present or FG callbacks. Reset,
// motion and rejected history deliberately are not inputs to the cadence.
struct TemporalCadence {
    uint64_t frames{}, full{}, reconstructed{}, unexpected{};
    uint32_t phase{};
    bool next(int interval) {
        const uint32_t n = uint32_t(std::clamp(interval, 2, 4));
        const bool run = phase == 0;
        phase = (phase + 1) % n;
        ++frames;
        run ? ++full : ++reconstructed;
        return run;
    }
    void stagger_interleaved_start(uint32_t slot, uint32_t slots, int interval) {
        if (frames != 1 || slots < 2 || slot >= slots || interval < 2 || interval > 4) return;
        const uint32_t n = uint32_t(interval);
        // After the initial full stack the stage visits slot 1 first, then
        // wraps through slot 0. For coprime periods exactly one visit per
        // cycle lands on a multiple of N. Keep the original phase otherwise
        // since a fixed global cadence would starve some slots of full NR.
        if (std::gcd(slots, n) != 1) return;
        const uint32_t first_visit = slot ? slot : slots;
        for (uint32_t skip = 0; skip < n; ++skip) {
            if ((first_visit + skip * slots) % n == 0) {
                phase = (n - skip) % n;
                return;
            }
        }
    }
};
} // namespace nr
