#include "slow_play.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "runtime.h"

namespace slow_play {

bool on_picture(bool plays, int rate) {
    using Clock = std::chrono::steady_clock;
    using Seconds = std::chrono::duration<double>;
    constexpr double kWindow = 10, kMostDropped = 0.25;  // seconds; of the pictures in them
    static Clock::time_point last, from, until;
    static int dropped = 0;
    static bool offered = false;
    if (!plays) {
        last = until = {};
        return false;
    }
    const Clock::time_point now = Clock::now();
    if (offered) return now < until;
    if (last == Clock::time_point{} || Seconds(now - from).count() >= kWindow) from = now, dropped = 0;
    // a single stall counts little, however long it is
    if (last != Clock::time_point{}) dropped += (int)std::clamp(std::round(Seconds(now - last).count() * rate) - 1, 0.0, 3.0);
    last = now;
    if (dropped <= rate * kWindow * kMostDropped) return false;
    LOG("[slow] %d pictures dropped in %.1f s, %d a second wanted", dropped, Seconds(now - from).count(), rate);
    offered = true;
    until = now + std::chrono::seconds(12);
    return true;
}

}  // namespace slow_play
