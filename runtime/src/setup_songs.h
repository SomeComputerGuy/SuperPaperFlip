// The game's own music for the pages that prepare it, read piece by piece from the player's disc.
#pragma once
#include <cstdint>
#include <memory>

#include "disc/partition.h"

struct Brstm;

namespace setup_songs {

// the next song after `song` that is on the disc (after the last one the first again), or -1; -1 gives the first
int after(const disc::Partition& disc, int song);
// The song after a press of R, `forward`, or L: the next one, or this one from its start, early in it the one before. `played`: frames of it
int step(const disc::Partition& disc, int song, bool forward, uint64_t played);

struct Place {
    int song;
    uint64_t at;  // the frame of it
};
// What is heard now: `waits` frames lie before `now`, which was decoded last, and the song `before` it (-1: none) may not be over yet
Place heard(Place now, Place before, uint64_t waits);

// One song as it is heard here. The game's songs go round without an end: it goes round twice.
class Song {
public:
    // `at`: the frame to go on from; nullptr: it cannot be read
    static std::unique_ptr<Song> open(std::shared_ptr<disc::Partition> disc, int song, uint64_t at);
    ~Song();
    int rate() const { return rate_; }
    uint64_t frames() const { return frames_; }  // in all
    // pairs of samples, as loud as the game plays them; how many there were, 0 at the end
    int read(int16_t* pairs, int count);

private:
    Song() = default;
    static size_t read_disc(void* song, uint64_t at, void* to, size_t size);

    std::shared_ptr<disc::Partition> disc_;
    uint64_t start_ = 0;
    uint32_t size_ = 0;
    Brstm* stream_ = nullptr;
    int rate_ = 0;
    uint64_t frames_ = 0, at_ = 0, length_ = 0, loop_ = 0;
};

}  // namespace setup_songs
