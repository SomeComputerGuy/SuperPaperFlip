#include "overlay.h"

#include <SDL3/SDL.h>
#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <cmath>
#include <memory>

#include "../live.h"
#include "../ui/font.h"
#include "../ui/texts.h"
#include "controls.h"
#include "desktop.h"
#include "menu.h"
#include "once_hint.h"
#include "options.h"
#include "sdl_painter.h"

namespace desktop::overlay {
namespace {

constexpr float kSize = 1 / 18.0f, kAt = 0.89f;  // speech bubbles are at the top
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
    void show(SDL_Window* over, const std::string& words) {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(over, &w, &h);
        const float density = SDL_GetWindowPixelDensity(over);
        if (w <= 0 || h <= 0 || density <= 0 || (words == words_ && w == w_ && h == h_)) return;
        const std::u32string text = ui::wide(words);
        const ui::Font& font = ui::font(ui::kGame, text);
        float size = (float)std::min(w, h) * kSize;
        size *= std::min(1.0f, (float)w * 0.97f / (font.width(text, size) + size));
        const int wide = (int)std::ceil((font.width(text, size) + size) / density), high = (int)std::ceil(size * 1.5f / density);
        const int x = (int)((float)w / density - (float)wide) / 2, y = (int)((float)h * kAt / density);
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
        words_ = words;
        w_ = w;
        h_ = h;
        if (!renderer_) return;
        int pw = 0, ph = 0;
        SDL_GetRenderOutputSize(renderer_, &pw, &ph);
        canvas_.begin((float)pw, (float)ph);
        canvas_.round({0, 0, (float)pw, (float)ph}, (float)ph * 0.25f, kBack);
        font.draw(canvas_, text, ((float)pw - font.width(text, size)) / 2, ((float)ph - font.height(size)) / 2, size, ui::kWhite, kEdge, 0);
        painter_->paint(canvas_);
    }

private:
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    std::unique_ptr<SdlPainter> painter_;
    ui::Canvas canvas_;
    std::string words_;
    int w_ = 0, h_ = 0;
};

Bubble g_note;
Uint64 g_until = 0;
std::string g_said;
OnceHint g_settings_hint(kHint);

std::string fast_button() {
    for (const int f : {pad_map::kFast, pad_map::kFlipToo, pad_map::kFlip})
        if (const std::string name = controls::in_use(f); !name.empty()) return name;
    return "";
}

bool in_front() {
    const SDL_WindowFlags flags = SDL_GetWindowFlags(windows::game());
    return flags & SDL_WINDOW_INPUT_FOCUS && !(flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN));
}

}  // namespace

void tick() {
#ifdef _WIN32
    // Wine: Direct3D for a note and the game's Vulkan wait for each other for good
    static const bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    if (wine) return;
#endif
    const bool says = !menu::is_open() && SDL_GetTicks() < g_until;
    bool hints = false;
    if (!options::number("options_hint", 0)) {
        hints = g_settings_hint.look(!menu::is_open() && !says && in_front(), SDL_GetTicks());
        if (g_settings_hint.seen()) options::set("options_hint", 1);
    }
    const uint32_t news = menu::is_open() ? 0 : live::news();
    const bool used = options::number("fast_scene_used", 0);
    if (news & live::kSceneFast && !used) options::set("fast_scene_used", 1);
    if (says) g_note.show(windows::game(), g_said);
    else if (hints) g_note.show(windows::game(), ui::text("options_hint", {controls::settings_in_use()}));
    else if (news & live::kSceneFast) g_note.show(windows::game(), ui::text("fast_scene_on"));
    else if (const std::string button = news & live::kSceneHint && !used ? fast_button() : ""; !button.empty()) g_note.show(windows::game(), ui::text("fast_scene_hint", {button}));
    else g_note.hide();
}

void hide() {
    g_note.hide();
    g_until = 0;
}

void settings_opened() {
    if (g_settings_hint.shown()) g_settings_hint.done();
}

void say(const std::string& words) {
    g_said = words;
    g_until = SDL_GetTicks() + kSaid;
}

}  // namespace desktop::overlay
