#include "settings_file.h"

#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <utility>

#include "../folders.h"
#include "../on_thread.h"
#include "../runtime.h"

namespace desktop {
namespace {

using Values = SettingsFile::Values;

constexpr const char* kOwn[] = {"game", "game_accepted", "profile", "fg_risk_ok", "start_crash_seen", "start_skip", "start_trying", "start_running", "start_failed", "delete_save", "forget_shaders", "remove_game", "safe_start", "auto_update", "update_wait", "update_skip"};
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
    LOG("[settings] not written");
    return false;
}

// The device has it before it takes the place of the one from before: a power cut leaves either of them.
bool write_flushed(const std::string& file, const Values& values) {
    if (folders::write_whole(file, text(values))) return true;
    LOG("[settings] not written");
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

// It is there, or may be: nothing is written over a file that read() cannot read.
bool there(const std::string& file) {
    std::error_code e;
    return std::filesystem::status(file, e).type() != std::filesystem::file_type::not_found;
}

}  // namespace

struct SettingsFile::State {
    std::mutex mutex;  // never held while a file is used
    std::condition_variable rests;
    std::string file;
    Values shared, own;
    bool wanted = false, busy = false, ok = true;  // busy: a thread uses the file
    bool unread = false, own_unread = false;  // there, but not readable
    void wait(std::unique_lock<std::mutex>& lock) { rests.wait(lock, [this] { return !busy; }); }
};

SettingsFile::SettingsFile() : s_(std::make_shared<State>()) {}

void SettingsFile::write_all(State& s) {
    std::unique_lock lock(s.mutex);
    while (std::exchange(s.wanted, false)) {
        const Values values = s.shared;
        const std::string file = s.file;
        const bool unread = s.unread;
        lock.unlock();
        const bool ok = !unread && write(file, values);
        lock.lock();
        s.ok = ok;
    }
    s.busy = false;
    s.rests.notify_all();
}

// with the mutex
void SettingsFile::write_soon() const {
    s_->wanted = true;
    if (std::exchange(s_->busy, true)) return;
    on_thread([s = s_] { return write_all(*s), true; });
}

bool SettingsFile::written(std::chrono::milliseconds patience) const {
    std::unique_lock lock(s_->mutex);
    return s_->rests.wait_for(lock, patience, [this] { return !s_->busy; }) && s_->ok;
}

void SettingsFile::use_own(const std::string& file, const std::string& before) {
    own_file_ = file;
    Values mine, all, others;
    bool unread = false;
    if (!read(file, mine) && !(unread = there(file)) && !(unread = !read(before, all) && there(before))) {
        for (const auto& [name, value] : all)
            if (!own(name)) others[name] = value;
            else if (!among(kOrders, name)) mine[name] = value;
        if (write_flushed(file, mine) && others.size() != all.size()) write_flushed(before, others);
    }
    const std::lock_guard lock(s_->mutex);
    s_->own = std::move(mine);
    s_->own_unread = unread;
}

void SettingsFile::load(const std::string& file) {
    std::unique_lock lock(s_->mutex);
    s_->wait(lock);  // what is still to be written belongs to the file from before, or is this one
    lock.unlock();
    Values values;
    const bool unread = !read(file, values) && there(file);
    std::erase_if(values, [](const auto& v) { return own(v.first); });
    lock.lock();
    s_->file = file;
    s_->shared = std::move(values);
    s_->unread = unread;
}

Values SettingsFile::shared() const {
    const std::lock_guard lock(s_->mutex);
    return s_->shared;
}

bool SettingsFile::empty() const {
    const std::lock_guard lock(s_->mutex);
    return s_->shared.empty() && s_->own.empty();
}

std::optional<std::string> SettingsFile::find(const std::string& name) const {
    const std::lock_guard lock(s_->mutex);
    const Values& in = own(name) ? s_->own : s_->shared;
    const auto it = in.find(name);
    return it == in.end() ? std::nullopt : std::optional(it->second);
}

bool SettingsFile::changed(const std::string& name) const {
    std::unique_lock lock(s_->mutex);
    if (!own(name)) return write_soon(), true;
    if (s_->own_unread) return false;
    const Values mine = s_->own;
    lock.unlock();
    return write_flushed(own_file_, mine);
}

bool SettingsFile::set(const std::string& name, const std::string& value) {
    {
        const std::lock_guard lock(s_->mutex);
        (own(name) ? s_->own : s_->shared)[name] = value;
    }
    return changed(name);
}

bool SettingsFile::forget(const std::string& name) {
    {
        const std::lock_guard lock(s_->mutex);
        if (!(own(name) ? s_->own : s_->shared).erase(name)) return true;
    }
    return changed(name);
}

bool SettingsFile::clear() {
    {
        const std::lock_guard lock(s_->mutex);
        s_->shared.clear();
        s_->own.clear();
        s_->unread = s_->own_unread = false;
        write_soon();
    }
    return write_flushed(own_file_, {});
}

bool SettingsFile::copy_to(const std::string& file) const { return write(file, shared()); }

bool SettingsFile::take(const std::string& file) {
    Values values, there;
    if (!read(file, values)) return false;
    std::erase_if(values, [](const auto& v) { return own(v.first); });
    std::unique_lock lock(s_->mutex);
    s_->wait(lock);
    s_->busy = true;
    const std::string to = s_->file;
    lock.unlock();
    const bool taken = (read(to, there) && there == values) || write_flushed(to, values);
    lock.lock();
    if (taken) s_->shared = std::move(values), s_->ok = true, s_->unread = false;
    // what was set meanwhile
    if (s_->wanted) on_thread([s = s_] { return write_all(*s), true; });
    else s_->busy = false, s_->rests.notify_all();
    return taken;
}

}  // namespace desktop
