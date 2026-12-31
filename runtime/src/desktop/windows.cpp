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

#include "../runtime.h"
#include "../vk/native_window.h"
#include "../vk/vk.h"
#include "../vk/vk_window.h"
#include "desktop.h"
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

constexpr Uint64 kPointerRests = 3000;

ANativeWindow g_game;
bool g_shown = false, g_lent = false;
Uint64 g_pointer_moved = 0;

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

void destroy(ANativeWindow& w) {
#ifdef __APPLE__
    if (w.view) SDL_Metal_DestroyView(w.view);
    w.view = nullptr;
#endif
    if (w.sdl) SDL_DestroyWindow(w.sdl);
    w.sdl = nullptr;
}

bool create(ANativeWindow& w, const char* title, const Options& o) {
    w.sdl = SDL_CreateWindow(title, o.width, o.height, flags());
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
    if (o.x != SDL_WINDOWPOS_CENTERED) SDL_SetWindowPosition(w.sdl, o.x, o.y);
    if (o.fullscreen) SDL_SetWindowFullscreen(w.sdl, true);
    read_size(w);
    return true;
}

void resized() {
    read_size(g_game);
    keep_answering([] { gfx::set_window(&g_game); });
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
        if (p.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU) found = Graphics::Card;
        else if (found == Graphics::None) {
            found = Graphics::Software;
            name = p.deviceName;
        }
    }
    ((PFN_vkDestroyInstance)proc(instance, "vkDestroyInstance"))(instance, nullptr);
    return found;
}

bool open(const Options& options) {
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    if (!create(g_game, "SuperPaperFlip", options)) return false;
    gfx::set_window(&g_game);
    return true;
}

void show() {
    g_shown = true;
    SDL_ShowWindow(g_game.sdl);
    g_pointer_moved = SDL_GetTicks();
}

bool shown() { return g_shown; }

bool fullscreen() { return SDL_GetWindowFlags(g_game.sdl) & SDL_WINDOW_FULLSCREEN; }

void set_fullscreen(bool on) {
    SDL_SetWindowFullscreen(g_game.sdl, on);
    options::set("fullscreen", on);
}

Options place() {
    Options o;
    o.fullscreen = fullscreen();
    if (o.fullscreen) return o;
    SDL_GetWindowSize(g_game.sdl, &o.width, &o.height);
    SDL_GetWindowPosition(g_game.sdl, &o.x, &o.y);
    return o;
}

int picture_lines() {
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_game.sdl));
    if (!mode) return g_game.height;
    const auto [low, high] = std::minmax(mode->w, mode->h);
    return (int)(std::min((float)low, (float)high * 9 / 16) * mode->pixel_density);
}

bool other_shape() {
    const int w = g_game.width, h = g_game.height;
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

float refresh_rate() {
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(g_game.sdl ? SDL_GetDisplayForWindow(g_game.sdl) : SDL_GetPrimaryDisplay());
    return mode && mode->refresh_rate > 0 ? mode->refresh_rate : 60;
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
    if (const float hz = refresh_rate(); gfx::native_window::g_display_rate.exchange(hz) != hz) LOG("[window] the display shows %.2f pictures a second", hz);
    if (g_shown && !g_lent && SDL_GetTicks() - g_pointer_moved >= kPointerRests) SDL_HideCursor();
}

}  // namespace desktop::windows
