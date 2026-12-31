#include "options.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <utility>

#include "../audio_out.h"
#include "../live.h"
#include "../platform.h"
#include "../runtime.h"
#include "../states.h"
#include "../system/mods.h"
#include "../vk/vk_window.h"
#include "menu_audio.h"
#include "profiles.h"
#include "updater.h"

namespace desktop::options {
namespace {

std::string g_file;
std::map<std::string, std::string> g_values;

using Values = std::map<std::string, std::string>;

bool write(const std::string& file, const Values& values) {
    std::ofstream out(file, std::ios::trunc);
    for (const auto& [name, value] : values) out << name << "=" << value << "\n";
    return (bool)out.flush();
}

bool save() {
    const std::string part = g_file + ".new";
    std::error_code e;
    const bool ok = write(part, g_values);
    if (ok) std::filesystem::rename(part, g_file, e);
    if (ok && !e) return true;
    LOG("[settings] not written: %s", g_file.c_str());
    return false;
}

Values read(const std::string& file) {
    Values values;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        if (line.ends_with('\r')) line.pop_back();  // from an editor on Windows
        if (const size_t at = line.find('='); at != line.npos) values[line.substr(0, at)] = line.substr(at + 1);
    }
    return values;
}

// the place of the player's copy, and what this program notes for itself
bool stays(const std::string& name) {
    for (const char* own : {"game", "profile", "start_crash_seen", "start_skip", "start_trying", "delete_save", "forget_shaders", "remove_game", "safe_start", updater::kAuto, updater::kWait, updater::kSkipped})
        if (name == own) return true;
    return false;
}

std::optional<int> whole(const std::string& s) {
    int n = 0;
    const char* end = s.data() + s.size();
    const auto r = std::from_chars(s.data(), end, n);
    return r.ec == std::errc() && r.ptr == end ? std::optional(n) : std::nullopt;
}

// Safe mode: the player's settings stay as they are, but these are not used.
const std::map<std::string, int> kPlain = {{"res_lines", 480}, {"tv_aspect", 0}, {"vsync", 0}, {"redrawn", 0}, {"auto_state", 0}, {"leave_state", 0},
                                           {"skip_fade", 0}, {"intro_skip", 0}, {"instant_text", 0}, {"one_is_no", 0}, {"cheats", 0}};
bool g_plain = false;

void apply(const std::string& name) {
    const auto number = [](const std::string& n, int usual) { return in_use(n, usual); };
    const auto on = [&](bool usual) { return number(name, usual) != 0; };
    if (name == "vsync") gfx::set_vsync(on(false));
    else if (name == "tv_aspect") gfx::set_tv_aspect(number(name, 0));
    else if (name == "audio_boost_db") audio::set_boost_db(number(name, 0)), menu_audio::set_boost(number(name, 0));
    else if (name == "volume") audio::set_volume(number(name, 100)), menu_audio::set_volume(number(name, 100));
    else if (name == "auto_state") states::set_auto(number(name, 0));
    else if (name == "res_lines") live::set_lines(number(name, 0) > 0 ? std::clamp(number(name, 0), 240, 2160) : 0);
    else if (name == "redrawn") live::set_redrawn(on(true));
    else if (name == "detailed_log") platform::set_detailed_log(on(false));
    else if (const auto n = whole(word(name, "")); n || (g_plain && kPlain.contains(name))) mods::set_option(name, number(name, n.value_or(0)));
}

}  // namespace

void load(const std::string& file) {
    g_file = file;
    g_values = read(file);
    apply("volume"), apply("audio_boost_db");  // the music of the pages before the game
}

bool empty() { return g_values.empty(); }

int number(const std::string& name, int otherwise) {
    const auto it = g_values.find(name);
    return it == g_values.end() ? otherwise : whole(it->second).value_or(otherwise);
}

int in_use(const std::string& name, int otherwise) {
    const auto it = kPlain.find(name);
    return g_plain && it != kPlain.end() ? it->second : number(name, otherwise);
}

void be_plain() { g_plain = true; }
bool is_plain() { return g_plain; }

void forget(const std::string& name) {
    if (g_values.erase(name)) save();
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

bool copy_to(const std::string& file) {
    Values values = g_values;
    std::erase_if(values, [](const auto& v) { return stays(v.first); });
    return write(file, values);
}

bool take(const std::string& file) {
    Values values = read(file);
    std::erase_if(values, [](const auto& v) { return stays(v.first); });
    for (const auto& [name, value] : g_values)
        if (stays(name)) values[name] = value;
    const Values before = std::exchange(g_values, std::move(values));
    if (save()) return true;
    g_values = before;
    return false;
}

void apply_all() {
    for (const auto& [name, value] : g_values) apply(name);
    if (g_plain) for (const auto& [name, value] : kPlain) apply(name);
}

}  // namespace desktop::options
