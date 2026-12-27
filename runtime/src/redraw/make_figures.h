// Makes the drawings of the game's figures from the player's disc (figures.h).
#pragma once
#include <atomic>
#include <functional>
#include <string>

#include "../disc/partition.h"

namespace redraw {

// Whether `path` has all drawings of the game's version `version`; the versions share the file, as most of theirs are the same.
bool complete(const std::string& path, const std::string& version);
// Adds those that are missing; takes minutes. "" or why not; a device whose graphics chip can't do it is not asked again. `progress`: of 10000.
std::string make_figures(disc::Partition& disc, const std::string& path, const std::string& version, std::atomic<unsigned>& progress, const std::function<bool()>& cancel);

}  // namespace redraw
