// The icons with a head of Mario, Luigi, Peach or Bowser are 40 texels wide, too few for a face. The disc has the same heads
// several times as large in the pictures of the figures: the icon is made from that one, with its own rim around it.
#pragma once
#include <cstdint>
#include <vector>

#include "../art/picture.h"

namespace redraw {

struct Head;
const Head* head_of(uint64_t texture, int w, int h);  // nullptr: it is no such icon

// where the large head is: a file of the disc, and the name of the picture in it
const char* file_of(const Head& head);
uint64_t picture_of(const Head& head);

// The icon kTimes as large, red in the lowest byte; `from`: that picture.
std::vector<uint32_t> icon(const Head& head, const art::Picture& from);

}  // namespace redraw
