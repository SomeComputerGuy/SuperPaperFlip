// SPDX-License-Identifier: MPL-2.0
#include "fifo_writer.h"

#include <cstring>
#include <fstream>

namespace {
constexpr uint32_t kPage = 4096, kMem2 = 0x10000000;
constexpr uint32_t kHead = 128, kFrameBytes = 64, kUpdateBytes = 24;

void put(std::vector<uint8_t>& to, size_t at, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; i++) to[at + i] = uint8_t(v >> 8 * i);
}
}  // namespace

FifoWriter::FifoWriter(const gx::Registers& r, const gx::Memory& memory) : memory_(memory), mem1_(memory.mem1_size), mem2_(memory.mem2_size) {
    for (unsigned i = 0; i < 256; i++) bp_.push_back(r.bp(i)), cp_.push_back(r.cp(i));
    for (unsigned i = 0; i < 0x1000; i++) xf_.push_back(r.xf(i));
    for (unsigned i = 0x1000; i < gx::xf::kEnd; i++) xf_registers_.push_back(r.xf(i));
    sync();  // everything that is there
}

void FifoWriter::compare(const uint8_t* memory, std::vector<uint8_t>& before, uint32_t address) {
    for (uint32_t at = 0; at < before.size(); at += kPage) {
        if (!memcmp(memory + at, &before[at], kPage)) continue;
        memcpy(&before[at], memory + at, kPage);
        if (updates_.empty() || updates_.back().at != commands_.size() || updates_.back().address + updates_.back().data.size() != address + at) updates_.push_back({uint32_t(commands_.size()), address + at, {}});
        updates_.back().data.insert(updates_.back().data.end(), memory + at, memory + at + kPage);
    }
}

void FifoWriter::sync() {
    compare(memory_.mem1, mem1_, 0);
    compare(memory_.mem2, mem2_, kMem2);
}

void FifoWriter::written(uint32_t address, uint32_t size) {
    address &= 0x3FFFFFFF;
    const uint8_t* now = memory_.at(address, size);
    if (!now || !size) return;
    uint8_t* before = address >= kMem2 ? &mem2_[address - kMem2] : &mem1_[address];
    if (!std::memcmp(now, before, size)) return;
    std::memcpy(before, now, size);
    updates_.push_back({uint32_t(commands_.size()), address, {now, now + size}});
}

void FifoWriter::end_frame() {
    frames_.push_back({std::move(commands_), std::move(updates_)});
    commands_.clear(), updates_.clear();
}

bool FifoWriter::save(const std::string& path) const {
    std::vector<uint8_t> head(kHead + kFrameBytes * frames_.size());
    std::vector<uint8_t> rest;
    const auto place = [&] { return uint64_t(head.size() + rest.size()); };
    put(head, 0, 0x0D01F1F0, 4), put(head, 4, 6, 4), put(head, 8, 1, 4);
    size_t at = 12;
    for (const auto* words : {&bp_, &cp_, &xf_, &xf_registers_}) {
        put(head, at, place(), 8), put(head, at + 8, words->size(), 4);
        at += 12;
        const size_t to = rest.size();
        rest.resize(to + 4 * words->size());
        for (size_t i = 0; i < words->size(); i++) put(rest, to + 4 * i, (*words)[i], 4);
    }
    put(head, 60, kHead, 8), put(head, 68, frames_.size(), 4);
    put(head, 76, place(), 8);  // texture memory: none, the game fills it in each frame
    put(head, 88, mem1_.size(), 4), put(head, 92, mem2_.size(), 4);
    for (size_t i = 0; i < frames_.size(); i++) {
        const Frame& f = frames_[i];
        const size_t h = kHead + kFrameBytes * i;
        put(head, h, place(), 8), put(head, h + 8, f.commands.size(), 4);
        rest.insert(rest.end(), f.commands.begin(), f.commands.end());
        const size_t table = rest.size();
        put(head, h + 20, place(), 8), put(head, h + 28, f.updates.size(), 4);
        rest.resize(table + kUpdateBytes * f.updates.size());
        for (size_t k = 0; k < f.updates.size(); k++) {
            const Update& u = f.updates[k];
            const size_t t = table + kUpdateBytes * k;
            put(rest, t, u.at, 4), put(rest, t + 4, u.address, 4), put(rest, t + 8, place(), 8), put(rest, t + 16, u.data.size(), 4);
            rest.insert(rest.end(), u.data.begin(), u.data.end());
        }
    }
    std::ofstream file(path, std::ios::binary);
    file.write((const char*)head.data(), (std::streamsize)head.size());
    file.write((const char*)rest.data(), (std::streamsize)rest.size());
    return file.flush().good();
}
