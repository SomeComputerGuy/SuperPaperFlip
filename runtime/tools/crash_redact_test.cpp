// SPDX-License-Identifier: MPL-2.0
// What a crash log leaves out of its lines (crash_redact.h).
#include <string>

#include "crash_redact.h"
#include "system_test.h"

namespace {

std::string g_written;

std::string line(const char* home, const char* user, const std::string& text) {
    crash_context::Redactor r;
    r.initialize(home, user);
    g_written.clear();
    r.write(0, text, [](int, const char* part, size_t n) { g_written.append(part, n); });
    return g_written;
}

}  // namespace

void crash_redact_tests() {
    const auto linux_line = [](const std::string& text) { return line("/home/anna", "anna", text); };
    check(linux_line("open /home/anna/Games/a.iso failed") == "open ~/Games/a.iso failed" && linux_line("/home/anna") == "~" && linux_line("\"/home/anna\", 3") == "\"~\", 3", "a crash log has no home folder");
    check(linux_line("/home/annabel/x /home/bert/y") == "~/x ~/y", "nor one of somebody else");
    check(line("/mnt/data/anna/", "anna", "/mnt/data/anna/x /mnt/data/annas") == "~/x /mnt/data/<user>s", "wherever it is");
    check(linux_line("/run/media/bert/STICK/a /media/bert/b /Volumes/Berts/c") == "~/STICK/a ~/b ~/c", "nor the name of a drive's owner");
    const auto windows_line = [](const std::string& text) { return line("C:\\Users\\Anna Lee", "Anna Lee", text); };
    check(windows_line("C:\\Users\\Anna Lee\\AppData\\x.dll") == "~\\AppData\\x.dll" && windows_line("c:/users/anna lee/x") == "~/x" && windows_line("by ANNA LEE.") == "by <user>.", "on Windows in any spelling");
    check(line(nullptr, nullptr, "/storage/emulated/0/Roms/a /data/user/10/app/b") == "~/Roms/a ~/app/b", "on Android without a name");
    check(line("/home/pi", "pi", "pipeline of pi, api") == "pipeline of <user>, api", "a short name only where it stands alone");
    check(line("/", "", "a /b //") == "a /b //" && line("C:", "", "C:\\x") == "C:\\x", "a home that is a whole drive hides nothing");
    const std::string plain = "#03 pc 0x1f2e3d libc.so (abort+12)\n";
    check(linux_line(plain) == plain, "everything else stays as it is");
    const std::string filler(1020, 'x');
    check(linux_line(filler + "/home/anna/a " + filler) == filler + "~/a " + filler, "also in a long line");
}
