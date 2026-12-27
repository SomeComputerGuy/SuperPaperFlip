// SPDX-License-Identifier: MPL-2.0
// The game's lettering as a font file: its letters are small pictures (a BFN file), and their outlines are traced, so that
// computers and Android can write with them at every size.
#pragma once
#include <string>

#include "bytes.h"

namespace art {

// a TrueType file; empty: the BFN file is damaged, or not of this kind. `kept`: one made before, which is
// returned if it was made from the same file
std::string lettering(const Bytes& bfn, const std::string& kept);

}  // namespace art
