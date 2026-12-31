// SPDX-License-Identifier: MPL-2.0
// The folder with the save files: what stays there when a write fails or the program ends in the middle of it.
#include <cstddef>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>

#include "runtime.h"
#include "system/ios.h"
#include "system/save_file.h"
#include "system/saves.h"
#include "system_test.h"

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

namespace {

Bytes read(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

size_t count(const std::string& folder) {
    std::error_code e;
    size_t n = 0;
    for (fs::directory_iterator it(folder, e), end; !e && it != end; it.increment(e)) n++;
    return n;
}

}  // namespace

void save_tests(const std::string& folder) {
    using namespace console;
    std::map<std::string, Bytes> files;
    std::string err;
    check(saves::read(folder, files, err) && files.empty(), "a new folder for save files " + err);
    bool good = true;
    for (int i = 1; i <= 14; i++) good &= saves::write(folder, "slot", Bytes(100, (uint8_t)i));
    check(good && read(folder + "/slot") == Bytes(100, 14), "a save file is written");
    check(count(folder + "/backups") == saves::kBackups && read(folder + "/backups/slot.13") == Bytes(100, 13) && read(folder + "/backups/slot.4") == Bytes(100, 4), "the last ones are kept");

    std::ofstream(folder + "/slot.new") << "half";  // what a write leaves that did not end
    check(saves::read(folder, files, err) && files.size() == 1 && files["slot"] == Bytes(100, 14) && !fs::exists(folder + "/slot.new"), "half a file is not read");

    {  // several threads at once: every write succeeds, and what is there is always one of them
        const std::string busy = folder + "/busy";
        std::atomic<int> bad{0};
        std::vector<std::thread> threads;
        std::map<std::string, Bytes> none;
        saves::read(busy, none, err);
        for (int t = 0; t < 4; t++) threads.emplace_back([&, t] { for (int i = 0; i < 40; i++) bad += !saves::write(busy, "slot", Bytes(5000 + t, (uint8_t)t)); });
        for (std::thread& t : threads) t.join();
        const Bytes last = read(busy + "/slot");
        check(!bad && last.size() >= 5000 && last == Bytes(last.size(), (uint8_t)(last.size() - 5000)) && count(busy + "/backups") <= saves::kBackups, "several threads write one save file");
        fs::remove_all(busy);
    }

    // as the game does it: an empty file in its folder, the contents in another place, then the change of name
    nand::clear();
    nand::add_folder("/tmp");
    constexpr uint32_t kPaths = 0x80100000;
    check(nand::keep_on_device("/title/data", folder, err) && nand::find("/title/data/slot"), "the console has the save files " + err);
    const auto move = [&](const char* from, const char* to) {
        memset(ppc_ptr(kPaths), 0, 128), strcpy((char*)ppc_ptr(kPaths), from), strcpy((char*)ppc_ptr(kPaths + 64), to);
        const int32_t result = nand::control(8, kPaths, 0, 0);
        return nand::settle() ? result : nand::kBroken;
    };
    nand::add("/title/data/slot2", {});
    nand::add("/tmp/slot2", Bytes(50, 7));
    check(!fs::exists(folder + "/slot2") && move("/tmp/slot2", "/title/data/slot2") == 0 && read(folder + "/slot2") == Bytes(50, 7) && nand::find("/title/data/slot2")->size() == 50,
          "a save file moves from the console to the device");
    *nand::find("/title/data/slot2") = Bytes(50, 8), nand::changed("/title/data/slot2");
    check(nand::closed("/title/data/slot2") == 0 && nand::settle() && read(folder + "/slot2") == Bytes(50, 8), "a save file that was written to is on the device when it is closed");

    // a folder where the new file should go: the write fails, and nothing else changes
    fs::create_directories(folder + "/slot.new/in the way");
    nand::add("/tmp/slot", Bytes(9, 9));
    const uint32_t told = nand::not_kept();
    check(move("/tmp/slot", "/title/data/slot") == nand::kBroken && read(folder + "/slot") == Bytes(100, 14) && *nand::find("/title/data/slot") == Bytes(100, 14) && nand::find("/tmp/slot"),
          "the game is told when a save file cannot be written, and the old one stays");
    check(nand::not_kept() == told + 1, "so is the player");
    fs::remove_all(folder + "/slot.new");
    check(move("/tmp/slot", "/title/data/slot") == 0 && read(folder + "/slot") == Bytes(9, 9), "it can be written again afterwards");
    nand::clear();

    // files that the game would take for a game of level 0
    const Bytes unused = save_file::unused();
    const auto with = [](Bytes s, size_t at, uint8_t value) {
        s[1] = 0, s[at] = value;
        uint32_t sum = 4 * 0xFF;
        for (size_t i = 0; i < 0x25B0; i++) sum += s[i];
        for (int i = 0; i < 4; i++) s[0x25B0 + i] = (uint8_t)(sum >> (24 - 8 * i)), s[0x25B4 + i] = (uint8_t)~s[0x25B0 + i];
        return s;
    };
    const Bytes used = with(unused, 0x1B17, 12), foreign = with(used, 0x1B70, 0x70);
    const save_file::Look look = save_file::look(used);
    check(save_file::look(unused).state == save_file::State::Unused && look.state == save_file::State::Used && look.level == 12 && look.sound, "the sums of a save file");
    check(save_file::look(foreign).state == save_file::State::Used && !save_file::look(foreign).sound, "an item that the game does not know");
    check(save_file::look({}).state == save_file::State::Damaged && save_file::look(Bytes(save_file::kSize)).state == save_file::State::Damaged, "an empty file and one of zeros are damaged");
    const auto game_sum = [](const Bytes& s) { uint32_t n = 0; for (const uint8_t b : s) n += b; return n; };
    const auto kept_sum = [](const Bytes& s) { return (uint32_t)s[0x25B0] << 24 | (uint32_t)s[0x25B1] << 16 | (uint32_t)s[0x25B2] << 8 | s[0x25B3]; };
    check(game_sum(used) == kept_sum(used) && game_sum(save_file::damaged()) != kept_sum(save_file::damaged()), "the game sees the difference itself");
    saves::write(folder, "wiimario00", used), saves::write(folder, "wiimario01", {}), saves::write(folder, "wiimario02", Bytes(save_file::kSize));
    check(nand::keep_on_device("/title/data", folder, err) && *nand::find("/title/data/wiimario00") == used && *nand::find("/title/data/wiimario01") == save_file::damaged() &&
              *nand::find("/title/data/wiimario02") == save_file::damaged() && read(folder + "/wiimario01").empty(), "the game gets a damaged file as one that it calls so, and the device keeps it");
    nand::clear();

    const auto played = [&](uint32_t minutes, uint8_t level) {
        Bytes s = used;
        for (int i = 0; i < 4; i++) s[0x1C + i] = (uint8_t)(minutes * 3600 >> (24 - 8 * i));
        return with(s, 0x1B17, level);
    };
    const std::string stays = folder + "/stays";
    saves::read(stays, files, err);
    check(save_file::look(played(600, 1)).minutes == 600, "the time played");
    good = saves::write(stays, "wiimario00", played(600, 1)) && saves::write(stays, "wiimario00", played(610, 1)) && saves::write(stays, "wiimario00", unused);
    for (int i = 1; i <= 14; i++) good &= saves::write(stays, "wiimario00", played(i, 2));
    check(good && read(stays + "/backups/wiimario00.2.kept") == played(610, 1) && count(stays + "/backups") == saves::kBackups + 1, "a long game under a new one stays");
    good = saves::write(stays, "wiimario00", played(100, 3)) && saves::remove(stays, "wiimario00");
    check(good && count(stays + "/backups") == saves::kBackups + 2 && !fs::exists(stays + "/backups/wiimario00.2"), "so does one that is deleted");
}
