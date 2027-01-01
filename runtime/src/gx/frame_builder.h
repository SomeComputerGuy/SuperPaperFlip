// SPDX-License-Identifier: MPL-2.0
// Makes frames out of the command stream: decodes vertices, notes the state of each draw as an object, and joins
// neighbouring draws that differ only in what an object holds. The order of the draws never changes.
// For the graphics thread only.
#pragma once
#include <algorithm>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "gx/copies.h"
#include "gx/frame.h"
#include "gx/memory_watch.h"
#include "gx/parser.h"
#include "gx/texture_cache.h"
#include "gx/vertex_cache.h"

namespace gx {

class FrameBuilder : public Output {
public:
    // `finished` gets each frame when the game copies it to the display. It may swap the frame for another one
    // that is no longer needed.
    FrameBuilder(const Memory& memory, std::function<void(Frame&)> finished);

    void draw(const Registers& r, const Draw& d) override;
    void action(const Registers& r, uint8_t reg, uint32_t value, uint64_t position) override;
    void scene_drawn() override;

    // The game has written there: it cleaned the processor's cache over these bytes.
    void memory_written(uint32_t address, uint32_t size) {
        watch_.written(address, size);
        copies_.look_again(address, size);
    }

    // The game may have written anywhere without telling: it does so once it knows that the commands so far are carried
    // out, and on the console the processor's cache soon runs over.
    void look_again() { watch_.next_frame(); }

    // Copies to textures stay on the graphics chip. `write` puts the bytes of one into the game's memory (rows of
    // CopyShape::row_bytes, CopyShape::stride apart); the frame that made it was given to `finished` before, so it may
    // have to wait for the chip. Copies come in the order they were made. Without `write` they never reach memory.
    void set_copy_writer(std::function<void(const Copies::Made&)> write) { write_copy_ = std::move(write); }
    // Copies that nothing has used for a long time are written, too, before they are forgotten. The game may have another
    // use for that memory by now, so that waits until `quiet` says that the game does nothing meanwhile.
    void set_quiet(std::function<bool()> quiet) { quiet_ = std::move(quiet); }
    // The game is about to read these bytes (it drops them from the processor's cache), or a saved state needs them:
    // afterwards memory has them.
    void cpu_will_read(uint32_t address, uint32_t size) { write_copies(address, size); }
    bool copied(uint32_t to, uint32_t from, uint32_t size) { return copies_.again_at(to, from, size, frame_.old_textures); }  // Copies::again_at()
    // For any thread, so that the game waits for the graphics thread only when it must: false if cpu_will_read()
    // would do nothing. The commands before it have to be read already; a game waits for them before it reads a copy.
    bool copy_waits(uint32_t address, uint32_t size) const { return copies_.waiting(address, size); }

    // For a save state, which is only taken between two pictures: what was drawn on is empty then, as the last copy to the
    // display has left it.
    bool between_pictures() const { return between_; }
    const Copy& last_picture() const { return last_; }
    // Afterwards memory may change into that of the state, then load_state().
    void leave_memory();
    void load_state(const Copy& last_picture, const std::vector<uint8_t>& palettes, const std::vector<uint8_t>& preloaded);

    // An index holds the object's number in its draw call above the vertex's 16 bits. Every device takes indices of 24 bits;
    // `largest`: the one that this device takes.
    void set_largest_index(uint32_t largest) { objects_in_one_ = std::min((uint64_t(largest) + 1) >> 16, uint64_t(0x10000)); }

    // The frame so far; end_frame() finishes it without a copy to the display.
    const Frame& frame() const { return frame_; }
    void end_frame();

    const std::vector<Pipeline>& pipelines() const { return pipelines_; }  // numbers stay the same
    const VertexCache& vertex_cache() const { return vertices_; }
    const TextureCache& texture_cache() const { return textures_; }
    const Copies& copies() const { return copies_; }
    const MemoryWatch& watch() const { return watch_; }

private:
    // Groups of registers whose counters are added up: the sum moves when one of them does.
    struct Seen {
        uint32_t sum = 0;
        bool known = false;
        bool same(uint32_t now) {
            if (known && sum == now) return true;
            known = true;
            sum = now;
            return false;
        }
    };
    struct Reader {
        VertexReader reader;
        Seen format, arrays;
    };

    void start_frame();
    const VertexReader& reader(const Registers& r, unsigned format);
    void update_pipeline(const Registers& r, VertexLayout layout, Topology topology);
    bool second_matrices_matter(const Registers& r) const;
    enum class Textures { Ready, NewFrame, Failed };
    Textures update_textures(const Registers& r);  // NewFrame: the frame had to end, the draw starts again; Failed: see why_
    bool write_copies(uint32_t address, uint32_t size);  // true: the frame had to end for it
    bool outside(const Registers& r, const Extent& box);  // of the picture, with everything in it
    void update_view(const Registers& r);
    void update_matrices(const Registers& r, uint16_t matrix_bits);
    void update_state(const Registers& r, uint16_t matrix_bits);
    // Rows of a matrix memory, added to the frame if they are not the ones at `known` already.
    uint32_t rows(const uint32_t* memory, uint32_t width, uint32_t size, uint32_t first, uint32_t count, uint32_t known);

    MemoryWatch watch_;
    VertexCache vertices_;
    TextureCache textures_;
    Copies copies_;
    std::function<void(Frame&)> finished_;
    std::function<void(const Copies::Made&)> write_copy_;
    std::function<bool()> quiet_;
    Frame frame_;
    std::vector<Pipeline> pipelines_;
    std::unordered_multimap<uint64_t, uint32_t> pipeline_numbers_;

    // the state of the last draw
    std::array<Reader, 8> readers_{};
    Pipeline pipeline_{};
    uint32_t pipeline_number_ = 0;
    bool needs_normals_ = false;
    bool second_matrices_ = false;  // a second matrix changes a texture coordinate
    uint32_t textures_pipeline_ = ~0u, coords_pipeline_ = ~0u;  // that these were looked up for
    Object object_{};
    State state_{};
    uint16_t position_bits_ = 0, coord_bits_ = 0;  // vertices name their matrices
    bool had_normals_ = false;
    uint32_t all_positions_ = 0, all_normals_ = 0;  // rows with the whole matrix memory
    Seen pipeline_seen_, second_seen_, textures_seen_, view_seen_, position_seen_, coords_seen_, values_seen_;
    Seen sides_seen_;
    std::array<std::array<float, 4>, 4> sides_{};  // of the picture, for the positions of a list's vertices
    Seen fog_seen_, lights_seen_, indirect_seen_, all_positions_seen_, all_normals_seen_;

    uint32_t draws_ = 0;   // commands of this frame
    bool between_ = true;  // nothing drawn or copied since the last copy to the display
    Copy last_{};          // that one
    bool joined_ = false;  // the next draw may continue the last draw call
    uint32_t objects_in_one_ = 256;  // draw call
    std::string why_;
};

}  // namespace gx
