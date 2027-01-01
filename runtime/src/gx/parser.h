// SPDX-License-Identifier: MPL-2.0
// Reads the graphics chip's command stream: keeps the registers, follows display lists, and tells an
// Output about everything that is more than a register write.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "gx/memory.h"
#include "gx/regs.h"

namespace gx {

enum class Primitive : uint8_t { Quads, Quads2, Triangles, Strip, Fan, Lines, LineStrip, Points };

// Two commands the chip does not have, for what is drawn into the game's picture in addition: the registers as they are now
// are kept, and they are as they were.
constexpr uint8_t kKeepRegisters = 0x50, kRestoreRegisters = 0x58;
// and a third one: the scene is drawn, the counters and texts over it follow
constexpr uint8_t kSceneDrawn = 0x70;
// What the game draws between these two is as if it had not been (system/aside.h): the registers are the same again.
constexpr uint8_t kAside = 0x78, kAsideOver = 0x7C;
// The bytes after it, as many as its second one says, come a second time: nothing is done.
constexpr uint8_t kAgain = 0x74;

struct List {
    uint32_t address;  // as in the stream
    uint32_t size;
    const uint8_t* data;
};

struct Draw {
    Primitive primitive;
    uint8_t format;  // 0..7
    uint16_t count;  // vertices, may be 0
    uint32_t vertex_size;
    const uint8_t* vertices;  // count * vertex_size bytes, big endian; only valid during the call
    const List* list;         // the display list this draw is in, or nullptr
    uint32_t list_offset;     // of the draw command in that list
    bool added;               // not the game's: between kKeepRegisters and kRestoreRegisters
};

// What a renderer implements. The registers passed are those in force at that point of the stream.
class Output {
public:
    virtual ~Output() = default;
    virtual void draw(const Registers&, const Draw&) {}
    // One of the registers of bp::is_action was written. `position` is the end of the command in the stream
    // (for a command in a display list: the end of the call), as in Ring::position.
    virtual void action(const Registers&, uint8_t /*reg*/, uint32_t /*value*/, uint64_t /*position*/) {}
    virtual void list_begin(const Registers&, const List&) {}
    virtual void list_end(const Registers&, const List&) {}
    virtual void vertex_cache_invalidated() {}
    virtual void scene_drawn() {}
    virtual void aside(bool /*begins*/) {}

    // Not empty: what was wrong with the last draw or action. The parser stops there and names the place.
    const std::string& failure() const { return failure_; }

protected:
    void fail(std::string why) { failure_ = std::move(why); }

private:
    std::string failure_;
};

struct Counts {
    uint64_t draws = 0, vertices = 0;
    uint64_t bp = 0, cp = 0, xf = 0;  // load commands; xf with the indexed ones
    uint64_t lists = 0;
};

class Parser {
public:
    Parser(const Memory& memory, Output& output) : memory_(memory), output_(output) {}

    // The next bytes of the stream, cut anywhere. A command is carried out when its last byte is there.
    // false: the stream makes no sense, see error(). Nothing is read after that.
    bool feed(const uint8_t* data, size_t size);

    // Everything before this byte of the stream has been carried out.
    uint64_t position() const { return position_; }
    // Everything before this one has been read; a command may have begun.
    uint64_t read() const { return position_ + partial_.size(); }
    // bytes at the end of the stream so far that are only a part of a command
    size_t unfinished() const { return !partial_.empty() && partial_[0] == kAgain ? 0 : partial_.size(); }

    // A save state is loaded: the stream goes on with another command, whatever the last one was.
    void load(const Registers& saved) {
        registers_.load(saved);
        added_ = false;
        position_ += partial_.size();
        partial_.clear();
    }

    const std::string& error() const { return error_; }  // empty: none
    const Counts& counts() const { return counts_; }
    const Registers& registers() const { return registers_; }
    Registers& registers() { return registers_; }  // to set a state before the first command

private:
    struct Size {
        size_t bytes;  // needed from the start of the command
        bool whole;    // false: only to know more
    };
    Size command_size(const uint8_t* p, size_t have);
    size_t run(const uint8_t* p, size_t size);
    void carry_out(const uint8_t* p);
    void load_xf(uint32_t to, const uint8_t* data, uint32_t count);
    void call_list(const uint8_t* command);
    void fail(const uint8_t* command, const char* format, ...) __attribute__((format(printf, 3, 4)));

    const Memory memory_;
    Output& output_;
    Registers registers_;
    Counts counts_;
    std::vector<uint8_t> partial_;
    Registers kept_, before_;
    bool added_ = false;
    uint64_t position_ = 0;
    uint64_t command_end_ = 0;       // in the stream, of the command that is carried out now
    const List* list_ = nullptr;     // while in a display list
    std::string error_;
};

}  // namespace gx
