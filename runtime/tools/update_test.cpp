#include <archive.h>
#include <archive_entry.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>

#include <process.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "desktop/update_install.h"
#include "desktop/update_load.h"
#include "desktop/web.h"
#include "platform.h"
#include "recomp_table.h"

namespace fs = std::filesystem;
using namespace desktop::update_install;

const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;

void log_msg(const char* format, ...) {
    va_list a;
    va_start(a, format);
    vfprintf(stderr, format, a);
    fputc('\n', stderr);
    va_end(a);
}

namespace {

constexpr const char *kOldVersion = "0.7.0", *kNewVersion = "0.7.1", *kPackage = "superpaperflip-test";
constexpr int kEnded = 77, kRefused = 3;
#ifdef _WIN32
constexpr const char *kProgram = "SuperPaperFlip.exe";
#else
constexpr const char *kProgram = "superpaperflip";
#endif

using Files = std::map<std::string, std::string>;
int g_failed = 0, g_done = 0;
fs::path g_work;
std::string g_self;

void check(const std::string& what, bool ok) {
    g_done++;
    if (!ok) {
        printf("FAILED %s\n", what.c_str());
        fflush(stdout);
        g_failed++;
    }
}

std::string read(const fs::path& file) {
    std::ostringstream out;
    out << std::ifstream(file, std::ios::binary).rdbuf();
    return out.str();
}

void write(const fs::path& file, const std::string& bytes, bool program = false) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
    if (program) fs::permissions(file, (fs::perms)0755);
}

Files all(const fs::path& root) {
    Files found;
    for (const auto& f : fs::recursive_directory_iterator(root))
        if (f.is_regular_file()) found[f.path().lexically_relative(root).generic_string()] = read(f.path());
    return found;
}

void pause(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

void wipe(const fs::path& p) {
    std::error_code e;
    for (fs::recursive_directory_iterator it(p, e), end; !e && it != end; it.increment(e))
        if (it->is_regular_file()) fs::permissions(it->path(), fs::perms::owner_write, fs::perm_options::add);
    // Windows: a deleted file stays in its folder for as long as another program, a virus scanner for example, has it open
    for (int i = 0; i < 100; i++, pause(100)) {
        fs::remove_all(p, e);
        if (!e) return;
    }
    fs::remove_all(p);
}

int run(const fs::path& program, const std::vector<std::string>& words, bool wait = true) {
#ifdef _WIN32
    std::vector<std::wstring> wide = {L"\"" + program.wstring() + L"\""};
    for (const std::string& w : words) wide.push_back(L"\"" + fs::path(w).wstring() + L"\"");
    std::vector<const wchar_t*> pointers;
    for (const auto& w : wide) pointers.push_back(w.c_str());
    pointers.push_back(nullptr);
    return (int)_wspawnv(wait ? _P_WAIT : _P_NOWAIT, program.c_str(), pointers.data());
#else
    const pid_t child = fork();
    if (!child) {
        std::vector<char*> pointers = {(char*)program.c_str()};
        for (const std::string& w : words) pointers.push_back((char*)w.c_str());
        pointers.push_back(nullptr);
        execv(program.c_str(), pointers.data());
        _exit(127);
    }
    if (!wait) return 0;
    int status = 0;
    waitpid(child, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

struct Entry {
    std::string name, bytes;
    int type = AE_IFREG, mode = 0644;
};

void pack(const fs::path& file, const std::vector<Entry>& entries) {
    archive* a = archive_write_new();
#ifdef __linux__
    archive_write_set_format_pax_restricted(a);
    archive_write_add_filter_gzip(a);
#else
    archive_write_set_format_zip(a);
#endif
#ifdef _WIN32
    check("the archive is made", archive_write_open_filename_w(a, file.c_str()) == ARCHIVE_OK);
#else
    check("the archive is made", archive_write_open_filename(a, file.c_str()) == ARCHIVE_OK);
#endif
    for (const Entry& f : entries) {
        archive_entry* e = archive_entry_new();
        archive_entry_set_pathname(e, f.name.c_str());
        archive_entry_set_filetype(e, (unsigned)f.type);
        archive_entry_set_perm(e, (unsigned short)f.mode);
        if (f.type == AE_IFLNK) archive_entry_set_symlink(e, f.bytes.c_str());
        else archive_entry_set_size(e, (int64_t)f.bytes.size());
        archive_write_header(a, e);
        if (f.type == AE_IFREG) archive_write_data(a, f.bytes.data(), f.bytes.size());
        archive_entry_free(e);
    }
    archive_write_free(a);
}

#ifdef _WIN32
void hold(const fs::path& file, int ms) {
    const HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    std::thread([h, ms] {
        pause(ms);
        CloseHandle(h);
    }).detach();
}
#endif

int child(int argc, char** argv) {
    Program p{(Kind)atoi(argv[2]), fs::path(argv[3])};
    const std::string step = argv[1], version = read(p.file).ends_with("NEW") ? kNewVersion : kOldVersion;
    if (step == "--repair") {
        repair(p, kPackage, version);
        return 0;
    }
    if (step == "--updated") {
        const fs::path aside = p.file.parent_path() / (p.file.stem().string() + ".old.exe");
        repair(p, kPackage, version);
        const bool left = left_over(p, version) && fs::exists(aside);
        int tries = 0;
        for (; tries < 10 && left_over(p, version); tries++) {
            pause(1000);
            repair(p, kPackage, version);
        }
        write(argv[4], (left ? "in use, " : "") + std::string(left_over(p, version) || fs::exists(aside) ? "left over" : "clean"));
        return 0;
    }
    const std::string more = argc > 5 ? argv[5] : "";
    int left = argc > 4 ? atoi(argv[4]) : -1;
    const bool refuse = more == "refuse";
    const Move move = [&](const fs::path& from, const fs::path& to) {
        if (left-- != 0) return move_when_free(from, to);
        if (refuse) return false;
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), kEnded);
#endif
        _exit(kEnded);
    };
    const Update u{kPackage, kOldVersion, kNewVersion};
    if (!can_replace(p) || !take(p)) return 4;
    if (unpack(p, u) != Unpacked::Done) return 5;
#ifdef _WIN32
    if (more == "held") {
        hold(place(p) / "new" / kProgram, 1000);
        hold(place(p) / "new" / "data.bin", 4000);
        hold(p.file.parent_path() / "source.txt", 1000);
    }
#endif
    const bool done = swap(p, u, move);
    leave(p);
    if (done && more == "start") {
        run(p.file, {"--updated", argv[2], argv[3], argv[6]}, false);
        pause(2500);
    }
    return done ? 0 : kRefused;
}

#ifdef __APPLE__

void make_bundle(const fs::path& bundle, const std::string& program) {
    write(bundle / "Contents/MacOS/superpaperflip", program, true);
    write(bundle / "Contents/Info.plist", "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict><key>CFBundleIdentifier</key><string>io.github.somecomputerguy.updatetest</string>"
                                          "<key>CFBundleExecutable</key><string>superpaperflip</string><key>CFBundlePackageType</key><string>APPL</string></dict></plist>\n");
    check("signed " + bundle.string(), run("/usr/bin/codesign", {"--force", "--sign", "-", bundle.string()}) == 0);
}

void bundles() {
    const fs::path root = g_work / "Приложения 日本", app = root / "SuperPaperFlip 1.app", made = g_work / "made";
    const Program p{Kind::Bundle, app};
    for (const bool damaged : {false, true}) {
        wipe(g_work);
        make_bundle(app, g_self);
        make_bundle(made / "SuperPaperFlip.app", g_self);
        write(made / "SuperPaperFlip.app/Contents/Resources/new.txt", "NEW");
        check("signed again", run("/usr/bin/codesign", {"--force", "--sign", "-", (made / "SuperPaperFlip.app").string()}) == 0);
        if (damaged) write(made / "SuperPaperFlip.app/Contents/Resources/new.txt", "NEVER");
        check("marked", run("/usr/bin/xattr", {"-w", "io.github.somecomputerguy.test", "x", (made / "SuperPaperFlip.app/Contents/Resources/new.txt").string()}) == 0);
        write(root / "portable/data/save.txt", "mine");
        write(made / "recomplauncher.json", "{}");
        fs::create_directory(place(p));
        check("packed", run("/usr/bin/ditto", {"-c", "-k", "--norsrc", "--noextattr", made.string(), download(p).string()}) == 0);
        const Files before = all(app);
        const int result = run(app / "Contents/MacOS/superpaperflip", {"--swap", "2", app.string()});
        if (damaged) {
            check("a bundle with a wrong signature is refused", result == 5 && all(app) == before);
            continue;
        }
        check("the running bundle is replaced: " + std::to_string(result), result == 0 && all(app) == all(made / "SuperPaperFlip.app"));
        check("the new bundle is whole", run("/usr/bin/codesign", {"--verify", "--deep", "--strict", app.string()}) == 0);
        check("the new bundle starts", run(app / "Contents/MacOS/superpaperflip", {"--repair", "2", app.string()}) == 0);
        check("nothing is left over", !fs::exists(place(p)) && read(root / "portable/data/save.txt") == "mine");
    }
}

#else

void folders_replaced() {
    const fs::path root = g_work / "Ж ü 日本 program", program = root / "Мой SuperPaperFlip.exe";
    const Program p{Kind::Folder, program};
    const std::string top = std::string(kPackage) + "-v" + kNewVersion + "/", name = program.filename().string();
    const Files mine = {{"portable/data/save.txt", "mine"}, {"game/disc.rvz", "mine too"}, {"notes.txt", "keep"}};
    Files before = mine, after = mine;
    before.insert({{name, g_self}, {"data.bin", g_self + "1"}, {"licenses.txt", "same"}, {"source.txt", "old text"}});
    after.insert({{name, g_self + "NEW"}, {"data.bin", g_self + "22"}, {"licenses.txt", "same"}, {"source.txt", "new text"}, {"added.txt", "added"}});
    const std::vector<Entry> good = {{top, "", AE_IFDIR, 0755}, {top + kProgram, g_self + "NEW", AE_IFREG, 0755}, {top + "data.bin", g_self + "22"},
                                     {top + "licenses.txt", "same"}, {top + "source.txt", "new text"}, {top + "added.txt", "added"}};
    bool read_only = false;
    const auto prepare = [&](const std::vector<Entry>& entries) {
        wipe(root);
        for (const auto& [file, bytes] : before) write(root / file, bytes, file == name);
        if (read_only)
            for (const char* file : {name.c_str(), "data.bin", "source.txt"}) fs::permissions(root / file, (fs::perms)0222, fs::perm_options::remove);
        fs::create_directory(place(p));
        pack(download(p), entries);
    };
    const auto start = [&](const char* step, const std::vector<std::string>& more = {}) {
        const fs::path aside = root / (program.stem().string() + ".old.exe"), own = fs::exists(program) ? program : aside;
        std::vector<std::string> words = {step, "0", own.string()};
        words.insert(words.end(), more.begin(), more.end());
        return run(own, words);
    };
    int steps, missing;
    const auto every_step = [&] {
        for (steps = missing = 0;; steps++) {
            prepare(good);
            const int result = start("--swap", {std::to_string(steps)});
            const std::string at = std::string(read_only ? "read-only, " : "") + "ended at step " + std::to_string(steps);
            missing += !fs::exists(program);
            const bool committed = fs::exists(program) && read(program).ends_with("NEW");
            check(at + ": result " + std::to_string(result), result == kEnded || (result == 0 && committed));
            check(at + ": the next start works", start("--repair") == 0);
            start("--repair");
            std::error_code e;
            if (!committed) fs::remove(download(p), e);
            fs::remove(place(p), e);
            const Files now = all(root);
            check(at + ": all files " + (committed ? "new" : "old"), now == (committed ? after : before));
            if (now != (committed ? after : before))
                for (const auto& [file, bytes] : now) printf("  %s %zu\n", file.c_str(), bytes.size());
            if (result != kEnded) break;
            prepare(good);
            check(at + ": a refused step is told", start("--swap", {std::to_string(steps), "refuse"}) == kRefused);
            wipe(place(p));
            check(at + ": a refused step changes nothing", all(root) == before);
        }
        check("every step was tried", steps >= 4);
        printf("folder%s: %d steps, the program was missing after %d of them\n", read_only ? ", read-only files" : "", steps, missing);
    };
    every_step();
    read_only = true;
    every_step();
    read_only = false;

    prepare(good);
    const fs::path report = g_work / "report.txt";
    check("updated and started again", start("--swap", {"-1", "start", report.string()}) == 0);
    for (int i = 0; i < 150 && !fs::exists(report); i++) pause(200);
    pause(200);
#ifdef _WIN32
    const char* const expected = "in use, clean";
#else
    const char* const expected = "clean";
#endif
    check("the new program cleans up while the old one still runs: " + read(report), read(report) == expected);
    check("nothing is left over", all(root) == after && !fs::exists(place(p)));
#ifdef _WIN32
    prepare(good);
    check("files held by another program", start("--swap", {"-1", "held"}) == 0 && start("--repair") == 0 && all(root) == after);
#endif

    const auto refused = [&](const std::string& what, Entry bad, bool alone = false) {
        std::vector<Entry> entries = good;
        if (alone) entries.erase(entries.begin() + 1);
        else entries.push_back(std::move(bad));
        prepare(entries);
        check(what + " is refused", start("--swap") == 5);
        wipe(place(p));
        check(what + " changes nothing", all(root) == before && !fs::exists(g_work / "out.txt") && !fs::exists(root.parent_path() / "out.txt"));
    };
    refused("a path with ..", {top + "../out.txt", "x"});
    refused("a path out of the folder", {"../out.txt", "x"});
    refused("a full path", {(g_work / "out.txt").generic_string(), "x"});
    refused("another folder", {"other/out.txt", "x"});
    refused("a file in a folder", {top + "portable/data/save.txt", "x"});
    refused("a backslash", {top + "..\\out.txt", "x"});
    refused("a drive", {top + "C:out.txt", "x"});
    refused("a link", {top + "link", "../out.txt", AE_IFLNK});
    refused("a file twice", {top + "added.txt", "x"});
    refused("an archive without the program", {}, true);
    prepare(good);
    fs::resize_file(download(p), fs::file_size(download(p)) / 2);
    check("half an archive is refused", start("--swap") == 5);

    prepare(good);
    fs::remove(root / "source.txt");
    fs::create_directory(root / "source.txt");
    check("a folder in the way", start("--swap") == kRefused && fs::is_directory(root / "source.txt") && read(program) == g_self);

    prepare(good);
    check("held by another copy: ready", take(p));
    check("held by another copy: refused", start("--swap") == 4);
    leave(p);
    check("free again", start("--swap") == 0);
}

void images() {
#ifdef __linux__
    const fs::path root = g_work / "Ж ü 日本 image", image = root / "superpaperflip-linux-x86_64-v0.7.0.AppImage";
    const Program p{Kind::Image, image};
    std::string next = "\x7F" "ELF    AI\x02";
    next += "NEW";
    for (const int mode : {0755, 0700, 0644}) {
        wipe(root);
        write(image, g_self);
        fs::permissions(image, (fs::perms)mode);
        write(download(p), next);
        const Update u{kPackage, kOldVersion, kNewVersion};
        check("image taken", can_replace(p) && take(p) && unpack(p, u) == Unpacked::Done && swap(p, u));
        leave(p);
        check("image replaced", read(image) == next && fs::status(image).permissions() == (fs::perms)(mode | 0100));
        Program again = p;
        repair(again, kPackage, kNewVersion);
        check("image: nothing is left over", !fs::exists(place(p)));
    }
    write(download(p), "<html>");
    check("no image is refused", unpack(p, {}) == Unpacked::Damaged && read(image) == next);
#endif
}

#endif

std::string asset(const std::string& file, int size) {
    return R"({"name":")" + file + R"(","state":"uploaded","size":)" + std::to_string(size) + R"(,"digest":"sha256:)" + std::string(64, 'a') + R"(","browser_download_url":"https://github.com/x"})";
}

std::string release(const std::string& tag, bool pre, bool draft, const std::string& notes, const std::string& file) {
    const auto yes = [](bool b) { return std::string(b ? "true" : "false"); };
    return R"({"tag_name":")" + tag + R"(","draft":)" + yes(draft) + R"(,"prerelease":)" + yes(pre) + R"(,"body":")" + notes + R"(","assets":[)" + asset(file, 5) + "]}";
}

void answers() {
    using update::Found, update::newer;
    check("versions in their order", newer("0.0.2-alpha", "0.0.1-alpha") && newer("0.0.2", "0.0.2-alpha") && newer("0.0.10", "0.0.9") && newer("0.1.0-alpha", "0.0.9") &&
                                         newer("1.0.0-beta", "1.0.0-alpha") && !newer("0.0.2-alpha", "0.0.2") && !newer("0.0.2-alpha", "0.0.2-alpha") && !newer("nightly", "0.0.1"));
    const update::Package package{"test", ".zip", "abc"};
    update::Release r;
    const std::string notes = R"(**Alpha**\n\n**New since v0.0.1**\n\n- One\n\n**Fixed**\n\n- Two\n\n**Which file**\n\n| a | b |\n<!-- test code abc -->)";
    const std::string alpha = release("v0.0.3-alpha", true, false, notes, "test-v0.0.3-alpha.zip"), older = release("v0.0.2", false, false, "", "test-v0.0.2.zip"),
                      draft = release("v0.0.4", false, true, "", "test-v0.0.4.zip"), other = release("v0.0.5", false, false, "", "other-v0.0.5.zip");
    const std::string all = "[" + draft + "," + alpha + "," + older + "]";
    check("the newest one with alphas", find(all, "0.0.1", package, true, r) == Found::Newer && r.version == "0.0.3-alpha" && r.size == 5 && !r.prepares);
    check("only what is new is shown: " + r.notes, r.notes == "New since v0.0.1\n\n- One\n\nFixed\n\n- Two");
    check("the newest one without alphas", find(all, "0.0.1", package, false, r) == Found::Newer && r.version == "0.0.2" && r.prepares);
    check("nothing newer", find(all, "0.0.3-alpha", package, true, r) == Found::Nothing);
    check("no file for this system", find("[" + other + "]", "0.0.1", package, true, r) == Found::NoFile && r.version == "0.0.5");
    const std::string linux_files = R"([{"tag_name":"v0.0.6","draft":false,"prerelease":false,"body":"","assets":[)" + asset("test-v0.0.6.AppImage", 7) + "," + asset("test-v0.0.6.flatpak", 8) + "," + asset("test-v0.0.6.tar.gz", 9) + "]}]";
    bool own = true;
    for (const auto& [ending, size] : {std::pair{".AppImage", 7u}, {".flatpak", 8u}, {".tar.gz", 9u}}) own &= find(linux_files, "0.0.1", {"test", ending, "abc"}, true, r) == Found::Newer && r.size == size;
    check("an AppImage, a Flatpak and the plain program each find their own file", own);
    check("not an answer", find("<html>", "0.0.1", package, true, r) == Found::Unreadable);
}

// The newest release on GitHub: found, loaded and put in the place of this program.
void online() {
    using namespace desktop;
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> done{0};
#ifdef __linux__
    const update::Package package{update_load::kName, ".tar.gz", ""};
#else
    const update::Package package{update_load::kName, ".zip", ""};
#endif
    check("the system can load from the internet", web::available());
    const update_load::Check found = update_load::check("0.0.0-alpha", package, true, 0, stop);
    const char* const mark = getenv("GITHUB_ACTIONS") ? "::warning::" : "";  // GitHub shows it on the page of the run
    if (found.seen == update::Found::Limited) return (void)printf("%sNOT TESTED: GitHub answers this address no more questions for now\n", mark);
    if (found.seen == update::Found::NoFile) return (void)printf("%sNOT TESTED: %s has no file for this system yet\n", mark, found.release.version.c_str());
    check("a newer version is there", found.seen == update::Found::Newer);
    if (found.seen != update::Found::Newer) return;
#ifdef __APPLE__
    const fs::path app = g_work / "online/SuperPaperFlip.app", program = app / "Contents/MacOS/superpaperflip";
    make_bundle(app, g_self);
    const Program p{Kind::Bundle, app};
#else
    const fs::path program = g_work / "online" / kProgram;
    write(program, g_self, true);
    const Program p{Kind::Folder, program};
#endif
    check("its place", can_replace(p) && take(p));
    check("loaded", update_load::load(found.release, download(p), done, stop) == update_load::Result::Done && done == found.release.size && update_load::holds(download(p), found.release));
    const Update u{package.name, "0.0.0-alpha", found.release.version};
    check("unpacked", unpack(p, u) == Unpacked::Done);
    check("in its place", swap(p, u) && read(program) != g_self && fs::file_size(program) > 1 << 20);
    leave(p);
    printf("%s loaded and installed\n", found.release.version.c_str());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 3) return child(argc, argv);
    const bool internet = argc == 3 && !strcmp(argv[2], "online");
    if (argc != 2 && !internet) return 2;
    g_work = fs::absolute(argv[1]);
    g_self = read(platform::program_file());
    wipe(g_work);
    answers();
    if (internet) online();
#ifdef __APPLE__
    bundles();
#else
    folders_replaced();
    images();
#endif
    wipe(g_work);
    printf("%d checks, %d failed\n", g_done, g_failed);
    return g_failed != 0;
}
