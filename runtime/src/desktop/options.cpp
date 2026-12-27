#include "options.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>

#include "../audio_out.h"
#include "../live.h"
#include "../platform.h"
#include "../runtime.h"
#include "../system/mods.h"
#include "../vk/vk_window.h"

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

void apply(const std::string& name) {
    const auto on = [&](bool usual) { return number(name, usual) != 0; };
    if (name == "vsync") gfx::set_vsync(on(false));
    else if (name == "tv_aspect") gfx::set_tv_aspect(number(name, 0));
    else if (name == "audio_boost_db") audio::set_boost_db(number(name, 0));
    else if (name == "res_lines") live::set_lines(number(name, 0) ? std::clamp(number(name, 0), 240, 2160) : 0);
    else if (name == "redrawn") live::set_redrawn(on(true));
    else if (name == "detailed_log") platform::set_detailed_log(on(false));
    else {
        const std::string value = word(name, "");
        int n = 0;
        if (std::from_chars(value.data(), value.data() + value.size(), n).ec == std::errc()) mods::set_option(name, n);
    }
}

}  // namespace

void load(const std::string& file) {
    g_file = file;
    g_values.clear();
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);)
        if (const size_t at = line.find('='); at != line.npos) g_values[line.substr(0, at)] = line.substr(at + 1);
}

bool empty() { return g_values.empty(); }

int number(const std::string& name, int otherwise) {
    const auto it = g_values.find(name);
    return it == g_values.end() ? otherwise : atoi(it->second.c_str());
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

void apply_all() {
    for (const auto& [name, value] : g_values) apply(name);
}

}  // namespace desktop::options
