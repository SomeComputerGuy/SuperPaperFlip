#include "lossless.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <utility>
#include <vector>

#include "../system/mods.h"
#include "../system/rate.h"
#include "../vk/between.h"
#include "../vk/lsfg.h"
#include "../vk/vk_window.h"
#include "chooser.h"
#include "desktop.h"
#include "files_menu.h"
#include "rows.h"

namespace desktop::lossless {
namespace {

namespace fs = std::filesystem;
using namespace menu;

// What the game draws itself, and with pictures calculated in between so many times the game's, by Lossless Scaling or, from kBuiltin on, by us; 0: nothing in between.
constexpr int kBuiltin = 10;
struct Rate {
    int drawn, between;
    int times() const { return std::max(between % kBuiltin, 1); }
    int fps() const { return drawn * times(); }
    bool lossless() const { return between > 1 && between < kBuiltin; }
    bool builtin() const { return between > kBuiltin; }
};
constexpr Rate kRates[] = {{60, 0}, {120, 0}, {180, 0}, {240, 0}, {60, kBuiltin + 2}, {60, kBuiltin + 3}, {60, kBuiltin + 4}, {120, kBuiltin + 2}, {60, 2}, {60, 3}, {60, 4}, {120, 2}};
constexpr int kFlows[] = {25, 50, 75, 100};
constexpr uintmax_t kLargest = 64 << 20;
constexpr uint64_t kTried = 4;  // pictures: by then the game has tried to begin with it
const std::vector<SDL_DialogFileFilter> kDll = {{"Lossless.dll", "dll"}, {"*", "*"}};

fs::path g_dll;
bool g_tested = false;
std::string g_request;  // what the game was asked for last
uint64_t g_requested = 0;
bool g_told = true;     // what came of it

bool there() {
    std::error_code e;
    return fs::is_regular_file(g_dll, e);
}

// 180 only where every picture stands equally long
bool shows(int fps) {
    const float hz = windows::own_rate(), n = std::round(hz / (float)fps);
    return fps == 180 ? n > 0 && std::fabs(hz - n * (float)fps) <= 0.02f * hz : (float)fps <= hz * 1.1f;
}

std::vector<Rate> rates(bool dll) {
    std::vector<Rate> all;
    for (const Rate& r : kRates)
        if (&r == kRates || ((r.drawn == 60 || rate::possible()) && shows(r.fps()) && (dll || !r.lossless()))) all.push_back(r);
    return all;
}

// Mali chips can hang with Lossless Scaling: it runs there only after the player has accepted that, each time it is switched on.
bool risky() { return gfx::fg::risky_gpu() && !options::number("fg_risk_ok", 0); }

// The chosen rate, or the fastest one of its kind up to it that is possible now.
Rate rate() {
    const int drawn = options::in_use("frame_rate", 60), chosen = options::in_use("between", 0), between = chosen < kBuiltin && risky() ? 0 : chosen;
    Rate best = kRates[0];
    for (const Rate& r : rates(there()))
        if (r.drawn <= drawn && (!r.between || (r.between / kBuiltin == between / kBuiltin && r.between <= between)) && r.fps() > best.fps()) best = r;
    return best;
}

std::string name_of(const Rate& r) {
    return text(r.lossless() ? "fps_lossless" : r.builtin() ? "fps_builtin" : "fps_native", {std::to_string(r.fps()), std::to_string(r.times()), std::to_string(r.drawn)});
}

// the same for the rate that is chosen, and whether it does not work here
std::string shown_name(const Rate& r) { return name_of(r) + (r.builtin() && !gfx::between::last_error().empty() ? " (" + text("fg_not_working") + ")" : ""); }

void set(const Rate& r) {
    if (!r.lossless()) options::forget("fg_risk_ok");  // it is asked again the next time
    options::set("frame_rate", r.drawn);
    options::set("between", r.between);
    refill();
}

// `then` runs if it is chosen
void choose(const Rate& r, const std::function<void()>& then = [] {}) {
    if (!r.lossless() || !risky()) return set(r), then();
    sure("fg_risk_title", text("fg_risk_text", {gfx::gpu_name()}), "fg_risk_accept", [r, then] {
        options::set("fg_risk_ok", 1);
        set(r);
        then();
    });
    refill();
}

void tell_installed() {
    if (rate().lossless()) tell_now(text(g_tested ? "pc_fg_dll_ok" : "pc_fg_dll_untested"), "fg_title");
}

// `part`: the copy that takes the place of the one from before, or nothing
void install(const fs::path& part, bool tested) {
    std::error_code e;
    if (!part.empty()) {
        gfx::request_frame_generation(false, "", false, 1, 2, true);  // it has read the one from before
        g_request.clear();
        fs::rename(part, g_dll, e);
        if (e) {
            fs::remove(part, e);
            apply();
            return tell_now(text("files_not_written"), "fg_title");
        }
    }
    g_tested = tested;
    apply();
    refill();
    const std::vector<Rate> all = rates(true);
    const auto first = std::ranges::find_if(all, &Rate::lossless);
    rate().lossless() || first == all.end() ? tell_installed() : choose(*first, tell_installed);
}

void take(const std::string& file) {
    files_menu::work("folder_copying", [file, dll = g_dll]() -> Errands::Outcome {
        const auto say = [](const std::string& words) { return Errands::Outcome{.now = nullptr, .say = [words] { tell_now(words, "fg_title"); }}; };
        std::error_code e;
        bool tested = false;
        const std::string problem = fs::file_size(file, e) > kLargest || e ? "why_dll" : gfx::fg::check_dll(file, &tested);
        if (!problem.empty()) return say(text("fg_bad_dll", {text(problem)}));
        fs::path part;
        if (!fs::equivalent(file, dll, e)) {
            part = dll.string() + ".new";
            fs::create_directories(dll.parent_path(), e);
            if (!fs::copy_file(file, part, fs::copy_options::overwrite_existing, e)) return fs::remove(part, e), say(text("files_not_written"));
        }
        if (files_menu::stopped()) return fs::remove(part, e), Errands::Outcome{};
        return {.now = nullptr, .say = [part, tested] { install(part, tested); }};
    }, true);
}

std::string installed() { return text(!there() ? "fg_not_installed" : g_tested ? "fg_dll_tested_hint" : "fg_dll_untested_hint"); }

Row choose_dll() {
    return {.kind = Row::Open, .label = text("opt_fg_choose_dll"), .hint = installed(), .act = [](int) {
                chooser::open(window(), text("opt_fg_choose_dll"), kDll, {.endings = {"dll"}, .also = {{"Steam", browse::home() / ".local/share/Steam/steamapps/common"}}}, [](const std::vector<std::string>& files) { take(files[0]); });
            }};
}

std::vector<Row> rows() {
    static constexpr int kNetworks[] = {0, 1};
    std::vector<Row> rows = {title("fg_title")};
    if (!there()) {
        rows.push_back({.kind = Row::Note, .label = text("fg_about")});
        rows.push_back(choose_dll());
        return rows;
    }
    const bool on = rate().lossless();
    if (const std::string error = gfx::fg::last_error(); on && !error.empty()) rows.push_back({.kind = Row::Note, .label = text("fg_error", {text(error)})});
    if (!on) rows.push_back({.kind = Row::Note, .label = text("fg_needs_rate")});
    std::vector<std::string> flows;
    for (const int f : kFlows) flows.push_back(std::to_string(f) + "%");
    for (Row r : {choice("opt_fg_network", "opt_fg_network_hint", "fg_quality", kNetworks, {text("fg_performance"), text("fg_quality")}, 0),
                  choice("opt_fg_flow", "opt_fg_flow_hint", "fg_flow", kFlows, flows, 50), toggle("opt_fg_ui", "opt_fg_ui_hint", "fg_ui_detection", true)}) {
        r.enabled = on;
        rows.push_back(std::move(r));
    }
    rows.push_back(choose_dll());
    rows.push_back({.kind = Row::Delete, .label = text("opt_fg_remove_dll"), .values = {text("delete_save_go")}, .act = [](int) {
                        sure("opt_fg_remove_dll", text("opt_fg_remove_confirm"), "opt_fg_remove_dll", [] {
                            std::error_code e;
                            fs::remove(g_dll, e);
                            if (options::number("between", 0) < kBuiltin) options::forget("fg_risk_ok"), options::set("between", 0);
                            apply();
                            refill();
                        });
                    }});
    return rows;
}

}  // namespace

void use(const std::string& data) {
    g_dll = fs::path(data) / "lsfg" / "Lossless.dll";
    if (there()) gfx::fg::check_dll(g_dll.string(), &g_tested);
}

bool running() { return rate().times() > 1; }
int fps() { return rate().fps(); }

void apply() {
    const Rate r = rate();
    mods::set_option("frame_rate", r.drawn);
    // nearly as many pictures as refreshes: without VSync the two drift past each other and pictures show twice in bursts. Not on a slower display, which would hold the game back
    gfx::set_vsync_by_rate(r.times() == 1 && r.drawn >= 90 && windows::refresh_rate() >= (float)r.drawn * 0.998f ? r.drawn : 0);
    gfx::fg::set_risk_accepted(options::number("fg_risk_ok", 0) != 0);
    const int quality = options::number("fg_quality", 0) != 0, flow = options::number("fg_flow", 50), finds_signs = options::number("fg_ui_detection", 1) != 0;
    gfx::request_frame_generation(r.lossless(), g_dll.string().c_str(), quality, (float)flow / 100, r.times(), finds_signs);
    std::string request;
    for (const int n : {(int)r.lossless(), quality, flow, r.times(), finds_signs}) request += std::to_string(n) + ",";
    if (std::exchange(g_request, request) != request) g_requested = gfx::frames_finished(), g_told = false;
    gfx::between::set(r.builtin() ? r.times() : 0);
}

std::string trouble() {
    if (is_open()) g_requested = gfx::frames_finished();  // the game stands still
    if (is_open() || g_told || gfx::frames_finished() < g_requested + kTried) return "";
    g_told = true;
    return rate().lossless() ? gfx::fg::last_error() : "";
}

std::string name() {
    const Rate r = rate();
    return r.fps() == kRates[0].fps() ? "" : shown_name(r);
}

std::optional<ui::Row> rate_row() {
    const std::vector<Rate> all = rates(there());
    if (all.size() < 2) return {};
    const Rate now = rate();
    Row row{.kind = Row::Choice, .label = text("opt_frame_rate"), .hint = text("opt_frame_rate_hint"), .act = [all](int i) { choose(all[(size_t)i]); }, .usual = 0};
    for (const Rate& r : all) {
        const bool in_use = r.drawn == now.drawn && r.between == now.between;
        if (in_use) row.at = (int)row.values.size();
        row.values.push_back(in_use ? shown_name(r) : name_of(r));
    }
    return row;
}

ui::Row row() {
    const bool fits = rates(true).size() > 1;
    Row r = page("fg_title", fits ? installed() : text("fg_needs_display", {std::to_string((int)std::lround(windows::own_rate()))}), rows);
    r.indent = rates(there()).size() > 1;
    r.enabled = fits;
    if (const Rate now = rate(); there() && fits) r.values = {!now.lossless() ? text("opt_off") : !gfx::fg::last_error().empty() ? text("fg_not_working") : "×" + std::to_string(now.times())};
    return r;
}

void dropped(const std::string& file) {
    if (!SDL_strcasecmp(fs::path(file).extension().string().c_str(), ".dll")) take(file);
}

}  // namespace desktop::lossless
