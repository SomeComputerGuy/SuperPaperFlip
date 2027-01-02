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
    uint32_t base() const { return state_.base; }
    uint32_t end() const { return state_.end; }
    uint32_t position() const { return state_.position | (state_.wrapped ? kWrapped : 0); }
    void set_base(uint32_t v) { state_.base = v & kLine; }
    void set_end(uint32_t v) { state_.end = v & kLine; }
    // An unfinished line is dropped: the game fills it up with zeros before it changes the buffer.
    void set_position(uint32_t v) { state_.position = v & kLine, state_.wrapped = false, state_.held = 0; }
    // the graphics chip reads this buffer (bit 4 of its control register, 0xCC000002)
    void set_linked(bool linked) { state_.linked = linked; }

    struct State {
        uint32_t base = 0, end = 0, position = 0;
        bool wrapped = false, linked = false;
        uint8_t line[32] = {};  // what has not left yet: the first `held` bytes
        uint32_t held = 0;
    };
    const State& state() const { return state_; }  // for a save state
    void set_state(const State& s) { state_ = s; }
    static bool fits(const State& s) { return s.held < sizeof s.line && !((s.base | s.end | s.position) & ~kLine); }

private:
    static constexpr uint32_t kLine = 0x1FFFFFE0, kWrapped = 0x20000000;
    void send(const uint8_t* data, size_t size);

    Commands commands_;
    uint8_t* memory_;
    State state_;
};

}  // namespace gx
