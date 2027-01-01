#include "network_drives.h"

#ifdef __APPLE__
#include <sys/mount.h>
#include <sys/param.h>
#elif defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <algorithm>
#include <deque>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace desktop {
namespace {

// \\SERVER\SHARE, which only Windows has. Not \\?\C:
bool names_server(const fs::path& path) {
    const std::string root = path.root_name().generic_string();
    return root.starts_with("//") && root.size() > 2 && root[2] != '?' && root[2] != '.';
}

}  // namespace

NetworkDrives NetworkDrives::read(std::istream& in, const fs::path& home) {
    NetworkDrives out;
    for (std::string line; std::getline(in, line);) {
        std::string skipped, written, type, source, at;
        std::istringstream(line) >> skipped >> skipped >> skipped >> skipped >> written;
        if (const size_t end = line.find(" - "); end != std::string::npos) std::istringstream(line.substr(end + 3)) >> type >> source;
        for (size_t i = 0; i < written.size(); i++) {
            const bool code = written[i] == '\\' && i + 3 < written.size();  // \040 is a space
            at += code ? (char)std::stoi(written.substr(i + 1, 3), nullptr, 8) : written[i];
            if (code) i += 3;
        }
        static const std::set<std::string> kNetwork = {"nfs", "nfs4", "cifs", "smb3", "smbfs", "ceph", "afs", "9p", "fuse.sshfs", "fuse.rclone", "fuse.gvfsd-fuse", "fuse.kio-fuse",
                                                       "fuse.davfs", "fuse.davfs2", "fuse.curlftpfs", "fuse.smbnetfs", "fuse.glusterfs", "fuse.ceph-fuse", "fuse.s3fs"};
        const bool network = kNetwork.contains(type) || (type == "fuse" && source.find("://") != source.npos);  // davfs2 gives its address only
        out.add(at, home, network || type == "autofs" || type == "fuse" || type.starts_with("fuse."), {type == "autofs", network});
    }
    return out;
}

NetworkDrives NetworkDrives::now([[maybe_unused]] const fs::path& home) {
#ifdef __linux__
    std::ifstream in("/proc/self/mountinfo");
    return read(in, home);
#elif defined(__APPLE__)
    NetworkDrives out;
    std::vector<struct statfs> all((size_t)std::max(0, getfsstat(nullptr, 0, MNT_NOWAIT)) + 8);
    all.resize((size_t)std::max(0, getfsstat(all.data(), (int)(all.size() * sizeof all[0]), MNT_NOWAIT)));
    for (const struct statfs& s : all) {
        const std::string type = s.f_fstypename, source = s.f_mntfromname;
        const bool made = type == "autofs", fuse = type.find("fuse") != type.npos;  // FUSE calls everything remote; HOST:FOLDER is
        out.add(s.f_mntonname, home, !(s.f_flags & MNT_LOCAL), {made, !made && (!fuse || source.find(':') != source.npos)});
    }
    return out;
#else
    NetworkDrives out;
    const DWORD letters = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        const std::string drive = std::string(1, (char)('A' + i)) + ":", low = std::string(1, (char)('a' + i)) + ":";
        if (!(letters >> i & 1) || GetDriveTypeA((drive + "\\").c_str()) != DRIVE_REMOTE) continue;
        for (const std::string& name : {drive, low})
            for (const char* end : {"", "\\"}) out.mounts[name + end] = {false, true};
    }
    return out;
#endif
}

// a later one lies on top
void NetworkDrives::add(const fs::path& mount, const fs::path& home, bool remote, Mount how) {
    const bool under_home = std::mismatch(mount.begin(), mount.end(), home.begin(), home.end()).first == mount.end();  // the app runs from there
    if (remote && !under_home) mounts[mount] = how;
    else mounts.erase(mount);
}

fs::path NetworkDrives::find(const fs::path& path) const {
    if (names_server(path)) return path;
    if (mounts.empty()) return {};
    std::deque<fs::path> left(path.begin(), path.end());
    fs::path at;
    for (int links = 0; !left.empty() && links < 40;) {
        const fs::path part = left.front();
        left.pop_front();
        at = part == ".." ? at.parent_path() : part.empty() || part == "." ? at : at / part;
        if (mounts.contains(at)) {
            for (const fs::path& p : left) at /= p;
            return at;
        }
        std::error_code e;
        const fs::path to = fs::read_symlink(at, e);
        if (e) continue;
        links++;
        at = at.parent_path();
        left.insert(left.begin(), to.begin(), to.end());
    }
    return {};
}

fs::path NetworkDrives::drive(const fs::path& path) const {
    const fs::path at = find(path);
    if (names_server(at)) return at.relative_path().empty() ? at : at.root_path() / *at.relative_path().begin() / "";
    fs::path out = at;
    while (!out.empty() && !mounts.contains(out)) out = out.parent_path();
    if (out.empty() || out == at || !mounts.at(out).touched) return out;
    return out / *at.lexically_relative(out).begin();
}

bool NetworkDrives::network(const fs::path& path) const {
    fs::path at = find(path);
    if (names_server(at)) return true;
    while (!at.empty() && !mounts.contains(at)) at = at.parent_path();
    return !at.empty() && mounts.at(at).network;
}

}  // namespace desktop
