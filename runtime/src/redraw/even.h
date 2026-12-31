// For drawings of few even colours: each place gets the one of them that it is nearest to, so all edges are sharp and no colour is new.
#pragma once
#include "pixels.h"

namespace redraw {

// The drawing kTimes as large, red in the lowest byte. `blur`, in texels: more makes edges smoother and corners rounder.
std::vector<uint32_t> even_colors(const Drawing& d, float blur);

}  // namespace redraw
