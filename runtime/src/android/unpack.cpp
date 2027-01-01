// Unpacking an archive (zip, RAR, 7z, tar) or one packed file with libarchive into a folder.
#include <archive.h>
#include <archive_entry.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>

#include "unpack.h"

namespace {

constexpr uint64_t kMost = 2 * 8'511'160'320;  // written for one archive: two Wii discs with two layers
constexpr uint64_t kKeepFree = 128 << 20;
constexpr uint64_t kWiiDisc = 4'699'979'776;

// else `free` is what there is
bool has_room(const std::string& dest, uint64_t bytes, uint64_t& free) {
    std::error_code e;
    const auto space = std::filesystem::space(dest, e);
    free = space.available;
    return e || (space.available >= kKeepFree && space.available - kKeepFree >= bytes);
}

void make_dirs(const std::string& path) {
    for (size_t i = 1; i < path.size(); i++)
        if (path[i] == '/') mkdir(path.substr(0, i).c_str(), 0755);
}

// "" when the entry name is unsafe (absolute, "..", empty parts)
std::string safe_name(std::string n) {
    for (char& c : n)
        if (c == '\\') c = '/';
    if (!n.empty() && n[0] == '/') return "";
    std::string out;
    size_t i = 0;
    while (i <= n.size()) {
        size_t e = n.find('/', i);
        if (e == std::string::npos) e = n.size();
        std::string part = n.substr(i, e - i);
        if (part == "..") return "";
        if (!part.empty() && part != ".") out += (out.empty() ? "" : "/") + part;
        i = e + 1;
    }
    return out;
}

struct Shown {
    explicit Shown(int fd) {
        struct stat s;
        g_unpacking.read = 0;
        g_unpacking.size = fstat(fd, &s) == 0 ? (uint64_t)s.st_size : 0;
    }
    ~Shown() { g_unpacking.size = 0, g_unpacking.read = 0; }
};

}  // namespace

Unpacking g_unpacking;

std::string unpack(int fd, const std::string& dest, const std::function<bool()>& stopped, std::string* why) {
    archive* a = archive_read_new();
    archive_read_support_format_zip(a);
    archive_read_support_format_rar(a);
    archive_read_support_format_rar5(a);
    archive_read_support_format_7zip(a);  // (stored, deflate, LZMA/LZMA2 through liblzma)
    archive_read_support_format_tar(a);
    archive_read_support_format_raw(a);
    archive_read_support_filter_all(a);
    auto aerr = [&] { const char* s = archive_error_string(a); return std::string(s ? s : "unknown error"); };
    std::string err;
    if (archive_read_open_fd(a, fd, 1 << 16) != ARCHIVE_OK) {
        err = kNotAnArchive;
        archive_read_free(a);
        return err;
    }
    const Shown shown(fd);
    archive_entry* e;
    char buf[1 << 16];
    int r;
    uint64_t total = 0, free = 0;
    int files = 0;
    // what was written goes away again and counts as free. One packed file mostly does not say how large it is: as large as a disc then
    const auto no_space = [&](uint64_t size) {
        if (why) *why = "space " + std::to_string((size ? size : std::max(total, kWiiDisc)) + kKeepFree) + " " + std::to_string(free + total);
    };
    const auto locked = [&] {
        if (why) *why = "game_locked";
        return "the archive is password protected";
    };
    while ((r = archive_read_next_header(a, &e)) == ARCHIVE_OK || r == ARCHIVE_WARN) {
        if (archive_format(a) == ARCHIVE_FORMAT_RAW && archive_filter_code(a, 0) == ARCHIVE_FILTER_NONE) {
            err = kNotAnArchive;
            break;
        }
        if (archive_entry_is_encrypted(e)) {
            err = locked();
            break;
        }
        if (archive_entry_filetype(e) != AE_IFREG) continue;  // folders come with their files; no links
        files++;
        const char* given = archive_entry_pathname_utf8(e);
        if (!given) given = archive_entry_pathname(e);
        // Old archives have names in any character set, and some cannot be read here at all. Nobody sees them: only plain letters are kept
        std::string name = given ? safe_name(given) : "file";
        if (name.empty()) continue;
        for (char& c : name)
            if ((unsigned char)c >= 0x80) c = '_';
        std::error_code none;
        if (std::filesystem::exists(dest + "/" + name, none)) name = std::to_string(files) + "/" + name;
        const uint64_t size = archive_entry_size_is_set(e) ? (uint64_t)archive_entry_size(e) : 0;
        if (!has_room(dest, size, free)) {
            no_space(size ? total + size : 0);
            err = "not enough free space to unpack a file" + (size ? " of " + std::to_string(size >> 20) + " MB" : std::string());
            break;
        }
        std::string path = dest + "/" + name;
        make_dirs(path);
        FILE* f = fopen(path.c_str(), "wb");
        if (!f) {
            err = "cannot create a file";
            break;
        }
        const uint64_t earlier = total;
        la_ssize_t n;
        bool written = true;
        while ((n = archive_read_data(a, buf, sizeof buf)) > 0) {
            const uint64_t before = total;
            total += (uint64_t)n;
            g_unpacking.read = (uint64_t)std::max<la_int64_t>(archive_filter_bytes(a, -1), 0);
            if (stopped && stopped()) err = "stopped";
            else if (total > kMost) err = "the archive's contents are too large";
            else if (total >> 26 != before >> 26 && !has_room(dest, 0, free)) err = "not enough free space to unpack the rest", no_space(size ? earlier + size : 0);
            written = err.empty() && fwrite(buf, 1, (size_t)n, f) == (size_t)n;
            if (!written) break;
        }
        if (err.empty() && n == 0 && written) written = fflush(f) == 0 && fsync(fileno(f)) == 0;
        if (fclose(f) != 0) written = false;
        if (!err.empty()) break;
        if (n < 0) {
            err = "damaged file in the archive: " + aerr();
            break;
        }
        if (!written) {
            err = "cannot write a file (storage full or I/O error)";
            if (!has_room(dest, 0, free)) no_space(size ? earlier + size : 0);
            break;
        }
    }
    // one whose list of files is encrypted, too, has no entries to ask
    if (err.empty() && r != ARCHIVE_EOF) err = archive_read_has_encrypted_entries(a) > 0 ? locked() : "damaged archive: " + aerr();
    archive_read_free(a);
    return err;
}
