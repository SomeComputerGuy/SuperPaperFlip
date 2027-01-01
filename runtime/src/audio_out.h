// Host audio output: 48 kHz stereo s16 (SDL on computers, AAudio on Android), fed by the game's thread.
#pragma once
#include <cstdint>

namespace audio {

constexpr int kRate = 48000;

void init();                                    // opens the default output device (safe to call twice)
void output_added();                            // computers: another one is there now, which counts if there was none
// What the game plays, `rate` pairs of samples a second (console::g_on_sound). The game's clock follows that of this device, not
// that of the sound output: the speed is changed a little so that the queue stays at its target.
void play(const int16_t* pairs, uint32_t count, uint32_t rate);
void push(const int16_t* stereo, int frames);   // interleaved L/R
int buffered_frames();                          // frames queued for the device
int target_frames();                            // latency the producer should aim for
void stats(uint64_t& gaps, uint64_t& dropped);  // times the queue ran empty / frames discarded
void set_paused(bool paused);                   // app in the background: fades out and stops the device
void flush();                                   // drop what is queued
void set_muted(bool on);
void set_mono(bool on);                         // both sides play what they had apart
void set_boost_db(int db);
void set_volume(int percent);                   // 0 to 100, as it is heard: half of it sounds half as loud

}  // namespace audio
