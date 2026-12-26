// SPDX-License-Identifier: MPL-2.0
// Writes recordings of the graphics command stream in the form that fifo_recording.h reads. Display lists stay calls.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "gx/memory.h"
#include "gx/regs.h"

class FifoWriter {
public:
    // The recording begins here, with a frame that has the whole memory as a change.
    FifoWriter(const gx::Registers& registers, const gx::Memory& memory);
    void commands(const uint8_t* data, size_t size) { commands_.insert(commands_.end(), data, data + size); }
    // Ends a frame. What changed in the memory since the end of the last one counts as there from the frame's start.
    void end_frame();
    size_t frames() const { return frames_.size(); }
    bool save(const std::string& path) const;

private:
    struct Update {
        uint32_t address;
        std::vector<uint8_t> data;
    };
    struct Frame {
        std::vector<uint8_t> commands;
        std::vector<Update> updates;
    };
    void compare(const uint8_t* memory, std::vector<uint8_t>& before, uint32_t address, std::vector<Update>& updates) const;

    gx::Memory memory_;
    std::vector<uint32_t> bp_, cp_, xf_, xf_registers_;
    std::vector<uint8_t> mem1_, mem2_;  // as recorded so far
    std::vector<uint8_t> commands_;
    std::vector<Frame> frames_;
};
