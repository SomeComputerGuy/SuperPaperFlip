// SPDX-License-Identifier: MPL-2.0
// Makes frames out of the command stream: decodes vertices, notes the state of each draw as an object, and joins
// neighbouring draws that differ only in what an object holds. The order of the draws never changes.
// For the graphics thread only.
#pragma once
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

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

    // The game has written there: it cleaned the processor's cache over these bytes.
    void memory_written(uint32_t address, uint32_t size) { watch_.written(address, size); }

    // The frame so far; end_frame() finishes it without a copy to the display.
    const Frame& frame() const { return frame_; }
    void end_frame();

    const std::vector<Pipeline>& pipelines() const { return pipelines_; }  // numbers stay the same
    const VertexCache& vertex_cache() const { return vertices_; }
    const TextureCache& texture_cache() const { return textures_; }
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
    bool update_textures(const Registers& r);  // false: see why_
    void update_view(const Registers& r);
    void update_matrices(const Registers& r, uint16_t matrix_bits);
    void update_state(const Registers& r, uint16_t matrix_bits);
    // Rows of a matrix memory, added to the frame if they are not the ones at `known` already.
    uint32_t rows(const uint32_t* memory, uint32_t width, uint32_t size, uint32_t first, uint32_t count, uint32_t known);

    MemoryWatch watch_;
    VertexCache vertices_;
    TextureCache textures_;
    std::function<void(Frame&)> finished_;
    Frame frame_;
    std::vector<Pipeline> pipelines_;
    std::unordered_multimap<uint64_t, uint32_t> pipeline_numbers_;

    // the state of the last draw
    std::array<Reader, 8> readers_{};
    Pipeline pipeline_{};
    uint32_t pipeline_number_ = 0;
    bool needs_normals_ = false;
    Object object_{};
    State state_{};
    uint16_t position_bits_ = 0, coord_bits_ = 0;  // vertices name their matrices
    bool had_normals_ = false;
    uint32_t all_positions_ = 0, all_normals_ = 0;  // rows with the whole matrix memory
    Seen pipeline_seen_, textures_seen_, view_seen_, position_seen_, coords_seen_, values_seen_;
    Seen fog_seen_, lights_seen_, indirect_seen_, all_positions_seen_, all_normals_seen_;

    uint32_t draws_ = 0;   // commands of this frame
    bool joined_ = false;  // the next draw may continue the last draw call
    std::string why_;
};

}  // namespace gx
