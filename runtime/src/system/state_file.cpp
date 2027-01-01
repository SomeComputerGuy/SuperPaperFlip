// SPDX-License-Identifier: MPL-2.0
#include "state_file.h"

#include "../runtime.h"
#include "saves.h"
#include "state.h"
#include "state_stream.h"

namespace console {
using namespace state_stream;
namespace {

constexpr char kMagic[8] = {'S', 'P', 'F', 'S', 'T', 'A', 'T', 'E'};
constexpr uint32_t kVersion = 1;  // another one when anything in a state means something else than before

constexpr uint32_t kMaxConsole = 64 << 20;  // save_state() gives far less
constexpr uint32_t kPart = 16384;  // of the memory: all of it if it is not zero

// the parts of the memory, counted through all its ranges
uint32_t part_count() {
    uint32_t n = 0;
    for (const MemoryRange& r : kStateMemory) n += r.size / kPart;
    return n;
}
uint8_t* part_at(uint32_t i) {
    for (const MemoryRange& r : kStateMemory) {
        if (i < r.size / kPart) return ppc_ptr(r.address + i * kPart);
        i -= r.size / kPart;
    }
    return nullptr;
}
bool zero(const uint8_t* p) { return !*p && !memcmp(p, p + 1, kPart - 1); }

FILE* open_checked(const std::string& path, uint64_t game, FullStateHeader& h, StateFault& fault) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return fault = StateFault::Missing, nullptr;
    const bool whole = fread(&h, sizeof h, 1, f) == 1;
    const uint64_t rest = h.console_size + (uint64_t)h.memory_blocks * (4 + kPart);
    if (!whole || memcmp(h.magic, kMagic, sizeof kMagic)) fault = StateFault::Damaged;
    else if (h.version != kVersion || h.header_size != sizeof h) fault = StateFault::OtherApp;
    else if (h.game != game) fault = StateFault::OtherGame;
    else if (h.console_size > kMaxConsole || h.memory_blocks > part_count() || h.raw_size != rest || !memchr(h.room, 0, sizeof h.room)) fault = StateFault::Damaged;
    else return fault = StateFault::None, f;
    fclose(f);
    return nullptr;
}

const char* words(StateFault fault) {
    return fault == StateFault::Missing ? "there is none" : fault == StateFault::OtherApp ? "it is from another version of the app" : fault == StateFault::OtherGame ? "it is from another version of the game" : "it is damaged";
}

}  // namespace

std::function<bool()> write_state_file(const std::string& path, uint64_t game, const StateInfo& info, const std::vector<uint8_t>& state) {
    std::vector<uint32_t> parts;
    for (uint32_t i = 0; i < part_count(); i++)
        if (!zero(part_at(i))) parts.push_back(i);
    FullStateHeader h{};
    memcpy(h.magic, kMagic, sizeof kMagic);
    h.version = kVersion, h.header_size = sizeof h;
    h.created = info.created, h.game = game, h.saves = info.saves, h.order = info.order;
    snprintf(h.room, sizeof h.room, "%s", info.room.c_str());
    h.console_size = (uint32_t)state.size(), h.memory_blocks = (uint32_t)parts.size();
    std::vector<Piece> pieces = {{state.data(), state.size()}, {parts.data(), 4 * parts.size()}};
    for (const uint32_t i : parts) pieces.push_back({part_at(i), kPart});
    return [path, packed = std::make_shared<const Packed>(pack_full_state(h, pieces))] {
        const std::string part = path + ".new";
        FILE* f = fopen(part.c_str(), "wb");
        return saves::put_in_place(f, f && write_full_state(f, *packed), part, path);
    };
}

struct StateFile::Parts {
    std::unique_ptr<FullStateFile> file;
    std::vector<uint32_t> numbers;
    uint64_t first = 0;  // where the first of them is in the data
    uint32_t blocks = 0;
};

StateFile::StateFile() : parts_(std::make_unique<Parts>()) {}
StateFile::~StateFile() = default;

std::unique_ptr<StateFile> StateFile::open(const std::string& path, uint64_t game, std::string& why) {
    FullStateHeader h;
    StateFault fault;
    FILE* f = open_checked(path, game, h, fault);
    if (!f) return why = words(fault), nullptr;
    std::unique_ptr<StateFile> s(new StateFile);
    Parts& p = *s->parts_;
    p.file = std::make_unique<FullStateFile>(f);
    if (!check_full_state_size(f, h, why)) return nullptr;
    FullStateBlockReader in(f, h);
    s->state_.resize(h.console_size), p.numbers.resize(h.memory_blocks);
    bool good = in.read(s->state_.data(), s->state_.size()) && in.read(p.numbers.data(), 4 * p.numbers.size());
    p.first = h.console_size + 4ull * h.memory_blocks, p.blocks = h.blocks;
    for (size_t i = 0; good && i < p.numbers.size(); i++) good = p.numbers[i] < part_count() && (!i || p.numbers[i - 1] < p.numbers[i]) && in.read(nullptr, kPart);
    if (!good || !in.finish(why)) return why = "it is damaged", nullptr;
    p.file->checked(h, in.block_starts());
    return s;
}

bool StateFile::unchanged() const { return parts_->file->unchanged(); }

bool StateFile::load_memory() const {
    const Parts& p = *parts_;
    for (uint32_t i = 0, next = 0; i < part_count(); i++) {
        if (next < p.numbers.size() && p.numbers[next] == i) next++;
        else if (!zero(part_at(i))) memset(part_at(i), 0, kPart);  // what is zero already need not take memory
    }
    std::atomic<uint32_t> next{(uint32_t)(p.first / kStreamBlock)};
    std::atomic<bool> good{true};
    const auto put = [&](uint64_t at, const uint8_t* data, size_t size) {
        if (at < p.first) {
            const size_t before = (size_t)std::min<uint64_t>(size, p.first - at);
            at += before, data += before, size -= before;
        }
        while (size) {
            const uint64_t from = at - p.first;
            const size_t n = std::min<size_t>(size, kPart - from % kPart);
            memcpy(part_at(p.numbers[from / kPart]) + from % kPart, data, n);
            at += n, data += n, size -= n;
        }
    };
    on_cores([&] {
        std::vector<uint8_t> in, raw;
        for (uint32_t from; good && (from = next.fetch_add(kBlockRun)) < p.blocks;)
            if (!p.file->blocks(from, std::min(from + kBlockRun, p.blocks), in, raw, put)) good = false;
    });
    return good;
}

StateFault state_info(const std::string& path, uint64_t game, StateInfo& info) {
    FullStateHeader h;
    StateFault fault;
    if (FILE* f = open_checked(path, game, h, fault)) {
        fclose(f);
        info = {h.created, h.room, h.saves, h.order};
    }
    return fault;
}

}  // namespace console
