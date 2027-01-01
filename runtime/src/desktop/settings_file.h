// The settings on computers. Those of use on this computer only have a file of their own beside the program's other data: the
// player's may be in a folder that a sync program keeps, or come from another computer. That folder can be on a drive that is
// asleep or has gone, so those are written by a thread of their own; the few that only this computer has are written at once.
#pragma once
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

namespace desktop {

class SettingsFile {
public:
    using Values = std::map<std::string, std::string>;
    SettingsFile();
    // `before`: the file that held them until there were two. What is to be deleted at the next start is not taken from it.
    void use_own(const std::string& own, const std::string& before);
    void load(const std::string& file);

    Values shared() const;
    std::optional<std::string> find(const std::string& name) const;
    bool empty() const;
    // false: one of this computer's could not be written. What came of the others tells written()
    bool set(const std::string& name, const std::string& value);
    bool forget(const std::string& name);
    bool clear(const std::set<std::string>& but);  // `but` are some of this computer's
    bool written(std::chrono::milliseconds patience) const;  // waits for it so long at most

    // for a backup: all that is of use on another computer
    bool copy_to(const std::string& file) const;
    bool take(const std::string& file);  // false: the settings are those from before

private:
    struct State;
    static void write_all(State& s);
    void write_soon() const;
    bool changed(const std::string& name) const;

    std::string own_file_;
    const std::shared_ptr<State> s_;
};

}  // namespace desktop
