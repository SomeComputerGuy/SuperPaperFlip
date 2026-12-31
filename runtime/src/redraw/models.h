// Pictures that find_shapes() does not get right by itself, as too much lies on few texels. For each it is known what it is, a card, a key,
// a star, and so which shapes it has and which of their edges go together. Where these are and their colours is measured in the picture.
#pragma once
#include "fitter.h"

namespace redraw {

enum class Model { Tile, Rings, Ring, StarInStar, HoleInStar, Crosshair, Triangles, Card, QuarterFrame, Plus, Key, Kite, Bar, NameBar, Blobs, BubbleEdge, Intelligent, Check, CrossMark, Arrow, Button, Ball, TwoBlades, Chevrons, Stripes, Slab, Glow };

// Empty: the picture is not like that.
// `letters`: for Model::Intelligent, "YOU GOT A" in the same lettering but much larger; its G is taken from there.
std::vector<Layer> measure(const Drawing& d, Model model, const Drawing* letters = nullptr, const Stop& stop = {});

}  // namespace redraw
