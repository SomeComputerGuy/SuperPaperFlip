#pragma once
#include <chrono>
#include <functional>
#include <future>
#include <utility>

#include "../on_thread.h"

namespace desktop {

// One question to a drive of the player's, for a thread that draws: it asks, goes on, and looks for the answer now and then.
// What is asked later takes the place of what has no answer yet, and does not wait for it
template <class Answer> class Apart {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds kSlow{400};  // then the player is told what the program waits for

    void ask(std::function<Answer()> work) {
        if (!waits()) since_ = Clock::now();
        answer_ = on_thread(std::move(work));
    }
    void drop() { answer_ = {}; }
    bool waits() const { return answer_.valid(); }
    bool works() const { return waits() && !ready(answer_); }
    Clock::duration waited() const { return waits() ? Clock::now() - since_ : Clock::duration::zero(); }
    bool slow() const { return waited() >= kSlow; }
    // true once: the answer is there
    bool done(Answer& answer) {
        if (!waits() || !ready(answer_)) return false;
        answer = std::exchange(answer_, {}).get();
        return true;
    }

private:
    std::future<Answer> answer_;
    Clock::time_point since_;
};

}  // namespace desktop
