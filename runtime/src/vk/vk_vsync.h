#pragma once
#include <cstdint>

namespace gfx::refresh_clock {

struct Clock {
    int64_t at = 0;
    int64_t period = 0;
    int64_t lead = 0;
};

void want(bool on);
double rate();  // pictures of the display in a second, 0: not known yet
bool read(Clock& out);
void shown_at(int64_t ns);
void took(int64_t ns);

}  // namespace gfx::refresh_clock
