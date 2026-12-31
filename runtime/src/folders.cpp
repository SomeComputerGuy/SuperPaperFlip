#include "folders.h"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>

#ifdef _WIN32
#include "windows/posix.h"
#endif

namespace fs = std::filesystem;

namespace folders {
namespace {

class File {
public:
    File(const fs::path& path, int flags) : fd_(::open(path.string().c_str(), flags | O_CLOEXEC, 0666)) {}
    ~File() { close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    explicit operator bool() const { return fd_ >= 0; }
    int fd() const { return fd_; }
    bool close() {
        const int fd = fd_;
        fd_ = -1;
        return fd < 0 || ::close(fd) == 0;
    }
    bool write(const char* from, size_t n) const {
        while (n) {
            const auto r = ::write(fd_, from, (unsigned)n);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) return false;
            from += r;
            n -= (size_t)r;
        }
        return true;
    }

private:
    int fd_;
};

fs::path plus(fs::path path, const std::string& ending) {
    path += ending;
    return path;
}

}  // namespace

bool writable(const fs::path& folder) {
    std::error_code e;
    const fs::path probe = folder / ".superpaperflip-test";
    bool ok;
    {
        const File f(probe, O_WRONLY | O_CREAT | O_TRUNC);
        ok = f && f.write("x", 1);
    }
    fs::remove(probe, e);
    return ok;
}

bool write_whole(const fs::path& file, const std::string& text) {
    const fs::path part = plus(file, ".new");
    std::error_code e;
    {
        File out(part, O_WRONLY | O_CREAT | O_TRUNC);
        if (!out || !out.write(text.data(), text.size()) || fsync(out.fd()) != 0 || !out.close()) {
            out.close();
            fs::remove(part, e);
            return false;
        }
    }
    fs::rename(part, file, e);
    sync(file.parent_path());
    return !e;
}

void sync(const fs::path& path) {
    const File f(path, O_RDONLY);
    if (f) fsync(f.fd());
}

}  // namespace folders
