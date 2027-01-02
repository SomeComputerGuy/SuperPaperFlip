#include "errands.h"

#include <algorithm>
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
    Next next{status, std::move(change), can_stop, std::chrono::steady_clock::now(), {menu_.turn(), false}, ++numbers_};
    change_.waits() ? next_.push_back(std::move(next)) : begin(std::move(next));
}

void Errands::begin(Next next) {
    stop_ = left_ = false;
    status_ = next.status;
    can_stop_ = next.can_stop;
    change_at_ = {menu_.turn(), false};
    change_.ask(std::move(next.change));
}

void Errands::end_change(Outcome outcome) {
    const unsigned turn = menu_.turn();
    const auto shown = [turn](const Dialog& d) { return d.shown && d.turn == turn; };
    if (shown(change_at_) || std::ranges::any_of(next_, [&](const Next& n) { return shown(n.at); })) menu_.dismiss();
    change_at_.shown = false;
    for (Next& n : next_)
        if (n.at.turn == turn) n.at = {menu_.turn(), false};
    if (outcome.now) outcome.now();
    if (outcome.say) menu_.say(std::move(outcome.say));
    if (outcome.restarts) next_.clear();
    if (next_.empty() || change_.waits()) return;
    Next next = std::move(next_.front());
    next_.pop_front();
    begin(std::move(next));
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
    if (!next_.empty() && next_.back().at.turn == menu_.turn()) {
        Next& n = next_.back();
        if (!n.at.shown && std::chrono::steady_clock::now() - n.since >= Apart<Then>::kSlow) show(n.at, "pick_late", "opt_cancel", [this, number = n.number] { std::erase_if(next_, [number](const Next& of) { return of.number == number; }); });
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
    std::erase_if(next_, [](const Next& n) { return n.can_stop; });
    look_at_.shown = change_at_.shown = false;
    for (Next& n : next_) n.at.shown = false;
}

}  // namespace desktop
