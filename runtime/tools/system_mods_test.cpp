// SPDX-License-Identifier: MPL-2.0
// The player's changes to the game: found by the names in a program's map, and what they do to the registers.
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "recomp/program.h"
#include "runtime.h"
#include "system/mods.h"
#include "system_test.h"

namespace {

constexpr uint32_t kCode = 0x80100000, kEach = 0x2000, kStory = 0x80601000;

uint32_t at(const console::Map& map, const char* function, uint32_t offset) { return map.at(function) + offset; }

void game_changes(const console::Map& map, const std::map<uint32_t, PpcFunc>& sites) {
    Cpu c = {};
    const auto run = [&](const char* function, uint32_t offset) { sites.at(at(map, function, offset))(&c); };
    mods::set_option("skip_fade", 1);
    c.r[3] = 1, c.r[4] = 750;
    run("seq_logoMain", 0x128);
    check(c.r[3] == 18 && c.r[4] == 1, "the first screen is black at once");
    mods::set_option("intro_skip", 1);
    c.r[4] = 0x80000000, c.r[5] = 0x80000010;
    run("seq_loadMain", 0x8C);
    check(!strcmp((const char*)ppc_ptr(c.r[4]), "mac_02") && !c.r[5] && ld32(kStory) == 2, "a new game starts in Flipside");
    mods::set_option("instant_text", 1);
    c.r[3] = 0x20;
    run("msgMain", 0x1C4);
    bool good = c.r[3] == 0x24;
    c.r[3] = 0x80;
    run("msgMain", 0x3C0);
    check(good && c.r[3] == 0x80, "a page is written at once where the text allows it");
}

}  // namespace

void mods_tests() {
    console::Map map = {{"story", kStory}};
    for (const mods::Place& k : mods::kPlaces) map.insert({k.function, kCode + kEach * (uint32_t)map.size()});
    const auto program = [&](uint32_t wrong) {
        recomp::Section text{kCode, true, std::vector<uint8_t>(kEach * (map.size() + 1))};
        for (const mods::Place& k : mods::kPlaces) {
            const uint32_t a = at(map, k.function, k.offset), code = a == wrong ? 0 : k.code;
            for (int i = 0; i < 4; i++) text.bytes[a - kCode + i] = (uint8_t)(code >> (24 - 8 * i));
        }
        recomp::Program p;
        p.add(std::move(text));
        return p;
    };
    std::vector<recomp::Site> found;
    std::string err;
    check(mods::find_sites(program(0), map, found, err) && found.size() == mods::kPlaces.size(), "the places for the player's changes are found " + err);
    std::vector<recomp::Site> none;
    check(!mods::find_sites(program(at(map, "msgMain", 0x1C4)), map, none, err) && err.find("msgMain") != err.npos, "a program with other code is refused");
    console::Map less = map;
    less.erase("seq_loadMain");
    check(!mods::find_sites(program(0), less, none, err) && err.find("seq_loadMain") != err.npos, "a map without a function is refused");

    mods::set_option("skip_fade", 0);
    Cpu before = {};
    for (int i = 0; i < 32; i++) before.r[i] = 0x80600000 + 0x100 * i, before.f[i] = {1.5 + i, 2.5 + i}, before.cr[i] = i & 1;
    std::vector<uint8_t> memory(ppc_ptr(kStory), ppc_ptr(kStory) + 0x8000);
    bool same = true;
    for (const recomp::Site& s : found) {
        Cpu c = before;
        s.run(&c);
        same &= !memcmp(&c, &before, sizeof c);
    }
    check(same && !memcmp(memory.data(), ppc_ptr(kStory), memory.size()), "with every switch off nothing changes");
    check(!mods::set_option("no such switch", 1), "an unknown switch is refused");

    std::map<uint32_t, PpcFunc> sites;
    for (const recomp::Site& s : found) sites[s.address] = s.run;
    game_changes(map, sites);
}
