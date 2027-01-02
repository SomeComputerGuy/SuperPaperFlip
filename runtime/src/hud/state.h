// SPDX-License-Identifier: MPL-2.0
// What a second screen has to know of the running game, read from its memory once in each of its steps. The game's code stays as it is.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>

#include "../recomp/program.h"
#include "../system/natives.h"

namespace hud {

// What the game is doing; the first that fits counts.
enum class Moment : uint8_t {
    Start, Home, Logo, Title, Files, Over,
    Change,     // from room to room
    Menu,       // of "+", of "-", the quick one, or what was chosen there is being done (State::menu)
    Search,     // Tippi's
    Window,     // level-up, charm
    Message,    // the world stands still for an item, a key, saving
    Door,       // or a pipe: the player goes through
    Talk, Scene, Play
};
const char* name(Moment m);

enum Sequence : int32_t { kNone = -1, kLogo, kTitle, kGame, kChange, kOver, kFiles };
enum Menu : int32_t { kNoMenu = 0, kQuickMenu = 0x0A, kNewCharacter = 0x14, kNewPixl = 0x1E, kUsesItem = 0x28, kItemRuns = 0x29, kPlusMenu = 0x32, kMinusMenu = 0x3C };

// What the game lays over its picture as a room goes or comes
struct Fade {
    enum Shape : int32_t { kPlain, kMario, kKeyhole, kCircle };  // what of the picture is still seen
    int32_t shape;
    float closed;      // 0 to 1
    float x, y;        // the middle of the shape, as parts of the picture
    uint32_t colour;   // 0xRRGGBB
};

struct State {
    uint32_t steps;    // since the start; 0: nothing was read yet
    uint32_t files;    // times that the game was at its title or its files
    uint32_t loads;    // states of the player that were loaded meanwhile: nothing from before counts then
    Moment moment;
    bool went_black;   // the picture was covered since the last look, if only for a moment
    bool deep;         // 3D
    bool turned;       // 2D seen from behind: to the right x gets smaller
    bool card;         // a chapter's title is shown, not its first scene
    bool held;         // the player cannot act
    enum Show : uint8_t { kNoShow, kShow, kEnding } show;  // something of its own that fills the picture: the Mega Star, the end of a chapter
    int32_t sequence, stage, menu, menu_page;
    char room[32], door[32], before[32], next[32];  // the door it was entered by; the room before; while it changes, the one asked for
    int32_t story;     // GSW(0)
    uint32_t files_ground[2];  // 0xRRGGBB, above and below: what the save files lie on
    float place[3];

    int32_t hp, most_hp, flip, coins, score, next_score, level, attack, tokens;  // next_score 0: there is no higher level
    int32_t shown_hp, shown_most_hp, shown_coins, shown_score;                   // as the game's own numbers count up to them
    uint8_t character, characters;  // 0 Mario, 1 Peach, 2 Bowser, 3 Luigi; a bit for each who can be chosen
    uint16_t pixl;                  // item number, 0: none
    uint32_t pixls;                 // a bit for each of the twelve items from 220 on who can be chosen
    uint32_t effects;               // poison and so on, bits
    int16_t items[10], key_items[32];
    uint32_t maps_owned[2], maps_found[2], cards[8];  // bits: items from 234 and from 282 on

    Fade fade;
    float covered;     // 0 to 1: how much of the picture is gone by it
    int32_t effect;    // a fade that is a moving picture and has no such number: 1 it covers the room, 2 it opens it; 0: none

    // Bosses that have been hit (system/health_bars.h), by the item number of their Catch Card
    struct Boss { int32_t card, hp, most_hp; } bosses[3];

    uint32_t flags[42];           // GSWF
    uint8_t numbers[512];         // GSW, from 1 on

    uint64_t found;               // not of the game: the hidden ways that the player was seen to go, kept by the page (chapter.h)

    bool flag(uint32_t n) const { return n < 32 * 42 && flags[n / 32] >> n % 32 & 1; }
    bool in_room() const { return sequence == kGame && stage >= 1 && room[0]; }
    // 1 to 8 and 1 to 4, for 1-1 to 8-4; 0: the room belongs to none
    int chapter() const;
    int part() const { return chapter() ? room[2] - '0' : 0; }
};
static_assert(std::is_trivially_copyable_v<State>);

struct Live;  // the room around the player (live.h)

struct Addresses {
    uint32_t player, bag, room, story, global, sequence, next_sequence, sequence_work, system_level, home, pause, plus_menu, search, level_up, charm, bars, cameras, doors, windows, own_hud,
        fades, save_files, effects, actions, people, tribes, objects, items, shapes, shops, lifts;
    uint32_t chest, save, places[9];  // the functions that such objects run in each step
};
// From the program's map, each checked against an instruction that uses it. false: this is not the program we know
bool find(const recomp::Program& program, const console::Map& map, Addresses& to, std::string& err);

State read(const Addresses& from);  // between two steps, on the game's thread

// ---- the running game
void connect(const Addresses& from, uint64_t (*position)());  // position(): how much has been drawn once the picture of the last step is; null: at once
void watch(bool on);  // any thread. Off: nothing is read
bool connected();
void follow(State& before, State& now);
void forget();        // the game's thread: a state was loaded
// Any thread: how it was when the picture was made that is seen, once so much has been drawn. `live`: the room then, or null
State shown(uint64_t drawn, std::shared_ptr<const Live>* live = nullptr);

}  // namespace hud
