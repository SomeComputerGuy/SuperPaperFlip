// "Interpolated": pictures between the game's own, made from the last two. For each of the game's a small picture is drawn of
// how far everything in it has come since the one before (gx/moves.h, without the game's shaders). The present thread moves the
// finished pictures along it on their way to the window, so one in between is a single pass and is kept nowhere.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "gx/moves.h"
#include "vk.h"

namespace gfx::between {

void set(int times);  // pictures shown for each of the game's: 2 to 4, else none. Any thread
int times();          // what is in use
bool on();
enum class Trouble { None, Driver, Memory };  // why there are none, although they were chosen
Trouble trouble();
std::string last_error();  // the name of the text for it, else ""

// ---- render thread
bool changes(bool possible);  // use() would change something
void use(bool possible);  // between two pictures, when no picture waits to be shown: what was set counts from here on
void fail(Trouble why);   // there are no more from the next picture on, until something else is set
struct Scene {
    const gx::Frame& frame;
    const std::vector<gx::Pipeline>& pipelines;
    VkBuffer indices;
    VkDeviceSize indices_at;
    VkBuffer vertices;  // the cached ones
    VkDescriptorSetLayout texture_layout;
    const std::vector<VkDescriptorSet>& textures;  // as in the frame
    const std::vector<VkRect2D>& scissors;         // of each view, in the picture
    const std::function<bool(uint32_t draw, std::vector<VkRect2D>& parts)>& parts;  // where a layer with large holes shows something; false: it has none
    VkExtent2D size;
};
gx::Moves& moves();
void take(const Scene& scene, gx::Moves::Way way);
bool make_image(Image& to, VkFormat format, VkExtent2D size, VkImageUsageFlags usage, bool depth = false);  // false: fail(Memory)
void forget();  // the next picture has none before it
void shown(Image& before, const VkRect2D& part);  // what the picture just taken takes the place of; stays as it is until the next one is shown
uint64_t bytes();

struct Timed {  // the processor's part, for the log
    Timed();
    ~Timed();
    int64_t began;
};

constexpr uint32_t kTile = 8;  // `rough` has a pixel for each of so many of `motion`, see rough.frag
struct Pair {
    Image *picture = nullptr, *motion = nullptr, *motion_before = nullptr, *rough = nullptr;  // `picture`: the one before
    VkRect2D part{};     // of `picture`
    float cells[2] = {}, size[2] = {};  // of the small pictures, in part, and of the picture
    explicit operator bool() const { return picture; }
};
Pair pair();  // empty unless the last two pictures lead into each other

void next_frame();

// ---- what it costs, any thread
struct Cost { float fixed, sized; };  // ms of the graphics chip for each picture of the game: whatever the resolution, and at 480 lines
Cost cost();
void took(float ms, float area);  // one in between; area: how many times as large as 480 lines its picture is, 0: it does not follow the resolution

}  // namespace gfx::between
