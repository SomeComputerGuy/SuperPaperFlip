// SPDX-License-Identifier: MPL-2.0
// From the game's samples to those of the device, at a speed that can be changed a little at any time.
#pragma once
#include <cstdint>

namespace audio {

class RateChanger {
public:
    // Takes `count` pairs of samples and calls put(pairs, count) with what they give. `step`: samples of the game for each
    // one of the device.
    template <class Put>
    void change(const int16_t* pairs, uint32_t count, double step, Put&& put) {
        int16_t out[kPiece][2];
        uint32_t made = 0;
        for (uint32_t i = 0; i < count; i++) {
            take(pairs + 2 * i);
            for (; at_ < 1; at_ += step) {
                sample(at_, out[made]);
                if (++made == kPiece) put(out[0], made), made = 0;
            }
            at_ -= 1;
        }
        if (made) put(out[0], made);
    }

private:
    static constexpr uint32_t kPiece = 256, kTaps = 16;
    void take(const int16_t pair[2]);
    void sample(double at, int16_t out[2]) const;

    float last_[2][2 * kTaps] = {};  // of each side, twice, so that the last kTaps lie one behind the other
    uint32_t next_ = 0;
    double at_ = 0;                  // place of the next sample behind the middle of last_, 0 to 1
};

// How much faster than usual the queue of the device has to be filled (or slower), if it holds `queued` samples on average.
double speed_for(double queued, double wanted);

}  // namespace audio
