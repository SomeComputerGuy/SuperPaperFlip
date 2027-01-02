#include "options.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <map>
#include <optional>

#include "../audio_out.h"
#include "../live.h"
#include "../platform.h"
#include "../runtime.h"
#include "../states.h"
#include "../system/mods.h"
#include "../system/sound_mixer.h"
#include "../vk/vk_record.h"
#include "../vk/vk_window.h"
#include "desktop.h"
#include "lossless.h"
#include "map_view.h"
#include "menu_audio.h"
#include "profiles.h"
#include "settings_file.h"

namespace desktop::options {
namespace {

constexpr Uint64 kChoiceSettles = 1000;  // the display switches once, not for each resolution on the way to the one that is wanted
SettingsFile g_file;

std::optional<int> whole(const std::string& s) {
    int n = 0;
    const char* end = s.data() + s.size();
    const auto r = std::from_chars(s.data(), end, n);
    return r.ec == std::errc() && r.ptr == end ? std::optional(n) : std::nullopt;
}

// Safe mode: the player's settings stay as they are, but these are not used.
const std::map<std::string, int> kPlain = {{"res_lines", 480}, {"dyn_res", 0}, {"match_display", 0}, {"tv_aspect", 0}, {"frame_rate", 60}, {"between", 0}, {"redrawn", 0}, {"auto_state", 0}, {"leave_state", 0},
                                           {"skip_fade", 0}, {"intro_skip", 0}, {"instant_text", 0}, {"one_is_no", 0}, {"talk_on", 0}, {"hold_again", 0},
                                           {"cheats", 0}, {"hard", 0}, {"no_warning", 0}, {"hud_away", 0}, {"free_walk", 0}, {"other_enemies", 0}, {"health_bars", 0}, {"level_map", 0},
                                           {"sound_texts", 0}, {"slow_hint", 0}, {"smaa", 0}, {"fsr", 0}, {"paper_shadows", 0}, {"old_tv", 0}, {"sharpening", 0}, {"saturation", 100}, {"brightness", 100}, {"contrast", 100}, {"gamma", 100}, {"colours_apart", 0}};
bool g_plain = false;
std::atomic<bool> g_exchanged{false};

void apply(const std::string& name) {
    const auto number = [](const std::string& n, int usual) { return in_use(n, usual); };
    const auto on = [&](bool usual) { return number(name, usual) != 0; };
    if (name == "match_display" || name == "res_lines" || name == "tv_aspect" || name == "frame_rate" || name == "between") windows::match_display_soon(name == "match_display" ? 0 : kChoiceSettles);
    if (name == "match_display") return;
    if (name == "vsync") g_plain || word(name, "").empty() ? gfx::forget_vsync() : gfx::set_vsync(on(false));
    else if (name == "dyn_res") gfx::set_dynamic_resolution_min(on(false) ? 0.75f : 0);  // 540 lines
    else if (name == "tv_aspect") gfx::set_tv_aspect(number(name, 0));
    else if (name == "frame_rate" || name == "between" || name.starts_with("fg_")) lossless::apply();
    else if (name == "audio_boost_db") audio::set_boost_db(number(name, 0)), menu_audio::set_boost(number(name, 0));
    else if (name == "volume") audio::set_volume(number(name, 100)), menu_audio::set_volume(number(name, 100));
    else if (name == "music_volume") console::set_music_volume(number(name, 100)), menu_audio::set_music_volume(number(name, 100));
    else if (name == "record_thread") gfx::rec::use(on(true));
    else if (name == "mono") audio::set_mono(on(false));
    else if (name == "effects_volume") console::set_effects_volume(number(name, 100));
    else if (name == "auto_state") states::set_auto(number(name, 0));
    else if (name == "res_lines") live::set_lines(number(name, 0) > 0 ? std::clamp(number(name, 0), 240, 2160) : 0);
    else if (name == "level_map") mods::set_option(name, on(true));
    else if (name == "page_spoilers" || name == "page_boss_hp" || name == "page_filters") map_view::choose();
    else if (name == "redrawn") live::set_redrawn(on(true));
    else if (name == "detailed_log") platform::set_detailed_log(on(false));
    else if (const auto n = whole(word(name, "")); n || (g_plain && kPlain.contains(name))) {
        const int value = number(name, n.value_or(0));
        if (!live::set_look(name, value)) mods::set_option(name, value);
    }
}

}  // namespace

void use_own(const std::string& file, const std::string& before) { g_file.use_own(file, before); }

void load(const std::string& file) {
    g_file.load(file);
    apply("volume"), apply("music_volume"), apply("audio_boost_db");  // the music of the pages before the game
}

bool empty() { return g_file.empty(); }

int number(const std::string& name, int otherwise) {
    const std::optional<std::string> value = g_file.find(name);
    return value ? whole(*value).value_or(otherwise) : otherwise;
}

int in_use(const std::string& name, int otherwise) {
    const auto it = kPlain.find(name);
    return g_plain && it != kPlain.end() ? it->second : number(name, otherwise);
}

void be_plain() { g_plain = true; }
bool is_plain() { return g_plain; }

void forget(const std::string& name) { g_file.forget(name); }

std::string word(const std::string& name, const std::string& otherwise) {
    const std::optional<std::string> value = g_file.find(name);
    return value ? *value : otherwise;
}

std::map<std::string, std::string> all_of(const std::string& start) {
    std::map<std::string, std::string> all;
    for (const auto& [name, value] : g_file.shared())
        if (name.starts_with(start)) all[name] = value;
    return all;
}

bool set(const std::string& name, const std::string& value) {
    const bool written = g_file.set(name, value);
    apply(name);
    return written;
}

bool set(const std::string& name, int value) { return set(name, std::to_string(value)); }

void reset(std::chrono::milliseconds patience) {
    g_exchanged = true;
    g_file.clear({"game", "game_accepted", "start_crash_seen", "reset_settings"});
    profiles::as_new();
    if (written(patience)) forget("reset_settings");  // last: should the power fail before, the next start does it again
}

bool written(std::chrono::milliseconds patience) { return g_file.written(patience); }

bool copy_to(const std::string& file) { return g_file.copy_to(file); }
bool take(const std::string& file) { return g_file.take(file) && (g_exchanged = true); }
bool exchanged() { return g_exchanged; }

void apply_all() {
    apply("level_map");
    for (const auto& [name, value] : g_file.shared()) apply(name);
    if (g_plain) for (const auto& [name, value] : kPlain) apply(name);
}

}  // namespace desktop::options
