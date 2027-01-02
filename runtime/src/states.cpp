// SPDX-License-Identifier: MPL-2.0
#include "states.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

#include "hardware.h"
#include "live.h"
#include "platform.h"
#include "runtime.h"
#include "state_names.h"
#include "system/ios.h"
#include "system/scenes.h"
#include "system/state.h"
#include "system/threads.h"
#include "system/state_file.h"
#include "vk/vk_window.h"

namespace states {
namespace {

using Clock = std::chrono::steady_clock;
constexpr int kTries = 30;               // to save, one at each retrace: the game may be in the middle of a picture
constexpr double kAgain = 15;            // seconds of play after an automatic state that could not be taken
constexpr int kMemoryLeft = 96;          // MB
constexpr auto kLeave = std::chrono::seconds(1);
constexpr auto kKeptLately = std::chrono::seconds(10);  // loading again at once does not replace the moment before

std::string g_folder;
std::atomic<uint64_t> g_game{0};
uint32_t g_room = 0;

std::mutex g_mutex;
std::condition_variable g_changed;
int g_save = 0;       // the slot that is wanted
bool g_quiet = false;  // the player has not asked for it: only success counts
int g_tries = 0;
Result g_unkept = Result::None;  // what came of the moment before
int g_loading = 0;                            // the slot that is read or waits to be loaded
bool g_reads = false;                         // its file is not read yet
uint64_t g_read = 0;                          // the number of that reading; an older one was given up
int g_keeping = 0;                            // the slot that is loaded when the moment before it is saved
std::unique_ptr<console::StateFile> g_ready;  // read and checked
bool g_hold = false, g_holds = false;
uint64_t g_order = 0;
uint64_t g_orders[kAllSlots + 1] = {};        // of the states in the slots, 0: none that can be loaded
Last g_last;

std::atomic<bool> g_writing{false};
std::atomic<int> g_minutes{0}, g_memory_left{-1};
double g_played = 0, g_due = 0;  // the game's thread: seconds of play since the last automatic state, and when the next one is due

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

std::string path_of(int slot, const char* kind) {
    const std::lock_guard lock(g_mutex);  // the menu may ask while the game is opened
    return g_folder + "/" + file_name(slot, kind);
}

// with g_mutex
void tell(Result result, int slot) { g_last = {result, slot, g_last.number + 1}; }

// The rooms of the levels are named by chapter and level: ta3_07 belongs to 3-3.
std::string place_of(const std::string& room) {
    constexpr std::string_view kChapters[] = {"he", "mi", "ta", "sp", "gn", "wa", "an", "ls"};
    if (room.size() < 4 || room[2] < '1' || room[2] > '4' || room[3] != '_') return "";
    for (size_t i = 0; i < std::size(kChapters); i++)
        if (room.starts_with(kChapters[i])) return std::to_string(i + 1) + "-" + room[2];
    return "";
}

std::string room_now() { return scenes::name_at(g_room); }

// the automatic slot to write next: an empty one, else the older one
int older_auto_slot() {
    const std::lock_guard lock(g_mutex);
    const uint64_t* first = g_orders + kSlots + 1;
    return (int)(std::min_element(first, first + kAutoSlots) - g_orders);
}

void write_out(int slot, bool quiet, uint64_t order, const std::function<bool()>& to_file) {
    const auto began = Clock::now();
    const bool written = to_file();
    LOG("[states] slot %d: %s after %.0f ms", slot, written ? "written" : "could not be written", ms_since(began));
    std::error_code e;
    if (written) std::filesystem::remove(path_of(slot, ".png"), e);  // of the state before, should the app end now
    // the picture is written beside it and only takes the place of the one before when the state has
    while (gfx::pictures_pending()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (written) std::filesystem::rename(path_of(slot, kNewPicture), path_of(slot, ".png"), e);
    if (!written || e) std::filesystem::remove(path_of(slot, kNewPicture), e);
    {
        const std::lock_guard lock(g_mutex);
        g_writing = false;
        if (written) g_orders[slot] = order;
        if (slot == kBeforeSlot) g_unkept = written ? Result::None : Result::UnkeptNotWritten;
        else if (!quiet || !written) tell(written ? Result::Saved : Result::NotWritten, slot);  // now, as the menu shows the picture then
        g_changed.notify_all();
    }
    live::look_again();
}

void take(Cpu* c, uint32_t function, int slot, bool quiet) {
    const auto began = Clock::now();
    const int left = g_memory_left;
    std::vector<uint8_t> state;
    std::string why;
    const bool room = left < 0 || left >= kMemoryLeft;
    if (!room) why = "only " + std::to_string(left) + " MB of memory are left";
    else if (!console::save_state(c, function, state, why)) {
        const std::lock_guard lock(g_mutex);
        if (g_save != slot || ++g_tries < kTries) return;  // at the next retrace again
    }
    std::function<bool()> to_file;
    const uint64_t order = g_order + 1;
    if (why.empty()) {
        live::save_picture(path_of(slot, kNewPicture));
        to_file = console::write_state_file(path_of(slot, ".state"), g_game, {(uint64_t)time(nullptr), room_now(), console::nand::saves_key(), order}, state);
        g_order = order;
        LOG("[states] slot %d: taken, the game stood still for %.0f ms", slot, ms_since(began));
    } else LOG("[states] slot %d: not taken: %s", slot, why.c_str());
    if (slot > kSlots && slot < kLastSlot) g_played = 0, g_due = to_file ? 0 : kAgain;
    {
        const std::lock_guard lock(g_mutex);
        if (g_save == slot) g_save = 0;
        g_tries = 0;
        if (to_file) g_writing = true;
        else if (slot == kBeforeSlot) g_unkept = room ? Result::UnkeptNotSaved : Result::UnkeptNoMemory;
        else if (!quiet) tell(room ? Result::NotSaved : Result::NoMemory, slot);
        g_changed.notify_all();
    }
    if (to_file) std::thread([slot, quiet, order, to_file = std::move(to_file)] {
        platform::set_thread_name("save state");
        write_out(slot, quiet, order, to_file);
    }).detach();
}

std::unique_ptr<console::StateFile> g_loaded;  // load_state() leaves by a jump: nothing that needs an end may be on the stack

void load_memory() {
    if (!g_loaded->load_memory()) fatal("a save state can't be read any more");
    g_loaded = nullptr;
}

// False: it cannot be loaded, and nothing has changed.
bool can_load() {
    std::string why;
    const bool good = g_loaded->unchanged() && console::state_fits(g_loaded->state(), why);
    const std::lock_guard lock(g_mutex);
    LOG("[states] slot %d: %s", g_loading, good ? "loaded" : why.empty() ? "its file has changed" : why.c_str());
    tell(good ? Result::Loaded : Result::NotLoaded, g_loading);
    g_loading = 0, g_hold = false;
    g_played = 0, g_due = 0;
    return good;
}

bool busy() {
    const std::lock_guard lock(g_mutex);
    return g_save || g_writing || g_loading || g_keeping;
}

void want(int slot, bool quiet) {
    {
        const std::lock_guard lock(g_mutex);
        if (g_loading) {
            if (!quiet) tell(Result::NotSaved, slot);
            return;
        }
        if (g_save && !g_quiet) {
            if (quiet) return;  // the player's own comes first
            tell(Result::NotSaved, g_save);
        }
        g_save = slot, g_quiet = quiet, g_tries = 0;
    }
    live::look_again();
}

}  // namespace

void open(const std::string& folder, uint64_t game, uint32_t room) {
    std::error_code e;
    std::filesystem::create_directories(folder, e);
    if (e) LOG("[states] cannot use the folder: %s", e.message().c_str());
    {
        const std::lock_guard lock(g_mutex);
        g_game = game, g_room = room;
        g_folder = folder;
    }
    for (int n = 1; n <= kAllSlots; n++) {
        std::filesystem::remove(path_of(n, kNewPicture), e);  // left from a session that broke off
        const Slot s = slot(n);
        const std::lock_guard lock(g_mutex);
        g_orders[n] = s.compatible ? s.order : 0;
        g_order = std::max(g_order, s.order);
    }
}

Slot slot(int slot) {
    Slot s;
    if (slot < 1 || slot > kAllSlots) return s;
    {
        const std::lock_guard lock(g_mutex);
        if (g_folder.empty()) return s;  // no game is open yet
    }
    const std::string path = path_of(slot, ".state");
    std::error_code e;
    s.used = std::filesystem::exists(path, e);
    console::StateInfo info;
    s.compatible = s.used && console::state_info(path, g_game, info) == console::StateFault::None;
    s.created = info.created, s.place = place_of(info.room), s.picture = path_of(slot, ".png");
    s.saves = info.saves, s.order = info.order;
    return s;
}

std::string why_not(const std::string& file) {
    console::StateInfo info;
    switch (console::state_info(file, g_game, info)) {
    case console::StateFault::None: return "";
    case console::StateFault::OtherApp: return "backup_states_other_app";
    case console::StateFault::OtherGame: return "backup_states_other_edition";
    default: return "backup_states_damaged";
    }
}

bool remove(int slot) {
    if (slot < 1 || slot > kAllSlots) return false;
    {
        const std::lock_guard lock(g_mutex);
        if (g_folder.empty() || g_save || g_writing || g_loading || g_keeping) return false;
        g_writing = true;  // nothing else touches the files meanwhile
    }
    std::error_code e, no_picture;
    std::filesystem::remove(path_of(slot, ".state"), e);
    const bool gone = !e;
    if (gone) std::filesystem::remove(path_of(slot, ".png"), no_picture);
    LOG("[states] slot %d: %s", slot, gone ? "deleted" : "could not be deleted");
    {
        const std::lock_guard lock(g_mutex);
        g_writing = false;
        if (gone) g_orders[slot] = 0;
        g_changed.notify_all();
    }
    live::look_again();
    return gone;
}

void save(int slot) {
    if ((slot >= 1 && slot <= kSlots) || slot == kQuickSlot) want(slot, false);
}

// The moment that load() leaves behind. Not None: it could not be saved.
static Result keep_moment() {
    static Clock::time_point last{};  // the player's shortcut: never two at a time (g_keeping)
    const Slot before = slot(kBeforeSlot);
    if (before.compatible && last != Clock::time_point{} && Clock::now() - last < kKeptLately) return Result::None;
    const auto wait = [] {
        std::unique_lock lock(g_mutex);
        g_changed.wait(lock, [] { return !g_save && !g_writing; });
    };
    wait();
    {
        const std::lock_guard lock(g_mutex);
        g_unkept = Result::UnkeptNotSaved;  // unless take() or write_out() says otherwise
    }
    want(kBeforeSlot, true);
    wait();
    {
        const std::lock_guard lock(g_mutex);
        if (g_unkept != Result::None) return g_unkept;
    }
    last = Clock::now();
    return Result::None;
}

void load(int slot, bool keep) {
    if (slot < 1 || slot > kAllSlots) return;
    keep &= slot == kQuickSlot;
    uint64_t mine = 0;
    {
        const std::lock_guard lock(g_mutex);
        if (g_loading || g_keeping) return;
        keep &= !g_hold;  // at the start nothing has been played yet, and the moment kept last time stays
        (keep ? g_keeping : g_loading) = slot;
        if (!keep) g_reads = true, mine = ++g_read;
    }
    std::thread([slot, keep, mine]() mutable {
        if (keep) {
            const Result kept = keep_moment();
            const std::lock_guard lock(g_mutex);
            g_keeping = 0;
            if (kept != Result::None) return tell(kept, slot);
            if (g_loading) return;
            g_loading = slot, g_reads = true, mine = ++g_read;
        }
        {
            std::unique_lock lock(g_mutex);  // it may be the slot that is saved
            g_changed.wait(lock, [&] { return mine != g_read || (!g_save && !g_writing); });
        }
        const auto began = Clock::now();
        std::string why;
        std::unique_ptr<console::StateFile> file = console::StateFile::open(path_of(slot, ".state"), g_game, why);
        LOG("[states] slot %d: %s after %.0f ms", slot, file ? "read" : why.c_str(), ms_since(began));
        {
            const std::lock_guard lock(g_mutex);
            if (mine != g_read) return;
            g_reads = false;
            if (!file) tell(Result::NotLoaded, slot), g_loading = 0, g_hold = false;
            g_ready = std::move(file);
        }
        live::look_again();
    }).detach();
}

Last last_result() {
    const std::lock_guard lock(g_mutex);
    return g_last;
}

void set_memory_left(int mb) { g_memory_left = mb; }
void set_auto(int minutes) { g_minutes = std::max(minutes, 0); }

bool working() {
    const std::lock_guard lock(g_mutex);
    return g_save || g_writing || gfx::pictures_pending() || live::saving();
}

void hold_start(bool on) {
    {
        const std::lock_guard lock(g_mutex);
        g_hold = on;
        if (!on && g_reads) {
            tell(Result::NotLoaded, g_loading);
            g_loading = 0, g_reads = false, g_read++;
            g_changed.notify_all();
        }
    }
    live::look_again();
}

bool reads() {
    const std::lock_guard lock(g_mutex);
    return g_reads;
}

bool waits_at_start() {
    const std::lock_guard lock(g_mutex);
    return g_hold && g_holds;
}

int newest() {
    const uint64_t saves = console::nand::saves_key();
    int best = 0;
    uint64_t order = 0;
    for (int n = 1; n < kBeforeSlot; n++)
        if (const Slot s = slot(n); s.compatible && s.saves == saves && (!best || s.order > order)) best = n, order = s.order;
    return best;
}

void save_on_leave() {
    {
        const std::lock_guard lock(g_mutex);
        if (g_hold || g_loading || g_keeping) return;
    }
    want(kLastSlot, true);
    std::unique_lock lock(g_mutex);
    if (g_changed.wait_for(lock, kLeave, [] { return !g_save; })) return;
    LOG("[states] leaving: the game has not come to a place for a state yet");
    if (live::disc_lost() && g_save == kLastSlot) g_save = 0, g_changed.notify_all();
}

void played(bool held) {
    static Clock::time_point last = Clock::now();
    const auto now = Clock::now();
    if (!held) g_played += std::min(std::chrono::duration<double>(now - last).count(), 0.25);
    last = now;
    const int minutes = g_minutes;
    if (!minutes) g_played = 0, g_due = 0;
    else if (g_played >= (g_due ? g_due : minutes * 60.0) && !busy()) want(older_auto_slot(), true);
}

bool wanted() {
    const std::lock_guard lock(g_mutex);
    return (g_save && !g_writing) || g_ready;
}

bool holds() {
    const std::lock_guard lock(g_mutex);
    return g_holds = g_hold;
}

void carry_out(Cpu* c, uint32_t function) {
    console::at_next_function(nullptr);
    hardware::flush_pipe(c);
    int slot = 0;
    bool quiet = false;
    {
        const std::lock_guard lock(g_mutex);
        if (!g_writing) slot = g_save, quiet = g_quiet;
        if (!slot) g_loaded = std::move(g_ready);
    }
    if (slot) take(c, function, slot, quiet);
    else if (g_loaded && can_load()) console::load_state(g_loaded->state(), load_memory);
    g_loaded = nullptr;
}

}  // namespace states
