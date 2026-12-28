// SPDX-License-Identifier: MPL-2.0
// Save states as files.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace console {

// Writes the game's memory as it is now and `state` from save_state(); the game has to stand still until it returns.
// The file at `path` is the one before or the new one at any moment.
bool write_state_file(const std::string& path, uint64_t game, const std::string& room, const std::vector<uint8_t>& state, std::string& why);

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

struct StateInfo { uint64_t created = 0; std::string room; };
// false: no file, or one that this app or game cannot load
bool state_info(const std::string& path, uint64_t game, StateInfo& info, std::string& why);

}  // namespace console
