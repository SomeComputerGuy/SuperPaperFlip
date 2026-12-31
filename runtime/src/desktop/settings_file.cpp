#include "settings_file.h"

#include <filesystem>
#include <fstream>
#include <utility>

#include "../folders.h"
#include "../runtime.h"

namespace desktop {
namespace {

using Values = SettingsFile::Values;

constexpr const char* kOwn[] = {"game", "game_accepted", "profile", "start_crash_seen", "start_skip", "start_trying", "start_running", "start_failed", "delete_save", "forget_shaders", "remove_game", "safe_start", "auto_update", "update_wait", "update_skip"};
constexpr const char* kOrders[] = {"delete_save", "forget_shaders", "remove_game", "safe_start"};

template <size_t N>
bool among(const char* const (&names)[N], const std::string& name) {
    for (const char* n : names)
        if (name == n) return true;
    return false;
}

bool own(const std::string& name) { return among(kOwn, name); }

std::string text(const Values& values) {
    std::string all;
    for (const auto& [name, value] : values) all += name + "=" + value + "\n";
    return all;
}

bool write(const std::string& file, const Values& values) {
    const std::string part = file + ".new";
    std::error_code e;
    bool ok;
    {
        std::ofstream out(part, std::ios::trunc | std::ios::binary);
        out << text(values);
        ok = (bool)out.flush();
    }
    if (ok) std::filesystem::rename(part, file, e);
    if (ok && !e) return true;
    LOG("[settings] not written: %s", file.c_str());
    return false;
}

// The device has it before it takes the place of the one from before: a power cut leaves either of them.
bool write_flushed(const std::string& file, const Values& values) {
    if (folders::write_whole(file, text(values))) return true;
    LOG("[settings] not written: %s", file.c_str());
    return false;
}

bool read(const std::string& file, Values& values) {
    std::ifstream in(file);
    if (!in) return false;
    for (std::string line; std::getline(in, line);) {
        if (line.ends_with('\r')) line.pop_back();  // from an editor on Windows
        if (const size_t at = line.find('='); at != line.npos) values[line.substr(0, at)] = line.substr(at + 1);
    }
    return !in.bad();
}

}  // namespace

void SettingsFile::use_own(const std::string& file, const std::string& before) {
    own_file_ = file;
    own_.clear();
    if (read(file, own_)) return;
    Values all, others;
    read(before, all);
    for (const auto& [name, value] : all)
        if (!own(name)) others[name] = value;
        else if (!among(kOrders, name)) own_[name] = value;
    if (write_flushed(file, own_) && others.size() != all.size()) write_flushed(before, others);
}

void SettingsFile::load(const std::string& file) {
    file_ = file;
    shared_.clear();
    read(file, shared_);
    std::erase_if(shared_, [](const auto& v) { return own(v.first); });
}

const std::string* SettingsFile::find(const std::string& name) const {
    const Values& in = own(name) ? own_ : shared_;
    const auto it = in.find(name);
    return it == in.end() ? nullptr : &it->second;
}

bool SettingsFile::save(const std::string& name) const { return own(name) ? write_flushed(own_file_, own_) : write(file_, shared_); }

bool SettingsFile::set(const std::string& name, const std::string& value) {
    (own(name) ? own_ : shared_)[name] = value;
    return save(name);
}

bool SettingsFile::forget(const std::string& name) { return !(own(name) ? own_ : shared_).erase(name) || save(name); }

bool SettingsFile::clear() {
    shared_.clear();
    own_.clear();
    const bool ok = write(file_, shared_);
    return write_flushed(own_file_, own_) && ok;
}

bool SettingsFile::copy_to(const std::string& file) const { return write(file, shared_); }

bool SettingsFile::take(const std::string& file) {
    Values values, there;
    if (!read(file, values)) return false;
    std::erase_if(values, [](const auto& v) { return own(v.first); });
    if (!(read(file_, there) && there == values) && !write_flushed(file_, values)) return false;
    shared_ = std::move(values);
    return true;
}

}  // namespace desktop
