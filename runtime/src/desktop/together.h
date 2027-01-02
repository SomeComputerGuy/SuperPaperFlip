// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <cstdint>
#include <deque>
#include <optional>

namespace desktop {

class Together {
public:
    enum Now { Passes, Waits, Both, Ends };
    Now late(bool down, uint64_t now) {
        if (!down && dropped_) return dropped_ = false, Ends;
        if (down && other_ && now - since_ <= kWithin) return dropped_ = true, other_ = false, Both;
        waiting_.push_back({now + kWithin, down});
        return Waits;
    }
    Now other(bool down, uint64_t now) {
        other_ = down;
        if (!down) return Passes;
        since_ = now;
        if (waiting_.empty() || !waiting_.back().down || now > waiting_.back().at) return Passes;
        waiting_.pop_back(), dropped_ = true, other_ = false;
        return Both;
    }
    std::optional<bool> next(uint64_t now) {
        if (waiting_.empty() || now < waiting_.front().at) return std::nullopt;
        const bool down = waiting_.front().down;
        waiting_.pop_front();
        return down;
    }
    void forget() { waiting_.clear(), dropped_ = other_ = false; }

private:
    static constexpr uint64_t kWithin = 80;
    struct Waiting {
        uint64_t at;
        bool down;
    };
    std::deque<Waiting> waiting_;
    uint64_t since_ = 0;
    bool other_ = false, dropped_ = false;
};

}  // namespace desktop
