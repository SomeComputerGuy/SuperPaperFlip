// SPDX-License-Identifier: MPL-2.0
#include "map_view.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <utility>

#include "../hud/state.h"
#include "../live.h"
#include "../map_page.h"
#include "../system/map_hold.h"
#include "../ui/texts.h"
#include "../vk/vk_window.h"
#include "controls.h"
#include "desktop.h"
#include "menu.h"
#include "menu_audio.h"
#include "menu_painter.h"
#include "options.h"
#include "piece_painter.h"

namespace desktop::map_view {
namespace {

constexpr Uint64 kFrame = 16;
constexpr float kLongest = 0.1f, kGround = 0.9f;

std::shared_ptr<disc::Partition> g_disc;
art::Larger g_larger;
std::unique_ptr<hud::LevelPage> g_page;
map_page::Over g_over;
MenuPainter g_painter(true);
PiecePainter g_pieces;
Uint64 g_drawn = 0;
bool g_open = false, g_shown = false, g_mouse = false;
std::unordered_map<SDL_FingerID, SDL_FPoint> g_fingers;

hud::Choices choices() { return {std::clamp(options::number("page_spoilers", 0), 0, hud::kSpoilers - 1), (uint32_t)options::number("page_filters", 0), options::number("page_boss_hp", 0) != 0}; }

void carry(const hud::Order& order) {
    static constexpr ui::Sound kSounds[] = {ui::Sound::Cursor, ui::Sound::Cursor, ui::Sound::Decide, ui::Sound::Cancel};
    if (order.sound != hud::Order::Silent) menu_audio::play(kSounds[order.sound]);
    map_page::carry_out(order);
    if (order.what == hud::Order::Filters) options::set("page_filters", order.value);
    if (order.what == hud::Order::OwnMenu) menu::open();
}

void hide() {
    if (std::exchange(g_shown, false)) g_painter.show(nullptr);
}

void turn(bool on) {
    if (std::exchange(g_open, on) == on) return;
    g_mouse = false, g_fingers.clear();
    controls::on_map(on);
    hud::watch(on);
    g_page->hand(on, controls::marks());
    if (!on && !g_page->there()) g_page = nullptr;
}

void fingers(hud::Finger what) {
    float x = 0, y = 0, apart = 0;
    const float n = (float)g_fingers.size();
    for (const auto& [id, p] : g_fingers) x += p.x / n, y += p.y / n;
    for (const auto& [id, p] : g_fingers) apart += std::hypot(p.x - x, p.y - y) / n;
    carry(g_page->touch(what, x, y, (int)n, apart));
}

void draw(float seconds) {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(windows::game(), &w, &h);
    if (w <= 0 || h <= 0) return;
    auto canvas = std::make_shared<ui::Canvas>();
    canvas->begin((float)w, (float)h);
    canvas->fill({0, 0, (float)w, (float)h}, (ui::Color)std::lround(255 * kGround * g_over.ground()) << 24);
    if (g_page) {
        const auto text = [](const hud::Piece& p) {
            if (p.kind != hud::Piece::Words) return g_page->text(p.which);
            const std::string one = word((hud::Word)(p.which & 255));
            return p.which >> 8 ? ui::text("page_switched", {one, word((hud::Word)(p.which >> 8))}) : one;
        };
        g_pieces.paint(*canvas, g_over.show(*g_page, (float)w, (float)h, seconds), text, g_over.page());
    }
    g_shown = true;
    g_painter.show(std::move(canvas));
}

}  // namespace

void prepare(std::shared_ptr<disc::Partition> disc, art::Larger larger) { g_disc = std::move(disc), g_larger = std::move(larger); }

void open() {
    if (g_page) map_hold::open();
}

void press() {
    if (map_hold::is_open()) menu_audio::play(ui::Sound::Cancel), map_hold::close();
    else if (!menu::is_open()) open();
}

void choose() {
    if (g_page) g_page->choose(choices());
}

bool event(const SDL_Event& e) {
    if (!g_open || !g_page || menu::is_open()) return false;
    if (e.type >= SDL_EVENT_FINGER_DOWN && e.type <= SDL_EVENT_FINGER_CANCELED && SDL_GetTouchDeviceType(e.tfinger.touchID) != SDL_TOUCH_DEVICE_DIRECT) return false;
    SDL_Window* const window = windows::game();
    const float density = SDL_GetWindowPixelDensity(window);
    const auto finger = [&] {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window, &w, &h);
        return SDL_FPoint{e.tfinger.x * (float)w, e.tfinger.y * (float)h};
    };
    switch (e.type) {
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (e.button.button != SDL_BUTTON_LEFT) return false;
            if (e.button.which == SDL_TOUCH_MOUSEID) return true;
            g_mouse = true;
            carry(g_page->touch(hud::Finger::Down, e.button.x * density, e.button.y * density));
            return true;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (e.button.button != SDL_BUTTON_LEFT || !std::exchange(g_mouse, false)) return false;
            carry(g_page->touch(hud::Finger::Up, e.button.x * density, e.button.y * density));
            return true;
        case SDL_EVENT_MOUSE_MOTION:
            if (g_mouse) carry(g_page->touch(hud::Finger::Moves, e.motion.x * density, e.motion.y * density));
            return false;
        case SDL_EVENT_MOUSE_WHEEL:
            g_page->wheel(e.wheel.y * (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f), e.wheel.mouse_x * density, e.wheel.mouse_y * density);
            return true;
        case SDL_EVENT_FINGER_DOWN: {
            const bool first = g_fingers.empty();
            g_fingers[e.tfinger.fingerID] = finger();
            fingers(first ? hud::Finger::Down : hud::Finger::Moves);
            return true;
        }
        case SDL_EVENT_FINGER_MOTION:
            if (const auto at = g_fingers.find(e.tfinger.fingerID); at != g_fingers.end()) at->second = finger(), fingers(hud::Finger::Moves);
            return true;
        case SDL_EVENT_FINGER_UP: case SDL_EVENT_FINGER_CANCELED: {
            if (!g_fingers.contains(e.tfinger.fingerID)) return true;
            if (g_fingers.size() == 1) fingers(e.type == SDL_EVENT_FINGER_UP ? hud::Finger::Up : hud::Finger::Lost), g_fingers.clear();
            else g_fingers.erase(e.tfinger.fingerID), fingers(hud::Finger::Moves);
            return true;
        }
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            if (g_mouse || !g_fingers.empty()) g_mouse = false, g_fingers.clear(), g_page->touch(hud::Finger::Lost, 0, 0);
            return false;
        default: return false;
    }
}

void tick() {
    if (menu::is_open()) map_hold::close();
    if (!g_page && map_hold::on() && g_disc && hud::connected() && gfx::game_shown()) g_page = map_page::make(g_disc, g_larger, choices());
    if (!g_page) return hide();
    turn(map_hold::is_open());
    if (menu::is_open() || !map_hold::on()) {
        g_over = {};
        if (!menu::is_open()) hide();
        g_shown = false;
        if (!map_hold::on()) g_page = nullptr;
        return;
    }
    const Uint64 now = SDL_GetTicks();
    if ((!g_open && !g_shown) || now - g_drawn < kFrame || !g_painter.taken()) return;
    const float seconds = std::min((float)(now - std::exchange(g_drawn, now)) / 1000, kLongest);
    std::shared_ptr<const hud::Live> live;
    const hud::State state = g_open ? hud::shown(live::drawn(), &live) : hud::State{};
    if (!g_over.step(g_open, g_page && g_page->there(), state, std::move(live), seconds)) return hide();
    if (g_open) g_page->hand(true, controls::marks()), carry(g_page->steer(controls::hands(), seconds));
    if (menu::is_open()) return;
    draw(seconds);
}

int patience(int otherwise) {
    const Uint64 since = SDL_GetTicks() - g_drawn;
    return !g_open && !g_shown ? otherwise : since < kFrame ? std::min(otherwise, (int)(kFrame - since)) : std::min(otherwise, 2);
}

void close() {
    map_hold::close();
    if (g_page) turn(false);
    hide();
    g_page = nullptr;
}

}  // namespace desktop::map_view
