#include "frame.h"

#include <sstream>

namespace desktop::windows {
namespace {

constexpr Uint64 kSettles = 250;
constexpr SDL_WindowFlags kNotNormal = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED;

bool same(const SDL_Rect& a, const SDL_Rect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }

}  // namespace

// One that is shown in full screen at once is never seen as a normal one.
void Options::opened(const Now& now) {
    if (!(now.flags & kNotNormal)) x = now.window.x, y = now.window.y, width = now.window.w, height = now.window.h;
}

// An animation or a change of state shows sizes in between: only one that lasts is the player's.
void Options::follow(const Now& now) {
    if (now.flags & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) return;
    fullscreen = now.flags & SDL_WINDOW_FULLSCREEN;
    if (fullscreen || (now.flags & SDL_WINDOW_MAXIMIZED)) {
        if (!fullscreen) maximized = true;
        seen_ = {};
        return;
    }
    if (!same(now.window, seen_)) {
        seen_ = now.window;
        since_ = now.ms;
    } else if (now.ms - since_ >= kSettles) {
        x = seen_.x, y = seen_.y, width = seen_.w, height = seen_.h;
        maximized = false;
    }
}

Options Options::of(const Now& now, const SDL_Rect* display) const {
    Options o = *this;
    o.told_ = false;  // not the next window
    if (now.flags & SDL_WINDOW_HIDDEN) return o;
    o.follow(now);
    if (!(now.flags & kNotNormal)) {
        o.x = now.window.x, o.y = now.window.y, o.width = now.window.w, o.height = now.window.h;
        o.maximized = false;
        return o;
    }
    const int middle_x = o.x + o.width / 2, middle_y = o.y + o.height / 2;
    if (display && !(o.placed() && middle_x >= display->x && middle_x < display->x + display->w && middle_y >= display->y && middle_y < display->y + display->h)) {
        o.x = display->x + (display->w - o.width) / 2;
        o.y = display->y + (display->h - o.height) / 2;
    }
    return o;
}

std::string Options::text() const {
    std::string all;
    for (const int n : {width, height, x, y, (int)maximized, (int)fullscreen, (int)handed_over}) all += std::to_string(n) + " ";
    return all;
}

bool Options::take(const char* text) {
    std::istringstream in(text);
    Options o;
    in >> o.width >> o.height >> o.x >> o.y >> o.maximized >> o.fullscreen >> o.handed_over;
    if (!in || o.width <= 0 || o.height <= 0) return false;
    *this = o;
    return true;
}

}  // namespace desktop::windows
