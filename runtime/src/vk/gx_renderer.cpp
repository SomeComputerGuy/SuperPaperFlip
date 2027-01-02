// SPDX-License-Identifier: MPL-2.0
#include "gx_renderer.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <utility>

#include "between.h"
#include "gx/same_layers.h"
#include "redraw/buttons.h"
#include "letters.h"
#include "looks.h"
#include "platform.h"
#include "shapes.h"
#include "runtime.h"
#include "vk_window.h"

namespace gfx {
namespace {

// runtime/shaders, compiled to SPIR-V at build time
const uint32_t kCopyVertex[] = {
#include "gx_copy.vert.inc"
};
const uint32_t kCopyFragment[] = {
#include "gx_copy.frag.inc"
};
const uint32_t kCopyDisplay[] = {
#include "gx_copy_display.frag.inc"
};
const uint32_t kCopyCompute[] = {
#include "gx_copy.comp.inc"
};
const uint32_t kClearFragment[] = {
#include "gx_clear.frag.inc"
};

constexpr int kWidth = 640, kHeight = 528;  // of the picture memory
constexpr VkFormat kColor = VK_FORMAT_R8G8B8A8_UNORM;
constexpr float kFarthest = 16777215.0f;
constexpr size_t kTableStep = 64;  // words, the largest step that Vulkan allows for the start of a storage buffer

constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }
constexpr float signed_part(uint32_t v, unsigned low) { return float(int32_t(v << (21 - low)) >> 21); }  // eleven bits
constexpr float byte_part(uint32_t v, unsigned low) { return float(bits(v, low, 8)); }

// the uniform block DrawCall in gx_state.glsl
struct Call {
    uint32_t pipeline[88];
    uint32_t textures[8][4];
    float projection[8];
    float screen[4];
    float fit[4];
    float frozen_depth[4];
    uint32_t indices, lights, objects, rows;
    uint32_t first_index, first_object, options, unused;
    uint32_t state[60];
    float tev_colors[4][4], tev_constants[4][4];
    uint32_t fog[12];
    float fog_color[4];
    uint32_t indirect[12];
    float low_colors[4][4], low_constants[4][4], color_weights[4][4], constant_weights[4][4];
    float texture_steps[8][4];
};
static_assert(sizeof(Call) == 364 * 4 && offsetof(Call, state) == 148 * 4);
// the places that gx_state.glsl uses
using gx::Pipeline;
static_assert(sizeof(Pipeline) == 85 * 4 && offsetof(Pipeline, topology) == 4 && offsetof(Pipeline, indirect_stages) == 8 && offsetof(Pipeline, alpha_test) == 12 &&
              offsetof(Pipeline, vertex_flags) == 15 && offsetof(Pipeline, flags) == 16 && offsetof(Pipeline, swap) == 17 && offsetof(Pipeline, indirect_order) == 7 * 4 &&
              offsetof(Pipeline, color_in) == 8 * 4 && offsetof(Pipeline, order) == 56 * 4 && offsetof(Pipeline, coord_source) == 72 * 4 && offsetof(Pipeline, normalize) == 80 * 4);
static_assert(sizeof(gx::State) == 58 * 4 && offsetof(gx::State, tev_colors) == 20 * 4 && offsetof(gx::State, coord_scale) == 36 * 4 && offsetof(gx::State, alpha) == 52 * 4 &&
              offsetof(gx::State, line_and_point_size) == 57 * 4);
static_assert(sizeof(gx::Object) == 16 && sizeof(gx::Row) == 16 && sizeof(gx::Fog) == 48 && sizeof(gx::Lights) == 512 && sizeof(gx::Indirect) == 48);

// the constants in gx_copy.glsl
struct CopyConstants {
    int32_t origin[2], last[2], first_row, row_step;
    uint32_t kind, options;
    float weights[3], gamma, scale[2];
    int32_t size[2];
};
constexpr uint32_t kDisplay = 13, kCopyHalf = 1, kCopyDepth = 2, kCopyAlpha = 4, kCopyLuminance = 8, kCopySixBits = 16, kCopyDepthFloat = 32;
static_assert(sizeof(CopyConstants) == 64 && offsetof(CopyConstants, weights) == 32 && offsetof(CopyConstants, scale) == 48);

CopyConstants copy_constants(const gx::CopyShape& s, const gx::Copy& c, bool six_bits) {
    CopyConstants k{};
    k.kind = s.kind;
    k.options = (s.half ? kCopyHalf : 0) | (s.depth ? kCopyDepth | (depth_picture().shader_rounds() ? kCopyDepthFloat : 0) : 0) | (s.alpha ? kCopyAlpha : 0) | (s.luminance ? kCopyLuminance : 0) | (six_bits ? kCopySixBits : 0);
    // seven weights, two for the row above, three for this one and two for the one below
    uint32_t w[7];
    for (unsigned i = 0; i < 7; ++i) w[i] = i < 4 ? bits(c.filter[0], 6 * i, 6) : bits(c.filter[1], 6 * (i - 4), 6);
    k.weights[0] = float(w[0] + w[1]);
    k.weights[1] = float(w[2] + w[3] + w[4]);
    k.weights[2] = float(w[5] + w[6]);
    static constexpr float kGamma[4] = {1.0f, 1.7f, 2.2f, 2.2f};
    k.gamma = 1 / kGamma[bits(c.control, 7, 2)];
    return k;
}

VkImageView view_of(Image& image) { return make_view(image); }

constexpr VkImageUsageFlags kPictureUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
constexpr VkImageUsageFlags kMemoryUsage = kPictureUsage | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

void make_image(Image& image, VkFormat format, uint32_t width, uint32_t height, uint32_t levels, VkImageUsageFlags usage) {
    if (!create_image(image, format, width, height, levels, usage))
        fatal("no memory for a picture of %ux%u", width, height);
}

VkFramebuffer make_framebuffer(VkRenderPass pass, std::initializer_list<VkImageView> views, uint32_t width, uint32_t height) {
    VkFramebufferCreateInfo i{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    i.renderPass = pass;
    i.attachmentCount = uint32_t(views.size());
    i.pAttachments = views.begin();
    i.width = width;
    i.height = height;
    i.layers = 1;
    VkFramebuffer f;
    VK_CHECK(vkCreateFramebuffer(R.device, &i, nullptr, &f));
    return f;
}

void retire_framebuffer(VkFramebuffer& f) {
    if (f) on_complete([f] { vkDestroyFramebuffer(R.device, f, nullptr); });
    f = VK_NULL_HANDLE;
}

// what is taken off the depth: fog starts at c, a is its scale
struct FogLine {
    float a, c;
};
FogLine fog_line(const gx::Fog& fog) {
    // eleven bits of a float's fraction, its exponent and sign
    auto number = [](uint32_t v) {
        const uint32_t whole = (v << 12 & 0x7FFFFFFF) | (v >> 19 & 1) << 31;
        float f;
        std::memcpy(&f, &whole, 4);
        return f;
    };
    const uint32_t first = fog.param[0], last = fog.param[3];
    // both without end: only the sign counts
    if (bits(first, 11, 8) == 255 && bits(last, 11, 8) == 255) return {0, bits(first, 19, 1) == 0 && bits(last, 19, 1) == 0 ? -1e30f : 1e30f};
    return {number(first), number(last)};
}

// A viewport on whole pixels: Qualcomm's driver (676.53) also cuts at the viewport's edges and rounds them down, so
// one that ends a twelfth of a pixel early loses its last column. `fit` moves clip space to where the game wants it.
struct Port {
    VkViewport port;
    float fit[4];  // times x and y, then plus w times x and y
};
bool culls_all(const gx::Pipeline& p) { return p.topology == gx::Topology::Triangles && p.cull == 3; }

Port port_of(const gx::View& v, const GxRenderer::Options& o, const gx::Placement& at) {
    float p[6];
    std::memcpy(p, v.viewport, sizeof p);
    Port r{};
    const float shift = o.sample_place - 0.5f;  // Vulkan looks at the middle of a pixel
    auto side = [&](float middle, float half, uint32_t offset, float scale, float screen, float wide, const gx::Side& at, float& start, float& size, float& times, float& plus) {
        middle -= 2.0f * float(offset);
        float first = std::min(middle - half, middle + half), last = std::max(middle - half, middle + half);
        o.wide.part(first, last, screen, wide, true);
        const float from = at(middle - half) * scale, length = 2 * half * at.times * scale;
        const float low = std::floor(first * scale + 1.0f / 64), high = std::ceil(last * scale - 1.0f / 64);
        start = low;
        size = std::max(high - low, 1.0f);
        times = length / size;
        plus = (2 * (from - shift - low) + length) / size - 1;
    };
    // the game's y points up: its height is negative
    side(p[3], p[0], bits(v.scissor[2], 0, 10), o.scale_x, gx::kScreenWidth, o.wide.x, at.x, r.port.x, r.port.width, r.fit[0], r.fit[2]);
    side(p[4], p[1], bits(v.scissor[2], 10, 10), o.scale_y, gx::kScreenHeight, o.wide.y, at.y, r.port.y, r.port.height, r.fit[1], r.fit[3]);
    r.port.minDepth = std::clamp(depth_picture().at(p[5]), 0.0f, 1.0f);
    r.port.maxDepth = std::clamp(depth_picture().at(p[5] - p[2]), 0.0f, 1.0f);
    return r;
}

// Where the last triangle before the draw call `draw` has its depth: a frozen depth goes on in the same plane.
// In pixels of the picture memory: depth = x * [0] + y * [1] + [2]. `before`: that of the frame before.
std::array<float, 3> last_plane(const gx::Frame& f, const std::vector<gx::Placement>& placed, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached, uint32_t draw, const std::array<float, 3>& before) {
    while (draw-- > 0) {
        const gx::DrawCall& d = f.draws[draw];
        const gx::Pipeline& p = pipelines[d.pipeline];
        if (p.topology != gx::Topology::Triangles || p.flags & gx::Pipeline::kFlatDepth) continue;
        const gx::View& view = f.views[d.view];
        float projection[7], port[6], at[3][3];
        std::memcpy(projection, view.projection, sizeof projection);
        std::memcpy(port, view.viewport, sizeof port);
        const gx::Placement place = placed.empty() ? gx::Placement{} : placed[draw];
        for (uint32_t end = d.index_count; end >= 3; end -= 3) {
            bool good = true;
            for (uint32_t i = 0; i < 3; ++i) {
                const uint32_t index = f.indices[d.first_index + end - 3 + i];
                const gx::Object& o = f.objects[d.first_object + (index >> 16)];
                const uint32_t first = o.vertices + (index & 0xFFFF) * gx::layout_words(p.layout);
                const uint32_t* v = (d.vertices_in_frame ? f.vertices.data() : cached.data()) + first;
                const uint32_t row = o.position + (p.layout & gx::part::kMatrices ? v[0] & 63 : 0);
                float position[3], q[3];
                std::memcpy(position, v + gx::layout_offset(p.layout, gx::part::kPosition), sizeof position);
                for (uint32_t k = 0; k < 3; ++k) {
                    float m[4];
                    std::memcpy(m, f.rows[row + k].data(), sizeof m);
                    q[k] = m[0] * position[0] + m[1] * position[1] + m[2] * position[2] + m[3];
                }
                const bool flat = view.projection[6] != 0;
                const float w = flat ? 1 : -q[2], other = flat ? 1 : q[2];
                good = good && w > 0;
                at[i][0] = place.x((projection[0] * q[0] + projection[1] * other) / w * port[0] + port[3] - 2.0f * float(bits(view.scissor[2], 0, 10)));
                at[i][1] = place.y((projection[2] * q[1] + projection[3] * other) / w * port[1] + port[4] - 2.0f * float(bits(view.scissor[2], 10, 10)));
                at[i][2] = (projection[4] * q[2] + projection[5]) / w * port[2] + port[5];
            }
            const float x1 = at[1][0] - at[0][0], y1 = at[1][1] - at[0][1], z1 = at[1][2] - at[0][2];
            const float x2 = at[2][0] - at[0][0], y2 = at[2][1] - at[0][1], z2 = at[2][2] - at[0][2];
            const float area = x1 * y2 - x2 * y1;
            if (!good || area == 0) continue;
            const float dx = (z1 * y2 - z2 * y1) / area, dy = (x1 * z2 - x2 * z1) / area;
            return {dx, dy, at[0][2] - dx * at[0][0] - dy * at[0][1]};
        }
    }
    return before;
}

}  // namespace

// where the frame's numbers are in the memory that the shaders read
struct GxRenderer::Tables {
    VkBuffer buffer = VK_NULL_HANDLE, calls = VK_NULL_HANDLE;
    VkDeviceSize indices = 0;       // bytes
    uint32_t first_call = 0, call_size = 0;
    VkDescriptorSet state[2]{};  // with the cached vertices, with those of the frame
    std::vector<VkDescriptorSet> textures;  // as in the frame
    struct Layers {
        uint32_t first, count;  // draw calls that are one
        VkPipeline pipeline;
        VkDescriptorSet textures;
    };
    std::vector<Layers> layers;
    std::vector<gx::Placement> placed;  // each draw call; empty: as the game says
    std::vector<gx::Row> more_rows;         // of their coordinates
    std::vector<uint32_t> first_more;       // of each draw call
};

GxRenderer::GxRenderer() {
    copy_vertex_ = create_module(kCopyVertex, sizeof kCopyVertex);
    copy_fragment_ = create_module(kCopyFragment, sizeof kCopyFragment);
    copy_display_ = create_module(kCopyDisplay, sizeof kCopyDisplay);
    copy_compute_ = create_module(kCopyCompute, sizeof kCopyCompute);
    clear_fragment_ = create_module(kClearFragment, sizeof kClearFragment);
    if (!copy_vertex_ || !copy_fragment_ || !copy_display_ || !copy_compute_ || !clear_fragment_)
        fatal("the driver does not take the shaders of the graphics chip");
    pictures_ = redraw::Pictures::open(config::pictures_file());
    const auto reads = [](redraw::Packing p) { return bool(p == redraw::Packing::BC7 ? R.features.textureCompressionBC : R.features.textureCompressionASTC_LDR); };
    if (pictures_ && !reads(pictures_->packing())) {
        const redraw::Packing other = pictures_->packing() == redraw::Packing::BC7 ? redraw::Packing::ASTC : redraw::Packing::BC7;
        LOG("[gx] this graphics driver can't read the redrawn pictures%s", reads(other) ? ": they are made again at the next start, for it" : "");
        pictures_ = nullptr;
        if (reads(other)) redraw::Pictures::make(config::pictures_file(), other);  // begins anew
    }
    if (pictures_) reader_ = std::make_unique<redraw::Reader>(pictures_);
    LOG("[gx] %zu redrawn pictures", pictures_ ? pictures_->count() : 0);

    auto set_layout = [](std::initializer_list<VkDescriptorSetLayoutBinding> bindings) {
        VkDescriptorSetLayoutCreateInfo i{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        i.bindingCount = uint32_t(bindings.size());
        i.pBindings = bindings.begin();
        VkDescriptorSetLayout l;
        VK_CHECK(vkCreateDescriptorSetLayout(R.device, &i, nullptr, &l));
        return l;
    };
    constexpr VkShaderStageFlags both = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    state_layout_ = set_layout({{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, both, nullptr},
                                {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
                                {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
                                {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}});
    texture_layout_ = set_layout({{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}});
    constexpr VkShaderStageFlags copying = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    copy_set_layout_ = set_layout({{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, copying, nullptr}, {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}});
    const VkDescriptorSetLayout sets[2] = {state_layout_, texture_layout_};
    VkPipelineLayoutCreateInfo i{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    i.setLayoutCount = 2;
    i.pSetLayouts = sets;
    VK_CHECK(vkCreatePipelineLayout(R.device, &i, nullptr, &layout_));
    const VkPushConstantRange constants{copying, 0, sizeof(CopyConstants)};
    i.setLayoutCount = 1;
    i.pSetLayouts = &copy_set_layout_;
    i.pushConstantRangeCount = 1;
    i.pPushConstantRanges = &constants;
    VK_CHECK(vkCreatePipelineLayout(R.device, &i, nullptr, &copy_layout_));
    create_passes();
    pipelines_ = std::make_unique<GxPipelines>(layout_, passes_[0][0][1]);

    FixedState copy{copy_vertex_, copy_fragment_, copy_layout_, copy_pass_};
    copy.blend.colorWriteMask = 15;
    copy_pipeline_ = make_pipeline(copy);
    copy.fragment = copy_display_;
    display_pipeline_ = make_pipeline(copy);
    VkComputePipelineCreateInfo bytes{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    bytes.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    bytes.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    bytes.stage.module = copy_compute_;
    bytes.stage.pName = "main";
    bytes.layout = copy_layout_;
    VK_CHECK(create_compute_pipelines(1, &bytes, &bytes_pipeline_));
    FixedState clear{copy_vertex_, clear_fragment_, copy_layout_, passes_[0][0][1]};
    clear.blend.colorWriteMask = 7;
    clear_color_ = make_pipeline(clear);
    clear.blend.colorWriteMask = 8;
    clear_alpha_ = make_pipeline(clear);
    if (!copy_pipeline_ || !display_pipeline_ || !clear_color_ || !clear_alpha_) fatal("the driver does not take the shaders of the copies");

    make_image(white_.image, kColor, 1, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    prepare(white_.image, Use::COPY_DST);
    const VkClearColorValue white{{1, 1, 1, 1}};
    const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(command_buffer(), white_.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &white, 1, &all);
    prepare_read(white_.image, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    white_.view = view_of(white_.image);
    white_.view_number = ++views_;
}

GxRenderer::~GxRenderer() {
    wait_idle();
    auto drop = [](Image& image) {
        vkDestroyImageView(R.device, image.attachView, nullptr);
        vkDestroyImageView(R.device, image.view, nullptr);
        if (image.image) vmaDestroyImage(R.vma, image.image, image.alloc);
    };
    textures_.push_back(white_);
    for (Texture& t : textures_) {
        vkDestroyImageView(R.device, t.view, nullptr);
        vkDestroyFramebuffer(R.device, t.framebuffer, nullptr);
        if (t.bytes) vmaDestroyBuffer(R.vma, t.bytes, t.bytes_memory);
        drop(t.image);
    }
    for (auto* all : {&sharp_, &buttons_})
        for (auto& [hash, l] : *all) {
            vkDestroyImageView(R.device, l.view, nullptr);
            drop(l.image);
        }
    drop(color_);
    drop(depth_);
    drop(picture_);
    drop(other_);
    for (const Framebuffer& f : framebuffers_) vkDestroyFramebuffer(R.device, f.framebuffer, nullptr);
    vkDestroyFramebuffer(R.device, picture_framebuffer_, nullptr);
    vkDestroyFramebuffer(R.device, shown_framebuffer_, nullptr);
    if (vertices_) vmaDestroyBuffer(R.vma, vertices_, vertices_memory_);
    pipelines_.reset();
    for (VkPipeline p : {copy_pipeline_, display_pipeline_, bytes_pipeline_, clear_color_, clear_alpha_}) vkDestroyPipeline(R.device, p, nullptr);
    for (VkSampler s : samplers_) vkDestroySampler(R.device, s, nullptr);
    for (auto& a : passes_)
        for (auto& b : a)
            for (VkRenderPass p : b) vkDestroyRenderPass(R.device, p, nullptr);
    vkDestroyRenderPass(R.device, copy_pass_, nullptr);
    for (VkPipelineLayout l : {layout_, copy_layout_}) vkDestroyPipelineLayout(R.device, l, nullptr);
    for (VkDescriptorPool p : set_pools_) vkDestroyDescriptorPool(R.device, p, nullptr);
    for (VkDescriptorSetLayout l : {state_layout_, texture_layout_, copy_set_layout_}) vkDestroyDescriptorSetLayout(R.device, l, nullptr);
    for (VkShaderModule m : {copy_vertex_, copy_fragment_, copy_display_, copy_compute_, clear_fragment_}) vkDestroyShaderModule(R.device, m, nullptr);
}

void GxRenderer::create_passes() {
    // what a pass writes is there for the next one; images that are read get their barrier from prepare()
    constexpr VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr VkAccessFlags writes = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkSubpassDependency before{VK_SUBPASS_EXTERNAL, 0, stages, stages, writes, writes | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, 0};
    VkAttachmentDescription a[2]{};
    a[0].format = kColor;
    a[1].format = depth_picture().format;
    for (VkAttachmentDescription& d : a) {
        d.samples = VK_SAMPLE_COUNT_1_BIT;
        d.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        d.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        d.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    a[0].initialLayout = a[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    a[1].initialLayout = a[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    const VkAttachmentReference color{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}, depth{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &color;
    sub.pDepthStencilAttachment = &depth;
    VkRenderPassCreateInfo i{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    i.attachmentCount = 2;
    i.pAttachments = a;
    i.subpassCount = 1;
    i.pSubpasses = &sub;
    i.dependencyCount = 1;
    i.pDependencies = &before;
    for (int n = 0; n < 8; ++n) {
        a[0].loadOp = n & 4 ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        a[1].loadOp = n & 2 ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        a[1].storeOp = n & 1 ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        VK_CHECK(vkCreateRenderPass(R.device, &i, nullptr, &passes_[n >> 2][n >> 1 & 1][n & 1]));
    }
    a[0].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    i.attachmentCount = 1;
    sub.pDepthStencilAttachment = nullptr;
    VK_CHECK(vkCreateRenderPass(R.device, &i, nullptr, &copy_pass_));
}

// ---------------------------------------------------------------- what a frame brings

void GxRenderer::take_vertices(const gx::Frame& f, const std::vector<uint32_t>& cached) {
    ++vertex_frame_;
    on_complete([done = vertex_frame_done_, before = vertex_frame_ - 1] { *done = before; });
    std::vector<VkBufferCopy> regions;
    VkDeviceSize size = 0;
    auto add = [&](uint32_t first, uint32_t count) {
        regions.push_back({size, VkDeviceSize(first) * 4, VkDeviceSize(count) * 4});
        size += (VkDeviceSize(count) * 4 + 63) & ~VkDeviceSize(63);
    };
    if (cached.size() > vertex_words_ || !vertices_) {
        if (vertices_) on_complete([b = vertices_, m = vertices_memory_] { vmaDestroyBuffer(R.vma, b, m); });
        vertex_words_ = std::max<size_t>(cached.size() * 3 / 2, 1u << 18);
        VkBufferCreateInfo i{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        i.size = VkDeviceSize(vertex_words_) * 4;
        i.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo a{};
        a.usage = VMA_MEMORY_USAGE_AUTO;
        // where the graphics chip has no memory of its own, they are written where it reads them
        const bool shared = R.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU || R.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
        if (shared) {
            a.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
            a.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        }
        VmaAllocationInfo info{};
        if (!shared || vmaCreateBuffer(R.vma, &i, &a, &vertices_, &vertices_memory_, &info) != VK_SUCCESS) {
            a.flags = 0, a.requiredFlags = 0, info = {};
            VK_CHECK(vmaCreateBuffer(R.vma, &i, &a, &vertices_, &vertices_memory_, nullptr));
        }
        vertices_mapped_ = static_cast<uint8_t*>(info.pMappedData);
        if (!cached.empty()) add(0, uint32_t(cached.size()));
    } else {
        for (const gx::Words& w : f.new_vertices)
            if (w.count) add(w.first, w.count);
    }
    if (regions.empty()) return;
    if (vertices_mapped_) {
        if (vertex_frame_ - *vertex_frame_done_ > gx::WordPool::kKeep) end_pass(), wait_idle();  // the chip may still read what was there
        for (const VkBufferCopy& r : regions) write_upload(vertices_mapped_ + r.dstOffset, cached.data() + r.dstOffset / 4, r.size);
        return;
    }
    const Upload u = upload_alloc(size);
    for (const VkBufferCopy& r : regions) write_upload(u.ptr + r.srcOffset, cached.data() + r.dstOffset / 4, r.size);
    for (VkBufferCopy& r : regions) r.srcOffset += u.offset;
    end_pass();
    VkBufferMemoryBarrier b{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.buffer = vertices_;
    b.size = VK_WHOLE_SIZE;
    b.srcAccessMask = b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(command_buffer(), VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &b, 0, nullptr);
    vkCmdCopyBuffer(command_buffer(), u.buf, vertices_, uint32_t(regions.size()), regions.data());
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(command_buffer(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, 0, 0, nullptr, 1, &b, 0, nullptr);
}

void GxRenderer::want_button(uint64_t texture, Sharp& l) {
    l.made = std::async(std::launch::async, [texture] {
        platform::set_thread_name("redraw");
        const platform::LowPriority low;
        const std::vector<uint32_t> all = redraw::buttons::picture(texture);
        std::vector<uint8_t> bytes(all.size() * 4);
        std::memcpy(bytes.data(), all.data(), bytes.size());
        return bytes;
    });
}

void GxRenderer::take_textures(const gx::Frame& f) {
    if (f.new_textures.empty()) return;
    const Upload u = upload(f.texels.data(), VkDeviceSize(f.texels.size()) * 4);
    for (const gx::NewTexture& t : f.new_textures) {
        if (t.number >= textures_.size()) textures_.resize(t.number + 1);
        Texture& to = textures_[t.number];
        if (to.sharp && to.sharp->drawing) to.sharp->users--;
        to = {};
        make_image(to.image, kColor, t.width, t.height, t.levels, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        prepare(to.image, Use::COPY_DST);
        std::vector<VkBufferImageCopy> regions(t.levels);
        VkDeviceSize at = u.offset + VkDeviceSize(t.first_texel) * 4;
        for (uint32_t l = 0; l < t.levels; ++l) {
            regions[l].bufferOffset = at;
            regions[l].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1};
            regions[l].imageExtent = {std::max(uint32_t(t.width) >> l, 1u), std::max(uint32_t(t.height) >> l, 1u), 1};
            at += VkDeviceSize(regions[l].imageExtent.width) * regions[l].imageExtent.height * 4;
        }
        vkCmdCopyBufferToImage(command_buffer(), u.buf, to.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, t.levels, regions.data());
        prepare_read(to.image, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        to.view = view_of(to.image);
        to.view_number = ++views_;
        if (redraw::buttons::known(t.name.texture, t.width, t.height)) {
            to.button = &buttons_[t.name.texture];
            to.button->steps = redraw::kLevels - 1;
            to.button->width = uint32_t(t.width) * redraw::kTimes, to.button->height = uint32_t(t.height) * redraw::kTimes;
            to.button->format = kColor;
        }
        const bool shape = t.levels == 1 && shapes::known(t.name.texture);
        if (!shape && !t.letters && take_drawing(t, &f.texels[t.first_texel], to)) continue;
        if (t.letters || shape) {
            to.sharp = &sharp_[t.name.texture];
            if (Sharp& l = *to.sharp; !l.width) {
                l.steps = shape ? shapes::kSteps : letters::kSteps;
                l.width = uint32_t(t.width) << l.steps, l.height = uint32_t(t.height) << l.steps;
                l.format = shape ? kColor : VK_FORMAT_R8_UNORM;
                std::vector<uint32_t> small(&f.texels[t.first_texel], &f.texels[t.first_texel] + size_t(t.width) * t.height);
                l.made = std::async(std::launch::async, [small = std::move(small), w = int(t.width), h = int(t.height), shape, hash = t.name.texture] {
                    platform::set_thread_name("redraw");
                    const platform::LowPriority low;
                    if (shape) return shapes::levels(hash, small.data(), w, h);
                    return letters::levels(hash, {small.begin(), small.end()}, w, h);  // red, as all are the same
                });
            }
            continue;  // where the original is empty the larger one may not be
        }
        if (t.levels == 1 && !to.button) to.cells = gx::EmptyCells::of(&f.texels[t.first_texel], t.width, t.height);
    }
}

bool GxRenderer::take_drawing(const gx::NewTexture& t, const uint32_t* texels, Texture& to) {
    const uint64_t name = redraw::shown_for(t.name.texture);
    const std::optional<redraw::Pictures::Entry> e = pictures_ ? pictures_->find(name) : std::nullopt;
    if (!e || e->w != t.width || e->h != t.height || e->smaller + 1 < t.levels) return false;
    Sharp& l = sharp_[name];
    if (!l.width) {
        l.drawing = true;
        l.steps = redraw::kLevels - 1;
        l.smaller = e->smaller;
        l.width = e->w * redraw::kTimes, l.height = e->h * redraw::kTimes;
        l.format = pictures_->packing() == redraw::Packing::BC7 ? VK_FORMAT_BC7_UNORM_BLOCK : VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
        l.unread = e;
    }
    l.users++;
    to.sharp = &l;
    if (t.levels == 1 && !to.button) to.cells = gx::EmptyCells::of(texels, t.width, t.height, true);  // its edge is a curve between the texels
    return true;
}

void GxRenderer::take_sharp() {
    size_t taken = 0;
    for (auto i = sharp_.begin(); i != sharp_.end();) {
        auto& [hash, l] = *i;
        if (l.unread && options_.redrawn) l.made = reader_->read(*std::exchange(l.unread, std::nullopt));
        const bool ready = l.made.valid() && l.made.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
        if (l.drawing && !l.users && (ready || !l.made.valid())) {
            drop_sharp(l);
            i = sharp_.erase(i);
            continue;
        }
        ++i;
        constexpr size_t kInOnePicture = 4 << 20;  // bytes: more would make it late when a place with many figures begins
        if (!ready || taken > kInOnePicture) continue;
        const std::vector<uint8_t> all = l.made.get();
        if (all.empty()) continue;  // the original stays
        taken += all.size();
        put_sharp(l, all);
    }
}

void GxRenderer::put_sharp(Sharp& l, const std::vector<uint8_t>& all) {
    const bool blocks = l.drawing;
    static int left = getenv("SUPERPAPERFLIP_REDRAWN_NO_MEMORY") ? std::atoi(getenv("SUPERPAPERFLIP_REDRAWN_NO_MEMORY")) : -1;  // for tests: the picture with this number can't be made
    if (left-- == 0 || !create_image(l.image, l.format, l.width, l.height, l.steps + 1 + l.smaller, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
        l.image = {};
        return LOG("[gx] no memory for a redrawn picture of %ux%u: the original stays", l.width, l.height);
    }
    const Upload u = upload(all.data(), all.size(), 16);  // a block
    prepare(l.image, Use::COPY_DST);
    std::vector<VkBufferImageCopy> regions(l.steps + 1 + l.smaller);
    VkDeviceSize at = u.offset;
    for (uint32_t n = 0; n < regions.size(); ++n) {
        const uint32_t w = std::max(l.width >> n, 1u), h = std::max(l.height >> n, 1u);
        regions[n].bufferOffset = at;
        regions[n].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, n, 0, 1};
        regions[n].imageExtent = {w, h, 1};
        at += blocks ? VkDeviceSize(redraw::blocks(w, h)) * 16 : VkDeviceSize(w) * h * (l.format == kColor ? 4 : 1);
    }
    vkCmdCopyBufferToImage(command_buffer(), u.buf, l.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(regions.size()), regions.data());
    prepare_read(l.image, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    constexpr VkComponentSwizzle kGrey = VK_COMPONENT_SWIZZLE_R;
    l.view = l.format != VK_FORMAT_R8_UNORM ? view_of(l.image) : make_view(l.image, {kGrey, kGrey, kGrey, kGrey});
    l.view_number = ++views_;
}

void GxRenderer::drop_sharp(Sharp& l) {
    if (!l.image.image) return;
    retire_image(l.image);
    on_complete([view = l.view] { vkDestroyImageView(R.device, view, nullptr); });
    l.image = {}, l.view = VK_NULL_HANDLE;
}

void GxRenderer::take_buttons() {
    const uint32_t now = redraw::buttons::version() + 1;
    for (auto& [hash, l] : buttons_) {
        if (l.version != now && !l.made.valid()) l.version = now, want_button(hash, l);
        if (!l.made.valid() || l.made.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
        const std::vector<uint8_t> all = l.made.get();
        drop_sharp(l);
        if (!all.empty()) put_sharp(l, all);
    }
}

uint32_t GxRenderer::sharp_steps(const gx::TextureSet& s, uint32_t slot) const {
    if (!(s.used >> slot & 1)) return 0;
    const Sharp* l = sharp_of(textures_[s.slot[slot].texture]);
    return l ? l->steps : 0;
}

void GxRenderer::retire(Texture& t) {
    if (!t.image.image) return;
    if (t.sharp && t.sharp->drawing) t.sharp->users--;
    retire_image(t.image);
    on_complete([t] {
        vkDestroyImageView(R.device, t.view, nullptr);
        vkDestroyFramebuffer(R.device, t.framebuffer, nullptr);
        if (t.bytes) vmaDestroyBuffer(R.vma, t.bytes, t.bytes_memory);
    });
    t = {};
}

void GxRenderer::drop_textures() {
    for (uint32_t n : old_textures_)
        if (n < textures_.size()) retire(textures_[n]);
    old_textures_.clear();
}

VkDescriptorSet GxRenderer::texture_set(const gx::TextureSet& s) {
    VkDescriptorImageInfo images[8];
    SetKey key;
    for (int i = 0; i < 8; ++i) {
        const bool used = s.used >> i & 1;
        const Texture& t = used ? textures_[s.slot[i].texture] : white_;
        const Sharp* l = sharp_of(t);
        constexpr uint32_t kSmooth = 1 << 4 | 1 << 7;  // larger and smaller
        const uint32_t mode = (used ? s.slot[i].mode0 & 0xFF : 0) | (l ? kSmooth : 0), steps = l ? l->steps : 0;  // all that sampler() looks at
        images[i] = {sampler(mode, steps), l ? l->view : t.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        key[i] = uint64_t(l ? l->view_number : t.view_number) << 32 | steps << 8 | mode;
    }
    const auto [kept, added] = texture_sets_.try_emplace(key, KeptSet{});
    kept->second.frame = frame_;
    if (!added) return kept->second.set;
    if (free_sets_->empty()) {
        constexpr uint32_t kSets = 256;
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kSets * 8};
        VkDescriptorPoolCreateInfo p{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        p.maxSets = kSets;
        p.poolSizeCount = 1;
        p.pPoolSizes = &size;
        VK_CHECK(vkCreateDescriptorPool(R.device, &p, nullptr, &set_pools_.emplace_back()));
        const std::vector<VkDescriptorSetLayout> layouts(kSets, texture_layout_);
        VkDescriptorSetAllocateInfo a{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        a.descriptorPool = set_pools_.back();
        a.descriptorSetCount = kSets;
        a.pSetLayouts = layouts.data();
        free_sets_->resize(kSets);
        VK_CHECK(vkAllocateDescriptorSets(R.device, &a, free_sets_->data()));
    }
    const VkDescriptorSet set = kept->second.set = free_sets_->back();
    free_sets_->pop_back();
    VkWriteDescriptorSet x{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    x.dstSet = set;
    x.descriptorCount = 8;
    x.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    x.pImageInfo = images;
    vkUpdateDescriptorSets(R.device, 1, &x, 0, nullptr);
    return set;
}

void GxRenderer::drop_texture_sets() {
    ++frame_;
    if (frame_ % 64) return;
    std::vector<VkDescriptorSet> old;
    std::erase_if(texture_sets_, [&](const auto& s) {
        if (frame_ - s.second.frame < 128) return false;
        old.push_back(s.second.set);
        return true;
    });
    if (!old.empty()) on_complete([free = free_sets_, old = std::move(old)] { free->insert(free->end(), old.begin(), old.end()); });
}

GxRenderer::Tables GxRenderer::upload_tables(const gx::Frame& f, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached) {
    Tables t;
    if (f.draws.empty()) return t;
    std::vector<gx::Placement>& placed = t.placed;
    placed.resize(options_.wide.on() ? f.draws.size() : 0);
    std::vector<gx::Row>& more_rows = t.more_rows;
    std::vector<uint32_t>& first_more = t.first_more;
    first_more.resize(placed.size());
    for (size_t n = 0; n < placed.size(); ++n) {
        const gx::TextureSet& s = f.textures[f.draws[n].textures];
        gx::CopiedTextures copied;
        for (uint32_t i = 0; i < 8; ++i) {
            if (!(s.used >> i & 1) || s.slot[i].texture >= textures_.size() || !textures_[s.slot[i].texture].framebuffer) continue;
            const gx::CopyShape c(textures_[s.slot[i].texture].copy);
            copied.any |= 1u << i;
            if (c.x <= 0 && c.x + c.source_width >= gx::kScreenWidth) copied.across |= 1u << i;
            if (c.y <= 0 && c.y + c.source_height >= gx::kScreenHeight) copied.down |= 1u << i;
        }
        placed[n] = options_.wide.of(f, f.draws[n], pipelines[f.draws[n].pipeline], cached, copied);
        first_more[n] = uint32_t(more_rows.size());
        for (const auto& c : placed[n].coordinates) {
            const gx::State& state = f.states[f.draws[n].state];
            more_rows.insert(more_rows.end(), c.rows.begin(), c.rows.end());
            const size_t third = state.coord_rows[c.number] + 2;  // the shader takes them from one place; not every matrix has it
            more_rows.push_back(third < f.rows.size() ? f.rows[third] : gx::Row{});
        }
    }
    size_t words = 0;
    auto place = [&](const auto& v) {
        const size_t at = words;
        // each could be a binding of its own
        words = (at + v.size() * sizeof v[0] / 4 + kTableStep - 1) / kTableStep * kTableStep;
        return uint32_t(at);
    };
    const uint32_t first[6] = {place(f.indices), place(f.vertices), place(f.objects), place(f.rows), place(more_rows), place(f.lights)};
    const Upload u = upload_alloc(VkDeviceSize(words) * 4);
    auto put = [&](const auto& v, uint32_t at) {
        write_upload(u.ptr + size_t(at) * 4, v.data(), v.size() * sizeof v[0]);
    };
    put(f.indices, first[0]);
    put(f.vertices, first[1]);
    put(f.objects, first[2]);
    put(f.rows, first[3]);
    put(more_rows, first[4]);
    put(f.lights, first[5]);
    const uint32_t more_at = (first[4] - first[3]) / 4;  // counted as the frame's own rows are
    t.buffer = u.buf;
    t.indices = u.offset;

    joins_.clear();
    // the clear or the copy between two draws keeps them apart
    for (uint32_t n = 0, copy = 0; options_.join_layers && n < f.draws.size();) {
        while (copy < f.copies.size() && f.copies[copy].draws <= n) ++copy;
        const gx::Layers same = gx::same_layers(f, pipelines, cached, n, copy < f.copies.size() ? f.copies[copy].draws : uint32_t(f.draws.size()));
        uint32_t count = same.count;
        const gx::Pipeline& p = pipelines[f.draws[n].pipeline];
        if (!can_be_seen(f.views[f.draws[n].view]) || culls_all(p)) count = 1;
        auto sharp_layer = [&](uint32_t draw) {
            const gx::TextureSet& s = f.textures[f.draws[draw].textures];
            return sharp_steps(s, uint32_t(std::countr_zero(s.used)));
        };
        // a layer with large holes costs less on its own
        for (uint32_t i = 0; count > 1 && i < count; ++i)
            if (parts_of_layer(f, n + i, p, t.placed) || sharp_layer(n + i) != sharp_layer(n)) count = std::max(i, 1u);
        bool moved = same.moved;
        // their corners are the same, so they are placed the same way, but not all of the pictures may go on beyond the game's screen
        for (uint32_t i = 1; i < count && !t.placed.empty(); ++i) moved |= t.placed[n + i].coordinates.empty() != t.placed[n].coordinates.empty();
        if (count > 1) joins_.push_back({n, count, gx::Layers{count, moved}.number(), gx::textures_of_layers(f, n, count)});
        n += count;
    }
    // every state of the frame, before the first one is waited for
    const auto expect = [&](uint32_t n) {
        const gx::DrawCall& d = f.draws[n];
        const gx::Pipeline& p = pipelines[d.pipeline];
        if (can_be_seen(f.views[d.view]) && !culls_all(p)) pipelines_->expect(d.pipeline, p, f.textures[d.textures], has_six_bits(p), options_.shaders);
    };
    const bool waits = pipelines_->waits(options_.shaders);
    auto join = joins_.begin();
    for (uint32_t n = 0; waits && n < f.draws.size(); ++n) {
        if (join != joins_.end() && join->first == n) {
            const uint32_t number = f.draws[n].pipeline;
            pipelines_->expect(number, pipelines[number], join->textures, has_six_bits(pipelines[number]), options_.shaders, join->number);
            n += join++->count - 1;
        } else expect(n);
    }
    for (const Join& j : joins_) {
        const gx::Pipeline& p = pipelines[f.draws[j.first].pipeline];
        bool general;
        if (const VkPipeline ready = pipelines_->find(f.draws[j.first].pipeline, p, j.textures, has_six_bits(p), options_.shaders, general, j.number))
            t.layers.push_back({j.first, j.count, ready, texture_set(j.textures)});
        else
            for (uint32_t i = 0; waits && i < j.count; ++i) expect(j.first + i);
    }

    const uint32_t step = uint32_t(R.props.limits.minUniformBufferOffsetAlignment);
    t.call_size = (uint32_t(sizeof(Call)) + step - 1) / step * step;
    const Upload calls = upload_alloc(VkDeviceSize(t.call_size) * f.draws.size());
    t.calls = calls.buf;
    t.first_call = uint32_t(calls.offset);
    auto layers = t.layers.begin();
    // Most draws have the textures, the view or the state of the one before: only what is different is made again.
    Call c{};
    constexpr uint32_t kNone = ~0u;
    uint32_t has_pipeline = kNone, has_textures = kNone, has_view = kNone, has_state = kNone;
    for (uint32_t n = 0; n < f.draws.size(); ++n) {
        const gx::DrawCall& d = f.draws[n];
        const gx::Pipeline& p = pipelines[d.pipeline];
        const gx::View& view = f.views[d.view];
        if (!can_be_seen(view) || culls_all(p)) continue;  // as draw_calls()
        uint32_t joined = 0;  // the draws after it that it stands for
        if (has_pipeline != d.pipeline) std::memcpy(c.pipeline, &p, sizeof p);
        for (int i = 0; has_textures != d.textures && i < 8; ++i) {
            const gx::TextureUse& use = f.textures[d.textures].slot[i];
            const uint32_t larger = sharp_steps(f.textures[d.textures], uint32_t(i));
            c.textures[i][0] = (use.mode0 & 0xFFFFFF) | larger << 24;
            c.textures[i][1] = use.mode1;
            const float width = 1 / (float(bits(use.image, 0, 10) + 1) * 128), height = 1 / (float(bits(use.image, 10, 10) + 1) * 128);
            std::memcpy(&c.textures[i][2], &width, 4);
            std::memcpy(&c.textures[i][3], &height, 4);
            // The console's 128 steps. For a larger picture they would be so coarse that its level jumped from pixel to pixel.
            const float finer = larger ? 64 : 1;
            c.texture_steps[i][0] = 128 * finer, c.texture_steps[i][1] = width / finer, c.texture_steps[i][2] = height / finer;
        }
        const gx::Placement at = placed.empty() ? gx::Placement{} : placed[n];
        if (has_view != d.view || !placed.empty()) {
            std::memcpy(c.projection, view.projection, 6 * 4);
            c.projection[6] = float(view.projection[6]);
            std::memcpy(c.screen, view.viewport, 2 * 4);
            c.screen[2] = 1 / options_.scale_x;
            c.screen[3] = 1 / options_.scale_y;
            c.screen[0] *= at.x.times, c.screen[1] *= at.y.times;
            const Port port = port_of(view, options_, at);
            std::memcpy(c.fit, port.fit, sizeof c.fit);
        }
        c.frozen_depth[3] = depth_picture().steps;
        if (p.flags & gx::Pipeline::kFlatDepth) {
            const std::array<float, 3> plane = last_plane(f, placed, pipelines, cached, n, last_plane_);
            c.frozen_depth[0] = plane[0] / options_.scale_x;
            c.frozen_depth[1] = plane[1] / options_.scale_y;
            c.frozen_depth[2] = plane[2];
        }
        const gx::State& state = f.states[d.state];
        if (has_state != d.state) {
            std::memcpy(c.state, &state, sizeof state);
            for (int i = 0; i < 4; ++i) {
                const uint32_t *v = state.tev_colors + 2 * i, *k = state.tev_constants + 2 * i;
                const float color[4] = {signed_part(v[0], 0), signed_part(v[1], 12), signed_part(v[1], 0), signed_part(v[0], 12)};
                const float constant[4] = {signed_part(k[0], 0), signed_part(k[1], 12), signed_part(k[1], 0), signed_part(k[0], 12)};
                std::memcpy(c.tev_colors[i], color, sizeof color);
                std::memcpy(c.tev_constants[i], constant, sizeof constant);
                for (int k = 0; k < 4; ++k) {
                    const int low = int(color[k]) & 255, low_constant = int(constant[k]) & 255;
                    c.low_colors[i][k] = float(low) / 255, c.color_weights[i][k] = float(low + (low >> 7)) / 256;
                    c.low_constants[i][k] = float(low_constant) / 255, c.constant_weights[i][k] = float(low_constant + (low_constant >> 7)) / 256;
                }
            }
        }
        for (size_t i = 0; i < at.coordinates.size(); ++i) c.state[offsetof(gx::State, coord_rows) / 4 + at.coordinates[i].number] = more_at + first_more[n] + 3 * uint32_t(i);
        has_pipeline = d.pipeline, has_textures = d.textures, has_view = d.view, has_state = at.coordinates.empty() ? d.state : kNone;
        if (layers != t.layers.end() && layers->first == n) {
            // all have textures of one size; the shader finds them and the colours by the number of the layer
            const int slot = std::countr_zero(f.textures[d.textures].used);
            std::copy_n(c.textures[slot], 4, c.textures[0]);
            std::copy_n(c.texture_steps[slot], 4, c.texture_steps[0]);
            for (uint32_t i = 0; i < layers->count; ++i) {
                const uint32_t material = f.states[f.draws[n + i].state].material[0];
                float color[4];
                for (unsigned k = 0; k < 4; ++k) color[k] = float(material >> (24 - 8 * k) & 255) / 255;
                std::memcpy(i < 7 ? static_cast<void*>(c.textures[i + 1]) : c.texture_steps[7], color, sizeof color);
                const bool goes_on = !placed.empty() && !placed[n + i].coordinates.empty();
                c.state[offsetof(gx::State, coord_rows) / 4 + i] = goes_on ? more_at + first_more[n + i] : f.states[f.draws[n + i].state].coord_rows[0];
            }
            joined = layers++->count - 1;
            has_textures = has_state = kNone;  // the next one has its own again
        }
        if (p.fog) {
            const gx::Fog& fog = f.fogs[state.fog];
            std::memcpy(c.fog, &fog, sizeof c.fog);
            const FogLine line = fog_line(fog);
            std::memcpy(&c.fog[6], &line.a, 4);
            std::memcpy(&c.fog[9], &line.c, 4);
            for (unsigned i = 0; i < 3; ++i) c.fog_color[i] = byte_part(fog.color, 16 - 8 * i);
        }
        if (p.indirect_stages) std::memcpy(c.indirect, &f.indirects[state.indirect], sizeof c.indirect);
        c.indices = first[0];
        c.lights = state.lights == gx::Object::kNone ? 0 : first[5] + state.lights * uint32_t(sizeof(gx::Lights) / 4);
        c.objects = first[2] / 4;
        c.rows = first[3] / 4;
        c.first_index = d.first_index;
        c.first_object = d.first_object;
        c.options = options_.six_bits && (p.pixel_format & 7) == 1 ? GxPipelines::Key::kSixBits : 0;
        write_upload(calls.ptr + size_t(n) * t.call_size, &c, sizeof c);
        n += joined;
    }
    last_plane_ = last_plane(f, placed, pipelines, cached, uint32_t(f.draws.size()), last_plane_);

    const VkDescriptorBufferInfo calls_part{t.calls, 0, sizeof(Call)}, tables{u.buf, u.offset, VkDeviceSize(words) * 4};
    const VkDescriptorBufferInfo vertices[2] = {{vertices_, 0, VK_WHOLE_SIZE}, {u.buf, u.offset + VkDeviceSize(first[1]) * 4, std::max<VkDeviceSize>(f.vertices.size(), 1) * 4}};
    for (int k = 0; k < 2; ++k) {
        t.state[k] = alloc_descriptor_set(state_layout_);
        const VkDescriptorBufferInfo* buffers[4] = {&calls_part, &vertices[k], &tables, &tables};
        VkWriteDescriptorSet w[4];
        for (uint32_t i = 0; i < 4; ++i) {
            w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w[i].dstSet = t.state[k];
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = i ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            w[i].pBufferInfo = buffers[i];
        }
        vkUpdateDescriptorSets(R.device, 4, w, 0, nullptr);
    }

    for (const gx::TextureSet& s : f.textures) t.textures.push_back(texture_set(s));
    return t;
}

VkSampler GxRenderer::sampler(uint32_t mode, uint32_t larger) {
    // wrap s and t, larger, between levels, smaller; the shader does what is left: levels, their limits and the bias
    // Without the game's smaller levels and with one filter for both ways the shader leaves the level to the chip: only the levels of ours that are larger.
    const bool plain = bits(mode, 5, 2) == 0 && bits(mode, 4, 1) == bits(mode, 7, 1);
    const uint32_t key = bits(mode, 0, 5) | (bits(mode, 5, 2) == 2) << 5 | bits(mode, 7, 1) << 6 | (plain ? larger + 1 : 0) << 7;
    static_assert(redraw::kLevels <= 3 && shapes::kSteps <= 2 && std::size(decltype(samplers_){}) == 512);  // `larger` is at most 2
    VkSampler& s = samplers_[key];
    if (s) return s;
    auto wrap = [](uint32_t how) { return how == 1 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : how == 2 ? VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; };
    VkSamplerCreateInfo i{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    i.addressModeU = wrap(bits(key, 0, 2));
    i.addressModeV = wrap(bits(key, 2, 2));
    i.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    i.magFilter = key >> 4 & 1 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    i.mipmapMode = key >> 5 & 1 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    i.minFilter = key >> 6 & 1 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    i.maxLod = plain ? float(larger) : VK_LOD_CLAMP_NONE;
    VK_CHECK(vkCreateSampler(R.device, &i, nullptr, &s));
    return s;
}

// ---------------------------------------------------------------- drawing

bool GxRenderer::has_six_bits(const gx::Pipeline& p) const { return options_.six_bits && bits(p.pixel_format, 0, 3) == 1; }

bool GxRenderer::can_be_seen(const gx::View& v) const {
    float port[2];
    std::memcpy(port, v.viewport, sizeof port);
    return !scissor(v).empty() && port[0] != 0 && port[1] != 0;
}

VkRect2D GxRenderer::inside_of(const VkRect2D& all, const gx::ScreenPart& a) const {
    const auto at = [](int v, float scale, int from, uint32_t size) { return std::clamp(int(std::lround(float(v) * scale)), from, from + int(size)); };
    const int x0 = at(a.x0, options_.scale_x, all.offset.x, all.extent.width), x1 = at(a.x1, options_.scale_x, all.offset.x, all.extent.width);
    const int y0 = at(a.y0, options_.scale_y, all.offset.y, all.extent.height), y1 = at(a.y1, options_.scale_y, all.offset.y, all.extent.height);
    return {{x0, y0}, {uint32_t(x1 - x0), uint32_t(y1 - y0)}};
}

GxRenderer::Rect GxRenderer::scissor(const gx::View& v) const {
    const int x = int(bits(v.scissor[2], 0, 10)) * 2, y = int(bits(v.scissor[2], 10, 10)) * 2;
    return {std::max(int(bits(v.scissor[0], 12, 11)) - x, 0), std::max(int(bits(v.scissor[0], 0, 11)) - y, 0),
            std::min(int(bits(v.scissor[1], 12, 11)) + 1 - x, kWidth), std::min(int(bits(v.scissor[1], 0, 11)) + 1 - y, kHeight)};
}

VkRect2D GxRenderer::scaled(const Rect& r, bool whole) const {
    float left = float(r.x0), top = float(r.y0), right = float(r.x1), bottom = float(r.y1);
    options_.wide.part(left, right, gx::kScreenWidth, options_.wide.x, whole);
    options_.wide.part(top, bottom, gx::kScreenHeight, options_.wide.y, whole);
    auto at = [](float v, float scale) { return int(std::lround(v * scale)); };
    const int x0 = at(left, options_.scale_x), y0 = at(top, options_.scale_y);
    return {{x0, y0}, {uint32_t(std::max(at(right, options_.scale_x) - x0, 0)), uint32_t(std::max(at(bottom, options_.scale_y) - y0, 0))}};
}

// Even: the chip of the Raspberry Pi 4 does not leave out hidden pixels where the depth is read into tiles from a picture with an odd side.
VkExtent2D GxRenderer::memory_size() const {
    const VkExtent2D size = scaled({0, 0, kWidth, kHeight}).extent;
    return {size.width + size.width % 2, size.height + size.height % 2};
}

void GxRenderer::resize(const Options& o) {
    const bool same = color_.image && o.scale_x == options_.scale_x && o.scale_y == options_.scale_y && o.wide == options_.wide;
    options_ = o;
    if (same) return;
    no_other_ = false;
    end_pass();
    for (Image* i : {&other_, &spare_}) {
        if (i->image) retire_image(*i);
        *i = {};
    }
    for (Framebuffer& f : framebuffers_) retire_framebuffer(f.framebuffer);
    framebuffers_.clear();
    changed_ = {};
    for (Image* i : {&color_, &depth_}) {
        if (i->image) retire_image(*i);
        *i = {};
    }
    const VkExtent2D size = memory_size();
    make_image(depth_, depth_picture().format, size.width, size.height, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    make_color();
    // what was there is lost; the game's display copies clear it anyway
    clear_ = {};
    clear_.depth = true;
    clear_.rect = {0, 0, kWidth, kHeight};
    clear_.depth_value = depth_picture().at(kFarthest);
}

// a black picture memory for depth_
void GxRenderer::make_color(const Image& made) {
    const VkExtent2D size = memory_size();
    if (made.image) color_ = made;
    else make_image(color_, kColor, size.width, size.height, 1, kMemoryUsage);
    framebuffers_.push_back({color_.image, make_framebuffer(passes_[0][0][1], {attachment_view(color_), attachment_view(depth_)}, size.width, size.height), size});
    prepare(color_, Use::COPY_DST);
    const VkClearColorValue black{{0, 0, 0, 1}};
    const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(command_buffer(), color_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
}

VkFramebuffer GxRenderer::framebuffer(VkExtent2D size) {
    const auto whole = std::ranges::find(framebuffers_, color_.image, &Framebuffer::color);
    const auto part = std::find_if(whole + 1, framebuffers_.end(), [&](const Framebuffer& f) { return f.color == color_.image; });
    for (const auto f : {whole, part})
        if (f != framebuffers_.end() && f->size.width == size.width && f->size.height == size.height) return f->framebuffer;
    const Framebuffer made{color_.image, make_framebuffer(passes_[0][0][1], {attachment_view(color_), attachment_view(depth_)}, size.width, size.height), size};
    if (part == framebuffers_.end()) framebuffers_.push_back(made);
    else retire_framebuffer(part->framebuffer), *part = made;
    return made.framebuffer;
}

void GxRenderer::show() {
    R.tv.shape = kPictureShape * options_.wide.x / options_.wide.y;
    const VkRect2D part_before = R.tv.part;
    const bool between = between::on();  // the picture before is needed to show this one: a third image takes its place
    showed_ = true;
    if (!shown_memory_) {
        if (!picture_new_) return;  // the one that is shown stays
        picture_new_ = false;
        end_pass();
        show_own(picture_, false, shown_);
        std::swap(picture_framebuffer_, shown_framebuffer_);
        if (!between) return;
        drop_spare(spare_);
        const auto turn = [&] { std::swap(picture_, spare_picture_), std::swap(picture_framebuffer_, spare_framebuffer_); };
        turn();
        if (!picture_framebuffer_ || picture_.width != shown_.extent.width || picture_.height != shown_.extent.height) {
            Image third;
            if (!between::make_image(third, kColor, shown_.extent, kPictureUsage)) return turn();
            if (picture_.image) retire_image(picture_);
            retire_framebuffer(picture_framebuffer_);
            picture_ = third;
            picture_framebuffer_ = make_framebuffer(copy_pass_, {attachment_view(picture_)}, picture_.width, picture_.height);
        }
        return between::shown(spare_picture_, part_before);
    }
    if (!color_.image) return;
    end_pass();
    retire_framebuffer(shown_framebuffer_);  // its picture is no longer the one that is shown
    const VkImage shown = color_.image;
    show_own(color_, false, shown_);
    const auto ours = [&] { return std::ranges::find(framebuffers_, color_.image, &Framebuffer::color) != framebuffers_.end(); };
    Image third;
    if (between) {
        drop_spare(spare_picture_);
        std::swap(color_, spare_);
        if (!ours() && !between::make_image(third, kColor, memory_size(), kMemoryUsage)) std::swap(color_, spare_);
        else between::shown(spare_, part_before);
    }
    if (!ours()) {  // not one of ours: at first, and after another size
        if (color_.image) retire_image(color_);
        color_ = {};
        std::erase_if(framebuffers_, [&](Framebuffer& f) {
            if (f.color == shown || (spare_.image && f.color == spare_.image)) return false;
            retire_framebuffer(f.framebuffer);
            return true;
        });
        if (other_.image) retire_image(other_);
        no_other_ = false;
        other_ = {};
        make_color(third);
    }
    // what the next draws do not clear goes on as it was
    const Rect clears = clear_.color && clear_.alpha ? clear_.rect : Rect{};
    if (clears.contains(changed_)) return;
    std::vector<VkImageCopy> parts;
    for (const Rect& r : {Rect{0, 0, kWidth, clears.y0}, Rect{0, clears.y1, kWidth, kHeight}, Rect{0, clears.y0, clears.x0, clears.y1}, Rect{clears.x1, clears.y0, kWidth, clears.y1}}) {
        const VkRect2D at = scaled(r);
        if (!at.extent.width || !at.extent.height) continue;
        VkImageCopy c{};
        c.srcSubresource = c.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        c.srcOffset = c.dstOffset = {at.offset.x, at.offset.y, 0};
        c.extent = {at.extent.width, at.extent.height, 1};
        parts.push_back(c);
    }
    if (parts.empty()) return;
    prepare(R.tv.img, Use::COPY_SRC);
    prepare(color_, Use::COPY_DST);
    vkCmdCopyImage(command_buffer(), R.tv.img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, color_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(parts.size()), parts.data());
}

void GxRenderer::drop_spare(Image& spare) {
    if (!spare.image) return;
    end_pass();
    if (&spare == &spare_picture_) retire_framebuffer(spare_framebuffer_);
    else std::erase_if(framebuffers_, [&](Framebuffer& f) {
        if (f.color != spare.image) return false;
        retire_framebuffer(f.framebuffer);
        return true;
    });
    retire_image(spare);
    spare = {};
}

void GxRenderer::drop_other() {
    no_other_ = false;
    if (!other_.image) return;
    std::erase_if(framebuffers_, [&](Framebuffer& f) {
        if (f.color != other_.image) return false;
        retire_framebuffer(f.framebuffer);
        return true;
    });
    retire_image(other_);
    other_ = {};
}

void GxRenderer::change_scene(const gx::Frame& f, uint32_t draws) {
    // the level is what most is drawn in
    std::vector<uint32_t> times(f.views.size());
    for (uint32_t n = 0; n < draws; ++n) times[f.draws[n].view]++;
    looks::Distance distance;
    if (draws) {
        const gx::View& v = f.views[std::ranges::max_element(times) - times.begin()];
        float port[6], see[6];
        std::memcpy(port, v.viewport, sizeof port), std::memcpy(see, v.projection, sizeof see);
        distance.steps = depth_picture().steps;
        distance.flat = v.projection[6] != 0;
        if (distance.flat) distance.a = 16777215 - port[5] - port[2] * see[5], distance.b = port[2] * see[4] == 0 ? 0 : -1 / (port[2] * see[4]);
        else distance.a = 16777215 - port[5] + port[2] * see[4], distance.b = port[2] * see[5];
    }
    if (no_other_) return;
    end_pass();
    if (!other_.image && !create_image(other_, kColor, color_.width, color_.height, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
        no_other_ = true;
        return LOG("[gx] no memory for smoothing, paper shadows, sharpening and colours at %ux%u: the picture stays without them", color_.width, color_.height);
    }
    if (looks::scene(color_, other_, depth_, distance) && std::ranges::find(framebuffers_, color_.image, &Framebuffer::color) == framebuffers_.end())
        framebuffers_.push_back({color_.image, make_framebuffer(passes_[0][0][1], {attachment_view(color_), attachment_view(depth_)}, color_.width, color_.height), {color_.width, color_.height}});
}

void GxRenderer::begin_pass(const Rect& touched, const Clear& next) {
    changed_ = changed_.with(touched);
    if (clear_.color || clear_.alpha) changed_ = changed_.with(clear_.rect);
    prepare(color_, Use::COLOR);
    prepare(depth_, Use::DEPTH);
    const VkRect2D cleared = scaled(clear_.rect);
    const bool clears = cleared.extent.width && cleared.extent.height;
    const bool color = clear_.color && clear_.alpha, half = clear_.color != clear_.alpha, free = clears && clear_.rect.contains(touched) && (color || clear_.depth);
    VkRenderPassBeginInfo i{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    const Rect area = free ? clear_.rect : Rect{0, 0, kWidth, kHeight};
    i.renderArea = free ? scaled(area) : VkRect2D{{0, 0}, memory_size()};
    i.renderPass = passes_[free && color][free && clear_.depth][!(next.depth && next.rect.contains(area))];
    // Chips that draw in tiles read every tile first when the area ends inside of one, but not where the framebuffer ends, too.
    const bool corner = !i.renderArea.offset.x && !i.renderArea.offset.y;
    i.framebuffer = framebuffer(corner ? i.renderArea.extent : memory_size());
    VkClearValue values[2];
    values[0].color = clear_.value;
    values[1].depthStencil = {clear_.depth_value, 0};
    i.clearValueCount = 2;
    i.pClearValues = values;
    vkCmdBeginRenderPass(command_buffer(), &i, VK_SUBPASS_CONTENTS_INLINE);
    R.pass = i.renderPass;
    prof_pass_begin(color_.width, color_.height, &color_.format, 1, depth_picture().format);
    if (!free && clears) {
        VkClearAttachment a[2];
        uint32_t n = 0;
        if (color) a[n++] = {VK_IMAGE_ASPECT_COLOR_BIT, 0, values[0]};
        if (clear_.depth) a[n++] = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, values[1]};
        const VkClearRect r{cleared, 0, 1};
        if (n) vkCmdClearAttachments(command_buffer(), n, a, 1, &r);
    }
    if (half && clears) {  // Vulkan clears colour and alpha only together
        const VkViewport all{0, 0, float(color_.width), float(color_.height), 0, 1};
        vkCmdBindPipeline(command_buffer(), VK_PIPELINE_BIND_POINT_GRAPHICS, clear_.color ? clear_color_ : clear_alpha_);
        vkCmdSetViewport(command_buffer(), 0, 1, &all);
        vkCmdSetScissor(command_buffer(), 0, 1, &cleared);
        vkCmdPushConstants(command_buffer(), copy_layout_, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof clear_.value, &clear_.value);
        vkCmdDraw(command_buffer(), 3, 1, 0, 0);
    }
    clear_ = {};
}

bool GxRenderer::parts_of_layer(const gx::Frame& f, uint32_t draw, const gx::Pipeline& p, const std::vector<gx::Placement>& placed) {
    const gx::DrawCall& d = f.draws[draw];
    const gx::TextureSet& s = f.textures[d.textures];
    if (!options_.skip_empty || d.index_count != 6 || !std::has_single_bit(s.used)) return false;
    const uint32_t slot = uint32_t(std::countr_zero(s.used));
    const gx::EmptyCells& cells = textures_[s.slot[slot].texture].cells;
    if (!cells.width) return false;
    const Rect r = scissor(f.views[d.view]);
    float left = float(r.x0), top = float(r.y0), right = float(r.x1), bottom = float(r.y1);
    options_.wide.part(left, right, gx::kScreenWidth, options_.wide.x, false);
    options_.wide.part(top, bottom, gx::kScreenHeight, options_.wide.y, false);
    const gx::ScreenPart inside{int(std::floor(left)), int(std::floor(top)), int(std::ceil(right)), int(std::ceil(bottom))};
    return gx::filled_parts(f, d, p, *cached_, cells, slot, placed.empty() ? gx::Placement{} : placed[draw], inside, parts_);
}

void GxRenderer::draw_calls(const gx::Frame& f, const std::vector<gx::Pipeline>& pipelines, const Tables& t, uint32_t from, uint32_t to, const Clear& next) {
    Rect touched{kWidth, kHeight, 0, 0};
    for (uint32_t n = from; n < to; ++n) {
        const Rect r = scissor(f.views[f.draws[n].view]);
        if (r.empty()) continue;
        touched = {std::min(touched.x0, r.x0), std::min(touched.y0, r.y0), std::max(touched.x1, r.x1), std::max(touched.y1, r.y1)};
    }
    begin_pass(touched, next);
    const VkCommandBuffer cmd = command_buffer();
    if (from < to) vkCmdBindIndexBuffer(cmd, t.buffer, t.indices, VK_INDEX_TYPE_UINT32);
    VkPipeline bound = VK_NULL_HANDLE;
    VkDescriptorSet bound_textures = VK_NULL_HANDLE;
    const auto bind_sets = [&](uint32_t n, VkDescriptorSet textures) {
        const VkDescriptorSet sets[2] = {t.state[f.draws[n].vertices_in_frame], textures};
        const uint32_t offset = t.first_call + n * t.call_size;
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, textures == bound_textures ? 1 : 2, sets, 1, &offset);
        bound_textures = textures;
    };
    uint32_t view = ~0u;
    bool visible = false;
    auto layers = std::find_if(t.layers.begin(), t.layers.end(), [from](const Tables::Layers& x) { return x.first >= from; });
    for (uint32_t n = from; n < to; ++n) {
        const gx::DrawCall& d = f.draws[n];
        while (layers != t.layers.end() && layers->first < n) ++layers;
        if (d.view != view) {
            view = d.view;
            const gx::View& v = f.views[view];
            const Rect r = scissor(v);
            visible = can_be_seen(v);
            if (visible) {
                const VkViewport to_screen = port_of(v, options_, {}).port;
                vkCmdSetViewport(cmd, 0, 1, &to_screen);
                const VkRect2D s = scaled(r);
                vkCmdSetScissor(cmd, 0, 1, &s);
            }
        }
        const gx::Pipeline& p = pipelines[d.pipeline];
        const bool triangles = p.topology == gx::Topology::Triangles;
        if (!visible || culls_all(p)) continue;
        if (layers != t.layers.end() && layers->first == n) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bound = layers->pipeline);
            bind_sets(n, layers->textures);
            vkCmdDrawIndexed(cmd, d.index_count, 1, d.first_index, 0, 0);
            ++R.drawCount;
            n += layers->count - 1;
            continue;
        }
        bool general;
        if (const VkPipeline now = pipelines_->find(d.pipeline, p, f.textures[d.textures], has_six_bits(p), options_.shaders, general); now != bound) vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bound = now);
        if (general && R.dynamicState) rec::CmdSetCullAndDepth(cmd, GxPipelines::cull_and_depth(p));
        bind_sets(n, t.textures[d.textures]);
        if (triangles && parts_of_layer(f, n, p, t.placed)) {
            const VkRect2D s = scaled(scissor(f.views[view]));
            for (const gx::ScreenPart& a : parts_) {
                const VkRect2D part = inside_of(s, a);
                if (!part.extent.width || !part.extent.height) continue;
                vkCmdSetScissor(cmd, 0, 1, &part);
                vkCmdDrawIndexed(cmd, d.index_count, 1, d.first_index, 0, 0);
            }
            vkCmdSetScissor(cmd, 0, 1, &s);
        } else if (triangles) vkCmdDrawIndexed(cmd, d.index_count, 1, d.first_index, 0, 0);
        else vkCmdDraw(cmd, p.topology == gx::Topology::Lines ? d.index_count * 3 : d.index_count * 6, 1, 0, 0);
        ++R.drawCount;
    }
    end_pass();
}

void GxRenderer::copy_picture(const gx::CopyShape& s, const gx::Copy& c, uint32_t kind, Image& to, VkFramebuffer framebuffer) {
    prepare_read(s.depth ? depth_ : color_, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    prepare(to, Use::COLOR);
    const VkRect2D from = scaled({s.x, s.y, s.x + s.source_width, s.y + s.source_height}, true);
    CopyConstants k = copy_constants(s, c, options_.six_bits);
    k.kind = kind;
    k.origin[0] = from.offset.x;
    k.origin[1] = from.offset.y;
    // rows outside the copied part count only if the game does not forbid it
    k.first_row = c.control & 1 ? from.offset.y : 0;
    k.last[0] = int(color_.width) - 1;
    k.last[1] = c.control & 2 ? from.offset.y + int(from.extent.height) - 1 : int(color_.height) - 1;
    k.row_step = options_.copy_filter ? std::max(int(std::lround(options_.scale_y)), 1) : 0;
    if (!k.row_step) k.weights[1] += k.weights[0] + k.weights[2];

    const VkDescriptorSet set = alloc_descriptor_set(copy_set_layout_);
    const VkDescriptorImageInfo image{sampler(0), whole_view(s.depth ? depth_ : color_), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = set;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(R.device, 1, &write, 0, nullptr);

    const VkCommandBuffer cmd = command_buffer();
    VkRenderPassBeginInfo i{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    i.renderPass = copy_pass_;
    i.framebuffer = framebuffer;
    i.renderArea = {{0, 0}, {to.width, to.height}};
    vkCmdBeginRenderPass(cmd, &i, VK_SUBPASS_CONTENTS_INLINE);
    R.pass = copy_pass_;
    prof_pass_begin(to.width, to.height, &to.format, 1, VK_FORMAT_UNDEFINED);
    const bool simple = kind == kDisplay && k.gamma == 1 && k.weights[0] + k.weights[1] + k.weights[2] <= 64;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, simple ? display_pipeline_ : copy_pipeline_);
    const VkViewport all{0, 0, float(to.width), float(to.height), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &all);
    vkCmdSetScissor(cmd, 0, 1, &i.renderArea);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, copy_layout_, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, copy_layout_, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof k, &k);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    end_pass();
}

bool GxRenderer::copies_as_it_is(const gx::Copy& c) const {
    const CopyConstants k = copy_constants(gx::CopyShape(c), c, false);
    return !options_.copy_filter && k.gamma == 1 && k.weights[0] + k.weights[1] + k.weights[2] == 64;
}

void GxRenderer::take_moves(const gx::Frame& f, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached, const Tables& t) {
    const gx::Copy& last = f.copies.back();
    const gx::CopyShape shape(last);
    const VkRect2D part = scaled({shape.x, shape.y, shape.x + shape.source_width, shape.y + shape.source_height}, true);
    // what the game drew before it cleared the picture, only to copy it, is not seen
    const uint32_t end = uint32_t(f.draws.size());
    uint32_t from = 0, to = end;
    bool covered = false;
    for (const gx::Copy& c : f.copies) {
        if (c.scene) to = c.draws, covered = c.draws < last.draws;
        else if (!c.to_display() && !covered && c.control >> 11 & 1 && c.blend_mode >> 3 & 1) from = c.draws;
    }
    std::vector<VkRect2D> scissors(f.views.size());
    for (size_t n = 0; n < scissors.size(); ++n) {
        if (!can_be_seen(f.views[n])) continue;
        const VkRect2D r = scaled(scissor(f.views[n]));
        const int x0 = std::max(r.offset.x - part.offset.x, 0), y0 = std::max(r.offset.y - part.offset.y, 0);
        const int x1 = std::min(r.offset.x - part.offset.x + int(r.extent.width), int(part.extent.width)), y1 = std::min(r.offset.y - part.offset.y + int(r.extent.height), int(part.extent.height));
        if (x1 > x0 && y1 > y0) scissors[n] = {{x0, y0}, {uint32_t(x1 - x0), uint32_t(y1 - y0)}};
    }
    const auto in_picture = [&](uint32_t view, const gx::Placement& at) {
        const Port p = port_of(f.views[view], options_, at);
        const float w = p.port.width / float(part.extent.width), h = p.port.height / float(part.extent.height), depth = p.port.maxDepth - p.port.minDepth;
        return gx::ToPicture{{p.fit[0] * w, p.fit[1] * h, depth},
                             {p.fit[2] * w + 2 * (p.port.x - float(part.offset.x)) / float(part.extent.width) + w - 1, p.fit[3] * h + 2 * (p.port.y - float(part.offset.y)) / float(part.extent.height) + h - 1, p.port.minDepth}, {}};
    };
    std::vector<gx::ToPicture> at(f.draws.size());
    std::vector<bool> skip(f.draws.size());
    for (uint32_t n = from; n < end; ++n) {
        const gx::DrawCall& d = f.draws[n];
        const bool own = !t.placed.empty();
        at[n] = n > from && !own && d.view == f.draws[n - 1].view ? at[n - 1] : in_picture(d.view, own ? t.placed[n] : gx::Placement{});
        std::copy_n(f.states[d.state].coord_rows, 8, at[n].rows.begin());
        for (size_t i = 0; own && i < t.placed[n].coordinates.size(); ++i) at[n].rows[t.placed[n].coordinates[i].number] = uint32_t(f.rows.size()) + t.first_more[n] + 3 * uint32_t(i);
        const gx::TextureSet& s = f.textures[d.textures];
        for (uint32_t i = 0; i < 8; ++i) {
            if (!(s.used >> i & 1) || !textures_[s.slot[i].texture].framebuffer) continue;
            const gx::CopyShape c(textures_[s.slot[i].texture].copy);
            if (c.source_width >= gx::kScreenWidth && float(c.source_height) >= gx::kScreenHeight / 2) skip[n] = true;
        }
    }
    const float width = float(part.extent.width) / options_.scale_x, height = float(part.extent.height) / options_.scale_y;
    const gx::Moves::Way way = between::moves().take({f, pipelines, cached, at, t.more_rows, skip, from, to, end, width, height});
    const auto inside = [&](const VkRect2D& r, const VkRect2D& s) {
        const int x0 = std::max(r.offset.x - part.offset.x, s.offset.x), y0 = std::max(r.offset.y - part.offset.y, s.offset.y);
        const int x1 = std::min(r.offset.x - part.offset.x + int(r.extent.width), s.offset.x + int(s.extent.width)), y1 = std::min(r.offset.y - part.offset.y + int(r.extent.height), s.offset.y + int(s.extent.height));
        return VkRect2D{{x0, y0}, {uint32_t(std::max(x1 - x0, 0)), uint32_t(std::max(y1 - y0, 0))}};
    };
    const std::function<bool(uint32_t, std::vector<VkRect2D>&)> parts = [&](uint32_t n, std::vector<VkRect2D>& to) {
        if (!parts_of_layer(f, n, pipelines[f.draws[n].pipeline], t.placed)) return false;
        const VkRect2D& s = scissors[f.draws[n].view];
        for (const gx::ScreenPart& a : parts_)
            if (const VkRect2D r = inside(inside_of(scaled(scissor(f.views[f.draws[n].view])), a), s); r.extent.width && r.extent.height) to.push_back(r);
        return true;
    };
    between::take({f, pipelines, t.buffer, t.indices, vertices_, texture_layout_, t.textures, scissors, parts, part.extent}, way);
}

void GxRenderer::copy_to_display(const gx::Copy& c) {
    const gx::CopyShape s(c);
    if (s.source_width <= 0 || s.source_height <= 0) return;
    const VkRect2D part = scaled({s.x, s.y, s.x + s.source_width, s.y + s.source_height}, true);
    const VkExtent2D size{std::max(part.extent.width, 1u), std::max(part.extent.height, 1u)};
    shown_memory_ = copies_as_it_is(c);
    shown_ = shown_memory_ ? part : VkRect2D{{0, 0}, size};
    if (shown_memory_) return;
    picture_new_ = true;
    if (!picture_framebuffer_ || picture_.width != size.width || picture_.height != size.height) {
        end_pass();
        retire_framebuffer(picture_framebuffer_);
        if (picture_.image) retire_image(picture_);
        picture_ = {};
        make_image(picture_, kColor, size.width, size.height, 1, kPictureUsage);
        picture_framebuffer_ = make_framebuffer(copy_pass_, {attachment_view(picture_)}, size.width, size.height);
    }
    gx::CopyShape whole = s;  // what the texture options say does not concern it
    whole.half = whole.depth = whole.luminance = false;
    copy_picture(whole, c, kDisplay, picture_, picture_framebuffer_);
}

// Before the frame's descriptors, which name all textures of the frame.
void GxRenderer::prepare_copies(const gx::Frame& f) {
    for (const gx::Copy& c : f.copies) {
        if (c.texture == gx::Copies::kNone) continue;
        const gx::CopyShape s(c);
        VkExtent2D size = scaled({s.x, s.y, s.x + s.source_width, s.y + s.source_height}, true).extent;
        if (s.half) size = {(size.width + 1) / 2, (size.height + 1) / 2};
        size = {std::max(size.width, 1u), std::max(size.height, 1u)};
        if (c.texture >= textures_.size()) textures_.resize(c.texture + 1);
        Texture& t = textures_[c.texture];
        if (t.image.image && t.image.width == size.width && t.image.height == size.height) continue;
        Texture now;
        make_image(now.image, kColor, size.width, size.height, 1,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        now.view = view_of(now.image);
        now.view_number = ++views_;
        now.framebuffer = make_framebuffer(copy_pass_, {attachment_view(now.image)}, size.width, size.height);
        // The resolution has changed: draws before the copy still show what was copied last. A new one has nothing to show.
        prepare(now.image, Use::COPY_DST);
        if (t.image.image) {
            prepare(t.image, Use::COPY_SRC);
            VkImageBlit whole{};
            whole.srcSubresource = whole.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            whole.srcOffsets[1] = {int(t.image.width), int(t.image.height), 1};
            whole.dstOffsets[1] = {int(size.width), int(size.height), 1};
            vkCmdBlitImage(command_buffer(), t.image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, now.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &whole, VK_FILTER_LINEAR);
        } else {
            const VkClearColorValue nothing{};
            const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdClearColorImage(command_buffer(), now.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &nothing, 1, &all);
        }
        prepare_read(now.image, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        now.copy = t.made ? t.copy : c;
        now.made = t.made;
        retire(t);
        t = now;
    }
}

void GxRenderer::copy_to_texture(const gx::Copy& c) {
    if (c.texture == gx::Copies::kNone) return;
    const gx::CopyShape s(c);
    Texture& t = textures_[c.texture];
    copy_picture(s, c, s.kind, t.image, t.framebuffer);
    prepare_read(t.image, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

    t.copy = c;
    t.made = ++copies_;
}

const uint8_t* GxRenderer::copy_bytes(uint32_t number) {
    Texture& t = textures_[number];
    if (t.bytes && t.bytes_of == t.made) return t.mapped;
    const gx::CopyShape s(t.copy);
    if (!t.bytes) {
        VkBufferCreateInfo i{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        i.size = VkDeviceSize(s.row_bytes) * s.rows;
        i.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        VmaAllocationCreateInfo a{};
        a.usage = VMA_MEMORY_USAGE_AUTO;
        a.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo info{};
        VK_CHECK(vmaCreateBuffer(R.vma, &i, &a, &t.bytes, &t.bytes_memory, &info));
        t.mapped = static_cast<const uint8_t*>(info.pMappedData);
    }
    end_pass();
    prepare_read(t.image, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    // its picture has everything but the filter, and that too if ours is on
    CopyConstants k = copy_constants(s, t.copy, options_.six_bits);
    const float sum = k.weights[0] + k.weights[1] + k.weights[2];
    if (options_.copy_filter || s.half || sum != 64) k.weights[0] = k.weights[2] = 0, k.weights[1] = 64;
    k.origin[0] = s.half ? 0 : s.x;
    k.origin[1] = s.half ? 0 : s.y;
    k.last[0] = int(t.image.width) - 1;
    k.last[1] = int(t.image.height) - 1;
    k.scale[0] = options_.scale_x;
    k.scale[1] = options_.scale_y;
    if (options_.wide.on()) k.scale[0] = float(t.image.width << s.half) / float(s.source_width), k.scale[1] = float(t.image.height << s.half) / float(s.source_height);
    k.size[0] = int(s.width);
    k.size[1] = int(s.height);
    const VkDescriptorSet set = alloc_descriptor_set(copy_set_layout_);
    const VkDescriptorImageInfo image{sampler(0), t.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorBufferInfo bytes{t.bytes, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    w[0].dstSet = w[1].dstSet = set;
    w[0].descriptorCount = w[1].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[0].pImageInfo = &image;
    w[1].dstBinding = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w[1].pBufferInfo = &bytes;
    vkUpdateDescriptorSets(R.device, 2, w, 0, nullptr);

    const VkCommandBuffer cmd = command_buffer();
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bytes_pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, copy_layout_, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, copy_layout_, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof k, &k);
    // groups of 8x4 blocks, the smallest block has 4x4 texels
    vkCmdDispatch(cmd, (s.width + 31) / 32, (s.height + 15) / 16, 1);
    VkBufferMemoryBarrier b{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.buffer = t.bytes;
    b.size = VK_WHOLE_SIZE;
    b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &b, 0, nullptr);
    prepare_read(t.image, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    ++waits_;
    wait_idle();
    vmaInvalidateAllocation(R.vma, t.bytes_memory, 0, VK_WHOLE_SIZE);
    t.bytes_of = t.made;
    return t.mapped;
}

void GxRenderer::draw(const gx::Frame& f, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached, const Options& options, bool wanted) {
    drop_textures();
    drop_texture_sets();
    old_textures_ = f.old_textures;
    resize(options);
    take_vertices(f, cached);
    take_textures(f);
    draw_frame(f, pipelines, cached, wanted);
}

void GxRenderer::draw_again(const gx::Frame& f, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached, const Options& options) {
    resize(options);
    draw_frame(f, pipelines, cached, true, true);
}

void GxRenderer::exchange_kept() {
    std::swap(options_, kept_.options);
    std::swap(color_, kept_.color);
    std::swap(depth_, kept_.depth);
    std::swap(picture_, kept_.picture);
    std::swap(other_, kept_.other);
    std::swap(no_other_, kept_.no_other);
    std::swap(spare_, kept_.spare);
    std::swap(spare_picture_, kept_.spare_picture);
    std::swap(spare_framebuffer_, kept_.spare_framebuffer);
    std::swap(framebuffers_, kept_.framebuffers);
    std::swap(changed_, kept_.changed);
    std::swap(picture_framebuffer_, kept_.picture_framebuffer);
    std::swap(shown_framebuffer_, kept_.shown_framebuffer);  // still_picture::begin() has put its picture away
    std::swap(picture_new_, kept_.picture_new);
    std::swap(shown_memory_, kept_.shown_memory);
    std::swap(shown_, kept_.shown);
    std::swap(clear_, kept_.clear);
    std::swap(last_plane_, kept_.last_plane);
}

void GxRenderer::keep(const gx::Frame& f) {
    end_pass();
    between::forget();
    kept_ = {};
    exchange_kept();
    last_plane_ = kept_.last_plane;
    for (const gx::Copy& c : f.copies)
        if (c.texture != gx::Copies::kNone && !kept_.copies.contains(c.texture)) kept_.copies[c.texture] = std::exchange(textures_[c.texture], {});
}

void GxRenderer::bring_back() {
    end_pass();
    exchange_kept();
    for (Image* i : {&kept_.color, &kept_.depth, &kept_.picture, &kept_.other, &kept_.spare, &kept_.spare_picture})
        if (i->image) retire_image(*i);
    for (Framebuffer& f : kept_.framebuffers) retire_framebuffer(f.framebuffer);
    retire_framebuffer(kept_.picture_framebuffer);
    retire_framebuffer(kept_.shown_framebuffer);
    retire_framebuffer(kept_.spare_framebuffer);
    for (auto& [n, t] : kept_.copies) {
        retire(textures_[n]);
        textures_[n] = t;
    }
    kept_ = {};
}

uint64_t GxRenderer::sized_bytes() const {
    uint64_t points = 0;
    for (const Image* i : {&color_, &depth_, &picture_, &other_, &spare_, &spare_picture_})
        if (i->image) points += uint64_t(i->width) * i->height;
    for (const Texture& t : textures_)
        if (t.framebuffer) points += uint64_t(t.image.width) * t.image.height;
    return points * 4 + between::bytes();
}

void GxRenderer::draw_frame(const gx::Frame& f, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached, bool wanted, bool again) {
    cached_ = &cached;
    take_sharp();
    take_buttons();
    prepare_copies(f);

    // what a copy clears: only what draws may change, and alpha only if the memory has it
    auto clear_of = [this](const gx::Copy& c) {
        Clear k;
        if (!(c.control >> 11 & 1)) return k;
        const int x = int(bits(c.source, 0, 10)), y = int(bits(c.source, 10, 10));
        k.rect = {x, y, std::min(x + int(bits(c.size, 0, 10)) + 1, kWidth), std::min(y + int(bits(c.size, 10, 10)) + 1, kHeight)};
        const bool has_alpha = bits(c.pixel_format, 0, 3) == 1;
        k.color = c.blend_mode >> 3 & 1;
        k.alpha = has_alpha ? c.blend_mode >> 4 & 1 : k.color;
        k.depth = c.depth_mode >> 4 & 1;
        auto part = [&](uint32_t v, unsigned low) {
            const uint32_t p = bits(v, low, 8);
            return float(options_.six_bits && has_alpha ? (p & 0xFC) | p >> 6 : p) / 255;
        };
        k.value = {{part(c.clear_alpha_red, 0), part(c.clear_green_blue, 8), part(c.clear_green_blue, 0), has_alpha ? part(c.clear_alpha_red, 8) : 1.0f}};
        k.depth_value = depth_picture().at(float(c.clear_depth));
        return k;
    };
    if (!wanted && !f.copies.empty() && std::ranges::count(f.copies, false, &gx::Copy::scene) == 1) {
        const Clear k = clear_of(f.copies.back());
        const bool all = f.copies.back().to_display() && k.color && k.alpha && k.depth;
        Rect used{0, 0, 0, 0};
        for (const gx::View& v : f.views) {
            const Rect r = scissor(v);
            if (!r.empty()) used = {std::min(used.x0, r.x0), std::min(used.y0, r.y0), std::max(used.x1, r.x1), std::max(used.y1, r.y1)};
        }
        if (all && k.rect.contains(used) && k.rect.contains(clear_.rect)) {
            clear_ = k;
            return;
        }
    }

    // All passes of a frame use the same buffers and sets, and these belong to the command buffer that is open now.
    // So nothing may be submitted before the last one.
    pipelines_->next_frame();
    const Tables tables = upload_tables(f, pipelines, cached);
    uint32_t from = 0;
    const bool looks = looks::over_scene();
    if (!looks) drop_other();
    // of a picture that comes in parts only the last one is here
    const bool moves = between::on() && wanted && f.complete() && !again && whole_before_ && !f.draws.empty() && gx::CopyShape(f.copies.back()).source_width > 0 && gx::CopyShape(f.copies.back()).source_height > 0;
    if (between::on() && wanted && !again) {
        if (!moves || !showed_) between::forget();
        whole_before_ = f.complete();
        showed_ = false;
    }
    if (!between::on() && !again) drop_spare(spare_), drop_spare(spare_picture_);
    for (size_t n = 0; n <= f.copies.size(); ++n) {
        const gx::Copy* c = n < f.copies.size() ? &f.copies[n] : nullptr;
        if (c && c->scene && !(looks && wanted)) continue;
        const uint32_t to = c ? c->draws : uint32_t(f.draws.size());
        const Clear next = c ? clear_of(*c) : Clear{};
        const bool reads_depth = c && c->texture != gx::Copies::kNone && gx::CopyShape(*c).depth;
        if (from < to || (c && !clear_.rect.empty())) draw_calls(f, pipelines, tables, from, to, reads_depth ? Clear{} : next);
        from = to;
        if (!c) break;
        if (c->scene) change_scene(f, c->draws);
        else if (c->to_display()) copy_to_display(*c);
        else copy_to_texture(*c);
        if (!next.rect.empty()) clear_ = next;
    }
    // now that every draw has asked for its own
    for (const gx::Beside& b : f.beside) {
        const gx::Pipeline& p = pipelines[b.pipeline];
        if (!culls_all(p)) pipelines_->expect_later(b.pipeline, p, f.textures[b.textures], has_six_bits(p), options_.shaders);
    }
    if (moves) {
        const between::Timed timed;
        take_moves(f, pipelines, cached, tables);
    }
}

}  // namespace gfx
