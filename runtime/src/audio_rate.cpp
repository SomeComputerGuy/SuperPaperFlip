// SPDX-License-Identifier: MPL-2.0
#include "audio_rate.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "audio_out.h"
#include "platform.h"
#include "runtime.h"

namespace audio {
namespace {

constexpr int kPhases = 256;

// A sinc with a Kaiser window, for each 1/256 of the way between two samples
template <size_t Taps>
struct Weights {
    std::array<std::array<float, Taps>, kPhases + 1> at;
    Weights() {
        constexpr double kPi = 3.14159265358979323846, kLimit = 0.92, kShape = 7;
        const auto bessel = [](double x) {
            double sum = 1, term = 1;
            for (int k = 1; k < 30; k++) sum += term *= x * x / (4.0 * k * k);
            return sum;
        };
        for (int p = 0; p <= kPhases; p++) {
            double sum = 0, w[Taps];
            for (size_t i = 0; i < Taps; i++) {
                const double x = (double)i - (Taps / 2 - 1) - (double)p / kPhases, edge = x / (Taps / 2);
                w[i] = (x == 0 ? kLimit : std::sin(kPi * kLimit * x) / (kPi * x)) * bessel(kShape * std::sqrt(std::max(0.0, 1 - edge * edge)));
                sum += w[i];
            }
            for (size_t i = 0; i < Taps; i++) at[p][i] = (float)(w[i] / sum);
        }
    }
};

}  // namespace

void RateChanger::take(const int16_t pair[2]) {
    for (int side = 0; side < 2; side++) last_[side][next_] = last_[side][next_ + kTaps] = pair[side];
    next_ = (next_ + 1) % kTaps;
}

void RateChanger::sample(double at, int16_t out[2]) const {
    static const Weights<kTaps> weights;
    const double place = at * kPhases;
    const int phase = (int)place;
    const float part = (float)(place - phase);
    const float *a = weights.at[phase].data(), *b = weights.at[phase + 1].data();
    float w[kTaps];
    for (uint32_t i = 0; i < kTaps; i++) w[i] = a[i] + (b[i] - a[i]) * part;
    for (int side = 0; side < 2; side++) {
        const float* s = last_[side] + next_;
        float sum = 0;
        for (uint32_t i = 0; i < kTaps; i++) sum += s[i] * w[i];
        out[side] = (int16_t)std::lrint(std::clamp(sum, -32768.f, 32767.f));
    }
}

// Two clocks that differ a little need less than 0.1 %, which nobody hears. After a picture that came too late, or while
// the game is too slow for this device, the queue is nearly empty: then up to 8 % slower is better than a gap.
double speed_for(double queued, double wanted) {
    const double less = std::clamp((wanted - queued) / wanted, -1.0, 1.0);
    return 1 + 0.005 * less + (less > 0 ? 0.075 * less * less * less : 0);
}

void play(const int16_t* pairs, uint32_t count, uint32_t rate) {
    static RateChanger changer;
    static double queued = target_frames();
    // the game brings its sound in portions, one for each picture: about one second counts
    const double part = std::min(1.0, (double)count / rate);
    queued += (buffered_frames() - queued) * part;
    changer.change(pairs, count, rate / (kRate * speed_for(queued, target_frames())), push);
    if (!platform::detailed_log()) return;
    static uint32_t since = 0;
    if ((since += count) < 5 * rate) return;
    uint64_t gaps, dropped;
    stats(gaps, dropped);
    LOG("[audio] %.0f ms queued on average, %.2f %% slower; %llu gaps so far, %llu samples dropped", queued * 1000 / kRate, 100 * (speed_for(queued, target_frames()) - 1), (unsigned long long)gaps, (unsigned long long)dropped);
    since = 0;
}

}  // namespace audio
