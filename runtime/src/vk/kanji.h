// The kanji of the game's Japanese letters. Its pictures of them are too small for all their strokes, so they are drawn from
// the outlines of a font: Rounded M+ 1c Medium, Copyright 2016 The Rounded M+ Project Authors, SIL Open Font License 1.1
// (licenses/LICENSE-mplus.txt), each as large as the game's own and in its place.
#pragma once
#include <cstdint>

namespace kanji {

// `out`: the sheet with this hash, `times` as large, `wide` points in a row; without kanji it stays as it is
void draw(uint64_t texture, uint8_t* out, int wide, int times);

}  // namespace kanji
