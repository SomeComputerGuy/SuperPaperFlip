// SPDX-License-Identifier: MPL-2.0
#include "scenes.h"

#include <atomic>
#include <chrono>

#include "aside.h"
#include "machine.h"

namespace scenes {
namespace {

using Clock = std::chrono::steady_clock;
constexpr uint32_t kStandsStill = 0x35;      // of the player: how many scripts hold him
constexpr uint32_t kPlaying = 2, kChangesMap = 3;
constexpr int kAsked = 6;                    // fields that a question lasts after the game read the buttons for it
constexpr int kLasts = 30;                   // fields after which the button that turns means the scene
constexpr int kAgainAfter = 24, kAgain = 8;  // steps
constexpr uint32_t kHeldFor = 24, kPageSeen = 30, kPageGap = 6;  // steps: until the held button counts, that a page stands still at least, that lie between two pages
constexpr auto kHintAfter = std::chrono::seconds(2), kHintUntil = std::chrono::seconds(5);
constexpr uint32_t kText = input::kOne | input::kTwo;

Addresses g_at;
std::atomic<bool> g_hold{false}, g_talk_on{false}, g_stop{false}, g_title{false};
std::atomic<uint32_t> g_state{0};
bool g_offered = false, g_held = false, g_again = false;
int g_asked = 0, g_lasts = 0, g_held_steps = 0;
uint32_t g_steps = 0, g_rooms = 0, g_jump_held = 0, g_page_since = 0, g_page_last = 0;
bool g_changes = false;
Clock::time_point g_since;

bool runs() { return g_state.load(std::memory_order_relaxed) & kFast; }

// The name "title" for a room makes the game show its title once it has left the room and forgotten everything that was in it.
void leave_for_title(uint32_t now, uint32_t next) {
    if (now != kPlaying && now != kChangesMap) g_title = false;
    if (now != kPlaying || next != kPlaying || !g_title.exchange(false)) return;
    st32(g_at.next_map, g_at.title_name);
    st32(g_at.next_map + 4, 0);
    st32(g_at.now + 4, kChangesMap);
}

}  // namespace

void known_at(const Addresses& at) { g_at = at; }

input::Remote read(input::Remote r) {
    const bool turns = r.buttons & input::kA, down = r.fast || turns;
    if (!down) g_held = g_stop = false;
    else if (g_stop) g_held = false;
    else if (g_offered && (r.fast || g_lasts >= kLasts)) g_held = true;
    if (g_held) r.buttons &= ~input::kA;
    r.fast = false;
    g_steps++;
    const uint32_t button = r.buttons & kText;
    g_held_steps = button && button != kText ? g_held_steps + 1 : 0;
    g_jump_held = r.buttons & input::kTwo ? g_jump_held + 1 : 0;
    g_again = g_hold.load(std::memory_order_relaxed) && g_held_steps >= kAgainAfter && g_held_steps % kAgain == 0;
    return r;
}

void after_field() {
    if (!g_at.player) return;
    leave_for_title(ld32(g_at.now), ld32(g_at.now + 4));
    const uint32_t now = ld32(g_at.now), next = ld32(g_at.now + 4);
    if (const bool changes = now == kChangesMap; changes != g_changes) g_changes = changes, g_rooms += changes;
    const bool plays = now == kPlaying && next == kPlaying, between = !plays && (now == kPlaying || now == kChangesMap) && (next == kPlaying || next == kChangesMap);
    const bool scene = plays && (int8_t)ld8(g_at.player + kStandsStill) > 0;
    if (g_asked) g_asked--;
    g_offered = scene && !g_asked;
    g_lasts = g_offered ? g_lasts + 1 : 0;
    const bool fast = g_held && !g_stop && !g_asked && (scene || (runs() && between));
    const auto time = Clock::now();
    if (!g_offered || g_lasts == 1 || fast) g_since = time;
    const auto lasts = time - g_since;
    g_state = (fast ? kFast : 0) | (plays ? kInRoom : 0) | (g_offered && lasts > kHintAfter && lasts < kHintUntil ? kHint : 0);
}

uint32_t state() { return g_state.load(std::memory_order_relaxed); }
uint32_t rooms_entered() { return g_rooms; }
std::string name_at(uint32_t place) {
    std::string name;
    for (uint32_t i = 0; place && i < 31; i++) {
        const char c = (char)ld8(place + i);
        if (c <= ' ' || c > '~') break;
        name += c;
    }
    return name;
}
std::string next_room() { return ld32(g_at.now) == kChangesMap || ld32(g_at.now + 4) == kChangesMap ? name_at(ld32(g_at.next_map)) : ""; }
void to_title() { g_title = true; }
void stop() { g_stop = true, g_state = 0; }
void set_hold(bool on) { g_hold = on; }
void set_talk_on(bool on) { g_talk_on = on; }

// The player's own step reads the buttons that way, too, and is no question: there the call before was for the buttons that
// were let go, into r29.
void asks(Cpu* c) {
    constexpr uint32_t kKeepsLetGo = 0x7C7D1B78;
    if (console::aside::running()) return;
    if (!c->lr || ld32(c->lr - 12) == kKeepsLetGo) return;
    g_asked = kAsked;
}

// r3: the buttons that were pressed. One page in two steps, so that the game sees each press as a new one.
void turns_page(Cpu* c) {
    const bool both = (console::machine.remote.held & kText) == kText;
    if ((both || runs()) && !g_asked && g_steps & 1) c->r[3] |= kText;
}

// The same where a whole page waits for the player.
void leaves_page(Cpu* c) {
    turns_page(c);
    if (console::aside::running()) return;
    if (g_steps - g_page_last > kPageGap) g_page_since = g_steps;
    g_page_last = g_steps;
    if (!g_talk_on || g_asked || g_jump_held < kHeldFor || g_steps - g_page_since < kPageSeen) return;
    c->r[3] |= input::kTwo;
    g_page_since = g_steps;
}

// r3: the buttons; r0: 0 for the first Remote
void pressed(Cpu* c) {
    if (g_again && !g_asked && !c->r[0]) c->r[3] |= console::machine.remote.held & kText;
}

}  // namespace scenes
