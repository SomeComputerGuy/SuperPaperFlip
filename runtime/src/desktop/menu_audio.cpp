#include "menu_audio.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <future>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "../menu_sounds.h"
#include "../platform.h"
#include "../setup_songs.h"
#include "options.h"

namespace desktop::menu_audio {
namespace {

constexpr int kFade = 400, kCut = 40, kEnd = 3000, kFrames = 1024;
constexpr size_t kStreams = 4, kWavHeader = 44, kWavRate = 24;
constexpr float kCeiling = 31000, kRelease = 2.1e-4f;  // as in audio_queue.cpp

std::atomic<float> g_boost{1}, g_volume{1}, g_music_volume{1};
std::atomic<bool> g_muted{false};

float loudness() { return g_muted ? 0 : g_volume.load(); }

struct FreeStream { void operator()(SDL_AudioStream* s) const { SDL_DestroyAudioStream(s); } };
using Stream = std::unique_ptr<SDL_AudioStream, FreeStream>;

SDL_AudioDeviceID device() {
    static std::mutex mutex;
    static SDL_AudioDeviceID id = 0;  // 0: there is no output, or none yet
    const std::scoped_lock lock(mutex);
    if (!id && SDL_InitSubSystem(SDL_INIT_AUDIO)) id = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
    return id;
}

class Music {
public:
    // `again`: the same song without an end, else the others follow
    Music(std::shared_ptr<disc::Partition> disc, int song, uint64_t at, bool again) : disc_(std::move(disc)), song_(song), at_(at), again_(again), thread_([this](std::stop_token stop) { run(stop); }) {}
    void fade_out() { leaves_ = true; }
    void hush() { silent_ = true; }
    void step(bool forward) { if (!again_) step_ = forward ? 1 : -1; }
    bool leaves() const { return leaves_; }
    struct Heard {
        int song;
        uint64_t at;  // the frame
    };
    // now; the decoder can be in the next song already
    Heard heard() {
        const std::scoped_lock lock(waiting_mutex_);
        const uint64_t waits = waiting_.size() / 2;
        if (waits <= at_) return {song_, at_ - waits};
        return before_.song < 0 ? Heard{song_, 0} : Heard{before_.song, before_.at - std::min(before_.at, waits - at_)};
    }

private:
    void run(const std::stop_token& stop) {
        platform::set_thread_name("menu music");
        int broken = -1;  // the first of the songs that could not be read, one after the other
        auto song = setup_songs::Song::open(disc_, song_, at_);
        Stream out;
        int16_t pairs[2 * kFrames];
        while (!stop.stop_requested() && !silent_) {
            if (const int way = step_.exchange(0)) {
                const Heard now = heard();
                const int next = setup_songs::step(*disc_, now.song, way > 0, now.at);
                cut();
                go_to(next, {-1, 0});
                if (next < 0) return;
                level_ = 0;
                song = setup_songs::Song::open(disc_, next, 0);
            }
            const int n = song ? song->read(pairs, kFrames) : 0;
            if (n <= 0) {
                if (!song || at_ == 0) {
                    if (broken == song_) return;
                    if (broken < 0) broken = song_;
                }
                go_to(again_ ? song_ : setup_songs::after(*disc_, song_), at_ ? Heard{song_, at_} : before_);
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
            while (!stop.stop_requested() && !silent_ && !step_ && waits() > (size_t)rate * 2) SDL_Delay(20);
        }
        for (int i = 0; i < 50 && silent_ && !stop.stop_requested() && SDL_GetAudioStreamAvailable(out.get()) > 0; i++) SDL_Delay(10);
    }

    // `before`: what of the one until now can still wait to be heard
    void go_to(int song, Heard before) {
        const std::scoped_lock lock(waiting_mutex_);
        before_ = before, song_ = song, at_ = 0;
    }

    // what waits to be heard ends within a moment
    void cut() {
        const std::scoped_lock lock(waiting_mutex_);
        const size_t pairs = std::min(waiting_.size() / 2, (size_t)rate_ * kCut / 1000);
        waiting_.resize(pairs * 2);
        for (size_t i = 0; i < pairs * 2; i++) waiting_[i] = (int16_t)((float)waiting_[i] * (1 - (float)(i / 2 + 1) / (float)pairs));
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
            const float boost = g_boost, volume = loudness() * g_music_volume;
            for (int i = 0; i < n; i++) {
                if (m.leaves_) m.left_ = std::max(0.0f, m.left_ - 1000.0f / ((float)kFade * (float)m.rate_));
                const float peak = std::max(std::abs((float)pairs[i * 2]), std::abs((float)pairs[i * 2 + 1])) * boost;
                m.limit_ = std::min(peak > kCeiling ? kCeiling / peak : 1.0f, m.limit_ + (1 - m.limit_) * kRelease);
                for (int c = 0; c < 2; c++) pairs[i * 2 + c] = (int16_t)std::lround((float)pairs[i * 2 + c] * boost * m.limit_ * m.left_ * volume);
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
    int song_;     // that is decoded, and how far; the decoder changes them, under waiting_mutex_
    uint64_t at_;
    Heard before_{-1, 0};
    std::atomic<int> rate_{0}, step_{0};
    const bool again_;
    std::atomic<bool> leaves_{false}, silent_{false};
    std::mutex waiting_mutex_;
    std::deque<int16_t> waiting_;
    float level_ = 0, left_ = 1, limit_ = 1;  // left_: of the fade at the end of all
    std::jthread thread_;
};

std::atomic<int> g_ending{0};
// It is silent at once; its end waits for what it is reading, which a sleeping drive can hold up.
struct EndMusic {
    void operator()(Music* m) const {
        m->hush();
        g_ending++;
        std::thread([m] {
            delete m;
            g_ending--;
        }).detach();
    }
};
std::unique_ptr<Music, EndMusic> g_music;
std::shared_ptr<disc::Partition> g_disc;  // of the running game
std::vector<std::vector<uint8_t>> g_waves;
std::future<std::vector<std::vector<uint8_t>>> g_loading;
std::vector<Stream> g_streams;

// on from where it was, if it still fades out
void start(const std::shared_ptr<disc::Partition>& disc, bool again) {
    if (g_music && !g_music->leaves()) return;
    const auto from = g_music ? g_music->heard() : Music::Heard{setup_songs::after(*disc, -1), 0};
    g_music.reset();
    if (from.song >= 0) g_music.reset(new Music(disc, from.song, from.at, again));
}

}  // namespace

bool has_music(const disc::Partition& disc) { return setup_songs::after(disc, -1) >= 0; }

bool setup_music_on() { return options::number("setup_music", 1) != 0; }

void setup_music(const std::shared_ptr<disc::Partition>& disc) {
    if (!disc || !setup_music_on()) {
        if (g_music) g_music->fade_out();
        return;
    }
    start(disc, false);
}

void setup_music_step(bool forward) {
    if (g_music && !g_music->leaves()) g_music->step(forward);
}

void toggle_setup_music(const std::shared_ptr<disc::Partition>& disc) {
    options::set("setup_music", !setup_music_on());
    setup_music(disc);
}

void prepare(std::shared_ptr<disc::Partition> disc) {
    g_disc = std::move(disc);
    g_loading = std::async(std::launch::async, [disc = g_disc] {
        platform::set_thread_name("menu sounds");
        std::vector<std::vector<uint8_t>> all;
        for (int i = 0; i < menu_sounds::kCount; i++) all.push_back(menu_sounds::wav(*disc, i));
        return all;
    });
}

void play(ui::Sound sound) {
    static_assert((int)ui::Sound::Close == menu_sounds::kClose);
    if (g_loading.valid() && g_loading.wait_for(std::chrono::seconds(0)) == std::future_status::ready) g_waves = g_loading.get();
    if ((size_t)sound >= g_waves.size() || g_waves[(size_t)sound].size() <= kWavHeader) return;
    std::erase_if(g_streams, [](const Stream& s) { return SDL_GetAudioStreamAvailable(s.get()) <= 0; });
    if (g_streams.size() >= kStreams) g_streams.erase(g_streams.begin());
    const std::vector<uint8_t>& w = g_waves[(size_t)sound];
    Uint32 rate;
    memcpy(&rate, &w[kWavRate], sizeof rate);
    const SDL_AudioSpec spec{SDL_AUDIO_S16LE, 1, (int)SDL_Swap32LE(rate)};
    Stream s(device() ? SDL_CreateAudioStream(&spec, nullptr) : nullptr);
    if (!s || !SDL_BindAudioStream(device(), s.get())) return;
    SDL_SetAudioStreamGain(s.get(), g_boost * loudness());
    SDL_PutAudioStreamData(s.get(), &w[kWavHeader], (int)(w.size() - kWavHeader));
    SDL_FlushAudioStream(s.get());
    g_streams.push_back(std::move(s));
}

bool menu_music_on() { return options::number("menu_music", 1) != 0; }

void music(bool on) {
    if (on && menu_music_on()) start(g_disc, true);
    else if (g_music) g_music->fade_out();
}

void toggle_menu_music() {
    options::set("menu_music", !menu_music_on());
    music(true);
}

void set_boost(int db) { g_boost = std::pow(10.0f, (float)std::clamp(db, 0, 15) / 20); }

float gain(int percent) {
    const float part = (float)std::clamp(percent, 0, 100) / 100;
    return part * part;
}
void set_volume(int percent) { g_volume = gain(percent); }
void set_music_volume(int percent) { g_music_volume = gain(percent); }

void set_muted(bool on) { g_muted = on; }

void end() {
    g_music.reset();
    for (int i = 0; i < 100 && g_ending; i++) SDL_Delay(10);  // SDL_Quit() comes next
    g_streams.clear();
}

}  // namespace desktop::menu_audio
