// Redraws the game's pictures from the player's disc (pictures.h).
#pragma once
#include <atomic>
#include <functional>
#include <string>

#include "../disc/partition.h"

namespace redraw {

// Whether `path` has all that this device can redraw of the game's version `version` with the storage it has.
bool complete(const std::string& path, const std::string& version);

struct Limits {
    uint64_t memory;  // bytes, for all pictures in work
    unsigned jobs;    // threads beside the one that feeds the graphics chip
};
// Adds those that are missing; takes minutes, on slow devices much longer. "" (also if the storage gets short) or why not.
// `progress`: of 10000. What is there when it is stopped stays.
std::string make_pictures(disc::Partition& disc, const std::string& path, const std::string& version, const Limits& limits, std::atomic<unsigned>& progress, const std::function<bool()>& cancel);

}  // namespace redraw
