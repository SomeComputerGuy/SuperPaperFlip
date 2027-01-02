// What the options read from the player's folders and change there, all of it apart from the thread that draws: the folders can
// be on a drive that is asleep or has gone. The player is told when it takes long, and need not wait.
#pragma once
#include <atomic>
#include <deque>
#include <functional>

#include "apart.h"

namespace desktop {

class Errands {
public:
    using Then = std::function<void()>;
    // now: as soon as it has ended, whatever the player does meanwhile. say: a dialog, as soon as no other is shown
    struct Outcome {
        Then now, say;
        bool restarts = false;
    };
    using Read = std::function<Then()>;
    using Change = std::function<Outcome()>;

    struct Menu {
        std::function<unsigned()> turn;  // another number once the player has opened, left or answered something
        std::function<bool()> open, asking;
        std::function<void(const char* status, const char* button, Then pressed)> wait;  // shows that, with one button
        std::function<void()> dismiss;
        std::function<void(Then)> say;
    };
    explicit Errands(Menu menu) : menu_(std::move(menu)) {}

    // What `read` returns runs if the player is still where he was. A later one does not wait for one that hangs.
    void look(Read read);
    // For all that changes files: one after the other. A job that can be stopped asks stopped(); one that the player has only left goes on, and says at the end what came of it.
    void work(const char* status, Change change, bool can_stop = false);
    bool stopped() const { return stop_; }  // any thread
    bool working() const { return change_.works(); }

    void tick();
    void leave();                  // the menu closes
    void stop() { stop_ = true; }  // the program ends

private:
    struct Dialog {
        unsigned turn = 0;
        bool shown = false;
    };
    struct Next {
        const char* status = nullptr;
        Change change;
        bool can_stop = false;
        Apart<Then>::Clock::time_point since;
        Dialog at;
        unsigned number = 0;
    };
    void begin(Next next);
    void show(Dialog& dialog, const char* status, const char* button, Then pressed);
    void end_change(Outcome outcome);

    const Menu menu_;
    Apart<Then> look_;
    Apart<Outcome> change_;
    std::deque<Next> next_;
    unsigned numbers_ = 0;
    Dialog look_at_, change_at_;
    const char* status_ = nullptr;
    bool can_stop_ = false, left_ = false;
    std::atomic<bool> stop_{false};
};

}  // namespace desktop
