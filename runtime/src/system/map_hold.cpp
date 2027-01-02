// SPDX-License-Identifier: MPL-2.0
#include "map_hold.h"

#include <mutex>
#include <utility>

namespace map_hold {
namespace {

constexpr int kWishSteps = 60, kUnaskedSteps = 30;

std::mutex g_mutex;
bool g_on = false, g_open = false, g_holds = false, g_wish = false, g_menu = false, g_refused = false, g_ate = false;
int g_waited = 0, g_unasked = 0;
uint32_t g_kept = 0;

bool held() { return g_open || g_holds; }
void end() { g_open = g_wish = g_menu = false; }

}  // namespace

void set_on(bool on) {
    const std::lock_guard lock(g_mutex);
    g_on = on;
    if (!on) end();
}

bool on() {
    const std::lock_guard lock(g_mutex);
    return g_on;
}

void open() {
    const std::lock_guard lock(g_mutex);
    if (g_on && !g_open) g_menu = false, g_wish = true, g_waited = 0;
}

void close() {
    const std::lock_guard lock(g_mutex);
    end();
}

bool is_open() {
    const std::lock_guard lock(g_mutex);
    return g_open;
}

void game_menu() {
    const std::lock_guard lock(g_mutex);
    end();
    g_menu = true, g_waited = 0;
}

bool holds() {
    const std::lock_guard lock(g_mutex);
    return held();
}

void state_loaded() {
    const std::lock_guard lock(g_mutex);
    end();
    g_holds = false, g_refused = false, g_unasked = 0;
}

input::Remote read(input::Remote remote) {
    const std::lock_guard lock(g_mutex);
    if ((g_wish || (g_menu && !held())) && ++g_waited > kWishSteps) g_wish = g_menu = false, g_refused = true;
    if (held() && ++g_unasked > kUnaskedSteps) g_open = g_holds = false;
    if (held()) {
        g_ate = true;
        remote = {};
    } else {
        g_kept = std::exchange(g_ate, false) ? remote.buttons : g_kept & remote.buttons;
        remote.buttons &= ~g_kept;
    }
    return remote;
}

bool wanted() {
    const std::lock_guard lock(g_mutex);
    return g_wish;
}

bool menu_wanted() {
    const std::lock_guard lock(g_mutex);
    return g_menu && !held();
}

void forget() {
    const std::lock_guard lock(g_mutex);
    g_wish = g_menu = false;
}

void opened() {
    const std::lock_guard lock(g_mutex);
    g_open = std::exchange(g_wish, false), g_holds = true;
    g_unasked = 0;
}

bool stays() {
    const std::lock_guard lock(g_mutex);
    g_unasked = 0;
    return g_holds = g_open;
}

bool take_refused() {
    const std::lock_guard lock(g_mutex);
    return std::exchange(g_refused, false);
}

}  // namespace map_hold
