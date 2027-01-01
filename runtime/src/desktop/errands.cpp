#include "errands.h"

#include <utility>

namespace desktop {

void Errands::show(Dialog& dialog, const char* status, const char* button, Then pressed) {
    menu_.wait(status, button, std::move(pressed));
    dialog = {menu_.turn(), true};
}

void Errands::look(Read read) {
    look_.ask(std::move(read));
    look_at_ = {menu_.turn(), false};
}

void Errands::work(const char* status, Change change, bool can_stop) {
    if (change_.waits()) {
        next_ = {status, std::move(change), can_stop, std::chrono::steady_clock::now()};
        next_at_ = {menu_.turn(), false};
        return;
    }
    stop_ = left_ = false;
    status_ = status;
    can_stop_ = can_stop;
    change_at_ = {menu_.turn(), false};
    change_.ask(std::move(change));
}

void Errands::end_change(Outcome outcome) {
    const unsigned turn = menu_.turn();
    Next next = std::exchange(next_, {});
    const bool waited = next.change && turn == next_at_.turn;
    if ((change_at_.shown && turn == change_at_.turn) || (waited && next_at_.shown)) menu_.dismiss();
    change_at_.shown = next_at_.shown = false;
    if (outcome.now) outcome.now();
    // it may ask for a restart: nothing else begins then
    if (outcome.say) menu_.say(std::move(outcome.say));
    else if (waited) work(next.status, std::move(next.change), next.can_stop);
}

void Errands::tick() {
    if (Outcome outcome; change_.done(outcome)) end_change(std::move(outcome));
    Then then;
    const bool there = menu_.open() && menu_.turn() == look_at_.turn;
    if (look_.done(then)) {
        if (there && look_at_.shown) menu_.dismiss();
        look_at_.shown = false;
        if (there && then) then();
    } else if (!there) look_.drop();
    else if (look_.slow() && !look_at_.shown) show(look_at_, "files_reading", "opt_cancel", [this] { look_.drop(); });
    if (!change_.waits() || !menu_.open()) return;
    if (next_.change) {
        if (menu_.turn() != next_at_.turn) next_ = {};
        else if (!next_at_.shown && std::chrono::steady_clock::now() - next_.since >= Apart<Then>::kSlow) show(next_at_, "pick_late", "opt_cancel", [this] { next_ = {}; });
        return;
    }
    if (change_at_.turn != menu_.turn()) change_at_.shown = false;  // another dialog took its place
    if (left_ || change_at_.shown || !change_.slow() || menu_.asking()) return;
    show(change_at_, status_, can_stop_ ? "opt_cancel" : "opt_back", [this] {
        left_ = true;
        if (can_stop_) stop_ = true;
    });
}

void Errands::leave() {
    look_.drop();
    next_ = {};
    look_at_.shown = change_at_.shown = next_at_.shown = false;
}

}  // namespace desktop
