#include "performance.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <thread>
#include <utility>
#include <vector>

#include "../vk/vk_window.h"
#include "lossless.h"
#include "options.h"
#include "power.h"
#include "rows.h"

namespace desktop::performance {
namespace {

namespace fs = std::filesystem;
using namespace menu;

enum Item { kFps = 1, kFrame = 2, kCpu = 4, kGpu = 8, kCpuHeat = 16, kGpuHeat = 32, kSettings = 128, kBattery = 256, kWatts = 512, kUsual = 255 };

float g_frames = -1, g_since = 0;

float number(const fs::path& file) {
    std::ifstream in(file);
    float v = -1;
    return in >> v ? v : -1;
}

struct Sources {
    fs::path cpu_heat, gpu_heat;
    std::vector<fs::path> gpu;
};

fs::path heat(const fs::path& monitors, std::initializer_list<const char*> names) {
    std::error_code e;
    for (fs::directory_iterator it(monitors, e), end; !e && it != end; it.increment(e)) {
        std::ifstream in(it->path() / "name");
        std::string name;
        in >> name;
        for (const char* n : names)
            if (name == n && number(it->path() / "temp1_input") > 0) return it->path() / "temp1_input";
    }
    return {};
}

const Sources& sources() {
    static const Sources found = [] {
        Sources s;
        s.cpu_heat = heat("/sys/class/hwmon", {"k10temp", "zenpower", "coretemp", "cpu_thermal", "soc_thermal", "package_thermal"});
        s.gpu_heat = heat("/sys/class/hwmon", {"amdgpu", "nouveau", "xe", "i915", "gpu_thermal"});
        std::error_code e;
        for (fs::directory_iterator it("/sys/class/drm", e), end; !e && it != end; it.increment(e))
            if (const fs::path f = it->path() / "device/gpu_busy_percent"; it->path().filename().string().starts_with("card") && it->path().filename().string().find('-') == std::string::npos && fs::exists(f, e)) s.gpu.push_back(f);
        return s;
    }();
    return found;
}

float cpu_load() {
    static double last = -1;
    static float load = -1;
    static Uint64 then = 0;
    timespec used{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &used);
    const double seconds = (double)used.tv_sec + (double)used.tv_nsec / 1e9;
    const Uint64 now = SDL_GetTicks();
    if (last >= 0 && now > then) load = 100000 * (float)(seconds - last) / (float)(now - then) / (float)std::max(1u, std::thread::hardware_concurrency());
    last = seconds;
    then = now;
    return load;
}

float gpu_load() {
    float most = -1;
    for (const fs::path& f : sources().gpu) most = std::max(most, number(f));
    return most;
}

std::string print(const char* format, float v) {
    char b[32];
    snprintf(b, sizeof b, format, v);
    return b;
}

std::string part(const std::string& name, float load, const fs::path& heat, bool with_heat) {
    std::string out = name;
    if (load >= 0) out += print(" %.0f%%", load);
    if (const float t = with_heat && !heat.empty() ? number(heat) : -1; t > 0) out += print(" %.0f°C", t / 1000);
    return out == name ? "" : out;
}

int items() {
    int can = kFps | kFrame | kCpu | kSettings;
    if (!sources().cpu_heat.empty()) can |= kCpuHeat;
    if (!sources().gpu.empty()) can |= kGpu;
    if (!sources().gpu_heat.empty()) can |= kGpuHeat;
    if (power::has_battery()) can |= kBattery | kWatts;
    return can;
}

std::vector<Row> rows() {
    static constexpr std::pair<int, const char*> kItems[] = {{kFps, "perf_fps"}, {kFrame, "perf_frame"}, {kCpu, "perf_cpu"}, {kGpu, "perf_gpu"},
                                                             {kCpuHeat, "perf_temp_cpu"}, {kGpuHeat, "perf_temp_gpu"}, {kBattery, "perf_battery"}, {kWatts, "perf_watts"}, {kSettings, "perf_settings"}};
    std::vector<Row> all = {title("opt_perf"), {.kind = Row::Toggle, .label = text("perf_show"), .values = on_off(), .at = shown(), .act = [](int on) { options::set("perf_hud", on); }, .usual = 0}};
    for (const auto& [bit, name] : kItems)
        if (items() & bit)
            all.push_back({.kind = Row::Toggle, .label = text(name), .values = on_off(), .at = (options::number("perf_items", kUsual) & bit) != 0,
                           .act = [bit = bit](int on) {
                               const int now = options::number("perf_items", kUsual);
                               options::set("perf_items", on ? now | bit : now & ~bit);
                           }, .enabled = shown(), .indent = true, .usual = (kUsual & bit) != 0});
    return all;
}

}  // namespace

bool shown() { return options::number("perf_hud", 0); }

std::string line() {
    float n[gfx::kPerfStats];
    gfx::perf_stats(n);
    if (g_frames < 0) g_frames = n[5], g_since = n[6];
    const int on = options::number("perf_items", kUsual) & items();
    std::vector<std::string> out;
    if (on & kFps) {
        std::string s = print("%.0f", n[0]);
        if (const std::string pictures = print("%.0f", n[3]); pictures != s) s += "→" + pictures;
        s += " fps";
        if (n[6] - g_since >= 1) s += print(" avg %.1f", (n[5] - g_frames) / (n[6] - g_since));
        out.push_back(s);
    }
    if (on & kFrame) out.push_back(print("%.1f ms", n[1]) + print(" max %.1f", n[2]));
    if (on & (kFrame | kSettings)) out.push_back(print("%.0f×", n[7]) + print("%.0f", n[8]));
    const float cpu = cpu_load();
    if (on & (kCpu | kCpuHeat)) out.push_back(part("CPU", on & kCpu ? cpu : -1, sources().cpu_heat, on & kCpuHeat));
    if (on & (kGpu | kGpuHeat)) out.push_back(part("GPU", on & kGpu ? gpu_load() : -1, sources().gpu_heat, on & kGpuHeat));
    if (on & (kBattery | kWatts)) {
        const power::Battery b = power::battery();
        std::string s;
        if (on & kBattery && b.percent >= 0) s = print(" %.0f%%", (float)b.percent);
        if (on & kWatts && b.watts >= 0) s += print(" %.1f W", b.watts);
        if (!s.empty()) out.push_back("Bat" + s);
    }
    if (on & kSettings) {
        if (const std::string rate = lossless::name(); !rate.empty()) out.push_back(rate);
        if (options::in_use("smaa", 0)) out.push_back("SMAA");
        if (options::in_use("fsr", 0)) out.push_back("FSR 1");
        if (options::in_use("paper_shadows", 0)) out.push_back(text("opt_paper_shadows"));
        if (options::in_use("old_tv", 0)) out.push_back(text("opt_old_tv"));
        if (const int s = options::in_use("sharpening", 0)) out.push_back(text("opt_sharpening") + " " + std::to_string(s) + "%");
        if (!options::in_use("redrawn", 1)) out.push_back(text("perf_own_pictures"));
    }
    std::string all;
    for (const std::string& s : out)
        if (!s.empty()) all += (all.empty() ? "" : " · ") + s;
    return all;
}

void restart() { g_frames = -1; }

Row row() {
    Row r = page("opt_perf", text("opt_perf_hint"), rows);
    r.values = {on_off()[shown()]};
    return r;
}

}  // namespace desktop::performance
