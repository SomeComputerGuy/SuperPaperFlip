// SPDX-License-Identifier: MPL-2.0
#include "gx_renderer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

#include "runtime.h"
#include "vk_window.h"

namespace gfx {
namespace {

// runtime/shaders, compiled to SPIR-V at build time
const uint32_t kVertex[] = {
#include "gx.vert.inc"
};
const uint32_t kFragment[] = {
#include "gx.frag.inc"
};
const uint32_t kFragmentEarly[] = {
#include "gx_early.frag.inc"
};
const uint32_t kFragmentDepth[] = {
#include "gx_depth.frag.inc"
};
const uint32_t kCopyVertex[] = {
#include "gx_copy.vert.inc"
};
const uint32_t kCopyFragment[] = {
#include "gx_copy.frag.inc"
};
const uint32_t kCopyCompute[] = {
#include "gx_copy.comp.inc"
};
const uint32_t kClearFragment[] = {
#include "gx_clear.frag.inc"
};

constexpr int kWidth = 640, kHeight = 528;  // of the picture memory
constexpr VkFormat kColor = VK_FORMAT_R8G8B8A8_UNORM, kDepth = VK_FORMAT_D32_SFLOAT;
constexpr float kDepthOne = 16777216.0f;
constexpr size_t kTableStep = 64;  // words, the largest step that Vulkan allows for the start of a storage buffer

constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }

// the uniform block DrawCall in gx_state.glsl
struct Call {
    uint32_t pipeline[88];
    uint32_t textures[8][4];
    float projection[8];
    float screen[4];
    float fit[4];
    float frozen_depth[4];
    uint32_t tables[8];
    uint32_t first_index, first_object, options, unused;
};
constexpr uint32_t kSixBits = 1;
static_assert(sizeof(Call) == 152 * 4);
// the places that gx_state.glsl uses
using gx::Pipeline;
static_assert(sizeof(Pipeline) == 85 * 4 && offsetof(Pipeline, topology) == 4 && offsetof(Pipeline, indirect_stages) == 8 && offsetof(Pipeline, alpha_test) == 12 &&
              offsetof(Pipeline, vertex_flags) == 15 && offsetof(Pipeline, flags) == 16 && offsetof(Pipeline, swap) == 17 && offsetof(Pipeline, indirect_order) == 7 * 4 &&
              offsetof(Pipeline, color_in) == 8 * 4 && offsetof(Pipeline, order) == 56 * 4 && offsetof(Pipeline, coord_source) == 72 * 4 && offsetof(Pipeline, normalize) == 80 * 4);
static_assert(sizeof(gx::State) == 58 * 4 && offsetof(gx::State, tev_colors) == 20 * 4 && offsetof(gx::State, coord_scale) == 36 * 4 && offsetof(gx::State, alpha) == 52 * 4);
static_assert(sizeof(gx::Object) == 16 && sizeof(gx::Row) == 16 && sizeof(gx::Fog) == 48 && sizeof(gx::Lights) == 512 && sizeof(gx::Indirect) == 48);

// the constants in gx_copy.glsl
struct CopyConstants {
    int32_t origin[2], last[2], first_row, row_step;
    uint32_t kind, options;
    float weights[3], gamma, scale[2];
    int32_t size[2];
};
constexpr uint32_t kDisplay = 13, kCopyHalf = 1, kCopyDepth = 2, kCopyAlpha = 4, kCopyLuminance = 8, kCopySixBits = 16;
static_assert(sizeof(CopyConstants) == 64 && offsetof(CopyConstants, weights) == 32 && offsetof(CopyConstants, scale) == 48);

CopyConstants copy_constants(const gx::CopyShape& s, const gx::Copy& c, bool six_bits) {
    CopyConstants k{};
    k.kind = s.kind;
    k.options = (s.half ? kCopyHalf : 0) | (s.depth ? kCopyDepth : 0) | (s.alpha ? kCopyAlpha : 0) | (s.luminance ? kCopyLuminance : 0) | (six_bits ? kCopySixBits : 0);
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

VkImageView view_of(Image& image) { return make_view(image, VK_IMAGE_VIEW_TYPE_2D, 0, 1, {}, image.aspect); }

void make_image(Image& image, VkFormat format, uint32_t width, uint32_t height, uint32_t levels, VkImageUsageFlags usage) {
    if (!create_image(image, VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, format, width, height, 1, 1, levels, usage, false, format == kDepth, false))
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

struct FixedState {
    VkShaderModule vertex, fragment;
    VkPipelineLayout layout;
    VkRenderPass pass;
    VkCullModeFlags cull = VK_CULL_MODE_NONE;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState blend{};
    bool logic = false;
    VkLogicOp logic_op = VK_LOGIC_OP_COPY;
};

VkPipeline make_pipeline(const FixedState& s) {
    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = s.vertex;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = s.fragment;
    stages[0].pName = stages[1].pName = "main";
    const VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo view{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    view.viewportCount = view.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.cullMode = s.cull;
    raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.logicOpEnable = s.logic;
    blend.logicOp = s.logic_op;
    blend.attachmentCount = 1;
    blend.pAttachments = &s.blend;
    const VkDynamicState changing[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = changing;
    VkGraphicsPipelineCreateInfo i{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    i.stageCount = 2;
    i.pStages = stages;
    i.pVertexInputState = &input;
    i.pInputAssemblyState = &assembly;
    i.pViewportState = &view;
    i.pRasterizationState = &raster;
    i.pMultisampleState = &samples;
    i.pDepthStencilState = &s.depth;
    i.pColorBlendState = &blend;
    i.pDynamicState = &dynamic;
    i.layout = s.layout;
    i.renderPass = s.pass;
    VkPipeline p;
    VK_CHECK(create_graphics_pipeline(&i, &p));
    return p;
}

// A viewport on whole pixels: Qualcomm's driver (676.53) also cuts at the viewport's edges and rounds them down, so
// one that ends a twelfth of a pixel early loses its last column. `fit` moves clip space to where the game wants it.
struct Port {
    VkViewport port;
    float fit[4];  // times x and y, then plus w times x and y
};
Port port_of(const gx::View& v, const GxRenderer::Options& o) {
    float p[6];
    std::memcpy(p, v.viewport, sizeof p);
    Port r{};
    const float shift = o.sample_place - 0.5f;  // Vulkan looks at the middle of a pixel
    auto side = [&](float middle, float half, uint32_t offset, float scale, float& start, float& size, float& times, float& plus) {
        middle -= 2.0f * float(offset);
        const float from = (middle - half) * scale, length = 2 * half * scale;
        const float low = std::floor(std::min(from, from + length) + 1.0f / 64), high = std::ceil(std::max(from, from + length) - 1.0f / 64);
        start = low;
        size = std::max(high - low, 1.0f);
        times = length / size;
        plus = (2 * (from - shift - low) + length) / size - 1;
    };
    // the game's y points up: its height is negative
    side(p[3], p[0], bits(v.scissor[2], 0, 10), o.scale_x, r.port.x, r.port.width, r.fit[0], r.fit[2]);
    side(p[4], p[1], bits(v.scissor[2], 10, 10), o.scale_y, r.port.y, r.port.height, r.fit[1], r.fit[3]);
    r.port.minDepth = std::clamp((kDepthOne - p[5]) / kDepthOne, 0.0f, 1.0f);
    r.port.maxDepth = std::clamp((kDepthOne - p[5] + p[2]) / kDepthOne, 0.0f, 1.0f);
    return r;
}

// Where the last triangle before the draw call `draw` has its depth: a frozen depth goes on in the same plane.
// In pixels of the picture memory: depth = x * [0] + y * [1] + [2]. `before`: that of the frame before.
std::array<float, 3> last_plane(const gx::Frame& f, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached, uint32_t draw, const std::array<float, 3>& before) {
    while (draw-- > 0) {
        const gx::DrawCall& d = f.draws[draw];
        const gx::Pipeline& p = pipelines[d.pipeline];
        if (p.topology != gx::Topology::Triangles || p.flags & gx::Pipeline::kFlatDepth) continue;
        const gx::View& view = f.views[d.view];
        float projection[7], port[6], at[3][3];
        std::memcpy(projection, view.projection, sizeof projection);
        std::memcpy(port, view.viewport, sizeof port);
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
                at[i][0] = (projection[0] * q[0] + projection[1] * other) / w * port[0] + port[3] - 2.0f * float(bits(view.scissor[2], 0, 10));
                at[i][1] = (projection[2] * q[1] + projection[3] * other) / w * port[1] + port[4] - 2.0f * float(bits(view.scissor[2], 10, 10));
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
};

GxRenderer::GxRenderer() {
    if (!R.features.fullDrawIndexUint32) fatal("this graphics chip cannot draw with indices of 32 bits");
    vertex_ = create_module(kVertex, sizeof kVertex);
    fragment_[0] = create_module(kFragment, sizeof kFragment);
    fragment_[1] = create_module(kFragmentEarly, sizeof kFragmentEarly);
    fragment_[2] = create_module(kFragmentDepth, sizeof kFragmentDepth);
    copy_vertex_ = create_module(kCopyVertex, sizeof kCopyVertex);
    copy_fragment_ = create_module(kCopyFragment, sizeof kCopyFragment);
    copy_compute_ = create_module(kCopyCompute, sizeof kCopyCompute);
    clear_fragment_ = create_module(kClearFragment, sizeof kClearFragment);
    if (!vertex_ || !fragment_[0] || !fragment_[1] || !fragment_[2] || !copy_vertex_ || !copy_fragment_ || !copy_compute_ || !clear_fragment_)
        fatal("the driver does not take the shaders of the graphics chip");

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
                                {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, both, nullptr}});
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

    FixedState copy{copy_vertex_, copy_fragment_, copy_layout_, copy_pass_};
    copy.blend.colorWriteMask = 15;
    copy_pipeline_ = make_pipeline(copy);
    VkComputePipelineCreateInfo bytes{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    bytes.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    bytes.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    bytes.stage.module = copy_compute_;
    bytes.stage.pName = "main";
    bytes.layout = copy_layout_;
    VK_CHECK(vkCreateComputePipelines(R.device, R.pipelineCache, 1, &bytes, nullptr, &bytes_pipeline_));
    FixedState clear{copy_vertex_, clear_fragment_, copy_layout_, passes_[0][0][1]};
    clear.blend.colorWriteMask = 7;
    clear_color_ = make_pipeline(clear);
    clear.blend.colorWriteMask = 8;
    clear_alpha_ = make_pipeline(clear);

    make_image(white_.image, kColor, 1, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    prepare(white_.image, Use::COPY_DST);
    const VkClearColorValue white{{1, 1, 1, 1}};
    const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(command_buffer(), white_.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &white, 1, &all);
    prepare_read(white_.image, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    white_.view = view_of(white_.image);
}

GxRenderer::~GxRenderer() {
    wait_idle();
    auto drop = [](Image& image) {
        for (VkImageView v : image.attachViews) vkDestroyImageView(R.device, v, nullptr);
        if (image.image) vmaDestroyImage(R.vma, image.image, image.alloc);
    };
    textures_.push_back(white_);
    for (Texture& t : textures_) {
        vkDestroyImageView(R.device, t.view, nullptr);
        vkDestroyFramebuffer(R.device, t.framebuffer, nullptr);
        if (t.bytes) vmaDestroyBuffer(R.vma, t.bytes, t.bytes_memory);
        drop(t.image);
    }
    drop(color_);
    drop(depth_);
    drop(picture_);
    vkDestroyImageView(R.device, color_view_, nullptr);
    vkDestroyImageView(R.device, depth_view_, nullptr);
    vkDestroyFramebuffer(R.device, framebuffer_, nullptr);
    vkDestroyFramebuffer(R.device, picture_framebuffer_, nullptr);
    if (vertices_) vmaDestroyBuffer(R.vma, vertices_, vertices_memory_);
    for (const Made& m : made_) vkDestroyPipeline(R.device, m.pipeline, nullptr);
    for (VkPipeline p : {copy_pipeline_, bytes_pipeline_, clear_color_, clear_alpha_}) vkDestroyPipeline(R.device, p, nullptr);
    for (VkSampler s : samplers_) vkDestroySampler(R.device, s, nullptr);
    for (auto& a : passes_)
        for (auto& b : a)
            for (VkRenderPass p : b) vkDestroyRenderPass(R.device, p, nullptr);
    vkDestroyRenderPass(R.device, copy_pass_, nullptr);
    for (VkPipelineLayout l : {layout_, copy_layout_}) vkDestroyPipelineLayout(R.device, l, nullptr);
    for (VkDescriptorSetLayout l : {state_layout_, texture_layout_, copy_set_layout_}) vkDestroyDescriptorSetLayout(R.device, l, nullptr);
    for (VkShaderModule m : {vertex_, fragment_[0], fragment_[1], fragment_[2], copy_vertex_, copy_fragment_, copy_compute_, clear_fragment_}) vkDestroyShaderModule(R.device, m, nullptr);
}

void GxRenderer::create_passes() {
    // what a pass writes is there for the next one; images that are read get their barrier from prepare()
    constexpr VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr VkAccessFlags writes = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkSubpassDependency before{VK_SUBPASS_EXTERNAL, 0, stages, stages, writes, writes | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, 0};
    VkAttachmentDescription a[2]{};
    a[0].format = kColor;
    a[1].format = kDepth;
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
    std::vector<VkBufferCopy> regions;
    VkDeviceSize size = 0;
    auto add = [&](uint32_t first, uint32_t count) {
        regions.push_back({size, VkDeviceSize(first) * 4, VkDeviceSize(count) * 4});
        size += VkDeviceSize(count) * 4;
    };
    if (cached.size() > vertex_words_ || !vertices_) {
        if (vertices_) on_complete([b = vertices_, m = vertices_memory_] { vmaDestroyBuffer(R.vma, b, m); });
        vertex_words_ = std::max<size_t>(cached.size() * 3 / 2, 1u << 18);
        VkBufferCreateInfo i{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        i.size = VkDeviceSize(vertex_words_) * 4;
        i.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo a{};
        a.usage = VMA_MEMORY_USAGE_AUTO;
        VK_CHECK(vmaCreateBuffer(R.vma, &i, &a, &vertices_, &vertices_memory_, nullptr));
        if (!cached.empty()) add(0, uint32_t(cached.size()));
    } else {
        for (const gx::Words& w : f.new_vertices)
            if (w.count) add(w.first, w.count);
    }
    if (regions.empty()) return;
    const Upload u = upload_alloc(size);
    for (const VkBufferCopy& r : regions) std::memcpy(u.ptr + r.srcOffset, cached.data() + r.dstOffset / 4, r.size);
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

void GxRenderer::take_textures(const gx::Frame& f) {
    if (f.new_textures.empty()) return;
    const Upload u = upload(f.texels.data(), VkDeviceSize(f.texels.size()) * 4);
    for (const gx::NewTexture& t : f.new_textures) {
        if (t.number >= textures_.size()) textures_.resize(t.number + 1);
        Texture& to = textures_[t.number];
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
    }
}

void GxRenderer::retire(Texture& t) {
    if (!t.image.image) return;
    retire_image(t.image);
    on_complete([t] {
        vkDestroyImageView(R.device, t.view, nullptr);
        vkDestroyFramebuffer(R.device, t.framebuffer, nullptr);
        if (t.bytes) vmaDestroyBuffer(R.vma, t.bytes, t.bytes_memory);
    });
    t = {};
}

// after the frame's draws: they may still use them
void GxRenderer::drop_textures(const gx::Frame& f) {
    for (uint32_t n : f.old_textures)
        if (n < textures_.size()) retire(textures_[n]);
}

GxRenderer::Tables GxRenderer::upload_tables(const gx::Frame& f, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached) {
    Tables t;
    if (f.draws.empty()) return t;
    size_t words = 0;
    auto place = [&](const auto& v) {
        const size_t at = words;
        // each could be a binding of its own
        words = (at + v.size() * sizeof v[0] / 4 + kTableStep - 1) / kTableStep * kTableStep;
        return uint32_t(at);
    };
    const uint32_t first[8] = {place(f.indices), place(f.vertices), place(f.objects), place(f.rows), place(f.states), place(f.fogs), place(f.lights), place(f.indirects)};
    const Upload u = upload_alloc(VkDeviceSize(words) * 4);
    auto put = [&](const auto& v, uint32_t at) {
        if (!v.empty()) std::memcpy(u.ptr + size_t(at) * 4, v.data(), v.size() * sizeof v[0]);
    };
    put(f.indices, first[0]);
    put(f.vertices, first[1]);
    put(f.objects, first[2]);
    put(f.rows, first[3]);
    put(f.states, first[4]);
    put(f.fogs, first[5]);
    put(f.lights, first[6]);
    put(f.indirects, first[7]);
    t.buffer = u.buf;
    t.indices = u.offset;

    const uint32_t step = uint32_t(R.props.limits.minUniformBufferOffsetAlignment);
    t.call_size = (uint32_t(sizeof(Call)) + step - 1) / step * step;
    const Upload calls = upload_alloc(VkDeviceSize(t.call_size) * f.draws.size());
    t.calls = calls.buf;
    t.first_call = uint32_t(calls.offset);
    for (uint32_t n = 0; n < f.draws.size(); ++n) {
        const gx::DrawCall& d = f.draws[n];
        const gx::Pipeline& p = pipelines[d.pipeline];
        const gx::View& view = f.views[d.view];
        Call c{};
        std::memcpy(c.pipeline, &p, sizeof p);
        for (int i = 0; i < 8; ++i) {
            const gx::TextureUse& use = f.textures[d.textures].slot[i];
            c.textures[i][0] = use.mode0;
            c.textures[i][1] = use.mode1;
            c.textures[i][2] = use.image;
        }
        std::memcpy(c.projection, view.projection, 6 * 4);
        c.projection[6] = float(view.projection[6]);
        std::memcpy(c.screen, view.viewport, 2 * 4);
        c.screen[2] = 1 / options_.scale_x;
        c.screen[3] = 1 / options_.scale_y;
        const Port port = port_of(view, options_);
        std::memcpy(c.fit, port.fit, sizeof c.fit);
        if (p.flags & gx::Pipeline::kFlatDepth) {
            const std::array<float, 3> plane = last_plane(f, pipelines, cached, n, last_plane_);
            c.frozen_depth[0] = plane[0] / options_.scale_x;
            c.frozen_depth[1] = plane[1] / options_.scale_y;
            c.frozen_depth[2] = plane[2];
        }
        std::memcpy(c.tables, first, sizeof first);
        c.first_index = d.first_index;
        c.first_object = d.first_object;
        c.options = options_.six_bits && (p.pixel_format & 7) == 1 ? kSixBits : 0;
        std::memcpy(calls.ptr + size_t(n) * t.call_size, &c, sizeof c);
    }
    last_plane_ = last_plane(f, pipelines, cached, uint32_t(f.draws.size()), last_plane_);

    const VkDescriptorBufferInfo calls_part{t.calls, 0, sizeof(Call)}, tables{u.buf, u.offset, VkDeviceSize(words) * 4};
    const VkDescriptorBufferInfo vertices[2] = {{vertices_, 0, VK_WHOLE_SIZE}, {u.buf, u.offset + VkDeviceSize(first[1]) * 4, std::max<VkDeviceSize>(f.vertices.size(), 1) * 4}};
    for (int k = 0; k < 2; ++k) {
        t.state[k] = alloc_descriptor_set(state_layout_);
        const VkDescriptorBufferInfo* buffers[3] = {&calls_part, &vertices[k], &tables};
        VkWriteDescriptorSet w[3];
        for (uint32_t i = 0; i < 3; ++i) {
            w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w[i].dstSet = t.state[k];
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = i ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            w[i].pBufferInfo = buffers[i];
        }
        vkUpdateDescriptorSets(R.device, 3, w, 0, nullptr);
    }

    for (const gx::TextureSet& s : f.textures) {
        VkDescriptorImageInfo images[8];
        for (int i = 0; i < 8; ++i) {
            const bool used = s.used >> i & 1;
            images[i] = {sampler(s.slot[i].mode0), used ? textures_[s.slot[i].texture].view : white_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        }
        const VkDescriptorSet set = alloc_descriptor_set(texture_layout_);
        VkWriteDescriptorSet x{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        x.dstSet = set;
        x.descriptorCount = 8;
        x.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        x.pImageInfo = images;
        vkUpdateDescriptorSets(R.device, 1, &x, 0, nullptr);
        t.textures.push_back(set);
    }
    return t;
}

VkSampler GxRenderer::sampler(uint32_t mode) {
    // wrap s and t, larger, between levels, smaller; the shader does what is left: levels, their limits and the bias
    const uint32_t key = bits(mode, 0, 5) | (bits(mode, 5, 2) == 2) << 5 | bits(mode, 7, 1) << 6;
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
    i.maxLod = VK_LOD_CLAMP_NONE;
    VK_CHECK(vkCreateSampler(R.device, &i, nullptr, &s));
    return s;
}

// ---------------------------------------------------------------- pipelines

VkPipeline GxRenderer::pipeline(uint32_t number, const gx::Pipeline& p) {
    if (number >= by_number_.size()) by_number_.resize(number + 1);
    if (by_number_[number]) return by_number_[number];
    const bool has_alpha = bits(p.pixel_format, 0, 3) == 1, own_alpha = p.flags & gx::Pipeline::kDestinationAlpha;
    const bool two_alphas = own_alpha && R.features.dualSrcBlend;  // one to blend with, one to write
    // a frozen depth has to be written, so the test cannot come first
    const uint32_t shader = p.flags & gx::Pipeline::kFlatDepth ? 2 : bits(p.pixel_format, 6, 1) ? 1 : p.depth_texture >> 2 ? 2 : 0;
    const uint32_t cull = p.topology == gx::Topology::Triangles ? p.cull : 0;
    const uint64_t key = p.blend | uint64_t(p.depth) << 16 | uint64_t(cull) << 24 | uint64_t(shader) << 28 | uint64_t(has_alpha) << 32 | uint64_t(own_alpha) << 33;
    for (const Made& m : made_)
        if (m.key == key) return by_number_[number] = m.pipeline;

    FixedState s{vertex_, fragment_[shader], layout_, passes_[0][0][1]};
    s.cull = cull == 1 ? VK_CULL_MODE_BACK_BIT : cull == 2 ? VK_CULL_MODE_FRONT_BIT : cull == 3 ? VK_CULL_MODE_FRONT_AND_BACK : VK_CULL_MODE_NONE;
    s.depth.depthTestEnable = p.depth & 1;
    s.depth.depthWriteEnable = p.depth >> 4 & 1;
    // the same numbers, but depth is turned round (gx.vert): less and greater change places
    const uint32_t how = bits(p.depth, 1, 3);
    s.depth.depthCompareOp = VkCompareOp((how & 2) | (how & 1) << 2 | how >> 2);
    VkPipelineColorBlendAttachmentState& b = s.blend;
    b.colorWriteMask = (p.blend & 8 ? 7 : 0) | (p.blend & 16 && has_alpha ? 8 : 0);
    if (p.blend & 1) {
        b.blendEnable = VK_TRUE;
        if (p.blend >> 11 & 1) {
            b.colorBlendOp = b.alphaBlendOp = VK_BLEND_OP_REVERSE_SUBTRACT;
            b.srcColorBlendFactor = b.dstColorBlendFactor = b.srcAlphaBlendFactor = b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        } else {
            if (own_alpha && !two_alphas) LOG("[gx] this graphics chip has no dualSrcBlend: a draw blends with the alpha that it writes");
            // the picture's alpha is 1 where it has none
            auto factor = [&](uint32_t n, bool source) {
                switch (n) {
                case 0: return VK_BLEND_FACTOR_ZERO;
                case 1: return VK_BLEND_FACTOR_ONE;
                case 2: return source ? VK_BLEND_FACTOR_DST_COLOR : VK_BLEND_FACTOR_SRC_COLOR;
                case 3: return source ? VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR : VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
                case 4: return two_alphas ? VK_BLEND_FACTOR_SRC1_ALPHA : VK_BLEND_FACTOR_SRC_ALPHA;
                case 5: return two_alphas ? VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                case 6: return has_alpha ? VK_BLEND_FACTOR_DST_ALPHA : VK_BLEND_FACTOR_ONE;
                default: return has_alpha ? VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : VK_BLEND_FACTOR_ZERO;
                }
            };
            b.srcColorBlendFactor = b.srcAlphaBlendFactor = factor(bits(p.blend, 8, 3), true);
            b.dstColorBlendFactor = b.dstAlphaBlendFactor = factor(bits(p.blend, 5, 3), false);
        }
        if (own_alpha) {
            b.alphaBlendOp = VK_BLEND_OP_ADD;
            b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        }
    } else if (p.blend & 2) {
        s.logic = true;
        s.logic_op = VkLogicOp(bits(p.blend, 12, 4));  // the same numbers
        if (!R.features.logicOp) {
            LOG("[gx] this graphics chip has no logic operations: %u is drawn as a plain copy", bits(p.blend, 12, 4));
            s.logic = false;
        }
    }
    const VkPipeline made = make_pipeline(s);
    made_.push_back({key, made});
    return by_number_[number] = made;
}

// ---------------------------------------------------------------- drawing

GxRenderer::Rect GxRenderer::scissor(const gx::View& v) const {
    const int x = int(bits(v.scissor[2], 0, 10)) * 2, y = int(bits(v.scissor[2], 10, 10)) * 2;
    return {std::max(int(bits(v.scissor[0], 12, 11)) - x, 0), std::max(int(bits(v.scissor[0], 0, 11)) - y, 0),
            std::min(int(bits(v.scissor[1], 12, 11)) + 1 - x, kWidth), std::min(int(bits(v.scissor[1], 0, 11)) + 1 - y, kHeight)};
}

VkRect2D GxRenderer::scaled(const Rect& r) const {
    auto at = [](int v, float scale) { return int(std::lround(float(v) * scale)); };
    const int x0 = at(r.x0, options_.scale_x), y0 = at(r.y0, options_.scale_y);
    return {{x0, y0}, {uint32_t(std::max(at(r.x1, options_.scale_x) - x0, 0)), uint32_t(std::max(at(r.y1, options_.scale_y) - y0, 0))}};
}

void GxRenderer::resize(const Options& o) {
    const bool same = color_.image && o.scale_x == options_.scale_x && o.scale_y == options_.scale_y;
    options_ = o;
    if (same) return;
    end_pass();
    retire_framebuffer(framebuffer_);
    on_complete([a = color_view_, b = depth_view_] {
        vkDestroyImageView(R.device, a, nullptr);
        vkDestroyImageView(R.device, b, nullptr);
    });
    for (Image* i : {&color_, &depth_}) {
        if (i->image) retire_image(*i);
        *i = {};
    }
    const VkRect2D size = scaled({0, 0, kWidth, kHeight});
    make_image(color_, kColor, size.extent.width, size.extent.height, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    make_image(depth_, kDepth, size.extent.width, size.extent.height, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    color_view_ = view_of(color_);
    depth_view_ = view_of(depth_);
    framebuffer_ = make_framebuffer(passes_[0][0][1], {attachment_view(color_, 0), attachment_view(depth_, 0)}, size.extent.width, size.extent.height);
    // what was there is lost; the game's display copies clear it anyway
    clear_.color = clear_.alpha = clear_.depth = true;
    clear_.rect = {0, 0, kWidth, kHeight};
    clear_.value = {{0, 0, 0, 1}};
    clear_.depth_value = 0;
}

void GxRenderer::begin_pass(const Rect& touched, const Clear& next) {
    prepare(color_, Use::COLOR);
    prepare(depth_, Use::DEPTH);
    const bool color = clear_.color && clear_.alpha, half = clear_.color != clear_.alpha, free = clear_.rect.contains(touched) && !clear_.rect.empty() && (color || clear_.depth);
    VkRenderPassBeginInfo i{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    const Rect area = free ? clear_.rect : Rect{0, 0, kWidth, kHeight};
    i.renderPass = passes_[free && color][free && clear_.depth][!(next.depth && next.rect.contains(area))];
    i.framebuffer = framebuffer_;
    i.renderArea = scaled(area);
    VkClearValue values[2];
    values[0].color = clear_.value;
    values[1].depthStencil = {clear_.depth_value, 0};
    i.clearValueCount = 2;
    i.pClearValues = values;
    vkCmdBeginRenderPass(command_buffer(), &i, VK_SUBPASS_CONTENTS_INLINE);
    R.pass = i.renderPass;
    prof_pass_begin(color_.width, color_.height, &color_.format, 1, kDepth, 0);
    if (!free && !clear_.rect.empty()) {
        VkClearAttachment a[2];
        uint32_t n = 0;
        if (color) a[n++] = {VK_IMAGE_ASPECT_COLOR_BIT, 0, values[0]};
        if (clear_.depth) a[n++] = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, values[1]};
        const VkClearRect r{scaled(clear_.rect), 0, 1};
        if (n) vkCmdClearAttachments(command_buffer(), n, a, 1, &r);
    }
    if (half && !clear_.rect.empty()) {  // Vulkan clears colour and alpha only together
        const VkRect2D r = scaled(clear_.rect);
        const VkViewport all{0, 0, float(color_.width), float(color_.height), 0, 1};
        vkCmdBindPipeline(command_buffer(), VK_PIPELINE_BIND_POINT_GRAPHICS, clear_.color ? clear_color_ : clear_alpha_);
        vkCmdSetViewport(command_buffer(), 0, 1, &all);
        vkCmdSetScissor(command_buffer(), 0, 1, &r);
        vkCmdPushConstants(command_buffer(), copy_layout_, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof clear_.value, &clear_.value);
        vkCmdDraw(command_buffer(), 3, 1, 0, 0);
    }
    clear_ = {};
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
    uint32_t view = ~0u;
    bool visible = false;
    for (uint32_t n = from; n < to; ++n) {
        const gx::DrawCall& d = f.draws[n];
        if (d.view != view) {
            view = d.view;
            const gx::View& v = f.views[view];
            float port[6];
            std::memcpy(port, v.viewport, sizeof port);
            const Rect r = scissor(v);
            visible = !r.empty() && port[0] != 0 && port[1] != 0;
            if (visible) {
                const VkViewport to_screen = port_of(v, options_).port;
                vkCmdSetViewport(cmd, 0, 1, &to_screen);
                const VkRect2D s = scaled(r);
                vkCmdSetScissor(cmd, 0, 1, &s);
            }
        }
        const gx::Pipeline& p = pipelines[d.pipeline];
        const bool triangles = p.topology == gx::Topology::Triangles;
        if (!visible || (triangles && p.cull == 3)) continue;
        if (const VkPipeline now = pipeline(d.pipeline, p); now != bound) vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bound = now);
        const VkDescriptorSet sets[2] = {t.state[d.vertices_in_frame], t.textures[d.textures]};
        const uint32_t offset = t.first_call + n * t.call_size;
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 2, sets, 1, &offset);
        if (triangles) vkCmdDrawIndexed(cmd, d.index_count, 1, d.first_index, 0, 0);
        else vkCmdDraw(cmd, p.topology == gx::Topology::Lines ? d.index_count * 3 : d.index_count * 6, 1, 0, 0);
        ++R.drawCount;
    }
    end_pass();
}

void GxRenderer::copy_picture(const gx::CopyShape& s, const gx::Copy& c, uint32_t kind, Image& to, VkFramebuffer framebuffer) {
    prepare_read(s.depth ? depth_ : color_, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    prepare(to, Use::COLOR);
    const VkRect2D from = scaled({s.x, s.y, s.x + s.source_width, s.y + s.source_height});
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
    const VkDescriptorImageInfo image{sampler(0), s.depth ? depth_view_ : color_view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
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
    prof_pass_begin(to.width, to.height, &to.format, 1, VK_FORMAT_UNDEFINED, 0);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, copy_pipeline_);
    const VkViewport all{0, 0, float(to.width), float(to.height), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &all);
    vkCmdSetScissor(cmd, 0, 1, &i.renderArea);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, copy_layout_, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, copy_layout_, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof k, &k);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    end_pass();
}

void GxRenderer::copy_to_display(const gx::Copy& c) {
    const gx::CopyShape s(c);
    if (s.source_width <= 0 || s.source_height <= 0) return;
    const VkExtent2D size = scaled({s.x, s.y, s.x + s.source_width, s.y + s.source_height}).extent;
    if (!picture_.image || picture_.width != size.width || picture_.height != size.height) {
        end_pass();
        retire_framebuffer(picture_framebuffer_);
        if (picture_.image) retire_image(picture_);
        picture_ = {};
        make_image(picture_, kColor, size.width, size.height, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        picture_framebuffer_ = make_framebuffer(copy_pass_, {attachment_view(picture_, 0)}, size.width, size.height);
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
        VkExtent2D size = scaled({s.x, s.y, s.x + s.source_width, s.y + s.source_height}).extent;
        if (s.half) size = {(size.width + 1) / 2, (size.height + 1) / 2};
        if (c.texture >= textures_.size()) textures_.resize(c.texture + 1);
        Texture& t = textures_[c.texture];
        if (t.image.image && t.image.width == size.width && t.image.height == size.height) continue;
        Texture now;
        make_image(now.image, kColor, size.width, size.height, 1,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        now.view = view_of(now.image);
        now.framebuffer = make_framebuffer(copy_pass_, {attachment_view(now.image, 0)}, size.width, size.height);
        VkBufferCreateInfo i{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        i.size = VkDeviceSize(s.row_bytes) * s.rows;
        i.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        VmaAllocationCreateInfo a{};
        a.usage = VMA_MEMORY_USAGE_AUTO;
        a.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo info{};
        VK_CHECK(vmaCreateBuffer(R.vma, &i, &a, &now.bytes, &now.bytes_memory, &info));
        now.mapped = static_cast<const uint8_t*>(info.pMappedData);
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

    // the bytes, in case somebody asks for them
    prepare_read(s.depth ? depth_ : color_, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    CopyConstants k = copy_constants(s, c, options_.six_bits);
    k.origin[0] = s.x;
    k.origin[1] = s.y;
    k.first_row = c.control & 1 ? s.y : 0;
    k.last[0] = kWidth - 1;
    k.last[1] = c.control & 2 ? s.y + s.source_height - 1 : kHeight - 1;
    k.scale[0] = options_.scale_x;
    k.scale[1] = options_.scale_y;
    k.size[0] = int(s.width);
    k.size[1] = int(s.height);
    const VkDescriptorSet set = alloc_descriptor_set(copy_set_layout_);
    const VkDescriptorImageInfo image{sampler(0), s.depth ? depth_view_ : color_view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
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
    VkBufferMemoryBarrier b{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.buffer = t.bytes;
    b.size = VK_WHOLE_SIZE;
    b.srcAccessMask = b.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 1, &b, 0, nullptr);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bytes_pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, copy_layout_, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, copy_layout_, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof k, &k);
    // groups of 8x4 blocks, the smallest block has 4x4 texels
    vkCmdDispatch(cmd, (s.width + 31) / 32, (s.height + 15) / 16, 1);
    b.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &b, 0, nullptr);
    t.made = ++copies_;
    on_complete([this, n = copies_] { copies_done_ = n; });
}

const uint8_t* GxRenderer::copy_bytes(uint32_t number) {
    const Texture& t = textures_[number];
    if (t.made > copies_done_) {
        ++waits_;
        wait_idle();
    }
    vmaInvalidateAllocation(R.vma, t.bytes_memory, 0, VK_WHOLE_SIZE);
    return t.mapped;
}

void GxRenderer::draw(const gx::Frame& f, const std::vector<gx::Pipeline>& pipelines, const std::vector<uint32_t>& cached, const Options& options, bool wanted) {
    resize(options);
    take_vertices(f, cached);
    take_textures(f);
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
        k.depth_value = (kDepthOne - float(c.clear_depth)) / kDepthOne;
        return k;
    };
    if (!wanted && f.copies.size() == 1) {
        const Clear k = clear_of(f.copies[0]);
        const bool all = f.copies[0].to_display() && k.color && k.alpha && k.depth;
        Rect used{0, 0, 0, 0};
        for (const gx::View& v : f.views) {
            const Rect r = scissor(v);
            if (!r.empty()) used = {std::min(used.x0, r.x0), std::min(used.y0, r.y0), std::max(used.x1, r.x1), std::max(used.y1, r.y1)};
        }
        if (all && k.rect.contains(used) && k.rect.contains(clear_.rect)) {
            clear_ = k;
            drop_textures(f);
            return;
        }
    }

    // All passes of a frame use the same buffers and sets, and these belong to the command buffer that is open now.
    // So nothing may be submitted before the last one: draws_since_commit() is not counted up.
    const Tables tables = upload_tables(f, pipelines, cached);
    uint32_t from = 0;
    for (size_t n = 0; n <= f.copies.size(); ++n) {
        const gx::Copy* c = n < f.copies.size() ? &f.copies[n] : nullptr;
        const uint32_t to = c ? c->draws : uint32_t(f.draws.size());
        const Clear next = c ? clear_of(*c) : Clear{};
        const bool reads_depth = c && c->texture != gx::Copies::kNone && gx::CopyShape(*c).depth;
        if (from < to || (c && !clear_.rect.empty())) draw_calls(f, pipelines, tables, from, to, reads_depth ? Clear{} : next);
        from = to;
        if (!c) break;
        if (c->to_display()) copy_to_display(*c);
        else copy_to_texture(*c);
        if (!next.rect.empty()) clear_ = next;
    }
    drop_textures(f);
}

}  // namespace gfx
