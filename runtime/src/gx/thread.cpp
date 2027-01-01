// SPDX-License-Identifier: MPL-2.0
#include "gx/thread.h"

#include <cstring>
#include <thread>

#include "gx/regs.h"

namespace gx {
namespace {

constexpr uint8_t kLoadBp = 0x61, kLoadBpBytes = 5;
// What is written in larger pieces comes from the disc or is a texture, which stays as it is until it was used.
constexpr uint32_t kKeepBytes = 64 << 10, kMostWritten = 4 << 20;
constexpr uint32_t kMem2 = 0x10000000;
// microseconds; several waits follow each other while the game measures its characters. With few cores another thread needs this one.
const uint32_t kSpin = std::thread::hardware_concurrency() - 1u < 4 ? 20 : 50;

bool reports(uint8_t reg) { return reg == bp::kDrawDone || reg == bp::kToken || reg == bp::kTokenInterrupt; }

Memory with(Memory memory, const Flushed* flushed) { return memory.flushed = flushed, memory; }

}  // namespace

GraphicsThread::GraphicsThread(const Memory& memory, Host host)
    : memory_(memory), host_(std::move(host)), box_(with(memory, &flushed_)),
      builder_(with(memory, &flushed_), [this](Frame& f) {
          draw_waiting();
          in_one_ = f.complete() && (waiting_.complete() || waiting_.copies.empty());
          std::swap(f, waiting_);
          has_waiting_ = true;
      }),
      parser_(memory, *this) {
    builder_.set_copy_writer([this](const Copies::Made& c) { write_copy(c); });
    builder_.set_quiet([this] {
        const uint64_t until = game_waits_for_.load();
        return until && !ring_.passed(until);
    });
    box_.set_bring([this](uint32_t address, uint32_t size) { builder_.cpu_will_read(address, size); });
    ring_.set_spin(kSpin);
}

bool GraphicsThread::run() {
    const bool good = ring_.run(parser_, this) || ring_.error().empty();
    wake_all();
    return good;
}

void GraphicsThread::draw(const Registers& r, const Draw& d) {
    take_written();
    if (!d.added) box_.draw(r, d);
    builder_.draw(r, d);
}

void GraphicsThread::action(const Registers& r, uint8_t reg, uint32_t value, uint64_t position) {
    take_written();
    builder_.action(r, reg, value, position);  // first: it brings a palette that was copied to memory
    box_.action(r, reg, value);
    if (!reports(reg)) return;
    host_.signal(reg, value, box_.box());
    // The game may change now what the commands so far used. At the end of a picture also what it did not write out
    // counts: on the console the cache has run over by then.
    if (reg == bp::kDrawDone) flushed_.clear();
    builder_.look_again();
}

// The game's writes that came before the command that is carried out now.
void GraphicsThread::take_written() {
    if (any_written_.load(std::memory_order_acquire)) {
        const std::lock_guard<std::mutex> lock(mutex_);
        to_take_.erase(to_take_.begin(), to_take_.begin() + std::ptrdiff_t(taken_));
        taken_ = 0;
        to_take_.insert(to_take_.end(), std::make_move_iterator(written_.begin()), std::make_move_iterator(written_.end()));
        written_.clear(), written_bytes_ = 0;
        any_written_.store(false, std::memory_order_relaxed);
    }
    for (; taken_ < to_take_.size() && to_take_[taken_].position <= parser_.position(); ++taken_) {
        Written& w = to_take_[taken_];
        if (w.bytes.empty()) flushed_.drop(w.address, w.size);
        else flushed_.add(w.address, std::move(w.bytes));
        builder_.memory_written(w.address, w.size);
    }
}

void GraphicsThread::draw_waiting() {
    if (!has_waiting_) return;
    has_waiting_ = false;
    host_.draw(waiting_, builder_);
}

bool GraphicsThread::draw_again(const std::function<void(const Frame&, const FrameBuilder&)>& draw) const {
    if (has_waiting_ || !in_one_) return false;
    draw(waiting_, builder_);
    return true;
}

void GraphicsThread::write_copy(const Copies::Made& c) {
    draw_waiting();  // it may be the frame that makes the copy
    const uint8_t* bytes = host_.copy_bytes(c.number);
    waits_for_copies_.fetch_add(1, std::memory_order_relaxed);
    flushed_.drop(c.shape.address, c.shape.size());
    for (uint32_t y = 0; y < c.shape.rows; ++y) {
        const uint32_t address = c.shape.address + y * c.shape.stride;
        const uint8_t *to = memory_.at(address, c.shape.row_bytes), *row = bytes + size_t(y) * c.shape.row_bytes;
        if (!to) continue;
        std::memcpy(const_cast<uint8_t*>(to), row, c.shape.row_bytes);
        if (aside_ && c.frame < first_aside_ && host_.stays) host_.stays(address, row, c.shape.row_bytes);
    }
}

void GraphicsThread::aside(bool begins) {
    if ((aside_ = begins)) box_before_ = box_.state(), first_aside_ = builder_.copies().frame();
    else box_.set_state(box_before_);
}

void GraphicsThread::before() {
    if (host_.delay) host_.delay();
    std::function<void()> wish, soon;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        wish.swap(wish_), soon.swap(soon_);
        at_wish_ = wish != nullptr;
    }
    if (soon) soon();
    if (!wish) return;
    wish();
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        at_wish_ = false;
    }
    changed_.notify_all();
}

void GraphicsThread::after() {
    draw_waiting();
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        drawn_.store(parser_.read());  // a retrace may come in the middle of a command
    }
    changed_.notify_all();
}

// The game writes the commands that report something as they are, not in a display list. Their bytes may also turn up in
// something else, which only makes the game wait once more.
void GraphicsThread::commands(const uint8_t* data, size_t size) {
    if (!size) return;
    if (last_byte_ == kLoadBp && reports(data[0])) signals_until_ = sent_ - 1 + kLoadBpBytes;
    const auto look = [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i)
            if (data[i] == kLoadBp && reports(data[i + 1])) signals_until_ = sent_ + i + kLoadBpBytes;
    };
    size_t i = 0;
    typedef uint8_t Bytes __attribute__((vector_size(16)));
    typedef uint64_t Halves __attribute__((vector_size(16)));
    for (; i + sizeof(Bytes) < size; i += sizeof(Bytes)) {
        Bytes at, next;
        std::memcpy(&at, data + i, sizeof at), std::memcpy(&next, data + i + 1, sizeof next);
        const Halves found = (Halves)((at == kLoadBp) & ((next == uint8_t(bp::kDrawDone)) | (next == uint8_t(bp::kToken)) | (next == uint8_t(bp::kTokenInterrupt))));
        if (found[0] | found[1]) look(i, i + sizeof(Bytes));
    }
    look(i, size - 1);
    last_byte_ = data[size - 1];
    ring_.write(data, size);
    sent_ += size;
}

void GraphicsThread::wait_for_signals() {
    // A command whose end is still on its way to the pipe reports nothing yet.
    if (!signals_until_ || signals_until_ > sent_) return;
    ring_.position();
    game_waits_for_.store(signals_until_);
    ring_.wait(signals_until_);
    game_waits_for_.store(0);
    signals_until_ = 0;
}

void GraphicsThread::memory_written(uint32_t address, uint32_t size) {
    if (!size || !memory_.at(address, size)) return;
    Written w{sent_, address, size, {}};
    const std::lock_guard<std::mutex> lock(mutex_);
    if (size <= kKeepBytes && written_bytes_ + size <= kMostWritten) w.bytes.assign(memory_.at(address, size), memory_.at(address, size) + size), written_bytes_ += size;
    written_.push_back(std::move(w));
    any_written_.store(true, std::memory_order_release);
}

void GraphicsThread::will_read(uint32_t address, uint32_t size) {
    if (!size || !memory_.at(address, size) || !builder_.copy_waits(address & 0x3FFFFFFF, size)) return;
    run_there([&] { take_written(), builder_.cpu_will_read(address, size); });
}

bool GraphicsThread::copied(uint32_t to, uint32_t from, uint32_t size) {
    if (!size || !memory_.at(from, size) || !builder_.copy_waits(from & 0x3FFFFFFF, size)) return false;
    bool there = false;
    run_there([&] { take_written(), there = builder_.copied(to, from, size); });
    return there;
}

void GraphicsThread::run_there(std::function<void()> wish) {
    const std::lock_guard<std::mutex> one(one_wish_);
    std::unique_lock<std::mutex> lock(mutex_);
    wish_ = std::move(wish);
    lock.unlock();
    ring_.call();
    lock.lock();
    changed_.wait(lock, [&] { return !at_wish_ && (!wish_ || ring_.stopped()); });
    wish_ = nullptr;
}

void GraphicsThread::run_soon(std::function<void()> wish) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        soon_ = std::move(wish);
    }
    ring_.call();
}

bool GraphicsThread::save_state(State& to) {
    ring_.wait(ring_.position());
    bool possible = false;
    run_there([&] {
        possible = builder_.between_pictures() && !parser_.unfinished();
        if (!possible) return;
        take_written();  // a copy does not come back over what the game has written since
        builder_.cpu_will_read(0, memory_.mem1_size);
        builder_.cpu_will_read(kMem2, memory_.mem2_size);
        const TextureCache& t = builder_.texture_cache();
        to = {parser_.registers(), builder_.last_picture(), box_.state(), t.palettes().data(), t.preloaded().data()};
    });
    return possible;
}

void GraphicsThread::load_state(const State& from, const std::function<void()>& memory) {
    ring_.wait(ring_.position());
    run_there([&] {
        builder_.leave_memory();
        draw_waiting();
        in_one_ = false;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            written_.clear(), written_bytes_ = 0;
            any_written_.store(false, std::memory_order_relaxed);
        }
        to_take_.clear(), taken_ = 0;
        flushed_.clear();
        memory();
        parser_.load(from.registers);
        box_.load_state(from.box, from.palettes, from.preloaded);
        builder_.load_state(from.last_picture, from.palettes, from.preloaded);
    });
    last_byte_ = 0, signals_until_ = 0;
}

void GraphicsThread::wait_until_drawn(uint64_t position) {
    if (drawn_.load() >= position) return;
    std::unique_lock<std::mutex> lock(mutex_);
    changed_.wait(lock, [&] { return drawn_.load() >= position || ring_.stopped(); });
}

void GraphicsThread::wake_all() {
    { const std::lock_guard<std::mutex> lock(mutex_); }
    changed_.notify_all();
}

}  // namespace gx
