#include "display_mode.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <tuple>

#include "lossless.h"
#include "options.h"

namespace desktop::display_mode {
namespace {

struct Listed {
    std::unique_ptr<SDL_DisplayMode*, decltype(&SDL_free)> all;
    int count = 0;
    explicit Listed(SDL_DisplayID display) : all(nullptr, SDL_free) { all.reset(SDL_GetFullscreenDisplayModes(display, &count)); }
    SDL_DisplayMode** begin() const { return all.get(); }
    SDL_DisplayMode** end() const { return all.get() + (all ? count : 0); }
};

int pixels(int points, const SDL_DisplayMode& m) { return (int)std::lround(points * (m.pixel_density > 0 ? m.pixel_density : 1)); }
int64_t area(const SDL_DisplayMode& m) { return (int64_t)pixels(m.w, m) * pixels(m.h, m); }
bool shaped(const SDL_DisplayMode& m, float shape) { return std::fabs((float)m.w / (float)m.h / shape - 1) < 0.01f; }

}  // namespace

float rate(const SDL_DisplayMode* mode) { return mode && mode->refresh_rate > 0 ? mode->refresh_rate : 60; }

bool same(const SDL_DisplayMode* a, const SDL_DisplayMode* b) {
    if (!a || !b) return a == b;
    return a->displayID == b->displayID && a->w == b->w && a->h == b->h && a->pixel_density == b->pixel_density && a->refresh_rate == b->refresh_rate;
}

std::optional<SDL_DisplayMode> wanted(SDL_DisplayID display) {
    const int height = options::in_use("res_lines", 0);  // 0: as large as the display
    const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display);
    if (!options::in_use("match_display", 0) || height <= 0 || !desktop || desktop->w <= 0 || desktop->h <= 0) return {};
    const int width = height * 16 / 9;
    const float hz = rate(desktop);
    const int fps = lossless::fps();
    const float wanted = std::min((float)fps, std::round(hz));
    const auto uneven = [&](float hz) { return std::lround(hz) % fps != 0; };

    const Listed all(display);
    const auto best_of = [&](float shape) {
        std::optional<SDL_DisplayMode> best;
        // smallest first, then a rate that shows each picture equally long, then the one nearest to the desktop's
        std::tuple<int64_t, bool, float> best_rank;
        for (const SDL_DisplayMode* m : all) {
            if (!shaped(*m, shape) || pixels(m->w, *m) < width || pixels(m->h, *m) < height || area(*m) >= area(*desktop)) continue;
            if (std::round(rate(m)) < wanted || (fps == 180 && uneven(rate(m)))) continue;
            const std::tuple rank{area(*m), uneven(rate(m)), std::fabs(rate(m) - hz)};
            if (best && rank >= best_rank) continue;
            best = *m;
            best_rank = rank;
        }
        return best;
    };
    // graphics drivers may stretch another shape over the whole display; and a picture as wide or tall as the display needs the display's own
    const auto best = best_of((float)desktop->w / (float)desktop->h);
    return best || options::in_use("tv_aspect", 0) ? best : best_of(16 / 9.0f);
}

}  // namespace desktop::display_mode
