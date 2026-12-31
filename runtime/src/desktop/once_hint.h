// A hint that is shown once: until it has been seen, or the player has done what it says. What covers it takes it away for now.
#pragma once
#include <cstdint>

namespace desktop {

class OnceHint {
public:
    explicit OnceHint(uint64_t lasts) : lasts_(lasts) {}
    // Is it to be shown now? `free`: it has its place on the screen and the player's attention. `now` in the unit of `lasts`.
    bool look(bool free, uint64_t now) {
        if (seen_ || !free) return shown_ = false;
        if (!shown_) since_ = now, shown_ = true;
        if (now - since_ < lasts_) return true;
        done();
        return false;
    }
    void done() { seen_ = true, shown_ = false; }
    bool shown() const { return shown_; }
    bool seen() const { return seen_; }

private:
    uint64_t lasts_, since_ = 0;
    bool shown_ = false, seen_ = false;
};

}  // namespace desktop
