// SPDX-License-Identifier: MPL-2.0
// Reads recordings of the graphics command stream made with the Dolphin emulator (.dff, version 6), for tests
// and tools. Every place in the file is checked: a damaged file ends in an exception, never in a wild read.
#pragma once
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "gx/memory.h"
#include "gx/regs.h"

class FifoRecording {
public:
    // Memory that the game had changed before the byte `at` of the frame's commands.
    struct Update {
        uint32_t at;
        uint32_t address;
        std::span<const uint8_t> data;
    };
    // The emulator writes the contents of a display list into the stream instead of its call.
    struct List {
        uint32_t at;  // in the frame's commands
        uint32_t address;
        uint32_t size;
    };
    struct Frame {
        std::span<const uint8_t> commands;
        std::vector<Update> updates;
        std::vector<List> lists;  // see load_lists
    };

    explicit FifoRecording(std::vector<uint8_t> file);  // throws std::runtime_error
    static FifoRecording open(const std::string& path);
    FifoRecording(FifoRecording&&) = default;

    // Where the lists were, from a text file that a changed recorder writes beside the recording. A line for
    // each border: frame, byte in the frame's commands, address (hexadecimal), size, "B" (begin) or "E" (end).
    void load_lists(const std::string& text);

    // Plays a frame: `memory` for each change of memory, `commands` for the bytes between them. Lists that are
    // known come as in the game: contents to memory, then the call.
    void play(const Frame& frame, const std::function<void(uint32_t address, std::span<const uint8_t>)>& memory,
              const std::function<void(std::span<const uint8_t>)>& commands) const;

    void set_registers(gx::Registers& r) const;  // to their values before the first frame
    const std::vector<Frame>& frames() const { return frames_; }
    std::span<const uint8_t> texture_memory() const { return texture_memory_; }  // before the first frame
    uint32_t mem1_size() const { return mem1_size_; }
    uint32_t mem2_size() const { return mem2_size_; }

private:
    std::span<const uint8_t> part(uint64_t at, uint64_t size) const;
    uint32_t u32(uint64_t at) const;
    uint64_t u64(uint64_t at) const;

    std::vector<uint8_t> file_;
    std::vector<uint32_t> bp_, cp_, xf_, xf_registers_;
    std::span<const uint8_t> texture_memory_;
    uint32_t mem1_size_ = 0, mem2_size_ = 0;
    std::vector<Frame> frames_;
};

// The console's memory for playing recordings.
class RecordedMemory {
public:
    RecordedMemory(uint32_t mem1_size, uint32_t mem2_size) : mem1_(mem1_size), mem2_(mem2_size) {}
    gx::Memory view() const { return {mem1_.data(), uint32_t(mem1_.size()), mem2_.data(), uint32_t(mem2_.size())}; }
    bool same(uint32_t address, std::span<const uint8_t> data) const;  // already there
    void write(uint32_t address, std::span<const uint8_t> data);       // throws outside the memory

private:
    std::vector<uint8_t> mem1_, mem2_;
};
