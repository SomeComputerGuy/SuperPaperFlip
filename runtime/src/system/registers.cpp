// SPDX-License-Identifier: MPL-2.0
#include "../runtime.h"
#include "aside.h"
#include "devices.h"
#include "interrupts.h"
#include "ios.h"
#include "machine.h"

namespace console {
namespace {

enum class Block { None, Command, Pixel, Video, Processor, Memory, Sound, Requests, System, Drive, Ports, Expansion, Streaming };

// the parts of the address space with registers that the console has
Block block_of(uint32_t address, uint32_t size) {
    static const struct { uint32_t from, to; Block block; } blocks[] = {
        {0xCC000000, 0xCC000080, Block::Command}, {0xCC001000, 0xCC001020, Block::Pixel},     {0xCC002000, 0xCC002080, Block::Video},
        {0xCC003000, 0xCC003030, Block::Processor}, {0xCC004000, 0xCC004080, Block::Memory},  {0xCC005000, 0xCC005040, Block::Sound},
        {0xCD000000, 0xCD00000C, Block::Requests}, {0xCD000030, 0xCD000038, Block::Requests}, {0xCD00000C, 0xCD000400, Block::System},
        {0xCD006000, 0xCD006030, Block::Drive},   {0xCD006400, 0xCD006500, Block::Ports},     {0xCD006800, 0xCD00683C, Block::Expansion},
        {0xCD006C00, 0xCD006C20, Block::Streaming}, {0xCD800000, 0xCD800400, Block::System}};
    for (const auto& b : blocks)
        if (address >= b.from && address + size <= b.to) return b.block;
    return Block::None;
}

uint32_t processor_read(uint32_t at) {
    switch (at) {
    case 0x00: return machine.interrupts.cause | 0x10000;  // the reset button is not pressed
    case 0x04: return machine.interrupts.mask;
    case 0x18: return 0;
    case 0x24: return 0;           // no reset under way
    case 0x2C: return 0x20000000;  // which chip it is
    default: fatal("the game reads the unknown register CC0030%02X", at);
    }
}

void processor_write(Cpu* c, uint32_t at, uint32_t v) {
    switch (at) {
    case 0x00: return;  // takes back reports of errors, which never come
    case 0x04: return set_mask(c, v);
    case 0x18: return;
    case 0x24: fatal("the game restarts the console (%08X); that is not supported yet", v);
    default: fatal("the game writes %08X to the unknown register CC0030%02X", v, at);
    }
}

}  // namespace

uint32_t register_read(Cpu* c, uint32_t address, uint32_t size) {
    look(c, 8);
    const uint32_t at = address & 0xFFF;
    switch (block_of(address, size)) {
    case Block::Command: case Block::Pixel: return graphics_read(c, address, size);
    case Block::Video: return video_read(c, at, size);
    case Block::Processor: return processor_read(at);
    case Block::Sound: return sound_read(c, at, size);
    case Block::Requests: return requests_read(c, at);
    case Block::Streaming: return streaming_read(c, at & 0xFF);
    case Block::Memory: case Block::System: case Block::Drive: case Block::Ports: case Block::Expansion: return peripherals_read(c, address, size);
    case Block::None: break;
    }
    fatal("the game reads %u bytes of the unknown register %08X", size, address);
}

void register_write(Cpu* c, uint32_t address, uint32_t v, uint32_t size) {
    if (aside::running() && address >= 0xCC004000) aside::leave(c, "it gives a device an order");
    const uint32_t at = address & 0xFFF;
    switch (block_of(address, size)) {
    case Block::Command: case Block::Pixel: return graphics_write(c, address, v, size);
    case Block::Video: return video_write(c, at, v, size);
    case Block::Processor: return processor_write(c, at, v);
    case Block::Sound: return sound_write(c, at, v, size);
    case Block::Requests: return requests_write(c, at, v);
    case Block::Streaming: return streaming_write(c, at & 0xFF, v);
    case Block::Memory: case Block::System: case Block::Drive: case Block::Ports: case Block::Expansion: return peripherals_write(c, address, v, size);
    case Block::None: break;
    }
    fatal("the game writes %X to the unknown register %08X (%u bytes)", v, address, size);
}

}  // namespace console
