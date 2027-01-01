#pragma once
#include <filesystem>
#include <istream>
#include <map>

namespace desktop {

// Mounts of the network, and those that are only made when touched: with their server away, whoever looks at one hangs for minutes
struct NetworkDrives {
    struct Mount {
        bool touched = false;  // made when touched
        bool network = false;  // false: may hang too, but its files can be on this computer
    };
    std::map<std::filesystem::path, Mount> mounts;

    static NetworkDrives read(std::istream& mountinfo, const std::filesystem::path& home);  // proc_pid_mountinfo(5)
    static NetworkDrives now(const std::filesystem::path& home);                            // those of this computer

    // the path without links if it is on one of them, or else nothing; touches none of them
    std::filesystem::path find(const std::filesystem::path& path) const;
    // what answers or does not answer as one
    std::filesystem::path drive(const std::filesystem::path& path) const;
    bool network(const std::filesystem::path& path) const;  // really on another computer

private:
    void add(const std::filesystem::path& mount, const std::filesystem::path& home, bool remote, Mount how);
};

}  // namespace desktop
