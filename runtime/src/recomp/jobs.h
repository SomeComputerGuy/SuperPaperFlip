#pragma once
#include <algorithm>
#include <vector>

namespace recomp {

struct PartMemory {
    long long needs, holds;
};

struct JobRules {
    bool tv = false, quarter = false;
    long long total = 0;

    long long needs(long long work) const { return (tv ? 96 * 1024 + work * 4 : 160 * 1024 + work * 8) << 10; }
    long long reserve() const { return tv ? std::min(512ll << 20, total / 10) : std::min(quarter ? 1ll << 30 : 3ll << 30, total / 5); }
    long long stop_below() const { return tv ? reserve() * 2 / 3 : reserve(); }

    bool fits(long long available, const std::vector<PartMemory>& running, long long more) const {
        long long growth = 0, use = 0;
        for (const PartMemory& p : running) {
            growth += std::max(0ll, p.needs - p.holds);
            use += std::max(p.needs, p.holds);
        }
        if (quarter && use + more > total / 4) return false;
        return available - growth - reserve() >= more;
    }
};

// The system's share of time in which something waits for memory. Its average over ten seconds still tells of a process that is gone:
// after one was ended, only what came since then counts.
class Stall {
public:
    static constexpr double kMost = 10;  // percent
    bool too_much(double now, double average, double total) {  // seconds, percent, seconds
        if (ended_ < 0 || now - ended_ >= 10) return ended_ = -1, average > kMost;
        if (now - ended_ < 2) return false;
        return total < 0 ? average > kMost : (total - total_) * 100 > kMost * (now - ended_);
    }
    void ended(double now, double total) { ended_ = now, total_ = total; }

private:
    double ended_ = -1, total_ = 0;
};

inline unsigned choose_jobs(unsigned cores, bool tv = false) { return cores > 1 ? cores - !tv : 1; }

}
