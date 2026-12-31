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
#include "../vk/vk_window.h"
#include "desktop.h"
#include "menu_audio.h"
#include "profiles.h"

namespace desktop::options {
namespace {

std::string g_file;
std::map<std::string, std::string> g_values;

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

}  // namespace

void apply(const std::string& name) {
    const auto on = [&](bool usual) { return number(name, usual) != 0; };
    if (name == "vsync") gfx::set_vsync(on(false));
    else if (name == "tv_aspect") gfx::set_tv_aspect(number(name, 0));
    else if (name == "audio_boost_db") audio::set_boost_db(number(name, 0)), menu_audio::set_boost(number(name, 0));
    else if (name == "volume") audio::set_volume(number(name, 100)), menu_audio::set_volume(number(name, 100));
    else if (name == "auto_state") states::set_auto(number(name, 0));
    else if (name == "res_lines") live::set_lines(number(name, 0) > 0 ? std::clamp(number(name, 0), 240, 2160) : 0);
    else if (name == "redrawn") live::set_redrawn(on(true));
    else if (name == "detailed_log") platform::set_detailed_log(on(false));
    else if (name == "frame_rate") mods::set_option(name, windows::shows(120) ? number(name, 60) : 60);
    else if (const auto n = whole(word(name, ""))) mods::set_option(name, *n);
}

void load(const std::string& file) {
    g_file = file;
    g_values.clear();
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        if (line.ends_with('\r')) line.pop_back();  // from an editor on Windows
        if (const size_t at = line.find('='); at != line.npos) g_values[line.substr(0, at)] = line.substr(at + 1);
    }
    apply("volume"), apply("audio_boost_db");  // the music of the pages before the game
}

bool empty() { return g_values.empty(); }

int number(const std::string& name, int otherwise) {
    const auto it = g_values.find(name);
    return it == g_values.end() ? otherwise : whole(it->second).value_or(otherwise);
}

std::string word(const std::string& name, const std::string& otherwise) {
    const auto it = g_values.find(name);
    return it == g_values.end() ? otherwise : it->second;
}

void set(const std::string& name, const std::string& value) {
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
}

}  // namespace desktop::options
