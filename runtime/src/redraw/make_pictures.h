// Redraws the game's pictures from the player's disc (pictures.h).
#pragma once
#include <atomic>
#include <functional>
#include <string>

#include "../art/picture.h"
#include "../disc/partition.h"

namespace redraw {

// Whether `path` has all that this device can redraw of the game's version `version`.
bool done(const std::string& path, const std::string& version);
// The pictures in `path` for the app's own pages; nothing before all of that version are there.
art::Larger larger(const std::string& path, const std::string& version);
// Forgets what failed: the next make_pictures() tries it again. A picture that the app died of stays left out.
bool try_again(const std::string& path);
// "" if there is storage for a good part of them, else "space <bytes needed> <bytes free>".
std::string no_room(const std::string& path);

constexpr uint64_t kReserve = 600ull << 20;  // of the storage: for the game's code, saves, updates of the app and the system itself

struct Limits {
    uint64_t memory;  // bytes, for all pictures in work
    unsigned jobs;    // threads beside the one that feeds the graphics chip
    uint64_t reserve = kReserve;  // bytes of the storage that stay free
};
// Adds those that are missing; takes minutes, on slow devices much longer. "" or why some are still missing: the name of a text, or what no_room() says.
// `progress`: of 10000. What is there when it is stopped stays.
std::string make_pictures(disc::Partition& disc, const std::string& path, const std::string& version, const Limits& limits, std::atomic<unsigned>& progress, const std::function<bool()>& cancel);

}  // namespace redraw
