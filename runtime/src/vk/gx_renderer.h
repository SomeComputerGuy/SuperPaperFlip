// SPDX-License-Identifier: MPL-2.0
// Draws the frames of the graphics chip (gx/frame.h) with Vulkan: the picture memory at any size and the copies to the display and to textures. For the render thread, after gfx::init().
#pragma once
#include <array>
#include <cstdint>
#include <future>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

#include "gx/wide.h"
#include "gx/empty_cells.h"
#include "gx/frame.h"
#include "gx/word_pool.h"
#include "gx_pipelines.h"
#include "redraw/pictures.h"
#include "vk.h"

namespace gfx {

class GxRenderer {
public:
    struct Options {
        float scale_x = 1, scale_y = 1;  // our pixels for one of the game's; may change from frame to frame
        bool join_layers = true;         // draws layers with the same place as one, see gx/same_layers.h; for tests
        bool skip_empty = true;          // draws large layers only where they show something; for tests
        gx::Wide wide;                   // more than the game's screen is seen; the scales count its pixels, however close together they are
        bool copy_filter = false;        // a copy mixes each row with its neighbours, as on the console
        bool redrawn = true;             // the redrawn pictures and shapes, where there are any; letters are always sharp
        bool six_bits = false;           // for tests: colours of 6 bits with dithering, where nothing is blended
        // where in a pixel the chip looks at a triangle; Dolphin's software renderer does so elsewhere (0.495)
        float sample_place = 7.0f / 12.0f;
        GxPipelines::Shaders shaders = GxPipelines::Shaders::Game;  // for tests: only the general ones or only the fast ones
        bool operator==(const Options&) const = default;
    };

    GxRenderer();
    ~GxRenderer();  // waits for the graphics chip

    // Every frame, in the game's order, also those that nobody will see: they bring textures and vertices for later
    // ones. `wanted` false: its draws are left out if no later frame can show them. `pipelines` and `cached` are
    // FrameBuilder::pipelines() and VertexCache::words(). The size may change only after a gx::Frame::complete() one.
    void draw(const gx::Frame& frame, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached, const Options& options,
              bool wanted = true);

    // What the last display copy shows, for show(), until the next draw(): a copy that changes nothing is a part of the
    // picture memory itself. No image before the first one.
    struct Picture {
        Image& image;
        VkRect2D part;
    };
    // The last frame once more, as often as wanted and with any options: keep() puts away what that changes, bring_back() puts
    // it back. In between there is no draw(), and what the last frame needed is still there.
    void keep(const gx::Frame& frame);
    void draw_again(const gx::Frame& frame, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached, const Options& options);
    void bring_back();
    uint64_t sized_bytes() const;  // of the pictures that follow the options' scale

    void show();  // that picture, on the main screen, without a copy: the next one is made in another image
    Picture picture() { return {shown_memory_ ? color_ : picture_, shown_}; }

    // The bytes that the last copy to the texture `number` (gx::Copy::texture) has in the game's memory: rows of
    // gx::CopyShape::row_bytes without gaps. They are made now, from the texture's picture: games ask for few copies,
    // and it takes the graphics chip longer than the copy itself. Waits for the chip. Until the next draw().
    const uint8_t* copy_bytes(uint32_t number);
    GxPipelines& pipelines() { return *pipelines_; }
    uint64_t waits() const { return waits_; }  // of copy_bytes(), since the start

private:
    // A sheet of the game's font or a piece of its boxes, drawn larger by a thread of its own, or a figure's drawing, read by
    // one (redraw/pictures.h); the original is shown until then. Its smaller levels end with the original, or one as large, for
    // pictures that show it no larger than the console does.
    struct Sharp {
        std::future<std::vector<uint8_t>> made;  // the bytes of all levels
        uint32_t width = 0, height = 0, steps = 0;  // of the largest one; how many are larger than the original
        uint32_t smaller = 0;  // how many are smaller
        uint32_t version = 0;  // of a button: the controller that it was drawn for (redraw::buttons::version()) and 1
        VkFormat format{};
        Image image;
        VkImageView view = VK_NULL_HANDLE;
        uint32_t view_number = 0;
        uint32_t users = 0;   // textures that have it
        bool drawing = false;  // of a figure: there are thousands, so it goes with its last user
        std::optional<redraw::Pictures::Entry> unread;  // it is read once such pictures are wanted
    };
    struct Texture {
        Image image;
        VkImageView view = VK_NULL_HANDLE;
        uint32_t view_number = 0;
        // only for a copy of the picture memory
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        VkBuffer bytes = VK_NULL_HANDLE;
        VmaAllocation bytes_memory = nullptr;
        const uint8_t* mapped = nullptr;
        gx::EmptyCells cells;  // not for a copy
        Sharp* sharp = nullptr;
        Sharp* button = nullptr;  // the same button of the player's controller, see redraw/buttons.h
        gx::Copy copy{};               // the last one that made its picture
        uint64_t made = 0, bytes_of = 0;  // number of that copy, and of the one whose bytes are in `bytes`
    };
    struct Rect {
        int x0, y0, x1, y1;  // pixels of the game, x1 and y1 behind the last one
        bool empty() const { return x0 >= x1 || y0 >= y1; }
        Rect with(const Rect& r) const {
            if (empty() || r.empty()) return empty() ? r : *this;
            return {std::min(x0, r.x0), std::min(y0, r.y0), std::max(x1, r.x1), std::max(y1, r.y1)};
        }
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
    void draw_frame(const gx::Frame& frame, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached, bool wanted, bool again = false);
    void take_vertices(const gx::Frame& frame, const std::vector<uint32_t>& cached);
    void take_textures(const gx::Frame& frame);
    void drop_textures();
    void take_sharp();
    void take_buttons();
    void want_button(uint64_t texture, Sharp& l);
    void put_sharp(Sharp& l, const std::vector<uint8_t>& all);
    void drop_sharp(Sharp& l);
    bool take_drawing(const gx::NewTexture& t, const uint32_t* texels, Texture& to);  // false: there is none
    // the larger picture that draws see, if there is one, also where the game doesn't smooth its own (the page of the save files)
    const Sharp* sharp_of(const Texture& t) const {
        if (t.button && t.button->view) return t.button;
        const Sharp* s = t.sharp;
        return s && s->view && (options_.redrawn || s->format == VK_FORMAT_R8_UNORM) ? s : nullptr;
    }
    uint32_t sharp_steps(const gx::TextureSet& textures, uint32_t slot) const;
    void resize(const Options& options);
    Tables upload_tables(const gx::Frame& frame, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached);
    VkDescriptorSet texture_set(const gx::TextureSet& textures);
    void drop_texture_sets();
    // `next`: what is cleared after it
    bool parts_of_layer(const gx::Frame& frame, uint32_t draw, const gx::Pipeline& pipeline, const std::vector<gx::Placement>& placed);  // into parts_
    void draw_calls(const gx::Frame& frame, const std::vector<gx::Pipeline>& pipelines, const Tables& tables, uint32_t from, uint32_t to, const Clear& next);
    void begin_pass(const Rect& touched, const Clear& next);
    void prepare_copies(const gx::Frame& frame);  // the textures that its copies make
    void retire(Texture& t);
    // a copy into a picture with the size of `to`
    void copy_picture(const gx::CopyShape& shape, const gx::Copy& copy, uint32_t kind, Image& to, VkFramebuffer framebuffer);
    void copy_to_display(const gx::Copy& copy);
    bool copies_as_it_is(const gx::Copy& copy) const;  // the display copy needs no picture of its own
    void take_moves(const gx::Frame& frame, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached, const Tables& tables);
    void drop_other();
    void drop_spare(Image& spare);
    void change_scene(const gx::Frame& frame, uint32_t draws);  // the player's settings for the scene, see looks.h
    void copy_to_texture(const gx::Copy& copy);
    Rect scissor(const gx::View& view) const;
    bool can_be_seen(const gx::View& view) const;
    bool has_six_bits(const gx::Pipeline& p) const;  // each colour of the picture
    VkRect2D scaled(const Rect& r, bool whole = false) const;  // whole: an edge of the screen is one only if the other one is, too
    VkRect2D inside_of(const VkRect2D& all, const gx::ScreenPart& part) const;
    VkExtent2D memory_size() const;  // of color_ and depth_
    void make_color(const Image& made = {});
    VkSampler sampler(uint32_t mode, uint32_t larger = 0);

    Options options_;
    bool no_other_ = false;  // there was no memory for it, in this size
    Image color_, depth_, picture_, other_;  // other_: what color_ was before change_scene, and is again after the next one
    Image spare_, spare_picture_;  // with the pictures of between.h color_ and picture_ are three in turn: these are shown last, as what the next one comes from
    struct Framebuffer {
        VkImage color;
        VkFramebuffer framebuffer;
        VkExtent2D size;
    };
    VkFramebuffer framebuffer(VkExtent2D size);  // for color_ and depth_ from their upper left corner on
    std::vector<Framebuffer> framebuffers_;  // of the images that color_ is in turn (show): the first one of each is as large as it
    Rect changed_{};                         // what may have changed in them since they were made
    VkFramebuffer picture_framebuffer_ = VK_NULL_HANDLE, shown_framebuffer_ = VK_NULL_HANDLE, spare_framebuffer_ = VK_NULL_HANDLE;  // of picture_, and of the one before, which is shown and comes back (show)
    bool picture_new_ = false;       // since the last one that was shown
    VkRenderPass passes_[2][2][2]{};  // colour cleared, depth cleared, depth kept
    VkRenderPass copy_pass_ = VK_NULL_HANDLE;
    bool shown_memory_ = false;
    VkRect2D shown_{};
    Clear clear_;
    bool whole_before_ = true;  // the frame before ended a picture
    bool showed_ = true;        // it was shown
    std::array<float, 3> last_plane_{};  // where the last triangle had its depth

    struct Kept {
        Options options;
        Image color, depth, picture, other, spare, spare_picture;
        std::vector<Framebuffer> framebuffers;
        Rect changed{};
        VkFramebuffer picture_framebuffer = VK_NULL_HANDLE, shown_framebuffer = VK_NULL_HANDLE, spare_framebuffer = VK_NULL_HANDLE;
        bool picture_new = false;
        bool shown_memory = false;
        bool no_other = false;
        VkRect2D shown{};
        Clear clear;
        std::array<float, 3> last_plane{};
        std::map<uint32_t, Texture> copies;  // by number
    };
    Kept kept_;
    void exchange_kept();  // all but the copies

    VkBuffer vertices_ = VK_NULL_HANDLE;  // a copy of the cached vertices
    VmaAllocation vertices_memory_ = nullptr;
    uint8_t* vertices_mapped_ = nullptr;  // null: they are copied there by the graphics chip
    size_t vertex_words_ = 0;
    uint64_t vertex_frame_ = 0;
    const std::shared_ptr<uint64_t> vertex_frame_done_ = std::make_shared<uint64_t>(0);  // the last one that the chip has finished
    std::vector<Texture> textures_;  // by number
    std::vector<uint32_t> old_textures_;  // of the last frame: they go when the next one begins
    std::map<uint64_t, Sharp> sharp_;  // by the hash of the original
    std::map<uint64_t, Sharp> buttons_;  // the same
    std::shared_ptr<const redraw::Pictures> pictures_;
    std::unique_ptr<redraw::Reader> reader_;
    Texture white_;                  // for those that a draw does not use

    // Sets stay from frame to frame. A view's number is never given to another one, so a set of a view that is gone is
    // never found again, and is written anew for others once nobody has used it for some time.
    using SetKey = std::array<uint64_t, 8>;
    struct SetHash {
        size_t operator()(const SetKey& k) const {
            uint64_t h = 0;
            for (uint64_t v : k) h = (h ^ v) * 0x9E3779B97F4A7C15ull, h ^= h >> 32;
            return size_t(h);
        }
    };
    struct KeptSet {
        VkDescriptorSet set;
        uint64_t frame;  // of the last use
    };
    std::unordered_map<SetKey, KeptSet, SetHash> texture_sets_;
    std::vector<VkDescriptorPool> set_pools_;
    const std::shared_ptr<std::vector<VkDescriptorSet>> free_sets_ = std::make_shared<std::vector<VkDescriptorSet>>();
    uint64_t frame_ = 0;
    uint32_t views_ = 0;  // how many have a number

    VkDescriptorSetLayout state_layout_ = VK_NULL_HANDLE, texture_layout_ = VK_NULL_HANDLE, copy_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE, copy_layout_ = VK_NULL_HANDLE;
    VkShaderModule copy_vertex_ = VK_NULL_HANDLE, copy_fragment_ = VK_NULL_HANDLE, copy_display_ = VK_NULL_HANDLE, copy_compute_ = VK_NULL_HANDLE, clear_fragment_ = VK_NULL_HANDLE;
    std::unique_ptr<GxPipelines> pipelines_;
    VkPipeline copy_pipeline_ = VK_NULL_HANDLE, display_pipeline_ = VK_NULL_HANDLE, bytes_pipeline_ = VK_NULL_HANDLE;
    VkPipeline clear_color_ = VK_NULL_HANDLE, clear_alpha_ = VK_NULL_HANDLE;  // one of the two only
    uint64_t copies_ = 0, waits_ = 0;
    std::vector<gx::ScreenPart> parts_;
    struct Join {
        uint32_t first, count, number;  // see gx::Layers
        gx::TextureSet textures;
    };
    std::vector<Join> joins_;  // layers that are drawn as one, of this frame
    const std::vector<uint32_t>* cached_ = nullptr;  // vertices, during draw()
    VkSampler samplers_[512]{};
};

}  // namespace gfx
