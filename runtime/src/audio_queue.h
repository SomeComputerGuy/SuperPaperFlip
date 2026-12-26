#pragma once
#include <cstdint>

namespace audio::queue {

void init();
void put(const int16_t* stereo, int frames);
void pull(int16_t* out, int frames);
int size();
void set_quiet(bool quiet);  // true: fades out, and waits until that has happened
void dump(const int16_t* stereo, int frames);

}  // namespace audio::queue
