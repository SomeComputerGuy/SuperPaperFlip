// The game's pictures of the Remote's buttons, painted with what is printed on the button of the controller that does the same.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace redraw::buttons {

enum class Brand { Plain, Xbox, PlayStation };  // the colours of its letters

// What is printed on them. An empty one: the game's own picture stays.
struct Marks {
    std::string two, one, flip;
    Brand brand = Brand::Plain;
    bool operator==(const Marks&) const = default;
};

// By any thread. The number goes up with each change.
void use(const Marks& marks);
uint32_t version();

bool known(uint64_t texture, int w, int h);
// kTimes as large, then its smaller levels down to the size of the original, red in the lowest byte. Empty: the original stays.
std::vector<uint32_t> picture(uint64_t texture);

}  // namespace redraw::buttons
