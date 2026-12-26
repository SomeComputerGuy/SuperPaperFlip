#include "menu_audio.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

#include "../platform.h"
#include "../setup_songs.h"
#include "options.h"

namespace desktop::menu_audio {
namespace {

constexpr int kFade = 400, kEnd = 3000, kFrames = 1024;

struct FreeStream { void operator()(SDL_AudioStream* s) const { SDL_DestroyAudioStream(s); } };
using Stream = std::unique_ptr<SDL_AudioStream, FreeStream>;

SDL_AudioDeviceID device() {
    static const SDL_AudioDeviceID id = SDL_InitSubSystem(SDL_INIT_AUDIO) ? SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr) : 0;
    return id;
}

class Music {
public:
    Music(std::shared_ptr<disc::Partition> disc, int song, uint64_t at) : disc_(std::move(disc)), song_(song), at_(at), thread_([this](std::stop_token stop) { run(stop); }) {}
    void fade_out() { leaves_ = true; }
    bool leaves() const { return leaves_; }
    int song() const { return song_; }
    // the frame that is heard now
    uint64_t at() {
        const std::scoped_lock lock(waiting_mutex_);
        return at_ - std::min<uint64_t>(at_, waiting_.size() / 2);
    }

private:
    void run(const std::stop_token& stop) {
        platform::set_thread_name("menu music");
        int broken = -1;  // the first of the songs that could not be read, one after the other
        auto song = setup_songs::Song::open(disc_, song_, at_);
        Stream out;
        int16_t pairs[2 * kFrames];
        while (!stop.stop_requested() && !silent_) {
            const int n = song ? song->read(pairs, kFrames) : 0;
            if (n <= 0) {
                if (!song || at_ == 0) {
                    if (broken == song_) return;
                    if (broken < 0) broken = song_;
                }
                at_ = 0;
                song_ = setup_songs::after(*disc_, song_);
                if (song_ < 0) return;
                song = setup_songs::Song::open(disc_, song_, 0);
                continue;
            }
            broken = -1;
            const int rate = song->rate();
            fade(pairs, n, rate, song->frames() - at_);
            {
                const std::scoped_lock lock(waiting_mutex_);
                waiting_.insert(waiting_.end(), pairs, pairs + n * 2);
                at_ += (uint64_t)n;
            }
            if (!out) {
                const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, rate};
                rate_ = rate;
                out.reset(device() ? SDL_CreateAudioStream(&spec, nullptr) : nullptr);
                if (!out || !SDL_SetAudioStreamGetCallback(out.get(), pull, this) || !SDL_BindAudioStream(device(), out.get())) return;
            }
            while (!stop.stop_requested() && !silent_ && waits() > (size_t)rate * 2) SDL_Delay(20);
        }
        for (int i = 0; i < 50 && silent_ && SDL_GetAudioStreamAvailable(out.get()) > 0; i++) SDL_Delay(10);
    }

    size_t waits() {
        const std::scoped_lock lock(waiting_mutex_);
        return waiting_.size();
    }

    // The preparation leaves the decoder little time: a second waits here, and the sound's own thread fades it out.
    static void SDLCALL pull(void* music, SDL_AudioStream* to, int wanted, int) {
        Music& m = *(Music*)music;
        int16_t pairs[2 * kFrames];
        for (int left = (wanted + 3) / 4; left > 0 && !m.silent_;) {
            int n;
            {
                const std::scoped_lock lock(m.waiting_mutex_);
                n = std::min({left, kFrames, (int)(m.waiting_.size() / 2)});
                std::copy_n(m.waiting_.begin(), n * 2, pairs);
                m.waiting_.erase(m.waiting_.begin(), m.waiting_.begin() + n * 2);
            }
            if (n == 0) return;
            for (int i = 0; m.leaves_ && i < n; i++) {
                m.left_ = std::max(0.0f, m.left_ - 1000.0f / ((float)kFade * (float)m.rate_));
                for (int c = 0; c < 2; c++) pairs[i * 2 + c] = (int16_t)std::lround((float)pairs[i * 2 + c] * m.left_);
            }
            SDL_PutAudioStreamData(to, pairs, n * 4);
            if (m.left_ <= 0) m.silent_ = true;
            left -= n;
        }
    }

    // `left`: frames to the end of the song; the game's songs have no end of their own
    void fade(int16_t* pairs, int frames, int rate, uint64_t left) {
        const bool ends = left <= (uint64_t)kEnd * rate / 1000;
        const float step = 1000.0f / ((float)(ends ? kEnd : kFade) * (float)rate);
        for (int i = 0; i < frames; i++) {
            level_ = ends ? std::max(0.0f, level_ - step) : std::min(1.0f, level_ + step);
            for (int c = 0; c < 2; c++) pairs[i * 2 + c] = (int16_t)std::lround((float)pairs[i * 2 + c] * level_);
        }
    }

    const std::shared_ptr<disc::Partition> disc_;
    std::atomic<int> song_, rate_{0};
    std::atomic<uint64_t> at_;
    std::atomic<bool> leaves_{false}, silent_{false};
    std::mutex waiting_mutex_;
    std::deque<int16_t> waiting_;
    float level_ = 0, left_ = 1;  // left_: of the fade at the end of all
    std::jthread thread_;
};

std::unique_ptr<Music> g_music;

}  // namespace

bool has_music(const disc::Partition& disc) { return setup_songs::after(disc, -1) >= 0; }

bool setup_music_on() { return options::number("setup_music", 1) != 0; }

void setup_music(const std::shared_ptr<disc::Partition>& disc) {
    if (!disc || !setup_music_on()) {
        if (g_music) g_music->fade_out();
        return;
    }
    if (g_music && !g_music->leaves()) return;
    // on from where it was
    const int song = g_music ? g_music->song() : setup_songs::after(*disc, -1);
    const uint64_t at = g_music ? g_music->at() : 0;
    g_music.reset();
    if (song >= 0) g_music = std::make_unique<Music>(disc, song, at);
}

void toggle_setup_music(const std::shared_ptr<disc::Partition>& disc) {
    options::set("setup_music", !setup_music_on());
    setup_music(disc);
}

void end() { g_music.reset(); }

}  // namespace desktop::menu_audio
