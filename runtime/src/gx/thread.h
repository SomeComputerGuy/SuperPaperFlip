// SPDX-License-Identifier: MPL-2.0
// The graphics thread and what the game's thread has to do with it: it reads the stream of commands (ring.h), makes
// frames of it and works out the bounding box. The game waits only where the console's processor would wait for the
// graphics chip, and it goes on before a frame is drawn: drawing comes after the reports to the game.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "gx/bounding_box.h"
#include "gx/frame_builder.h"
#include "gx/ring.h"

namespace gx {

class GraphicsThread final : private Output, private Ring::Work {
public:
    // All of this is called on the graphics thread.
    struct Host {
        // each frame in the order of the game; one that is not complete is the first part of a picture
        std::function<void(const Frame& frame, const FrameBuilder& builder)> draw;
        std::function<const uint8_t*(uint32_t number)> copy_bytes;  // GxRenderer::copy_bytes()
        // "draw done" (kDrawDone), a token and one that interrupts, with the box at that point
        std::function<void(uint8_t reg, uint32_t value, const BoundingBox::Box& box)> signal;
        // A copy of before kAside is written to memory while that lasts: these bytes are to stay there.
        std::function<void(uint32_t address, const uint8_t* bytes, uint32_t size)> stays;
        std::function<void()> delay;  // for tests: before each piece of the stream
    };
    GraphicsThread(const Memory& memory, Host host);

    // ---- graphics thread
    void set_largest_index(uint32_t largest) { builder_.set_largest_index(largest); }  // before run()
    bool run();  // until stop(); false: the stream is bad, see error()

    // ---- the game's thread
    void commands(const uint8_t* data, size_t size);  // whole lines, from gx::Pipe
    void wait_for_signals();                          // until those of all commands so far are there
    // The game cleaned the processor's cache over these bytes, or a device wrote them.
    void memory_written(uint32_t address, uint32_t size);
    // The game is about to read these bytes: a copy of the picture among them comes to memory first.
    void will_read(uint32_t address, uint32_t size);
    // The game wants to copy these bytes for the graphics chip alone. True: a picture of it is there now without them.
    bool copied(uint32_t to, uint32_t from, uint32_t size);
    // Everything so far is on its way; for wait_until_drawn().
    uint64_t position() { return ring_.position(); }
    // until the frames up to there are handed to the graphics chip
    void wait_until_drawn(uint64_t position);

    // The last picture once more, in run_there(). False: there is none, or it came in parts.
    bool draw_again(const std::function<void(const Frame&, const FrameBuilder&)>& draw) const;

    // On the graphics thread, between two pieces of what was sent; waits for it. wait_until_drawn(position()) first if all of that has to be read.
    void run_there(std::function<void()> wish);

    // For save states, while the game stands still. A state is only possible between two pictures, else false; afterwards
    // memory has the bytes of all copies.
    struct State {
        gx::Registers registers;
        Copy last_picture;
        BoundingBox::State box;
        std::vector<uint8_t> palettes, preloaded;
    };
    bool save_state(State& to);
    // `memory` puts the state's memory into place when nothing here needs the one before any more.
    void load_state(const State& from, const std::function<void()>& memory);

    // ---- any thread
    void run_soon(std::function<void()> wish);  // as run_there(), but nobody waits; of several that wait for the thread the last one counts
    void stop() { ring_.stop(""); wake_all(); }
    std::string error() const { return ring_.error(); }
    uint64_t drawn() const { return drawn_.load(std::memory_order_acquire); }  // up to which position()
    uint64_t waits_for_copies() const { return waits_for_copies_.load(std::memory_order_relaxed); }

private:
    void draw(const Registers& r, const Draw& d) override;
    void action(const Registers& r, uint8_t reg, uint32_t value, uint64_t position) override;
    void scene_drawn() override { builder_.scene_drawn(); }
    void aside(bool begins) override;
    void before() override;
    void after() override;
    void draw_waiting();
    void write_copy(const Copies::Made& c);
    void wake_all();

    void take_written();

    Flushed flushed_;
    const Memory memory_;       // as the game sees it
    const Host host_;
    Ring ring_;
    BoundingBox box_;
    FrameBuilder builder_;
    Parser parser_;
    Frame waiting_;             // finished, to be drawn after the reports
    bool has_waiting_ = false;
    bool aside_ = false;        // between kAside and kAsideOver
    BoundingBox::State box_before_{};
    uint32_t first_aside_ = 0;  // the first frame after kAside
    bool in_one_ = false;       // it is a whole picture; it stays after it was drawn, until the next one

    // game thread only
    uint8_t last_byte_ = 0;     // of the line before
    uint64_t sent_ = 0;         // bytes
    uint64_t signals_until_ = 0;
    std::atomic<uint64_t> game_waits_for_{0};  // 0: it runs

    // what the game's thread wants
    std::mutex mutex_;
    std::condition_variable changed_;
    struct Written {
        uint64_t position;           // of the commands before it
        uint32_t address, size;
        std::vector<uint8_t> bytes;  // may be missing
    };
    std::vector<Written> written_;
    size_t written_bytes_ = 0;
    std::atomic<bool> any_written_{false};
    // of the graphics thread
    std::vector<Written> to_take_;
    size_t taken_ = 0;
    std::mutex one_wish_;         // best_settings.cpp asks beside the game's thread
    std::function<void()> wish_;  // run_there()
    std::function<void()> soon_;  // run_soon()
    bool at_wish_ = false;
    std::atomic<uint64_t> drawn_{0};
    std::atomic<uint64_t> waits_for_copies_{0};
};

}  // namespace gx
