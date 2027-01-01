#include "between.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>

#include "gx_pipelines.h"
#include "platform.h"
#include "runtime.h"
#include "vk_window.h"

namespace gfx::between {
namespace {

const uint32_t kMotionVertex[] = {
#include "motion.vert.inc"
};
const uint32_t kMotionFragment[] = {
#include "motion.frag.inc"
};
const uint32_t kCoverVertex[] = {
#include "cover.vert.inc"
};
const uint32_t kRoughFragment[] = {
#include "rough.frag.inc"
};

constexpr int kMostTimes = 4;
constexpr uint32_t kLines = 270;  // that the picture of the movement has at most
constexpr uint32_t kLeastCell = 4;  // finer looks the same (compared with pictures that were left out), and costs small graphics chips the most
constexpr int kMotions = 3;       // this picture's, that of the one before, and one that may still be needed to show the last
constexpr VkFormat kMotion = VK_FORMAT_R16G16_SINT, kRough = VK_FORMAT_R8G8_UNORM;

struct MotionDraw {  // as in motion.vert
    float size[2], cell, least;
    uint32_t first_thing, stride, position, coord;
    uint32_t channel, wraps, from_position, over;
};
struct Target {
    Image image, rough;
    VkFramebuffer frame = VK_NULL_HANDLE, rough_frame = VK_NULL_HANDLE;
};
struct Drawn {
    MotionDraw draw;
    VkPipeline pipeline;
    VkDescriptorSet textures;
    VkRect2D scissor;
    uint32_t first_index, index_count;
    bool own_vertices;
};

std::atomic<int> g_wanted{0}, g_times{0};
std::atomic<Trouble> g_trouble{Trouble::None};
struct {
    VkRenderPass motion = VK_NULL_HANDLE;
    VkDescriptorSetLayout things = VK_NULL_HANDLE;
    VkPipelineLayout motion_layout = VK_NULL_HANDLE;
    VkShaderModule motion_vertex = VK_NULL_HANDLE, motion_fragment = VK_NULL_HANDLE;
    VkRenderPass rough = VK_NULL_HANDLE;
    VkDescriptorSetLayout rough_image = VK_NULL_HANDLE;
    VkPipelineLayout rough_layout = VK_NULL_HANDLE;
    VkPipeline rough_pipeline = VK_NULL_HANDLE;
    VkSampler exact = VK_NULL_HANDLE;
    std::map<uint32_t, VkPipeline> draws;  // by cull, depth, slot and whether its texture slides
} g_gpu;
struct {
    VkExtent2D size{}, small{};
    uint32_t cell = 1;
    Target motions[kMotions];
    Image depth;
    int now = 0;
    Image* before = nullptr;
    VkRect2D part{};
} g_pictures;
gx::Moves g_moves;
std::vector<Drawn> g_drawn;
bool g_leads = false;
struct {
    uint64_t pictures = 0, ways[6] = {}, things = 0, found = 0, jumped = 0, own = 0, own_found = 0, several = 0, draws = 0;
    int64_t cpu_ns = 0;
} g_counts;

// ---- what it costs the graphics chip
constexpr uint32_t kSlots = 3;
VkQueryPool g_clock = VK_NULL_HANDLE;
uint32_t g_slot = 0;
bool g_timed[kSlots];  // on its way
bool g_times_this = false;
std::atomic<float> g_motion_ms{0}, g_made_ms{0}, g_made_sized_ms{0};

void keep_mean(std::atomic<float>& mean, float ms) { mean = mean > 0 ? mean + (ms - mean) * 0.05f : ms; }

void begin_clock() {  // outside of a pass
    g_slot = (g_slot + 1) % kSlots;
    g_times_this = gpu_timestamps() && !g_timed[g_slot];
    if (!g_times_this) return;
    if (!g_clock) {
        VkQueryPoolCreateInfo i{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        i.queryType = VK_QUERY_TYPE_TIMESTAMP, i.queryCount = 2 * kSlots;
        VK_CHECK(vkCreateQueryPool(R.device, &i, nullptr, &g_clock));
    }
    vkCmdResetQueryPool(command_buffer(), g_clock, 2 * g_slot, 2);
    vkCmdWriteTimestamp(command_buffer(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_clock, 2 * g_slot);
}
void end_clock() {
    if (!g_times_this) return;
    vkCmdWriteTimestamp(command_buffer(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_clock, 2 * g_slot + 1);
    g_timed[g_slot] = true;
    on_complete([slot = g_slot] {
        g_timed[slot] = false;
        uint64_t t[2];
        if (vkGetQueryPoolResults(R.device, g_clock, 2 * slot, 2, sizeof t, t, sizeof t[0], VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && t[1] > t[0])
            keep_mean(g_motion_ms, float(double(t[1] - t[0]) * R.props.limits.timestampPeriod * 1e-6));
    });
}

bool create() {
    if (g_gpu.motion) return g_gpu.rough_pipeline;
    g_gpu.motion_vertex = create_module(kMotionVertex, sizeof kMotionVertex), g_gpu.motion_fragment = create_module(kMotionFragment, sizeof kMotionFragment);
    if (!g_gpu.motion_vertex || !g_gpu.motion_fragment) return false;

    VkAttachmentDescription a[2]{};
    a[0].format = kMotion, a[1].format = depth_picture().format;
    for (VkAttachmentDescription& d : a) {
        d.samples = VK_SAMPLE_COUNT_1_BIT;
        d.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        d.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        d.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    a[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE, a[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, a[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    const VkAttachmentReference color{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}, depth{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1, sub.pColorAttachments = &color, sub.pDepthStencilAttachment = &depth;
    constexpr VkPipelineStageFlags kReads = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    constexpr VkPipelineStageFlags writes = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr VkAccessFlags written = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkSubpassDependency around[2] = {
        {VK_SUBPASS_EXTERNAL, 0, writes | kReads, writes, written, written | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, 0},
        {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, kReads, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0}};
    VkRenderPassCreateInfo i{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    i.attachmentCount = 2, i.pAttachments = a, i.subpassCount = 1, i.pSubpasses = &sub, i.dependencyCount = 2, i.pDependencies = around;
    VK_CHECK(vkCreateRenderPass(R.device, &i, nullptr, &g_gpu.motion));
    a[0].format = kRough, a[0].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    i.attachmentCount = 1, sub.pDepthStencilAttachment = nullptr;
    VK_CHECK(vkCreateRenderPass(R.device, &i, nullptr, &g_gpu.rough));
    const VkDescriptorSetLayoutBinding image{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo il{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    il.bindingCount = 1, il.pBindings = &image;
    VK_CHECK(vkCreateDescriptorSetLayout(R.device, &il, nullptr, &g_gpu.rough_image));
    const VkPushConstantRange picture{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 3 * sizeof(float)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1, pl.pSetLayouts = &g_gpu.rough_image, pl.pushConstantRangeCount = 1, pl.pPushConstantRanges = &picture;
    VK_CHECK(vkCreatePipelineLayout(R.device, &pl, nullptr, &g_gpu.rough_layout));
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(R.device, &si, nullptr, &g_gpu.exact));
    FixedState rough{create_module(kCoverVertex, sizeof kCoverVertex), create_module(kRoughFragment, sizeof kRoughFragment), g_gpu.rough_layout, g_gpu.rough};
    rough.blend.colorWriteMask = 15;
    const VkSpecializationMapEntry entry{0, 0, sizeof kTile};
    const VkSpecializationInfo constants{1, &entry, sizeof kTile, &kTile};
    g_gpu.rough_pipeline = rough.vertex && rough.fragment ? make_pipeline(rough, &constants) : VK_NULL_HANDLE;

    VkDescriptorSetLayoutBinding b[2]{};
    for (uint32_t n = 0; n < 2; ++n) b[n] = {n, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo l{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    l.bindingCount = 2, l.pBindings = b;
    VK_CHECK(vkCreateDescriptorSetLayout(R.device, &l, nullptr, &g_gpu.things));
    return g_gpu.rough_pipeline;
}

VkPipeline pipeline_for(const gx::Pipeline& p, int slot, bool slides, VkDescriptorSetLayout textures) {
    if (!g_gpu.motion_layout) {
        const VkDescriptorSetLayout sets[2] = {g_gpu.things, textures};
        const VkPushConstantRange draw{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(MotionDraw)};
        VkPipelineLayoutCreateInfo i{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        i.setLayoutCount = 2, i.pSetLayouts = sets, i.pushConstantRangeCount = 1, i.pPushConstantRanges = &draw;
        VK_CHECK(vkCreatePipelineLayout(R.device, &i, nullptr, &g_gpu.motion_layout));
    }
    const auto [at, fresh] = g_gpu.draws.try_emplace(uint32_t(p.depth) | uint32_t(p.cull) << 8 | uint32_t(slot + 1) << 16 | uint32_t(slides) << 24, VK_NULL_HANDLE);
    if (!fresh) return at->second;
    const rec::CullAndDepth c = GxPipelines::cull_and_depth(p);
    FixedState s{g_gpu.motion_vertex, g_gpu.motion_fragment, g_gpu.motion_layout, g_gpu.motion};
    s.cull = c.cull;
    s.depth.depthTestEnable = c.test, s.depth.depthWriteEnable = c.write, s.depth.depthCompareOp = c.compare;
    s.blend.colorWriteMask = 15;
    const int numbers[2] = {slot, slides};
    const VkSpecializationMapEntry entries[2] = {{0, 0, 4}, {1, 4, 4}};
    const VkSpecializationInfo constants{2, entries, sizeof numbers, numbers};
    return at->second = make_pipeline(s, &constants);
}

void drop(Target& t) {
    for (const VkFramebuffer f : {t.frame, t.rough_frame})
        if (f) on_complete([f] { vkDestroyFramebuffer(R.device, f, nullptr); });
    for (const Image* i : {&t.image, &t.rough})
        if (i->image) retire_image(*i);
    t = {};
}
void drop_pictures() {
    for (Target& t : g_pictures.motions) drop(t);
    if (g_pictures.depth.image) retire_image(g_pictures.depth);
    g_pictures.depth = {};
    g_pictures.size = {};
}

bool make_pictures(VkExtent2D size) {
    if (size.width == g_pictures.size.width && size.height == g_pictures.size.height) return true;
    forget();
    drop_pictures();
    const uint32_t cell = std::max(kLeastCell, (size.height + kLines - 1) / kLines);
    const VkExtent2D small{(size.width + cell - 1) / cell, (size.height + cell - 1) / cell}, tiles{(small.width + kTile - 1) / kTile, (small.height + kTile - 1) / kTile};
    if (!make_image(g_pictures.depth, depth_picture().format, small, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, true)) return false;
    for (Target& t : g_pictures.motions) {
        if (!make_image(t.image, kMotion, small, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT) || !make_image(t.rough, kRough, tiles, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) return false;
        const VkImageView views[2] = {attachment_view(t.image, 0), attachment_view(g_pictures.depth, 0)};
        VkFramebufferCreateInfo i{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        i.renderPass = g_gpu.motion, i.attachmentCount = 2, i.pAttachments = views, i.width = small.width, i.height = small.height, i.layers = 1;
        VK_CHECK(vkCreateFramebuffer(R.device, &i, nullptr, &t.frame));
        const VkImageView rough = attachment_view(t.rough, 0);
        i.renderPass = g_gpu.rough, i.attachmentCount = 1, i.pAttachments = &rough, i.width = tiles.width, i.height = tiles.height;
        VK_CHECK(vkCreateFramebuffer(R.device, &i, nullptr, &t.rough_frame));
    }
    g_pictures.size = size, g_pictures.small = small, g_pictures.cell = cell;
    return true;
}

void draw_rough(Target& t) {
    const VkDescriptorSet set = alloc_descriptor_set(g_gpu.rough_image);
    const VkDescriptorImageInfo motion{g_gpu.exact, make_view(t.image, VK_IMAGE_VIEW_TYPE_2D, 0, 1, {}, t.image.aspect), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set, w.descriptorCount = 1, w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, w.pImageInfo = &motion;
    vkUpdateDescriptorSets(R.device, 1, &w, 0, nullptr);
    const VkCommandBuffer cmd = command_buffer();
    VkRenderPassBeginInfo i{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    i.renderPass = g_gpu.rough, i.framebuffer = t.rough_frame, i.renderArea = {{0, 0}, {t.rough.width, t.rough.height}};
    const ProfName name("rough tiles");
    vkCmdBeginRenderPass(cmd, &i, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport all{0, 0, float(t.rough.width), float(t.rough.height), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &all);
    vkCmdSetScissor(cmd, 0, 1, &i.renderArea);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_gpu.rough_pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_gpu.rough_layout, 0, 1, &set, 0, nullptr);
    const float picture[3] = {float(g_pictures.size.width), float(g_pictures.size.height), float(g_pictures.cell)};
    vkCmdPushConstants(cmd, g_gpu.rough_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof picture, picture);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);
}

void draw_motion(const Scene& s, const VkDescriptorSet (&things)[2]) {
    g_pictures.now = (g_pictures.now + 1) % kMotions;
    Target& to = g_pictures.motions[g_pictures.now];
    wait_until_shown(to.image.image);
    end_pass();
    begin_clock();
    const VkCommandBuffer cmd = command_buffer();
    const VkClearValue clear[2]{};
    VkRenderPassBeginInfo i{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    i.renderPass = g_gpu.motion, i.framebuffer = to.frame, i.renderArea = {{0, 0}, g_pictures.small};
    i.clearValueCount = 2, i.pClearValues = clear;
    {
        const ProfName name("movement");
        vkCmdBeginRenderPass(cmd, &i, VK_SUBPASS_CONTENTS_INLINE);
    }
    const VkViewport all{0, 0, float(g_pictures.size.width) / float(g_pictures.cell), float(g_pictures.size.height) / float(g_pictures.cell), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &all);
    vkCmdBindIndexBuffer(cmd, s.indices, s.indices_at, VK_INDEX_TYPE_UINT32);
    VkPipeline bound = VK_NULL_HANDLE;
    VkDescriptorSet textures = VK_NULL_HANDLE;
    int own = -1;
    VkRect2D scissor{{-1, 0}, {}};
    for (const Drawn& d : g_drawn) {
        if (d.pipeline != bound) vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bound = d.pipeline);
        if (int(d.own_vertices) != own) vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_gpu.motion_layout, 0, 1, &things[own = d.own_vertices], 0, nullptr);
        if (d.textures != textures) vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_gpu.motion_layout, 1, 1, &(textures = d.textures), 0, nullptr);
        if (std::memcmp(&scissor, &d.scissor, sizeof scissor)) vkCmdSetScissor(cmd, 0, 1, &(scissor = d.scissor));
        vkCmdPushConstants(cmd, g_gpu.motion_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof d.draw, &d.draw);
        vkCmdDrawIndexed(cmd, d.index_count, 1, d.first_index, 0, 0);
    }
    vkCmdEndRenderPass(cmd);
    draw_rough(to);
    end_clock();
}

int64_t clock_ns() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

}  // namespace

void set(int times) {
    const int now = times >= 2 && times <= kMostTimes ? times : 0;
    if (g_wanted.exchange(now) == now) return;
    g_trouble = Trouble::None;
    g_motion_ms = g_made_ms = g_made_sized_ms = 0;
}
int times() { return g_times; }
bool on() { return g_times > 0; }
Trouble trouble() { return g_trouble; }
std::string last_error() {
    const Trouble t = g_trouble;
    return t == Trouble::None ? "" : t == Trouble::Driver ? "the graphics driver does not take the shaders" : "not enough memory";
}
gx::Moves& moves() { return g_moves; }

static int possible_times(bool possible) { return possible && g_trouble == Trouble::None ? g_wanted.load() : 0; }
bool changes(bool possible) { return possible_times(possible) != g_times; }
void use(bool possible) {
    const int wanted = possible_times(possible);
    if (wanted && !create()) return fail(Trouble::Driver);
    g_times = wanted;
    forget();
    if (!wanted) drop_pictures();
}
void fail(Trouble why) {
    g_pictures.before = nullptr;
    if (g_trouble.exchange(why) != why) LOG("[between] none any more: %s", last_error().c_str());
    forget();
}

bool make_image(Image& to, VkFormat format, VkExtent2D size, VkImageUsageFlags usage, bool depth) {
    static int left = getenv("SUPERPAPERFLIP_BETWEEN_NO_MEMORY") ? std::atoi(getenv("SUPERPAPERFLIP_BETWEEN_NO_MEMORY")) : -1;  // for tests: the image with this number can't be made
    if (left-- != 0 && create_image(to, VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, format, size.width, size.height, 1, 1, 1, usage, false, depth, format == VK_FORMAT_D24_UNORM_S8_UINT, false)) return true;
    fail(Trouble::Memory);
    return false;
}

void forget() { g_moves.forget(), g_leads = false; }
void shown(Image& before, const VkRect2D& part) { g_pictures.before = &before, g_pictures.part = part; }

Pair pair() {
    Pair p;
    const VkExtent2D part = g_pictures.part.extent, size = g_pictures.size;
    if (!g_leads || !g_pictures.before || !g_pictures.before->image || part.width != size.width || part.height != size.height) return p;
    p = {g_pictures.before, &g_pictures.motions[g_pictures.now].image, &g_pictures.motions[(g_pictures.now + kMotions - 1) % kMotions].image, &g_pictures.motions[g_pictures.now].rough, g_pictures.part, {}, {}};
    p.size[0] = float(size.width), p.size[1] = float(size.height);
    for (int i = 0; i < 2; ++i) p.cells[i] = p.size[i] / float(g_pictures.cell);
    return p;
}

uint64_t bytes() {
    return uint64_t(g_pictures.small.width) * g_pictures.small.height * 4 * (kMotions + 1);
}

Cost cost() {
    if (g_made_ms <= 0 && g_made_sized_ms <= 0) return {0, 0};
    const float made = float(std::max(times() - 1, 0));
    return {g_motion_ms + g_made_ms * made, g_made_sized_ms * made};
}
void took(float ms, float area) { area > 0 ? keep_mean(g_made_sized_ms, ms / area) : keep_mean(g_made_ms, ms); }

void take(const Scene& s, gx::Moves::Way way) {
    g_leads = false;
    ++g_counts.pictures;
    if (!make_pictures(s.size)) return drop_pictures();
    const uint32_t cell = g_pictures.cell;
    const auto small = [&](const VkRect2D& r) {
        const int x0 = r.offset.x / int(cell), y0 = r.offset.y / int(cell), x1 = (r.offset.x + int(r.extent.width + cell) - 1) / int(cell), y1 = (r.offset.y + int(r.extent.height + cell) - 1) / int(cell);
        return VkRect2D{{x0, y0}, {uint32_t(std::min(x1, int(g_pictures.small.width)) - x0), uint32_t(std::min(y1, int(g_pictures.small.height)) - y0)}};
    };
    g_drawn.clear();
    for (const gx::Moves::Draw& d : g_moves.draws) {
        const gx::DrawCall& call = s.frame.draws[d.call];
        const gx::Pipeline& p = s.pipelines[call.pipeline];
        const VkRect2D scissor = s.scissors[call.view];
        if (!scissor.extent.width || !scissor.extent.height) continue;
        const VkPipeline pipeline = pipeline_for(p, d.slot, d.slides && !d.over, s.texture_layout);
        if (!pipeline) return fail(Trouble::Driver);
        const Drawn drawn{{{float(s.size.width), float(s.size.height)}, float(cell), d.least, d.first_thing, gx::layout_words(p.layout), gx::layout_offset(p.layout, gx::part::kPosition), d.coord,
                            d.channel, uint32_t(d.wraps_x) | uint32_t(d.wraps_y) << 1, d.from_position, d.over}, pipeline, s.textures[call.textures], small(scissor), call.first_index, call.index_count, call.vertices_in_frame};
        static std::vector<VkRect2D> parts;
        parts.clear();
        if (d.slot < 0 || !s.parts(d.call, parts)) parts.assign(1, scissor);
        for (const VkRect2D& part : parts) g_drawn.push_back(drawn), g_drawn.back().scissor = small(part);
    }
    const gx::Moves::Counts& c = g_moves.counts;
    g_counts.things += c.things, g_counts.found += c.found, g_counts.jumped += c.jumped, g_counts.own += c.own_vertices, g_counts.own_found += c.own_found, g_counts.several += c.several_matrices, g_counts.draws += g_drawn.size();
    if (g_drawn.empty()) return forget();
    const auto buffer = [](const auto& v) { return upload(v.data(), std::max<VkDeviceSize>(v.size() * sizeof v[0], 4)); };
    const Upload things = buffer(g_moves.things), own = g_moves.vertices.empty() ? things : buffer(g_moves.vertices);
    const VkDescriptorBufferInfo objects{things.buf, things.offset, g_moves.things.size() * sizeof g_moves.things[0]};
    const VkDescriptorBufferInfo vertices[2] = {{s.vertices, 0, VK_WHOLE_SIZE}, {own.buf, own.offset, std::max<VkDeviceSize>(g_moves.vertices.size() * 4, 4)}};
    VkDescriptorSet sets[2];
    for (int n = 0; n < 2; ++n) {
        sets[n] = alloc_descriptor_set(g_gpu.things);
        VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
        for (uint32_t k = 0; k < 2; ++k) w[k].dstSet = sets[n], w[k].dstBinding = k, w[k].descriptorCount = 1, w[k].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, w[k].pBufferInfo = k ? &vertices[n] : &objects;
        vkUpdateDescriptorSets(R.device, 2, w, 0, nullptr);
    }
    draw_motion(s, sets);
    ++g_counts.ways[int(way)];
    g_leads = way == gx::Moves::Way::Moves;
}

Timed::Timed() : began(clock_ns()) {}
Timed::~Timed() { g_counts.cpu_ns += clock_ns() - began; }

void next_frame() {
    if (g_counts.pictures < 300) return;
    const double n = double(g_counts.pictures), things = double(std::max<uint64_t>(g_counts.things, 1));
    const auto of = [](gx::Moves::Way w) { return (unsigned long long)g_counts.ways[int(w)]; };
    using enum gx::Moves::Way;
    const Cost c = cost();
    if (platform::detailed_log())
        LOG("[between] last %.0f pictures: %llu lead on, in %llu nothing moves, %llu first ones, %llu another room, %llu another view, %llu jumps; %.0f objects in %.0f draws, %.2f %% found again, %.3f %% of them jumped; vertices of their own %.1f (%.1f found), several matrices %.1f; processor %.3f ms for each picture of the game, graphics chip %.2f + %.2f ms",
            n, of(Moves), of(Stands), of(First), of(OtherRoom), of(OtherView), of(Jump),
            things / n, double(g_counts.draws) / n, 100 * double(g_counts.found) / things, 100 * double(g_counts.jumped) / double(std::max<uint64_t>(g_counts.found, 1)), double(g_counts.own) / n, double(g_counts.own_found) / n, double(g_counts.several) / n, double(g_counts.cpu_ns) / n / 1e6, c.fixed, c.sized);
    g_counts = {};
}

}  // namespace gfx::between
