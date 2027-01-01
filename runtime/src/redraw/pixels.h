// What a drawing of the game needs besides the enlarging itself (enlarge.h): it was packed into blocks of 4 x 4 texels
// with few colours each, and has a hard cut-out edge.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace redraw {

constexpr int kTimes = 4;  // how much larger a drawing becomes

using Color = std::array<float, 3>;  // red, green, blue, 0 to 255

struct Drawing {
    int w = 0, h = 0;
    std::vector<uint32_t> texels;  // red in the lowest byte
};

// A few drawings have a fault of their own that shows when they are large: puts it right.
void touch_up(uint64_t texture, Drawing& d);

// Its colours, spread to where nothing is drawn. Where three areas meet in a block, the packing left mixtures of their
// colours that nobody drew: they get the colour of the area that lies there.
// `on_ground`: what is around its line is only the ground that it lies on, though there is much of it (lies_on_ground())
std::vector<Color> cleaned(const Drawing& d, bool on_ground = false);
bool lies_on_ground(uint64_t texture);
// a light or a border so near the rim of a shape that the shape's own colour is nowhere pure beside it
bool light_at_rim(uint64_t texture);

// drawings whose parts are as fine as the texels: the network's picture keeps them, shapes don't. Signs and numbers have two colours
enum class Fine { No, Sign, Number, Other };
Fine too_fine_for_shapes(uint64_t texture);
// Such a picture, light with a dark border: `large` gets nothing between the two colours but at the edge itself.
// `even_border`: returns the edge of the whole as outline() does, following the light one as far away as on the disc; otherwise nothing.
// `opaque`: the drawing's texels, 0 to 255.
std::vector<uint8_t> part_in_two(const Drawing& d, const std::vector<uint8_t>& opaque, const std::vector<Color>& cleaned, std::vector<Color>& large, bool even_border);

// How far each place of a picture is from a shape; `part`: how much of the shape each place has.
std::vector<float> away_from(const std::vector<float>& part, int w, int h);

// How much of each texel is drawn, 0 to 255, for the drawing kTimes as large: its cut-out edge as smooth curves.
std::vector<uint8_t> outline(const Drawing& d);

// The same for the part of a picture `steps` times as large as `d` where `inside(x, y)`.
std::vector<uint8_t> outline(int w, int h, int steps, const std::function<bool(int, int)>& inside);

// Where a round shape only just reaches the edge of its picture, by the places along that edge (`side`: left, right, top, bottom):
// a short piece of the outermost line of texels, and the shape is longer in the next one.
std::vector<bool> touches(int w, int h, int steps, int side, const std::function<bool(int, int)>& inside);

// A drawing that has only a few flat colours is a stack of closed shapes, each filled with one of them. Makes `large`, the
// enlarged picture, into that; false, and `large` as it was: it is another kind of drawing. `edge`: as outline() has it, if the
// shapes tell it, otherwise as it was. `look_further`: for light_at_rim().
bool draw_shapes(const Drawing& d, const std::vector<Color>& cleaned, std::vector<Color>& large, std::vector<uint8_t>& edge, bool look_further = false);

// The cover of a closed polygon, for the drawing kTimes as large; corners in texels of the small drawing.
std::vector<uint8_t> filled(const std::vector<std::array<float, 2>>& corners, int w, int h);

// How far two colours look apart.
float difference(const Color& a, const Color& b);
// The texel x, y of a picture `times` as large as `from`, which has w x h.
Color enlarged(const std::vector<Color>& from, int w, int h, int times, int x, int y);

// The enlarging shifts flat colours a little: brings `large`, kTimes as large, back to those of `original`.
void correct_colors(std::vector<Color>& large, const std::vector<Color>& original, const Drawing& d);

// The network takes fine lines for faults in some drawings and leaves them out: loses_lines(). Where a larger part of `large` is not what
// `cleaned` has there, that part gets the drawing's own colours, enlarged softly.
bool loses_lines(uint64_t texture);
void bring_back(const Drawing& d, const std::vector<Color>& cleaned, std::vector<Color>& large);

// The smooth edge shows places whose texels the disc left empty. In some drawings the network makes up colours for them: loses_rim().
// Those get the colours of the drawing beside them; `edge` as outline() has it.
bool loses_rim(uint64_t texture);
void fill_edge(const Drawing& d, const std::vector<uint8_t>& edge, std::vector<Color>& large);

// A round shape with a soft edge that only just reaches the edge of its picture is cut straight there, as nothing of the
// softness is left. It gets the bow back that the next two lines of texels tell.
void round_off(Drawing& d);

}  // namespace redraw
