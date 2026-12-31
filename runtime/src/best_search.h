// The decisions of "Find the best settings" (best_settings.h), apart from the renderer: what is measured comes from a Bench.
#pragma once
#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "best_settings.h"
#include "dynres_core.h"

namespace best_settings {

struct Load {
    double ms = 0, gpu = 0;  // a picture, and the graphics chip's part of it (0: it has no clock)
    bool whole = true;       // all shaders of the pictures were there
};

// From the last second of play (last_pictures.h)
struct Played {
    bool current = false;  // at this place, with the settings of now
    double steady = 0;     // pictures a second
    double game = 0;       // ms a picture that the game's own thread works, without its waits; 0 when not known
    double between_fixed = 0, between_sized = 0;  // ms for the pictures in between: the part that does not follow the resolution, the other at 480 lines
};

struct Memory {
    int room = -1, line = 0;  // MB above the system's low-memory line, -1 when not known, and how much of it stays free
    double pictures = 0;      // MB of all pictures that follow the resolution
    double lines = 480;       // of them, now
};

struct World {
    int target = 60;       // pictures a second that the game itself is to draw
    double display = 480;  // lines of the picture that fills it
    Played played;
    bool between = false;  // pictures are calculated between them
};

struct Bench {
    virtual ~Bench() = default;
    virtual Load measure(const Values& v, bool warm, int from, int to) = 0;  // percent of the whole search
    virtual Memory memory() = 0;  // read now
    virtual bool late() = 0;      // no new tries
};

struct Look {
    const char* option;
    std::vector<int> steps;  // from the lightest to the best
    bool taste = false;      // never more of it than the player has chosen
};

inline constexpr const char *kLines = "res_lines", *kEnlarging = "fsr";
inline constexpr int kHeights[] = {480, 720, 1080, 1440, 2160};
inline constexpr double kSame = 1.02;  // resolutions this close are the same one
// Tried one after the other once the resolution is found. A new setting is a line here, plus its names in the two menus.
inline const std::vector<Look> kLooks = {{"paper_shadows", {0, 1, 2}, true}, {"smaa", {0, 1}}, {kEnlarging, {0, 1}}};

// Play that held the rate can only lead to equal or higher values, any other only to equal or lower ones. Play held, was at the edge, or missed; one or
// two late pictures more or less must never turn the advice round, so near the lines a lower resolution is only one step lower.
class Search {
public:
    Search(const Values& now, const World& w, Bench& b) : old_(now), w_(w), b_(b) {}

    static bool played(const World& w) {
        const Played& p = w.played;
        return p.current && p.steady > 0 && (!w.between || p.between_fixed + p.between_sized > 0);
    }

    Report run() {
        if (!played(w_)) return with(State::Later);
        const Load before = measure(old_, 0, 20, true);
        if (!before.whole) return with(State::Failed);
        now_ = all(before, old_);
        chip_ = before.gpu > 0 ? before.gpu + between(old_) : now_;
        const double rate = w_.played.steady / w_.target;
        const bool held = rate >= kHeld;
        missed_ = rate < dynres::Controller::kMissed;
        const bool easy = now_ <= share(kEasy);
        limit_ = share(missed_ ? kEasy : kMost);
        const bool up = held && easy;
        if (easy && !held && (!missed_ || w_.played.game <= share(1))) return with(State::Other);
        if (!easy && !missed_ && (held || now_ <= limit_)) return with(kept());
        low_ = high_ = old_;
        if (up) {
            for (const Look& l : kLooks)
                if (!l.taste) high_[l.option] = std::max(old_.at(l.option), l.steps.back());
            if (w_.display > lines(old_) * kSame) {
                const auto exact = std::find_if(std::begin(kHeights), std::end(kHeights), [&](int s) { return same(s, w_.display); });
                high_[kLines] = exact == std::end(kHeights) ? 0 : *exact;
            }
        } else {
            for (const Look& l : kLooks) low_[l.option] = l.steps.front();
            int lower = lines(old_) > kHeights[0] ? kHeights[0] : old_.at(kLines);
            for (int s : kHeights)
                if (rate >= kNear && s * kStep < lines(old_)) lower = s;
            low_ = at(low_, lower);
            const Load light = measure(low_, 20, 30);
            if (!light.whole) return with(State::Failed);
            if (const auto end = without_reach(all(light, low_))) return *end;
        }
        for (bool warm = true;; warm = false) {
            const Values best = pick();
            if (best == old_) return with(missing_ ? State::Failed : State::Same);
            // the device is warm now: what does not fit any more is not picked again
            const Load t = done_[best] = b_.measure(best, warm, 80, 97);
            if (fits(t, best)) return close(State::Found, best);
            missing_ |= !t.whole;
            if (best != low_) continue;
            if (!t.whole) return with(State::Failed);
            done_ = {{low_, t}};
            if (const Load again = measure(old_, 80, 97); again.whole) now_ = all(again, old_);
            if (const auto end = without_reach(all(t, best))) return *end;
        }
    }

private:
    // One step takes at least 40 % of the pixels away; play that had kNear of its rate needs no more
    static constexpr double kHeld = 0.98, kNear = 0.80, kStep = 1.3, kMost = dynres::Controller::kDownShare, kEasy = dynres::Controller::kUpShare, kHardly = 1.05;

    double share(double of) const { return of * 1000 / w_.target; }
    State kept() const { return now_ > share(1 / kHeld) ? State::Heavier : State::Edge; }
    bool fits(const Load& l, const Values& v) const { return l.whole && all(l, v) <= limit_; }

    // The end of the search when lower settings do not bring the rate; `light` ms a picture with the lightest it may offer
    std::optional<Report> without_reach(double light) {
        if (light > limit_) limit_ = share(kMost);
        const double game = w_.played.game;
        const bool holds = light <= limit_ && game <= share(1);
        if (holds && now_ > limit_) return std::nullopt;
        if (!missed_) return with(kept());
        if (holds) return with(State::Other);
        limit_ = std::max(game, light * kHardly);  // then the graphics are not the slower part, or as fast as they get
        const bool more = lines(low_) > kHeights[0] * kSame && game <= share(1);  // lower ones could still do it
        if (now_ > limit_) return close(more ? State::Step : State::Lightest, pick());
        return with(game > share(1) && chip_ <= game ? State::Processor : State::Lightest);
    }

    // The best values from low_ to high_ that fit; low_ when none does
    Values pick() {
        Values best = highest();
        for (size_t i = 0; i < kLooks.size(); i++) {
            const Look& l = kLooks[i];
            if (l.option == std::string(kEnlarging) && !old_.at(kEnlarging) && lines(best) * kSame >= w_.display) continue;  // nothing to enlarge
            for (size_t s = l.steps.size(); s-- > 0 && l.steps[s] > best[l.option];) {
                if (l.steps[s] > high_[l.option]) continue;
                Values better = best;
                better[l.option] = l.steps[s];
                if (fits(measure(better, 60 + (int)(20 * i / kLooks.size()), 80), better)) best = better;
            }
        }
        return best;
    }

    // The highest resolution that fits with the lightest looks
    Values highest() {
        Values best = low_;
        std::vector<Values> tries;
        const auto add = [&](int height) {
            const Values v = at(low_, height);
            if (tries.empty() || lines(v) > lines(tries.back()) * kSame) tries.push_back(v);
        };
        add(low_[kLines]);
        for (int s : kHeights)
            if (s > lines(low_) && s * kSame < lines(high_)) add(s);
        add(high_[kLines]);
        size_t low = 0, high = tries.size();  // below low: holds; from high on: does not
        while (low < high) {
            const size_t mid = (low + high) / 2;
            const bool room = done_.contains(tries[mid]) || room_for(tries[mid]);
            if (!room) out_.memory = true;
            if (room && fits(measure(tries[mid], 30, 60), tries[mid])) best = tries[mid], low = mid + 1;
            else high = mid;
        }
        return best;
    }

    Values at(Values v, int height) const {
        v[kLines] = height;
        if (same(lines(v), lines(old_))) v[kLines] = old_.at(kLines);
        return v;
    }

    double lines(const Values& v) const { return v.at(kLines) ? v.at(kLines) : w_.display; }
    double between(const Values& v) const { return !w_.between ? 0 : w_.played.between_fixed + w_.played.between_sized * lines(v) * lines(v) / (480.0 * 480); }
    double all(const Load& l, const Values& v) const { return l.ms + between(v); }
    static bool same(double a, double b) { return a < b * kSame && b < a * kSame; }

    bool room_for(const Values& v) {
        if (lines(v) <= lines(old_) * kSame) return true;
        const Memory m = b_.memory();
        const double grow = lines(v) / m.lines;
        // the pictures of the size before are given back only after the new ones are there
        return m.room < 0 || m.room >= m.line + m.pictures * grow * grow;
    }

    Load measure(const Values& v, int from, int to, bool warm = false) {
        if (const auto it = done_.find(v); it != done_.end()) return it->second;
        const Load t = b_.late() ? Load{.whole = false} : b_.measure(v, warm, from, to);
        missing_ |= !t.whole;
        return done_[v] = t;
    }

    Report with(State s) {
        out_.state = s;
        return out_;
    }
    Report close(State s, const Values& best) {
        for (const auto& [name, value] : best)
            if (old_.at(name) != value) out_.values[name] = value;
        return with(s);
    }

    const Values old_;
    const World w_;
    Bench& b_;
    Values low_, high_;
    bool missed_ = false, missing_ = false;
    double now_ = 0, chip_ = 0, limit_ = 0;  // ms
    std::map<Values, Load> done_;
    Report out_;
};

}  // namespace best_settings
