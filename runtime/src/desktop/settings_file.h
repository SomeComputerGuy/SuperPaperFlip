// The settings on computers. Those of use on this computer only have a file of their own beside the program's other data: the
// player's may be in a folder that a sync program keeps, or come from another computer.
#pragma once
#include <map>
#include <string>

namespace desktop {

class SettingsFile {
public:
    using Values = std::map<std::string, std::string>;
    // `before`: the file that held them until there were two. What is to be deleted at the next start is not taken from it.
    void use_own(const std::string& own, const std::string& before);
    void load(const std::string& file);

    const Values& shared() const { return shared_; }
    const std::string* find(const std::string& name) const;
    bool empty() const { return shared_.empty() && own_.empty(); }
    bool set(const std::string& name, const std::string& value);
    bool forget(const std::string& name);
    bool clear();

    // for a backup: all that is of use on another computer
    bool copy_to(const std::string& file) const;
    bool take(const std::string& file);  // false: the settings are those from before

private:
    bool save(const std::string& name) const;

    std::string file_, own_file_;
    Values shared_, own_;
};

}  // namespace desktop
