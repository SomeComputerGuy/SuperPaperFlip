// SPDX-License-Identifier: MPL-2.0
#include "fifo_recording.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>

namespace {

[[noreturn]] void bad(const std::string& what) { throw std::runtime_error("recording: " + what); }

constexpr uint32_t kMagic = 0x0D01F1F0, kVersion = 6;
constexpr uint32_t kFrameBytes = 64, kUpdateBytes = 24;
constexpr uint8_t kTexture = 1;  // kind of memory change
constexpr uint32_t kMaxMem1 = 64u << 20, kMaxMem2 = 128u << 20;

}  // namespace

std::span<const uint8_t> FifoRecording::part(uint64_t at, uint64_t size) const {
    if (at > file_.size() || size > file_.size() - at) bad("the file is damaged or cut off");
    return {file_.data() + at, size_t(size)};
}
uint32_t FifoRecording::u32(uint64_t at) const {
    const auto b = part(at, 4);
    return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
}
uint64_t FifoRecording::u64(uint64_t at) const { return u32(at) | uint64_t(u32(at + 4)) << 32; }

// Head of the file (little endian): magic, version, oldest reader version; then place (64 bits) and number of
// words of the BP, CP, XF memory and XF registers; place and number of the frames; flags; place and size of the
// texture memory; sizes of the two memories; game id.
FifoRecording::FifoRecording(std::vector<uint8_t> file) : file_(std::move(file)) {
    if (u32(0) != kMagic) bad("not a recording of graphics commands");
    if (u32(4) < kVersion || u32(8) > kVersion) bad("version " + std::to_string(u32(4)) + " is not supported");
    auto words = [&](uint64_t head, uint32_t most) {
        const uint64_t at = u64(head);
        const uint32_t n = u32(head + 8);
        if (n > most) bad("too many registers");
        part(at, uint64_t(n) * 4);
        std::vector<uint32_t> v(n);
        for (uint32_t i = 0; i < n; ++i) v[i] = u32(at + 4 * i);
        return v;
    };
    bp_ = words(12, 256);
    cp_ = words(24, 256);
    xf_ = words(36, 0x1000);
    xf_registers_ = words(48, gx::xf::kEnd - 0x1000);
    const uint64_t frames = u64(60);
    const uint32_t count = u32(68);
    texture_memory_ = part(u64(76), u32(84));
    mem1_size_ = u32(88);
    mem2_size_ = u32(92);
    if (mem1_size_ > kMaxMem1 || mem2_size_ > kMaxMem2) bad("impossible memory size");

    part(frames, uint64_t(count) * kFrameBytes);
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t f = frames + uint64_t(i) * kFrameBytes;
        Frame frame;
        frame.commands = part(u64(f), u32(f + 8));
        const uint64_t updates = u64(f + 20);
        const uint32_t n = u32(f + 28);
        part(updates, uint64_t(n) * kUpdateBytes);
        for (uint32_t k = 0; k < n; ++k) {
            const uint64_t u = updates + uint64_t(k) * kUpdateBytes;
            frame.updates.push_back({u32(u), u32(u + 4), part(u64(u + 8), u32(u + 16))});
            if (frame.updates.back().at > frame.commands.size()) bad("a memory change lies outside its frame");
        }
        // The emulator notes a texture when it loads it, which can be some draws after the first one that uses it.
        // So a texture is there from the start of the frame, unless something else was at its place before.
        for (size_t k = 0; k < frame.updates.size(); ++k) {
            Update& t = frame.updates[k];
            if (part(updates + k * kUpdateBytes + 20, 1)[0] != kTexture) continue;
            const bool first = std::none_of(frame.updates.begin(), frame.updates.begin() + std::ptrdiff_t(k), [&](const Update& u) {
                return u.address < uint64_t(t.address) + t.data.size() && t.address < uint64_t(u.address) + u.data.size();
            });
            if (first) t.at = 0;
        }
        std::stable_sort(frame.updates.begin(), frame.updates.end(), [](const Update& a, const Update& b) { return a.at < b.at; });
        frames_.push_back(std::move(frame));
    }
}

FifoRecording FifoRecording::open(const std::string& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) bad("can't open " + path);
    std::vector<uint8_t> file(size_t(in.tellg()));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(file.data()), std::streamsize(file.size()))) bad("can't read " + path);
    return FifoRecording(std::move(file));
}

void FifoRecording::load_lists(const std::string& text) {
    std::istringstream in(text);
    std::vector<bool> open(frames_.size());
    for (std::string line; std::getline(in, line);) {
        std::istringstream l(line);
        size_t frame;
        uint32_t at, address, size;
        char border;
        if (!(l >> frame >> at >> std::hex >> address >> std::dec >> size >> border) || frame >= frames_.size() || (border != 'B' && border != 'E')) bad("list borders: bad line: " + line);
        std::vector<List>& lists = frames_[frame].lists;
        if (border == 'B') {
            if (open[frame] || at > frames_[frame].commands.size() || size > frames_[frame].commands.size() - at || (!lists.empty() && at < lists.back().at + lists.back().size)) bad("list borders: wrong begin: " + line);
            lists.push_back({at, address, size});
        } else if (!open[frame] || at != lists.back().at + lists.back().size) {
            bad("list borders: wrong end: " + line);
        }
        open[frame] = border == 'B';
    }
    if (std::find(open.begin(), open.end(), true) != open.end()) bad("list borders: a list has no end");
}

void FifoRecording::play(const Frame& frame, const std::function<void(uint32_t, std::span<const uint8_t>)>& memory,
                         const std::function<void(std::span<const uint8_t>)>& commands) const {
    size_t at = 0, next = 0;
    auto stream_to = [&](size_t end) {
        while (next < frame.updates.size() && frame.updates[next].at <= end) {
            const Update& u = frame.updates[next++];
            if (u.at > at) commands(frame.commands.subspan(at, u.at - at));
            at = std::max(at, size_t(u.at));
            memory(u.address, u.data);
        }
        if (end > at) commands(frame.commands.subspan(at, end - at));
        at = end;
    };
    for (const List& l : frame.lists) {
        stream_to(l.at);
        // the whole list is one command here, so what changes while it runs has to be there before it
        const size_t end = size_t(l.at) + l.size;
        while (next < frame.updates.size() && frame.updates[next].at < end) {
            memory(frame.updates[next].address, frame.updates[next].data);
            ++next;
        }
        memory(l.address, frame.commands.subspan(l.at, l.size));
        std::array<uint8_t, 9> call{0x40};
        for (int i = 0; i < 4; ++i) {
            call[1 + i] = uint8_t(l.address >> (24 - 8 * i));
            call[5 + i] = uint8_t(l.size >> (24 - 8 * i));
        }
        commands(call);
        at = end;
    }
    stream_to(frame.commands.size());
}

void FifoRecording::set_registers(gx::Registers& r) const {
    for (size_t i = 0; i < bp_.size(); ++i) {
        if (i != gx::bp::kMask) r.write_bp(uint8_t(i), bp_[i]);
    }
    for (size_t i = 0; i < cp_.size(); ++i) {
        // of registers that have several addresses, the first one counts
        const uint8_t reg = uint8_t(i), kind = reg & 0xF0;
        if (kind >= gx::cp::kMatrixIndex0 && kind <= gx::cp::kVertexParts1 && reg != kind) continue;
        if (kind >= gx::cp::kFormatA && kind <= gx::cp::kFormatC && (reg & 8)) continue;
        r.write_cp(reg, cp_[i]);
    }
    r.write_xf(0, xf_.data(), uint32_t(xf_.size()));
    r.write_xf(0x1000, xf_registers_.data(), uint32_t(xf_registers_.size()));
}

bool RecordedMemory::same(uint32_t address, std::span<const uint8_t> data) const {
    const uint8_t* p = view().at(address, uint32_t(data.size()));
    return p && (data.empty() || !std::memcmp(p, data.data(), data.size()));
}

void RecordedMemory::write(uint32_t address, std::span<const uint8_t> data) {
    const uint8_t* p = view().at(address, uint32_t(data.size()));
    if (!p) bad("a memory change lies outside the memory");
    if (!data.empty()) std::memcpy(const_cast<uint8_t*>(p), data.data(), data.size());
}
