// SPDX-License-Identifier: MPL-2.0
// Draws the frames of the graphics chip (gx/frame.h) with Vulkan: the picture memory at any size, one general shader
// for all of the chip's states, and the copy to the display. For the render thread, after gfx::init().
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "gx/frame.h"
#include "vk.h"

namespace gfx {

class GxRenderer {
public:
    struct Options {
        float scale_x = 1, scale_y = 1;  // our pixels for one of the game's; may change from frame to frame
        bool copy_filter = false;        // the display copy mixes each row with its neighbours, as on the console
        bool six_bits = false;           // for tests: colours of 6 bits with dithering, where nothing is blended
        // where in a pixel the chip looks at a triangle; Dolphin's software renderer does so elsewhere (0.495)
        float sample_place = 7.0f / 12.0f;
        bool operator==(const Options&) const = default;
    };

    GxRenderer();
    ~GxRenderer();  // waits for the graphics chip

    // Every frame, in the game's order, also those that nobody will see: they bring textures and vertices for later
    // ones. `wanted` false: its draws are left out if no later frame can show them. `pipelines` and `cached` are
    // FrameBuilder::pipelines() and VertexCache::words().
    void draw(const gx::Frame& frame, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached, const Options& options,
              bool wanted = true);

    // What the last display copy made, for show(). No image before the first one.
    Image& picture() { return picture_; }

private:
    struct Texture {
        Image image;
        VkImageView view = VK_NULL_HANDLE;
    };
    struct Rect {
        int x0, y0, x1, y1;  // pixels of the game, x1 and y1 behind the last one
        bool empty() const { return x0 >= x1 || y0 >= y1; }
        bool contains(const Rect& r) const { return r.empty() || (r.x0 >= x0 && r.y0 >= y0 && r.x1 <= x1 && r.y1 <= y1); }
    };
    // A copy clears the memory afterwards. It is done when the next draws begin, for free if it covers them all.
    struct Clear {
        bool color = false, alpha = false, depth = false;
        Rect rect{};
        VkClearColorValue value{};
        float depth_value = 0;
    };
    struct Tables;

    void create_passes();
    void take_vertices(const gx::Frame& frame, const std::vector<uint32_t>& cached);
    void take_textures(const gx::Frame& frame);
    void drop_textures(const gx::Frame& frame);
    void resize(const Options& options);
    Tables upload_tables(const gx::Frame& frame, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached);
    void draw_calls(const gx::Frame& frame, const std::vector<gx::Pipeline>& pipelines, const Tables& tables, uint32_t from, uint32_t to, const Clear& next);
    void begin_pass(const Rect& touched, const Clear& next);  // `next`: what is cleared after it
    void copy_to_display(const gx::Copy& copy);
    Rect scissor(const gx::View& view) const;
    VkRect2D scaled(const Rect& r) const;
    VkPipeline pipeline(uint32_t number, const gx::Pipeline& p);
    VkSampler sampler(uint32_t mode);

    Options options_;
    const VkFormat depth_format_;
    Image color_, depth_, picture_;
    VkImageView color_view_ = VK_NULL_HANDLE;  // for the shader of the display copy
    VkFramebuffer framebuffer_ = VK_NULL_HANDLE, picture_framebuffer_ = VK_NULL_HANDLE;
    VkRenderPass passes_[2][2][2]{};  // colour cleared, depth cleared, depth kept
    VkRenderPass copy_pass_ = VK_NULL_HANDLE;
    Clear clear_;

    VkBuffer vertices_ = VK_NULL_HANDLE;  // a copy of the cached vertices
    VmaAllocation vertices_memory_ = nullptr;
    size_t vertex_words_ = 0;
    std::vector<Texture> textures_;  // by number
    Texture white_;                  // for those that a draw does not use

    VkDescriptorSetLayout state_layout_ = VK_NULL_HANDLE, texture_layout_ = VK_NULL_HANDLE, copy_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE, copy_layout_ = VK_NULL_HANDLE;
    VkShaderModule vertex_ = VK_NULL_HANDLE, fragment_[3]{}, copy_vertex_ = VK_NULL_HANDLE, copy_fragment_ = VK_NULL_HANDLE;
    std::vector<VkPipeline> by_number_;  // of FrameBuilder::pipelines
    struct Made {
        uint64_t key;
        VkPipeline pipeline;
    };
    std::vector<Made> made_;  // few: the general shader needs one for each fixed state only
    VkPipeline copy_pipeline_ = VK_NULL_HANDLE;
    VkSampler samplers_[128]{};
};

}  // namespace gfx
