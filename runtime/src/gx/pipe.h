// SPDX-License-Identifier: MPL-2.0
// The processor's end of the graphics pipe: what the game writes to its address leaves in lines of 32 bytes and goes
// where the processor interface's registers point. Mostly that is the buffer the graphics chip reads; while the game
// records a display list, it is a buffer of the game's own.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>

namespace gx {

class Pipe {
public:
    using Commands = std::function<void(const uint8_t* data, size_t size)>;
    // `commands` takes what goes to the graphics chip; `memory` is the console's, from physical address 0 on
    Pipe(Commands commands, uint8_t* memory) : commands_(std::move(commands)), memory_(memory) {}

    void write(const uint8_t* data, size_t size);

    // the registers PI_FIFO_BASE, _END and _WPTR (0xCC00300C, 3010, 3014)
    uint32_t base() const { return base_; }
    uint32_t end() const { return end_; }
    uint32_t position() const { return position_ | (wrapped_ ? kWrapped : 0); }
    void set_base(uint32_t v) { base_ = v & kLine; }
    void set_end(uint32_t v) { end_ = v & kLine; }
    // An unfinished line is dropped: the game fills it up with zeros before it changes the buffer.
    void set_position(uint32_t v) { position_ = v & kLine, wrapped_ = false, held_ = 0; }
    // the graphics chip reads this buffer (bit 4 of its control register, 0xCC000002)
    void set_linked(bool linked) { linked_ = linked; }

private:
    static constexpr uint32_t kLine = 0x1FFFFFE0, kWrapped = 0x20000000;
    void send(const uint8_t* data, size_t size);

    Commands commands_;
    uint8_t* memory_;
    uint32_t base_ = 0, end_ = 0, position_ = 0;
    bool wrapped_ = false, linked_ = false;
    uint8_t line_[32];
    size_t held_ = 0;
};

}  // namespace gx
