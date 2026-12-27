// SPDX-License-Identifier: MPL-2.0
#include "mods.h"

#include <algorithm>
#include <atomic>
#include <cstring>

#include "../guest_map.h"

namespace mods {

namespace {

std::atomic<int> skip_fade{1}, intro_skip{0}, instant_text{0};

const struct { const char* name; std::atomic<int>* value; } kOptions[] = {
    {"skip_fade", &skip_fade}, {"intro_skip", &intro_skip}, {"instant_text", &instant_text}};

uint32_t g_story;  // where the program has it

bool on(const std::atomic<int>& option) { return option.load(std::memory_order_relaxed) != 0; }

// ---- the screens before the game: health and safety, "hold the Wii Remote sideways"

// Step 0 fades the first one in: now it makes the picture black at once, with the fade of step 8.
void first_fade(Cpu* c) {
    if (on(skip_fade)) c->r[3] = 18, c->r[4] = 1;
}
// Step 2 lets the game load its common files and shows the screen until a button is pressed, which counts after 1250 ms.
void button_time(Cpu* c) {
    if (on(skip_fade)) c->r[6] = 0;
}
void button_pressed(Cpu* c) {  // the branch for none is not taken
    if (on(skip_fade)) c->cr[2] = 0;
}
// It goes on to step 9, which waits until the files are there and then looks for the save file.
void next_screen(Cpu* c) {
    if (on(skip_fade)) c->r[3] += 6;
}

// ---- a new game

// seqSetSeq(3, "aa1_01", "pro_1_1"): the story's beginning up to Flipside. Its scenes leave nothing behind but the number
// of the story's step, 2, with which Flipside's first scene starts.
void new_game(Cpu* c) {
    if (!on(intro_skip)) return;
    memcpy(ppc_ptr(guestmap::kModBase), "mac_02", 7);
    c->r[4] = guestmap::kModBase, c->r[5] = 0;
    st32(g_story, 2);
}

// ---- speech bubbles

// As if the player held the button that writes a page at once (4), except where the text does not allow it (0x80).
void write_page(Cpu* c) {
    if (on(instant_text) && !(c->r[3] & 0x80)) c->r[3] |= 4;
}

constexpr uint32_t kAll = 0xFFFFFFFF, kCall = 0xFC000003;

}  // namespace

const std::vector<Place> kPlaces = {
    {"seq_logoMain", 0x128, 0x48000001, kCall, first_fade}, {"seq_logoMain", 0x1C4, 0x7C662010, kAll, button_time},
    {"seq_logoMain", 0x1E8, 0x41820014, kAll, button_pressed}, {"seq_logoMain", 0x1F0, 0x38030001, kAll, next_screen},
    {"seq_loadMain", 0x8C, 0x48000001, kCall, new_game}, {"seq_loadMain", 0xF4, 0x48000001, kCall, new_game},
    {"msgMain", 0x1C4, 0x5460077B, kAll, write_page}, {"msgMain", 0x3C0, 0x5460077B, kAll, write_page}};

bool find_sites(const recomp::Program& program, const console::Map& map, std::vector<recomp::Site>& sites, std::string& err) {
    sites.clear();
    const auto find = [&](const char* name, uint32_t& at) {
        const auto it = map.find(name);
        if (it == map.end()) return err = std::string("the program's map has no ") + name, false;
        return at = it->second, true;
    };
    if (!find("story", g_story)) return false;
    const auto word = [&](uint32_t a) { return program.inText(a) ? program.word(a) : 0; };
    uint32_t at = 0;
    for (const Place& s : kPlaces) {
        if (!find(s.function, at)) return false;
        const auto good = [&](uint32_t offset) { return (word(at + offset) & s.mask) == s.code; };
        if (!good(s.offset)) return err = std::string("the program is not as expected in ") + s.function, false;
        sites.push_back({at + s.offset, s.run});
    }
    std::sort(sites.begin(), sites.end(), [](const auto& a, const auto& b) { return a.address < b.address; });
    return true;
}

bool set_option(const std::string& name, int value) {
    for (const auto& o : kOptions)
        if (name == o.name) return o.value->store(value, std::memory_order_relaxed), true;
    return false;
}

}  // namespace mods
