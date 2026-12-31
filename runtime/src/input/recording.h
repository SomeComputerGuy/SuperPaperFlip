// SPDX-License-Identifier: MPL-2.0
// What the player did, as text. Each line is a time and how the Remote is held from then on:
//   <time> [left right up down 1 2 a b plus minus] [shake] [fast] [at <x> <y>] [stick <x> <y>] [feels <x> <y> <z>]
// The time counts from the start of the game: ticks of the console's clock (60.75 million in a second), or with "ms" or
// "s" behind it; with "+" before it, from the line before. What a line does not name is not pressed, not pointed at, or
// at rest. "#" starts a remark.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "remote.h"

namespace input {

class Recording {
public:
    bool read(const std::string& text, std::string& err);
    // How the Remote is held at `time`. A button that was pressed since the call before counts as pressed, however short
    // it was. The times must not go back.
    Remote at(uint64_t time);
    void go_to(uint64_t time);  // a save state was loaded: what lies between is not given to the game
    uint64_t end() const { return lines_.empty() ? 0 : lines_.back().time; }

private:
    struct Line { uint64_t time; Remote remote; };
    std::vector<Line> lines_;
    size_t next_ = 0;
};

// Writes what the game was given, so that the recording gives it the same again.
class Recorder {
public:
    explicit Recorder(FILE* file) : file_(file) {}
    void add(uint64_t time, const Remote& remote);

private:
    FILE* file_;
    Remote last_;
};

}  // namespace input
