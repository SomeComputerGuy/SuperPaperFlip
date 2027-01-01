// SPDX-License-Identifier: MPL-2.0
// Save states as files.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace console {

struct StateInfo {
    uint64_t created = 0;
    std::string room;    // the game's name of it
    uint64_t saves = 0;  // which contents the player's save files had: nand::saves_key()
    uint64_t order = 0;  // higher than that of all states made before, whatever the clock said
};

// Writes the game's memory as it is now and `state` from save_state(); the game has to stand still until it returns.
// What it returns ends the writing, on any thread, and has to be called once: only then the new file takes the place of
// the one at `path`. False: it could not be written, and the one before is still there.
std::function<bool()> write_state_file(const std::string& path, uint64_t game, const StateInfo& info, const std::vector<uint8_t>& state);

enum class StateFault { None, Missing, Damaged, OtherApp, OtherGame };

class StateFile {
public:
    // Reads and checks the whole file. Null: it cannot be loaded, `why` says it.
    static std::unique_ptr<StateFile> open(const std::string& path, uint64_t game, std::string& why);
    ~StateFile();
    const std::vector<uint8_t>& state() const { return state_; }
    // Is the file still the one that was checked? Ask before anything is loaded.
    bool unchanged() const;
    bool load_memory() const;  // into the game's memory

private:
    struct Parts;
    StateFile();
    std::unique_ptr<Parts> parts_;
    std::vector<uint8_t> state_;
};

// None: this app and game can load it
StateFault state_info(const std::string& path, uint64_t game, StateInfo& info);

}  // namespace console
