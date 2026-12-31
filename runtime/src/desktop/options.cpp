#include "options.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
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
#include "menu_audio.h"
#include "profiles.h"

namespace desktop::options {
namespace {

std::string g_file;
std::map<std::string, std::string> g_values;
const std::map<std::string, std::string> kPlain = {{"res_lines", "480"}, {"redrawn", "0"}, {"vsync", "0"}, {"tv_aspect", "0"}, {"leave_state", "0"}, {"cheats", "0"}, {"skip_fade", "0"},
                                                   {"intro_skip", "0"}, {"instant_text", "0"}, {"one_is_no", "0"}, {"hold_again", "0"}, {"smaa", "0"}, {"fsr", "0"}, {"paper_shadows", "0"}, {"old_tv", "0"}, {"slow_hint", "0"},
                                                   {"sharpening", "0"}, {"saturation", "100"}, {"brightness", "100"}, {"contrast", "100"}, {"gamma", "100"}};
std::map<std::string, std::string> g_plain;  // in the place of the player's, until one is changed
bool g_is_plain = false;

const std::string* find(const std::string& name) {
    for (const auto* values : {&g_plain, &g_values})
        if (const auto it = values->find(name); it != values->end()) return &it->second;
    return nullptr;
}

void save() {
    const std::string part = g_file + ".new";
    bool ok = false;
    {
        std::ofstream out(part, std::ios::trunc);
        for (const auto& [name, value] : g_values) out << name << "=" << value << "\n";
        ok = (bool)out.flush();
    }
    std::error_code e;
    if (ok) std::filesystem::rename(part, g_file, e);
    if (!ok || e) LOG("[settings] not written: %s", g_file.c_str());
}

std::optional<int> whole(const std::string& s) {
    int n = 0;
    const char* end = s.data() + s.size();
    const auto r = std::from_chars(s.data(), end, n);
    return r.ec == std::errc() && r.ptr == end ? std::optional(n) : std::nullopt;
}

void apply(const std::string& name) {
    const auto on = [&](bool usual) { return number(name, usual) != 0; };
    if (name == "vsync") gfx::set_vsync(on(false));
    else if (name == "tv_aspect") gfx::set_tv_aspect(number(name, 0));
    else if (name == "audio_boost_db") audio::set_boost_db(number(name, 0)), menu_audio::set_boost(number(name, 0));
    else if (name == "volume") audio::set_volume(number(name, 100)), menu_audio::set_volume(number(name, 100));
    else if (name == "music_volume") console::set_music_volume(number(name, 100)), menu_audio::set_music_volume(number(name, 100));
    else if (name == "record_thread") gfx::rec::use(on(true));
    else if (name == "mono") config::mono = on(false);
    else if (name == "effects_volume") console::set_effects_volume(number(name, 100));
    else if (name == "auto_state") states::set_auto(number(name, 0));
    else if (name == "res_lines") live::set_lines(number(name, 0) > 0 ? std::clamp(number(name, 0), 240, 2160) : 0);
    else if (name == "redrawn") live::set_redrawn(on(true));
    else if (name == "detailed_log") platform::set_detailed_log(on(false));
    else if (const auto n = whole(word(name, "")); n && !live::set_look(name, *n)) mods::set_option(name, *n);
}

}  // namespace

void load(const std::string& file) {
    g_file = file;
    g_values.clear();
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        if (line.ends_with('\r')) line.pop_back();  // from an editor on Windows
        if (const size_t at = line.find('='); at != line.npos) g_values[line.substr(0, at)] = line.substr(at + 1);
    }
    apply("volume"), apply("music_volume"), apply("audio_boost_db");  // the music of the pages before the game
}

bool empty() { return g_values.empty(); }

int number(const std::string& name, int otherwise) {
    const std::string* value = find(name);
    return value ? whole(*value).value_or(otherwise) : otherwise;
}

std::string word(const std::string& name, const std::string& otherwise) {
    const std::string* value = find(name);
    return value ? *value : otherwise;
}

void set(const std::string& name, const std::string& value) {
    g_plain.erase(name);
    g_values[name] = value;
    save();
    apply(name);
}

void set(const std::string& name, int value) { set(name, std::to_string(value)); }

void clear() {
    const std::string game = word("game");
    g_values.clear();
    profiles::first_start();
    set("game", game);
}

void apply_all() {
    for (const auto& [name, value] : g_values) apply(name);
    for (const auto& [name, value] : g_plain) apply(name);
}

void plain() {
    g_plain = kPlain;
    g_is_plain = true;
}

bool is_plain() { return g_is_plain; }

}  // namespace desktop::options
