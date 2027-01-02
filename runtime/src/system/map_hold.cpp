// SPDX-License-Identifier: MPL-2.0
#include "map_hold.h"

#include <atomic>
#include <utility>

namespace map_hold {
namespace {

constexpr int kWishSteps = 60, kUnaskedSteps = 30;

std::atomic<bool> g_on{false}, g_open{false}, g_holds{false}, g_wish{false}, g_menu{false}, g_fresh{false};
bool g_refused = false;
int g_waited = 0, g_unasked = 0;
uint32_t g_kept = 0;

}  // namespace

void set_on(bool on) {
    g_on = on;
    if (!on) close();
}

bool on() { return g_on; }

void open() {
    if (g_on && !g_open) g_fresh = true, g_menu = false, g_wish = true;
}

void close() { g_open = g_wish = g_menu = false; }
bool is_open() { return g_open; }
void game_menu() {
    close();
    g_fresh = g_menu = true;
}

bool holds() { return g_open || g_holds; }

void state_loaded() {
    close();
    g_holds = false, g_refused = false, g_unasked = 0;
}

input::Remote read(input::Remote remote) {
    if (g_fresh.exchange(false)) g_waited = 0;
    if ((g_wish || menu_wanted()) && ++g_waited > kWishSteps) g_wish = g_menu = false, g_refused = true;
    if (holds() && ++g_unasked > kUnaskedSteps) g_open = g_holds = false;
    if (holds()) {
        g_kept = remote.buttons;
        remote = {};
    } else {
        g_kept &= remote.buttons;
        remote.buttons &= ~g_kept;
    }
    return remote;
}

bool wanted() { return g_wish; }
bool menu_wanted() { return g_menu && !holds(); }
void forget() { g_wish = g_menu = false; }

void opened() {
    if (g_wish.exchange(false)) g_open = g_holds = true;
    g_unasked = 0;
}

bool stays() {
    g_unasked = 0;
    return g_holds = g_open.load();
}

bool take_refused() { return std::exchange(g_refused, false); }

}  // namespace map_hold
