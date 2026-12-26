// SPDX-License-Identifier: MPL-2.0
// The console below the game: starts it. The rest of this folder is what the game then finds there.
#pragma once
#include <cstdint>
#include <string>

#include "../disc/partition.h"
#include "../recomp/program.h"
#include "natives.h"
#include "settings.h"

namespace console {

struct Start {
    disc::Partition* disc;            // stays in use
    const recomp::Program* program;   // main program and module (wii::load_program)
    Map map;
    Settings settings;
    uint32_t pictures = 60;           // a second, less a thousandth as on television: 60 or 120
    bool component_cable = true;      // without it the game cannot show progressive pictures
};

// Sets everything up; the memory has to be zero, the program's code loaded and the pipe connected (hardware.h).
bool prepare(const Start& start, std::string& err);
// Lets the game run, on threads of its own.
void run(uint32_t entry);

}  // namespace console
