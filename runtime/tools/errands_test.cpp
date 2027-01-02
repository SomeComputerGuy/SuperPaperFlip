// What the options read and change in folders on a drive that does not answer. Part of menu_test
#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

#include "desktop/errands.h"

using namespace desktop;
using namespace std::chrono_literals;
using Check = void (*)(bool ok, const char* what);

namespace {

// Stands for the menu: what it shows, and what the player does
struct Player {
    unsigned turn = 0;
    bool open = true;
    std::string dialog;
    Errands::Then button, later;

    Errands::Menu menu() {
        return {.turn = [this] { return turn; }, .open = [this] { return open; }, .asking = [this] { return !dialog.empty(); },
                .wait = [this](const char* status, const char*, Errands::Then pressed) { ask(status), button = std::move(pressed); },
                .dismiss = [this] { dialog.clear(), turn++; },
                .say = [this](Errands::Then then) { open && dialog.empty() ? then() : void(later = std::move(then)); }};
    }
    void ask(const std::string& words) { dialog = words, turn++; }
    void press() {
        dialog.clear(), turn++;
        if (button) button();
    }
};

struct Drive {
    std::atomic<bool> asleep{true};
    std::atomic<int> asked{0}, answered{0};
    void answer() {
        asked++;
        while (asleep) std::this_thread::sleep_for(1ms);
        answered++;
    }
};

template <class F> bool until(Errands& e, F done, std::chrono::milliseconds limit = 5s) {
    for (const auto end = std::chrono::steady_clock::now() + limit; std::chrono::steady_clock::now() < end; std::this_thread::sleep_for(1ms)) {
        e.tick();
        if (done()) return true;
    }
    return false;
}

}  // namespace

void errands(Check check) {
    const auto sleeping = [] { return std::make_shared<Drive>(); };
    std::string page;
    const auto shows = [&page](const std::string& name, const std::shared_ptr<Drive>& drive = nullptr) -> Errands::Read {
        return [&page, name, drive] {
            if (drive) drive->answer();
            return [&page, name] { page = name; };
        };
    };
    {
        Player player;
        Errands e(player.menu());
        e.look(shows("saves"));
        check(page.empty() && until(e, [&] { return page == "saves"; }) && player.turn == 0, "a page opens when its files are read, without a dialog in between");
    }
    {
        Player player;
        Errands e(player.menu());
        const auto drive = sleeping(), other = sleeping();
        page.clear();
        e.look(shows("late", drive));
        check(!until(e, [&] { return !player.dialog.empty(); }, 200ms) && until(e, [&] { return player.dialog == "files_reading"; }), "a drive that is asleep: after a while the player is told");
        player.press();
        e.look(shows("another"));
        check(until(e, [&] { return page == "another"; }), "he can leave it, and what he opens then does not wait for it");
        drive->asleep = false;
        check(until(e, [&] { return drive->answered == 1; }) && !until(e, [&] { return page != "another"; }, 50ms), "an answer that comes late is dropped");

        e.look(shows("left", other));
        e.tick();
        player.turn++;
        e.tick();
        other->asleep = false;
        check(until(e, [&] { return other->answered == 1; }) && !until(e, [&] { return page != "another"; }, 50ms), "also when he has gone to another page");

        const auto woken = sleeping();
        e.look(shows("woken", woken));
        until(e, [&] { return !player.dialog.empty(); });
        woken->asleep = false;
        check(until(e, [&] { return page == "woken"; }) && player.dialog.empty(), "one that wakes up while he waits opens the page, and the dialog goes");
    }
    {
        Player player;
        Errands e(player.menu());
        const auto drive = sleeping();
        int told = 0, runs = 0, most = 0, second = 0;
        std::atomic<int> now{0};
        const auto change = [&](const std::shared_ptr<Drive>& on, int& count) -> Errands::Change {
            return [&, on] {
                const int at = ++now;
                if (on) on->answer();
                now--;
                return Errands::Outcome{[&, at] { runs++, most = std::max(most, at); }, on ? [&] { count++; } : Errands::Then()};
            };
        };
        e.work("deleting", change(drive, told));
        check(until(e, [&] { return player.dialog == "deleting"; }), "a change that takes long is shown");
        player.press();
        check(!until(e, [&] { return !player.dialog.empty(); }, 500ms) && e.working(), "the player can leave it, and it goes on");
        e.work("second", change(nullptr, second));
        page.clear();
        e.look(shows("meanwhile"));
        check(until(e, [&] { return page == "meanwhile"; }), "pages open meanwhile");
        check(until(e, [&] { return player.dialog == "pick_late"; }) && runs == 0, "another change waits for its end");
        player.press();
        drive->asleep = false;
        check(until(e, [&] { return told == 1; }) && runs == 1 && !until(e, [&] { return runs != 1; }, 50ms), "one that the player gave up does not run, and he is told what came of the first");

        const auto again = sleeping();
        const auto quiet = [&]() -> Errands::Outcome {
            const int at = ++now;
            again->answer();
            now--;
            return {[&, at] { runs++, most = std::max(most, at); }, nullptr};
        };
        e.work("first", quiet), e.work("second", quiet);
        until(e, [&] { return player.dialog == "pick_late"; });
        again->asleep = false;
        check(until(e, [&] { return runs == 3; }) && most == 1 && player.dialog.empty() && again->asked == 2, "two changes never run at the same time");
    }
    {
        Player player;
        Errands e(player.menu());
        const auto drive = sleeping();
        std::string done;
        std::atomic<int> at_once{0}, most{0};
        const auto change = [&](const char* name) {
            return [&, name]() -> Errands::Outcome {
                most = std::max(most.load(), ++at_once);
                std::this_thread::sleep_for(20ms);
                at_once--;
                return {[&, name] { done += name; }, nullptr};
            };
        };
        e.work("first", [&, drive]() -> Errands::Outcome {
            drive->answer();
            return {nullptr, [&] { e.work("its own", change("1")); }};
        });
        e.work("second", change("2"));
        drive->asleep = false;
        check(until(e, [&] { return done.size() == 2; }) && done == "12" && most == 1, "a change that begins another one does not lose it to what waits");
    }
    for (const bool restarts : {false, true}) {
        Player player;
        Errands e(player.menu());
        const auto drive = sleeping();
        std::string done;
        e.work("backup", [&, drive, restarts]() -> Errands::Outcome {
            drive->answer();
            return {nullptr, [&] { player.ask("written"); }, restarts};
        });
        e.work("one", [&]() -> Errands::Outcome { return {[&] { done += "1"; }, nullptr}; });
        player.turn++;
        e.work("two", [&]() -> Errands::Outcome { return {[&] { done += "2"; }, nullptr}; });
        player.turn++;
        drive->asleep = false;
        if (restarts) check(until(e, [&] { return player.dialog == "written"; }) && !until(e, [&] { return !done.empty(); }, 50ms), "nothing begins before a restart");
        else check(until(e, [&] { return done == "12"; }) && player.dialog == "written", "what waits is done in its order, also after a message and on another page");
    }
    {
        Player player;
        Errands e(player.menu());
        const auto drive = sleeping();
        std::string done;
        e.work("backup", [&, drive]() -> Errands::Outcome { return drive->answer(), Errands::Outcome{}; });
        e.work("restarting", [&]() -> Errands::Outcome { return {[&] { done += "r"; }, nullptr}; }, true);
        e.work("deleting", [&]() -> Errands::Outcome { return {[&] { done += "d"; }, nullptr}; });
        e.leave();
        player.open = false;
        drive->asleep = false;
        check(until(e, [&] { return !done.empty(); }) && !until(e, [&] { return done != "d"; }, 50ms), "after the menu is closed only what needs no restart is still done");
    }
    {
        Player player;
        Errands e(player.menu());
        const auto drive = sleeping();
        bool restored = false;
        e.work("restoring", [&, drive]() -> Errands::Outcome {
            drive->answer();
            if (e.stopped()) return {};
            return {nullptr, [&] { restored = true; }};
        }, true);
        until(e, [&] { return !player.dialog.empty(); });
        player.press();
        drive->asleep = false;
        check(until(e, [&] { return !e.working(); }) && !until(e, [&] { return restored; }, 50ms), "one that can be stopped changes nothing then");

        const auto last = sleeping();
        e.work("writing", [&, last]() -> Errands::Outcome {
            last->answer();
            return {nullptr, [&] { player.ask("written"); }};
        });
        e.leave();
        player.open = false;
        last->asleep = false;
        check(until(e, [&] { return (bool)player.later; }) && player.dialog.empty(), "after the menu is closed the end of a change is told as soon as it can be");
    }
}
