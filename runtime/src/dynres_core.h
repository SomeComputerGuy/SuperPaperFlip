// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, obtain one at https://mozilla.org/MPL/2.0/.
#pragma once
#include <algorithm>
#include <vector>

namespace dynres {

constexpr float kLevels[] = {1.0f, 0.875f, 0.75f, 0.625f, 0.5f};
constexpr int kLevelCount = int(sizeof kLevels / sizeof kLevels[0]);

inline int lowest_level(float minFactor) {
    if (!(minFactor > 0.0f) || minFactor >= 1.0f) return 0;
    int lo = 0;
    for (int i = 0; i < kLevelCount; i++)
        if (kLevels[i] >= minFactor - 1e-4f) lo = i;
    return lo;
}

struct Window {
    double seconds = 0;
    double busyMs = 0;
    int frames = 0;
    double targetFps = 30;
    double budgetMs = 0;
};

struct Decision {
    int level = 0;
    bool changed = false;
    bool judged = false;
    double share = -1, fps = 0;
};

struct Controller {
    static constexpr double kDownShare = 0.90, kUpShare = 0.80, kMissed = 0.95;
    static constexpr double kHoldBase = 2.0, kHoldMax = 32.0, kUndoneWithin = 4.0, kHoldReset = 30.0;
    static constexpr double kLongWindow = 2.0;
    int level = 0, lowest = 0;
    double hold = kHoldBase;
    double sinceDown = 1e9, sinceUp = 1e9;
    int room = 0;
    bool settle = false;
    int upperLimit = 0;

    void reset(int lowestLevel) {
        *this = Controller{};
        lowest = std::clamp(lowestLevel, 0, kLevelCount - 1);
    }
    void set_lowest(int lowestLevel) {
        lowest = std::clamp(lowestLevel, 0, kLevelCount - 1);
        if (level > lowest) level = lowest;
    }
    float factor() const { return kLevels[level]; }
    void force(int l) {
        l = std::clamp(l, 0, kLevelCount - 1);
        if (l != level) settle = true;
        level = l;
    }

    Decision decide(const Window& w) {
        Decision d;
        d.level = level;
        if (w.seconds <= 0) return d;
        sinceDown += w.seconds;
        sinceUp += w.seconds;
        if (sinceDown > kHoldReset) hold = kHoldBase;
        d.fps = w.frames / w.seconds;
        const bool budget = w.budgetMs > 0;
        if (w.frames > 0 && w.busyMs > 0)
            d.share = budget ? (w.busyMs / w.frames) / w.budgetMs : w.busyMs / (w.seconds * 1000.0);
        if (w.seconds > kLongWindow || w.frames < 3 || d.share < 0) { room = 0; return d; }
        if (settle) { settle = false; room = 0; return d; }
        d.judged = true;
        const double target = w.targetFps > 0 ? w.targetFps : 30.0;
        const bool missed = budget || d.fps < target * kMissed;
        const int before = level;
        if (missed && d.share > (budget ? 1.0 : kDownShare)) {
            room = 0;
            if (level < lowest) {
                level = std::min(lowest, level + 1);
                if (sinceUp < kUndoneWithin) hold = std::min(kHoldMax, hold * 2);
                sinceDown = 0;
            }
        } else if (level > upperLimit) {
            const double r = double(kLevels[level - 1]) / kLevels[level];
            const double predicted = d.share * r * r;
            room = predicted < kUpShare ? room + 1 : 0;
            if (room >= 2 && sinceDown >= hold) {
                level--;
                sinceUp = 0;
                room = 0;
            }
        } else {
            room = 0;
        }
        if (level != before) settle = true;
        d.level = level;
        d.changed = level != before;
        return d;
    }
};

struct MemoryGuard {
    static constexpr double kDownEvery = 1.0, kRoomFor = 60.0, kUpEvery = 10.0;
    int cap = 0;
    double sinceDown = 1e9, sinceUp = 1e9, room = -1;

    int step(double seconds, int headroomMb, int lineMb, int level, int lowest) {
        sinceDown += seconds;
        sinceUp += seconds;
        if (headroomMb < 0 || lineMb <= 0) return std::max(level, cap);
        if (headroomMb < lineMb) {
            room = -1;
            const bool far = headroomMb < lineMb / 2;
            if (!far && sinceDown < kDownEvery) return std::max(level, cap);
            const int to = far ? lowest : std::min(lowest, level + 1);
            if (to != level) sinceDown = 0;
            cap = std::max(cap, to);
            return to;
        }
        if (headroomMb < 2 * lineMb) { room = -1; return std::max(level, cap); }
        if (cap > 0) {
            room = room < 0 ? 0 : room + seconds;
            if (room >= kRoomFor && sinceDown >= kRoomFor && sinceUp >= kUpEvery) {
                cap--;
                sinceUp = 0;
            }
        }
        return std::max(level, cap);
    }
    bool tight(int headroomMb, int lineMb) const { return headroomMb >= 0 && headroomMb < 2 * lineMb; }
};

// How long the graphics chip was busy. Two threads tell its work, each in order, but one later than the other: what ended
// less than kLate before the newest waits for the next take().
struct BusyUnion {
    static constexpr double kLate = 0.25e9;
    struct Span { double start, end; };
    std::vector<Span> spans;
    double newest = 0, counted = 0;  // counted: up to here

    void add(double start, double end) {
        if (!(end > start)) return;
        if (end + 1e9 < newest) *this = {};  // the chip's clock began again
        spans.push_back({start, end});
        newest = std::max(newest, end);
    }
    double take() {
        std::sort(spans.begin(), spans.end(), [](const Span& a, const Span& b) { return a.end < b.end; });
        const auto late = std::find_if(spans.begin(), spans.end(), [&](const Span& s) { return s.end > newest - kLate; });
        std::sort(spans.begin(), late, [](const Span& a, const Span& b) { return a.start < b.start; });
        double busy = 0;
        for (auto s = spans.begin(); s != late; ++s) {
            busy += std::max(0.0, s->end - std::max(s->start, counted));
            counted = std::max(counted, s->end);
        }
        spans.erase(spans.begin(), late);
        return busy;
    }
};

}
