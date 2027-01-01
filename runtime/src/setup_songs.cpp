#include "setup_songs.h"

#include <algorithm>
#include <iterator>
#include <string>

#include "../third_party/paper-cut/brstm.h"
#include "runtime.h"

namespace setup_songs {
namespace {

// Flipside, the title theme, the first road of each chapter, then the other places
constexpr const char* kSongs[] = {
    "map_town_omote1_44k_lp", "sys_title1_44k_lp",       "map_stg1_1_44k_e_lp",     "map_stg2_1_e3_44k_lp",   "map_stg3_1_e6_44k_lp", "map_stg4_44k_lp",
    "map_stg5_1_e5_lp",       "map_stg6_44k_lp",         "map_stg7_44k_lp",         "map_stg1_sabaku_lp",     "map_stg2_yakata_e6_lp", "map_stg3_water1_22k_lp",
    "map_stg4_4d1_44k_lp",    "map_stg5_2_e14_lp",       "map_stg7_3_44k_lp",       "map_town_ura1_44k_lp",   "map_stg3_castle1_22k_lp", "map_stg5_truck2_44k_lp",
    "map_stg6_2_44k_lp",      "map_100f_44k_lp",         "map_dungeon1_22k_lp",     "map_stg8_1_44k_lp"};
constexpr int kCount = (int)std::size(kSongs);
constexpr int kRate = 44100;     // of all of them, as their files say; another one is not played
constexpr int kPlayed = kRate / 2;  // the game stores its songs twice as fast as it plays them (the Speed Flower plays them as they are)
constexpr int kAgain = 3;  // seconds
constexpr float kVolume = 0.4f;  // the game's mixer lowers its music by 8 dB

std::string file_of(int song) { return std::string("sound/") + kSongs[song] + ".brstm"; }

}  // namespace

int after(const disc::Partition& disc, int song) {
    uint64_t start;
    uint32_t size;
    for (int i = 1; i <= kCount; i++)
        if (const int next = (song + i) % kCount; disc.find(file_of(next), start, size)) return next;
    return -1;
}

int step(const disc::Partition& disc, int song, bool forward, uint64_t played) {
    if (forward) return after(disc, song);
    if (played >= kAgain * kPlayed) return song;
    uint64_t start;
    uint32_t size;
    for (int i = 1; i <= kCount; i++)
        if (const int before = (song + kCount - i) % kCount; disc.find(file_of(before), start, size)) return before;
    return -1;
}

Place heard(Place now, Place before, uint64_t waits) {
    if (waits <= now.at) return {now.song, now.at - waits};
    if (before.song < 0) return {now.song, 0};
    return {before.song, before.at - std::min(before.at, waits - now.at)};
}

size_t Song::read_disc(void* song, uint64_t at, void* to, size_t size) {
    const Song& s = *(const Song*)song;
    if (at >= s.size_) return 0;
    size = std::min<uint64_t>(size, s.size_ - at);
    return s.disc_->read(s.start_ + at, (uint32_t)size, (uint8_t*)to) ? size : 0;
}

std::unique_ptr<Song> Song::open(std::shared_ptr<disc::Partition> disc, int song, uint64_t at) {
    if (song < 0 || song >= kCount || !disc) return nullptr;
    std::unique_ptr<Song> s(new Song);
    if (!disc->find(file_of(song), s->start_, s->size_)) return nullptr;
    s->disc_ = std::move(disc);
    BrstmInfo info{};
    char why[64] = "";
    s->stream_ = brstmOpen(read_disc, s.get(), &info, why, sizeof why);
    if (!s->stream_ || info.rate != kRate || !info.length) {
        LOG("[setup] %s is not played: %s", kSongs[song], s->stream_ ? "another rate" : why);
        return nullptr;
    }
    s->rate_ = kPlayed;
    s->length_ = info.length;
    s->loop_ = info.loops ? info.loopStart : info.length;
    s->frames_ = s->length_ + (s->length_ - s->loop_);
    s->at_ = std::min(at, s->frames_);
    const uint64_t from = s->at_ <= s->length_ ? s->at_ : s->loop_ + (s->at_ - s->length_);
    return from == 0 || brstmSeek(s->stream_, (unsigned)from) ? std::move(s) : nullptr;
}

Song::~Song() { brstmClose(stream_); }

int Song::read(int16_t* pairs, int count) {
    if (at_ >= frames_) return 0;
    if (at_ == length_ && !brstmSeek(stream_, (unsigned)loop_)) return 0;
    const uint64_t end = at_ < length_ ? length_ : frames_;
    const int n = brstmRead(stream_, pairs, (int)std::min<uint64_t>((uint64_t)std::max(count, 0), end - at_));
    for (int i = 0; i < n * 2; i++) pairs[i] = (int16_t)((float)pairs[i] * kVolume);
    at_ += (uint64_t)n;
    return n;
}

}  // namespace setup_songs
