// SPDX-License-Identifier: MPL-2.0
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>

#include "disc/partition.h"
#include "gx/pipe.h"
#include "system/machine.h"
#include "system/state.h"
#include "system_test.h"

namespace fs = std::filesystem;

namespace {

bool fits(const std::function<void(console::Machine&, gx::Pipe::State&)>& change) {
    const auto machine = std::make_unique<console::Machine>();
    gx::Pipe::State pipe;
    change(*machine, pipe);
    return console::counts_fit(*machine, pipe);
}

void write(const fs::path& file, const std::string& data) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << data;
}

std::string number(uint32_t v) { return {(char)(v >> 24), (char)(v >> 16), (char)(v >> 8), (char)v}; }

bool opens(const fs::path& folder, const std::string& name) {
    fs::remove_all(folder);
    std::string boot(0x440, 0);
    boot.replace(0x420, 8, number(0x1000) + number(0x2000));
    write(folder / "sys/boot.bin", boot);
    write(folder / "sys/bi2.bin", std::string(0x2000, 0));
    for (const char* file : {"sys/apploader.img", "sys/main.dol", "tmd.bin", "files/a.bin", "secret.bin"}) write(folder / file, "12345678");
    write(folder / "sys/fst.bin", number(0x01000000) + number(0) + number(2) + number(0) + number(0x3000) + number(8) + name + std::string(1, 0));
    std::string err;
    return disc::open_folder(folder.string(), err, nullptr) != nullptr;
}

}  // namespace

void untrusted_tests(const std::string& folder) {
    using console::Machine;
    using State = gx::Pipe::State;
    check(fits([](Machine&, State&) {}), "a save state with sound counts fits");
    check(fits([](Machine& m, State& p) { m.ios.reply_count = m.ios.waiting = 32, m.sound.later_count = m.sound.mail_count = 8, m.graphics.signal_count = 32, p.held = 31, p.position = 0x1FFFFFE0; }), "also when all is full");
    check(!fits([](Machine&, State& p) { p.held = 32; }) && !fits([](Machine&, State& p) { p.position = 0x20000000; }) && !fits([](Machine&, State& p) { p.end = 1; }), "not with a pipe outside its bounds");
    check(!fits([](Machine& m, State&) { m.ios.reply_count = 33; }) && !fits([](Machine& m, State&) { m.ios.waiting = 1; }), "nor with too many answers on their way");
    check(!fits([](Machine& m, State&) { m.ios.reply_count = 1, m.ios.replies[0].length = 64, m.ios.replies[0].target = 0x93FFFFE0; }) && fits([](Machine& m, State&) { m.ios.reply_count = 1, m.ios.replies[0].length = 32, m.ios.replies[0].target = 0x93FFFFE0; }), "nor with a read past the memory");
    check(!fits([](Machine& m, State&) { std::fill(std::begin(m.ios.files[3].path), std::end(m.ios.files[3].path), 'x'); }), "nor with a name without an end");
    check(!fits([](Machine& m, State&) { m.sound.later_count = 9; }) && !fits([](Machine& m, State&) { m.sound.mail_count = 9; }) && !fits([](Machine& m, State&) { m.graphics.signal_count = 33; }), "nor with too many reports");
    const fs::path disc = fs::path(folder) / "untrusted-disc";
    check(opens(disc, "a.bin"), "an unpacked disc opens");
    bool refused = true;
    for (const char* name : {"../secret.bin", "..", ".", "", "..\\secret.bin", "/a.bin", "C:a.bin"}) refused &= !opens(disc, name);
    check(refused, "not with names that lead out of its folder");
    fs::remove_all(disc);
}
