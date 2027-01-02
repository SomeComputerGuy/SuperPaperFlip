#include "overlay.h"

#include <SDL3/SDL.h>
#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../live.h"
#include "../system/captions.h"
#include "../ui/font.h"
#include "../ui/texts.h"
#include "../vk/between.h"
#include "../vk/lsfg.h"
#include "best_menu.h"
#include "controls.h"
#include "desktop.h"
#include "menu.h"
#include "once_hint.h"
#include "options.h"
#include "performance.h"
#include "sdl_painter.h"

namespace desktop::overlay {
namespace {

constexpr float kSize = 1 / 18.0f, kAt = 0.89f;  // speech bubbles are at the top
constexpr float kFigures = 1 / 40.0f, kFiguresAt = 0.01f;
constexpr Uint64 kFiguresEvery = 1000;
constexpr float kSoundSize = 1 / 26.0f, kSoundsEnd = 0.87f;
constexpr ui::Color kBack = 0xA0000000, kEdge = 0xFF000000;
constexpr Uint64 kSaid = 2000, kHint = 8000;
#ifdef __APPLE__
constexpr SDL_WindowFlags kGraphics = SDL_WINDOW_METAL;
#else
constexpr SDL_WindowFlags kGraphics = SDL_WINDOW_VULKAN;
#endif

class Bubble {
public:
    ~Bubble() { hide(); }
    void hide() {
        painter_.reset();
        if (renderer_) SDL_DestroyRenderer(renderer_);
        if (window_) SDL_DestroyWindow(window_);
        renderer_ = nullptr;
        window_ = nullptr;
        words_.clear();
    }
    bool pressed(const SDL_MouseButtonEvent& e) const {
        if (!window_) return false;
        const SDL_FPoint at{e.x, e.y};
        return e.windowID == SDL_GetWindowID(window_) || (e.windowID == SDL_GetWindowID(SDL_GetWindowParent(window_)) && SDL_PointInRectFloat(&at, &place_));
    }
    // Lines under each other, that big beside the window; `ends`: the note ends at that height, else it starts at `starts`.
    void show(SDL_Window* over, const std::string& words, float of_window = kSize, float ends = 0, float starts = kAt, ui::Face face = ui::kGame) {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(over, &w, &h);
        const float density = SDL_GetWindowPixelDensity(over);
        if (window_ && SDL_GetWindowFlags(window_) & SDL_WINDOW_HIDDEN) hide();
        if (w <= 0 || h <= 0 || density <= 0 || (words == words_ && w == w_ && h == h_)) return;
        std::vector<std::u32string> lines(1);
        for (const char32_t c : ui::wide(words)) c == U'\n' ? lines.emplace_back() : lines.back() += c;
        const auto widest = [&](float size) {
            float all = 0;
            for (const std::u32string& l : lines) all = std::max(all, ui::font(face, l).width(l, size));
            return all;
        };
        float size = (float)std::min(w, h) * of_window;
        size *= std::min(1.0f, (float)w * 0.97f / (widest(size) + size));
        const int wide = (int)std::ceil((widest(size) + size) / density), high = (int)std::ceil(size * (0.2f + 1.3f * (float)lines.size()) / density);
        const int x = (int)((float)w / density - (float)wide) / 2, y = (int)((float)h * (ends > 0 ? ends : starts) / density) - (ends > 0 ? high : 0);
        if (!window_) {
            window_ = SDL_CreatePopupWindow(over, x, y, wide, high, SDL_WINDOW_TOOLTIP | SDL_WINDOW_TRANSPARENT | SDL_WINDOW_HIGH_PIXEL_DENSITY | kGraphics);
            renderer_ = window_ ? windows::renderer(window_) : nullptr;
            if (renderer_) painter_ = std::make_unique<SdlPainter>(renderer_, true);
            else hide();
        } else {
            SDL_SetWindowSize(window_, wide, high);
            SDL_SetWindowPosition(window_, x, y);
            SDL_SyncWindow(window_);
        }
        place_ = {(float)x, (float)y, (float)wide, (float)high};
        words_ = words;
        w_ = w;
        h_ = h;
        if (!renderer_) return;
        int pw = 0, ph = 0;
        SDL_GetRenderOutputSize(renderer_, &pw, &ph);
        canvas_.begin((float)pw, (float)ph);
        canvas_.round({0, 0, (float)pw, (float)ph}, size * 0.375f, kBack);
        for (size_t i = 0; i < lines.size(); i++) {
            const ui::Font& font = ui::font(face, lines[i]);
            font.draw(canvas_, lines[i], ((float)pw - font.width(lines[i], size)) / 2, (float)ph / 2 + size * 1.3f * ((float)i - (float)lines.size() / 2) + (size * 1.3f - font.height(size)) / 2, size, ui::kWhite, kEdge);
        }
        painter_->paint(canvas_);
    }

private:
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    std::unique_ptr<SdlPainter> painter_;
    ui::Canvas canvas_;
    std::string words_;
    SDL_FRect place_{};  // in the game's window
    int w_ = 0, h_ = 0;
};

Bubble g_note, g_sounds, g_figures;
Uint64 g_figures_next = 0;
Uint64 g_until = 0;
std::string g_said;
OnceHint g_settings_hint(kHint);
bool g_offers = false, g_offer_seen = false;  // it stands; its line is the one shown

std::string fast_button() {
    for (const int f : {pad_map::kFast, pad_map::kFlipToo, pad_map::kFlip})
        if (const std::string name = controls::in_use(f); !name.empty()) return name;
    return "";
}

bool offer_stands(uint32_t news) {
    static bool before = false;
    const bool slow = news & live::kSlow;
    if (slow != std::exchange(before, slow)) g_offers = slow && options::in_use("slow_hint", 1);
    return g_offers;
}

std::string sounds() {
    std::string all;
    if (menu::is_open() || !options::number("sound_texts", 0)) return all;
    for (const captions::Caption& c : captions::now()) all += (all.empty() ? "" : "\n") + (c.side < 0 ? "« " : std::string()) + ui::text(c.text) + (c.side > 0 ? " »" : "");
    return all;
}

bool in_front() {
    const SDL_WindowFlags flags = SDL_GetWindowFlags(windows::game());
    return flags & SDL_WINDOW_INPUT_FOCUS && !(flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN));
}

bool left_alone() {
    static const bool above_all = !strcmp(SDL_GetCurrentVideoDriver(), "x11");
    const SDL_WindowFlags flags = SDL_GetWindowFlags(windows::game());
    return flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN) || (above_all && !(flags & SDL_WINDOW_INPUT_FOCUS));
}

}  // namespace

void tick() {
#ifdef _WIN32
    // Wine: Direct3D for a note and the game's Vulkan wait for each other for good
    static const bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    if (wine) return;
#endif
    if (left_alone()) {
        g_note.hide(), g_sounds.hide(), g_figures.hide();
        g_figures_next = 0;
        return;
    }
    if (const std::string words = sounds(); !words.empty()) g_sounds.show(windows::game(), words, kSoundSize, kSoundsEnd);
    else g_sounds.hide();
    if (!performance::shown()) g_figures.hide(), g_figures_next = 0;
    else if (const Uint64 now = SDL_GetTicks(); now >= g_figures_next) {
        g_figures_next = now + kFiguresEvery;
        if (const std::string line = performance::line(); line.empty()) g_figures.hide();
        else g_figures.show(windows::game(), line, kFigures, 0, kFiguresAt, ui::kPlain);
    }
    const bool says = !menu::is_open() && SDL_GetTicks() < g_until;
    bool hints = false;
    if (!options::number("options_hint", 0)) {
        hints = g_settings_hint.look(!menu::is_open() && !says && in_front(), SDL_GetTicks());
        if (g_settings_hint.seen()) options::set("options_hint", 1);
    }
    const uint32_t news = menu::is_open() ? 0 : live::news();
    static bool none_between = false;
    if (const bool none = menu::is_open() ? none_between : live::news() & live::kNoneBetween; none != std::exchange(none_between, none) && none) say(ui::text("fg_error", {ui::text(gfx::between::last_error())}));
    if (const std::string why = menu::is_open() ? "" : gfx::fg::tell_error(); !why.empty()) say(ui::text("fg_error", {ui::text(why)}));
    const bool used = options::number("fast_scene_used", 0);
    if (news & live::kSceneFast && !used) options::set("fast_scene_used", 1);
    g_offer_seen = false;
    if (says) g_note.show(windows::game(), g_said);
    else if (hints) g_note.show(windows::game(), ui::text("options_hint", {controls::settings_in_use()}));
    else if (news & live::kSceneFast) g_note.show(windows::game(), ui::text("fast_scene_on"));
    else if (const std::string button = news & live::kSceneHint && !used ? fast_button() : ""; !button.empty()) g_note.show(windows::game(), ui::text("fast_scene_hint", {button}));
    else if (offer_stands(news)) {
        g_offer_seen = true;
        g_note.show(windows::game(), ui::text("slow_hint", {controls::settings_in_use(), ui::text("opt_best")}));
    }
    else g_note.hide();
}

void hide() {
    g_note.hide();
    g_sounds.hide();
    g_figures.hide();
    g_figures_next = 0;
    performance::restart();
    g_until = 0;
    g_offers = g_offer_seen = false;
}

bool offers() { return g_offer_seen; }

bool event(const SDL_Event& e) {
    if (!g_offer_seen || e.type != SDL_EVENT_MOUSE_BUTTON_DOWN || e.button.button != SDL_BUTTON_LEFT || !g_note.pressed(e.button)) return false;
    best_menu::offer();
    return true;
}

void settings_opened() {
    if (g_settings_hint.shown()) g_settings_hint.done();
}

void say(const std::string& words) {
    g_said = words;
    g_until = SDL_GetTicks() + kSaid;
}

}  // namespace desktop::overlay
