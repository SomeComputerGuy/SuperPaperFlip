#include <SDL3/SDL.h>
#ifdef __APPLE__
#include <SDL3/SDL_metal.h>
#include <dlfcn.h>
#else
#include <SDL3/SDL_vulkan.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <future>
#include <utility>

#include "../live.h"
#include "../runtime.h"
#include "../vk/native_window.h"
#include "../vk/vk.h"
#include "../vk/vk_window.h"
#include "desktop.h"
#include "display_keeper.h"
#include "display_mode.h"
#include "lossless.h"
#include "options.h"

struct ANativeWindow {
    SDL_Window* sdl = nullptr;
#ifdef __APPLE__
    SDL_MetalView view = nullptr;
    std::atomic<bool> covered{false};
#endif
    std::atomic<int> width{0}, height{0};
};
int32_t ANativeWindow_getWidth(ANativeWindow* w) { return w->width; }
int32_t ANativeWindow_getHeight(ANativeWindow* w) { return w->height; }

namespace gfx::native_window {

static std::atomic<float> g_display_rate{60};
double display_rate() { return g_display_rate; }

#ifdef __APPLE__
const char* vulkan_library() {
    static const std::string file = [] {
        const char* base = SDL_GetBasePath();
        return std::string(base ? base : "") + "../Frameworks/libMoltenVK.dylib";
    }();
    return file.c_str();
}

std::vector<const char*> instance_extensions() { return {VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_METAL_SURFACE_EXTENSION_NAME}; }

VkResult create_surface(VkInstance instance, ANativeWindow* window, VkSurfaceKHR* surface) {
    VkMetalSurfaceCreateInfoEXT info{VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT};
    info.pLayer = SDL_Metal_GetLayer(window->view);
    return vkCreateMetalSurfaceEXT(instance, &info, nullptr, surface);
}

bool mailbox_never_tears() { return false; }
bool covered(ANativeWindow* window) { return window->covered; }
bool window_system_enlarges(ANativeWindow*) { return false; }
int64_t slept() { return (int64_t)(clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) - clock_gettime_nsec_np(CLOCK_UPTIME_RAW)); }
#else
const char* vulkan_library() {
#ifdef _WIN32
    return "vulkan-1.dll";
#else
    return "libvulkan.so.1";
#endif
}

std::vector<const char*> instance_extensions() {
    Uint32 n = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&n);
    if (!names) fatal("no Vulkan window: %s", SDL_GetError());
    return {names, names + n};
}

bool mailbox_never_tears() { return !strcmp(SDL_GetCurrentVideoDriver(), "wayland"); }
bool covered(ANativeWindow*) { return false; }
bool window_system_enlarges(ANativeWindow* window) { return SDL_GetPointerProperty(SDL_GetWindowProperties(window->sdl), SDL_PROP_WINDOW_WAYLAND_VIEWPORT_POINTER, nullptr); }  // SDL sets it to the size of the window
int64_t slept() { return 0; }

VkResult create_surface(VkInstance instance, ANativeWindow* window, VkSurfaceKHR* surface) {
    if (SDL_Vulkan_CreateSurface(window->sdl, instance, nullptr, surface)) return VK_SUCCESS;
    LOG("[window] no Vulkan surface: %s", SDL_GetError());
    return VK_ERROR_INITIALIZATION_FAILED;
}
#endif

VkExtent2D extent(ANativeWindow* window, const VkSurfaceCapabilitiesKHR& caps) {
    if (caps.currentExtent.width != UINT32_MAX) return caps.currentExtent;
    return {std::clamp((uint32_t)window->width.load(), caps.minImageExtent.width, caps.maxImageExtent.width),
            std::clamp((uint32_t)window->height.load(), caps.minImageExtent.height, caps.maxImageExtent.height)};
}

}  // namespace gfx::native_window

namespace desktop::windows {
namespace {

constexpr Uint64 kPointerRests = 3000, kDisplaySettles = 1000;

ANativeWindow g_game;
bool g_shown = false, g_lent = false;
Uint64 g_pointer_moved = 0;
Uint64 g_match_at = 0;  // when match_display() is due
Options g_place;

#ifdef __APPLE__
constexpr SDL_WindowFlags kGraphics = SDL_WINDOW_METAL;
#else
constexpr SDL_WindowFlags kGraphics = SDL_WINDOW_VULKAN;
#endif

SDL_WindowFlags flags() {
    const bool hidden = strcmp(SDL_GetCurrentVideoDriver(), "wayland") != 0;
    return kGraphics | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (hidden && !g_shown ? SDL_WINDOW_HIDDEN : 0);
}

void read_size(ANativeWindow& w) {
    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(w.sdl, &width, &height);
    w.width = width;
    w.height = height;
}

bool several_displays() {
    int n = 0;
    SDL_free(SDL_GetDisplays(&n));
    return n > 1;
}

bool on_x11() { return !strcmp(SDL_GetCurrentVideoDriver(), "x11"); }
void keep_display(const SDL_DisplayMode& mode) {
    if (on_x11()) display_keeper::start(mode.w, mode.h);
}

bool matched() { return g_game.sdl && fullscreen() && SDL_GetWindowFullscreenMode(g_game.sdl); }
const SDL_DisplayMode* desktop_behind() { return matched() ? SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(g_game.sdl)) : nullptr; }

void match_display() {
    g_match_at = 0;
    const std::optional<SDL_DisplayMode> mode = display_mode::wanted(SDL_GetDisplayForWindow(g_game.sdl));
    if (display_mode::same(SDL_GetWindowFullscreenMode(g_game.sdl), mode ? &*mode : nullptr)) return;
    if (mode) LOG("[window] full screen: %dx%d at %.2f Hz", mode->w, mode->h, mode->refresh_rate);
    else LOG("[window] full screen: the desktop's resolution");
    if (mode && fullscreen()) keep_display(*mode);
    if (!SDL_SetWindowFullscreenMode(g_game.sdl, mode ? &*mode : nullptr)) LOG("[window] not possible: %s", SDL_GetError());
    const SDL_DisplayMode* const now = SDL_GetWindowFullscreenMode(g_game.sdl);
    if (!now) display_keeper::stop();
    else if (mode && fullscreen() && !display_mode::same(now, &*mode)) keep_display(*now);
}

void full_screen(bool on) {
    SDL_Window* const w = g_game.sdl;
    if (on) {
        match_display();
        if (const SDL_DisplayMode* const mode = SDL_GetWindowFullscreenMode(w)) keep_display(*mode);
    }
    const bool switches_back = !on && matched() && on_x11();
    const bool done = SDL_SetWindowFullscreen(w, on);
    if (switches_back) {
        SDL_SyncWindow(w);
        display_keeper::stop();
        // window managers push the window into the smaller screen
        if (g_place.placed() && !g_place.maximized) SDL_SetWindowSize(w, g_place.width, g_place.height), SDL_SetWindowPosition(w, g_place.x, g_place.y);
    }
    if (done || !on || !SDL_GetWindowFullscreenMode(w)) return;
    LOG("[window] the display does not switch: %s", SDL_GetError());
    SDL_SetWindowFullscreenMode(w, nullptr);
    display_keeper::stop();
    SDL_SetWindowFullscreen(w, true);
}

Options::Now now_of(SDL_Window* window) {
    Options::Now now{SDL_GetWindowFlags(window), {}, SDL_GetTicks()};
    SDL_GetWindowPosition(window, &now.window.x, &now.window.y);
    SDL_GetWindowSize(window, &now.window.w, &now.window.h);
    return now;
}

void destroy(ANativeWindow& w) {
#ifdef __APPLE__
    if (w.view) SDL_Metal_DestroyView(w.view);
    w.view = nullptr;
#endif
    if (w.sdl) SDL_DestroyWindow(w.sdl);
    w.sdl = nullptr;
}

bool on_a_display(const SDL_Rect& window) {
    SDL_DisplayID* all = SDL_GetDisplays(nullptr);
    bool found = false;
    for (int i = 0; all && all[i] && !found; i++) {
        SDL_Rect display;
        found = SDL_GetDisplayBounds(all[i], &display) && SDL_HasRectIntersection(&window, &display);
    }
    SDL_free(all);
    return found;
}

bool create(ANativeWindow& w, const Options& o) {
    w.sdl = make(o, flags());
    if (!w.sdl) {
        LOG("[window] cannot open a window: %s", SDL_GetError());
        return false;
    }
#ifdef __APPLE__
    if (!(w.view = SDL_Metal_CreateView(w.sdl))) {
        LOG("[window] cannot draw in a window: %s", SDL_GetError());
        destroy(w);
        return false;
    }
#endif
    g_place.opened(now_of(w.sdl));
    // Wayland tells on which of several displays a window is once it is shown: then show() looks
    if (o.fullscreen && ((flags() & SDL_WINDOW_HIDDEN) || !several_displays())) full_screen(true);
    else if (o.fullscreen) SDL_SetWindowFullscreen(w.sdl, true);
    read_size(w);
    return true;
}

void resized() {
    read_size(g_game);
    keep_answering([] { gfx::set_window(&g_game); });
    live::look_again();
}

}  // namespace

void keep_answering(const std::function<void()>& change) {
    const auto done = std::async(std::launch::async, change);
    while (done.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) SDL_PumpEvents();
}

Graphics graphics(std::string& name) {
#ifdef __APPLE__
    void* library = dlopen(gfx::native_window::vulkan_library(), RTLD_NOW | RTLD_LOCAL);
    const auto proc = library ? (PFN_vkGetInstanceProcAddr)dlsym(library, "vkGetInstanceProcAddr") : nullptr;
    if (!proc) return Graphics::None;
#else
    if (!SDL_Vulkan_LoadLibrary(gfx::native_window::vulkan_library()) && !SDL_Vulkan_LoadLibrary(nullptr)) return Graphics::None;
    const auto proc = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
#endif
    const auto create = (PFN_vkCreateInstance)proc(nullptr, "vkCreateInstance");
    const std::vector<const char*> extensions = gfx::native_window::instance_extensions();
    const VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, nullptr, 0, nullptr, (uint32_t)extensions.size(), extensions.data()};
    VkInstance instance = VK_NULL_HANDLE;
    if (!create || create(&info, nullptr, &instance) != VK_SUCCESS) return Graphics::None;
    const auto devices = (PFN_vkEnumeratePhysicalDevices)proc(instance, "vkEnumeratePhysicalDevices");
    uint32_t n = 0;
    devices(instance, &n, nullptr);
    std::vector<VkPhysicalDevice> all(n);
    if (n) devices(instance, &n, all.data());
    all.resize(n);
    Graphics found = Graphics::None;
    for (VkPhysicalDevice d : all) {
        VkPhysicalDeviceProperties p{};
        ((PFN_vkGetPhysicalDeviceProperties)proc(instance, "vkGetPhysicalDeviceProperties"))(d, &p);
        if (p.apiVersion < VK_API_VERSION_1_1) continue;
        if (p.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU) found = Graphics::Card;
        else if (found == Graphics::None) {
            found = Graphics::Software;
            name = p.deviceName;
        }
    }
    ((PFN_vkDestroyInstance)proc(instance, "vkDestroyInstance"))(instance, nullptr);
    return found;
}

SDL_Window* make(const Options& o, SDL_WindowFlags flags) {
    const bool placed = o.placed() && on_a_display({o.x, o.y, o.width, o.height});
    const SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetStringProperty(p, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "SuperPaperFlip");
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_X_NUMBER, placed ? o.x : SDL_WINDOWPOS_CENTERED);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_Y_NUMBER, placed ? o.y : SDL_WINDOWPOS_CENTERED);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, o.width);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, o.height);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, (Sint64)(flags | (o.maximized ? SDL_WINDOW_MAXIMIZED : 0)));
    SDL_Window* const window = SDL_CreateWindowWithProperties(p);
    SDL_DestroyProperties(p);
    return window;
}

bool open(const Options& options) {
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    g_place = options;
    if (!create(g_game, options)) return false;
    gfx::set_window(&g_game);
    return true;
}

void show() {
    g_shown = true;
    SDL_ShowWindow(g_game.sdl);
    match_display_soon(kDisplaySettles);
    g_pointer_moved = SDL_GetTicks();
}

bool shown() { return g_shown; }

bool in_front() { return g_shown || (!(flags() & SDL_WINDOW_HIDDEN) && gfx::window_used()); }

bool fullscreen() { return SDL_GetWindowFlags(g_game.sdl) & SDL_WINDOW_FULLSCREEN; }

void set_fullscreen(bool on) {
    full_screen(on);
    options::set("fullscreen", on);
}

void match_display_soon(Uint64 ms) { g_match_at = SDL_GetTicks() + ms; }

// Windows and X11 minimise a window that switched the display once another one is used.
void keep_shown(bool on) { SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, on ? "0" : "auto"); }

void Options::follow(SDL_Window* window) {
    const Now now = now_of(window);
    if (!(now.flags & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED))) {
        // SDL on X11 forgets it when a window is shown for the first time in full screen on another display
        if (now.flags & SDL_WINDOW_FULLSCREEN) {
            if (!std::exchange(told_, true) && maximized && on_x11()) SDL_MaximizeWindow(window);
        } else told_ = false;
    }
    follow(now);
}

Options Options::of(SDL_Window* window) const {
    SDL_Rect display;
    const SDL_DisplayID id = SDL_GetDisplayForWindow(window);
    const bool known = SDL_GetDisplayBounds(id, &display);
    // not the size that the display has for the game
    if (const SDL_DisplayMode* own = SDL_GetDesktopDisplayMode(id)) display.w = own->w, display.h = own->h;
    return of(now_of(window), known ? &display : nullptr);
}

Options place() { return g_place.of(g_game.sdl); }

bool other_shape() {
    const SDL_DisplayMode* own = desktop_behind();
    const int w = own ? own->w : g_game.width.load(), h = own ? own->h : g_game.height.load();
    return std::abs(w * 9 - h * 16) > h * 16 / 100;
}

SDL_Window* lend() {
    g_lent = true;
    SDL_ShowCursor();
    return g_game.sdl;
}

void take_back() {
    g_lent = false;
    g_pointer_moved = SDL_GetTicks();
}

void tell_display() {
    const SDL_DisplayMode* own = desktop_behind();
    live::set_display(own ? (int)std::lround(own->w * own->pixel_density) : 0, own ? (int)std::lround(own->h * own->pixel_density) : 0);
}

float refresh_rate() {
    static const char* const test = getenv("SUPERPAPERFLIP_DISPLAY_HZ");  // for tests with a window system that has no display
    if (test) return (float)atof(test);
    return display_mode::rate(SDL_GetCurrentDisplayMode(g_game.sdl ? SDL_GetDisplayForWindow(g_game.sdl) : SDL_GetPrimaryDisplay()));
}

float own_rate() {
    const SDL_DisplayMode* own = desktop_behind();
    return own ? display_mode::rate(own) : refresh_rate();
}

SDL_Window* game() { return g_game.sdl; }

SDL_Renderer* renderer(SDL_Window* window) {
    const SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetPointerProperty(p, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
    if (gfx::native_window::mailbox_never_tears()) SDL_SetPointerProperty(p, SDL_PROP_RENDERER_CREATE_VULKAN_INSTANCE_POINTER, gfx::R.instance);
    SDL_Renderer* r = SDL_CreateRendererWithProperties(p);
    SDL_DestroyProperties(p);
    return r;
}

void look_for_cover() {
#ifdef __APPLE__
    const bool covered = SDL_GetWindowFlags(g_game.sdl) & (SDL_WINDOW_OCCLUDED | SDL_WINDOW_MINIMIZED);
    if (g_game.covered.exchange(covered) != covered) LOG("[window] %s", covered ? "covered: the game goes on without it" : "seen again");
#endif
}

void close() {
    keep_answering([] { gfx::set_window(nullptr); });
    destroy(g_game);
}

bool event(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: return false;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        if (SDL_GetWindowFromID(e.window.windowID) == g_game.sdl) resized();
        return true;
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
        if (SDL_GetWindowFromID(e.window.windowID) == g_game.sdl) match_display_soon(kDisplaySettles);
        return true;
#ifdef __APPLE__
    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
        if (SDL_GetWindowFromID(e.window.windowID) == g_game.sdl) options::set("fullscreen", e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN);
        return true;
#endif
    case SDL_EVENT_MOUSE_MOTION:
        g_pointer_moved = SDL_GetTicks();
        SDL_ShowCursor();
        return true;
    case SDL_EVENT_KEY_DOWN:
        if (!e.key.repeat && (e.key.scancode == SDL_SCANCODE_F11 || (e.key.scancode == SDL_SCANCODE_RETURN && (e.key.mod & SDL_KMOD_ALT)))) set_fullscreen(!fullscreen());
        return true;
    default: return true;
    }
}

void tick() {
    if (const float hz = refresh_rate(); gfx::native_window::g_display_rate.exchange(hz) != hz) {
        LOG("[window] the display shows %.2f pictures a second", hz);
        lossless::apply();
    }
    if (g_game.sdl) g_place.follow(g_game.sdl);
    if (g_match_at && SDL_GetTicks() >= g_match_at && g_game.sdl) match_display();
    if (g_shown && !g_lent && SDL_GetTicks() - g_pointer_moved >= kPointerRests) SDL_HideCursor();
}

}  // namespace desktop::windows
