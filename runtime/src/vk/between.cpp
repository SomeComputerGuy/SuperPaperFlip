#include "between.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <map>
#include <utility>

#include "gx_pipelines.h"
#include "platform.h"
#include "runtime.h"

namespace gfx::between {
namespace {

const uint32_t kMotionVertex[] = {
#include "motion.vert.inc"
};
const uint32_t kMotionFragment[] = {
#include "motion.frag.inc"
};
const uint32_t kBetweenVertex[] = {
#include "gx_copy.vert.inc"
};
const uint32_t kBetweenFragment[] = {
#include "between.frag.inc"
};

constexpr int kMostTimes = 4;
constexpr uint32_t kLines = 270;  // that the picture of the movement has at most
constexpr VkFormat kMotion = VK_FORMAT_R16G16B16A16_SINT, kColor = VK_FORMAT_R8G8B8A8_UNORM;

struct MotionDraw {  // as in motion.vert
    float size[2], time, cell;
    uint32_t first_thing, stride, position, coord;
    float least;
    uint32_t channel, wraps, from_position, slides;
};
struct Step {  // as in between.frag
    int32_t origin[2], size[2];
    float time;
    int32_t cell, covered;
};
struct Target {
    Image image;
    VkFramebuffer frame = VK_NULL_HANDLE;
};
struct Drawn {
    MotionDraw draw;
    VkPipeline pipeline;
    VkDescriptorSet textures;
    VkRect2D scissor;
    uint32_t first_index, index_count;
    bool own_vertices;
};

std::atomic<int> g_times{0};
struct {
    VkRenderPass motion = VK_NULL_HANDLE, color = VK_NULL_HANDLE;
    VkDescriptorSetLayout things = VK_NULL_HANDLE, pictures = VK_NULL_HANDLE;
    VkPipelineLayout motion_layout = VK_NULL_HANDLE, layout = VK_NULL_HANDLE;
    VkShaderModule motion_vertex = VK_NULL_HANDLE, motion_fragment = VK_NULL_HANDLE, vertex = VK_NULL_HANDLE, fragment = VK_NULL_HANDLE;
    VkPipeline step = VK_NULL_HANDLE;
    VkSampler exact = VK_NULL_HANDLE;
    std::map<uint32_t, VkPipeline> draws;  // by cull, depth and slot
} g_gpu;
struct {
    VkExtent2D size{}, small{};
    uint32_t cell = 1;
    Target scenes[2], objects[2], motion, made[2][kMostTimes - 1];
    Image depth;
    Screen screens[2][kMostTimes - 1];
    int now = 0;
} g_pictures;
gx::Moves g_moves;
std::vector<Drawn> g_drawn;
VkDescriptorSet g_things[2]{};
VkBuffer g_indices = VK_NULL_HANDLE;
VkDeviceSize g_indices_at = 0;
bool g_ready = false, g_covered = false;
uint64_t g_commands = 0;
struct {
    uint64_t pictures = 0, made = 0, repeated[5] = {}, things = 0, found = 0, jumped = 0, own = 0, own_found = 0, several = 0, draws = 0;
    int64_t cpu_ns = 0;
} g_counts;

// ---- what it costs the graphics chip
constexpr uint32_t kSlots = 3, kSpans = 2 + 2 * (kMostTimes - 1);
struct Watch {
    int times = 0;
    float area = 1;
    uint32_t spans = 0;
    bool sized[kSpans];
} g_watches[kSlots];
VkQueryPool g_clock = VK_NULL_HANDLE;
uint32_t g_watch = 0;
std::atomic<float> g_fixed_ms{0}, g_sized_ms{0};

void read(const Watch& w, uint32_t slot) {
    uint64_t t[2 * kSpans];
    if (!w.spans || w.times != g_times || vkGetQueryPoolResults(R.device, g_clock, 2 * kSpans * slot, 2 * w.spans, sizeof t, t, sizeof t[0], VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) return;
    float fixed = 0, sized = 0;
    for (uint32_t i = 0; i < w.spans; ++i) (w.sized[i] ? sized : fixed) += float(double(std::max(t[2 * i + 1], t[2 * i]) - t[2 * i]) * R.props.limits.timestampPeriod * 1e-6);
    const float usual = g_fixed_ms + g_sized_ms * w.area;
    // a still scene costs next to nothing: stays near the moving ones
    const float share = usual <= 0 ? 1.0f : fixed + sized > usual ? 0.1f : 0.002f;
    g_fixed_ms = g_fixed_ms + (fixed - g_fixed_ms) * share;
    g_sized_ms = g_sized_ms + (sized / w.area - g_sized_ms) * share;
}
void watch(float lines) {  // a picture begins, outside of a pass
    if (!gpu_timestamps()) return;
    if (!g_clock) {
        VkQueryPoolCreateInfo i{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        i.queryType = VK_QUERY_TYPE_TIMESTAMP, i.queryCount = 2 * kSpans * kSlots;
        VK_CHECK(vkCreateQueryPool(R.device, &i, nullptr, &g_clock));
    }
    g_watch = (g_watch + 1) % kSlots;
    read(g_watches[g_watch], g_watch);
    g_watches[g_watch] = {g_times, lines * lines / (480 * 480), 0, {}};
    vkCmdResetQueryPool(command_buffer(), g_clock, 2 * kSpans * g_watch, 2 * kSpans);
}

bool create() {
    if (g_gpu.step) return true;
    static bool failed = false;
    if (failed) return false;
    failed = true;
    g_gpu.motion_vertex = create_module(kMotionVertex, sizeof kMotionVertex), g_gpu.motion_fragment = create_module(kMotionFragment, sizeof kMotionFragment);
    g_gpu.vertex = create_module(kBetweenVertex, sizeof kBetweenVertex), g_gpu.fragment = create_module(kBetweenFragment, sizeof kBetweenFragment);
    if (!g_gpu.motion_vertex || !g_gpu.motion_fragment || !g_gpu.vertex || !g_gpu.fragment) return false;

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
    constexpr VkPipelineStageFlags writes = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr VkAccessFlags written = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkSubpassDependency around[2] = {
        {VK_SUBPASS_EXTERNAL, 0, writes | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, writes, written, written | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, 0},
        {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0}};
    VkRenderPassCreateInfo i{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    i.attachmentCount = 2, i.pAttachments = a, i.subpassCount = 1, i.pSubpasses = &sub, i.dependencyCount = 2, i.pDependencies = around;
    VK_CHECK(vkCreateRenderPass(R.device, &i, nullptr, &g_gpu.motion));
    a[0].format = kColor, a[0].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    i.attachmentCount = 1, sub.pDepthStencilAttachment = nullptr;
    VK_CHECK(vkCreateRenderPass(R.device, &i, nullptr, &g_gpu.color));

    VkDescriptorSetLayoutBinding b[4]{};
    for (uint32_t n = 0; n < 4; ++n) b[n] = {n, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo l{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    l.bindingCount = 4, l.pBindings = b;
    VK_CHECK(vkCreateDescriptorSetLayout(R.device, &l, nullptr, &g_gpu.pictures));
    for (uint32_t n = 0; n < 2; ++n) b[n] = {n, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    l.bindingCount = 2;
    VK_CHECK(vkCreateDescriptorSetLayout(R.device, &l, nullptr, &g_gpu.things));
    const VkPushConstantRange step{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Step)};
    VkPipelineLayoutCreateInfo p{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    p.setLayoutCount = 1, p.pSetLayouts = &g_gpu.pictures, p.pushConstantRangeCount = 1, p.pPushConstantRanges = &step;
    VK_CHECK(vkCreatePipelineLayout(R.device, &p, nullptr, &g_gpu.layout));

    VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    s.addressModeU = s.addressModeV = s.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(R.device, &s, nullptr, &g_gpu.exact));
    FixedState made{g_gpu.vertex, g_gpu.fragment, g_gpu.layout, g_gpu.color};
    made.blend.colorWriteMask = 15;
    g_gpu.step = make_pipeline(made);
    failed = !g_gpu.step;
    if (failed) LOG("[between] the driver does not take the shaders");
    return !failed;
}

VkPipeline pipeline_for(const gx::Pipeline& p, int slot, VkDescriptorSetLayout textures) {
    if (!g_gpu.motion_layout) {
        const VkDescriptorSetLayout sets[3] = {g_gpu.things, textures, g_gpu.pictures};
        const VkPushConstantRange draw{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(MotionDraw)};
        VkPipelineLayoutCreateInfo i{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        i.setLayoutCount = 3, i.pSetLayouts = sets, i.pushConstantRangeCount = 1, i.pPushConstantRanges = &draw;
        VK_CHECK(vkCreatePipelineLayout(R.device, &i, nullptr, &g_gpu.motion_layout));
    }
    const auto [at, fresh] = g_gpu.draws.try_emplace(uint32_t(p.depth) | uint32_t(p.cull) << 8 | uint32_t(slot + 1) << 16, VK_NULL_HANDLE);
    if (!fresh) return at->second;
    const rec::CullAndDepth c = GxPipelines::cull_and_depth(p);
    FixedState s{g_gpu.motion_vertex, g_gpu.motion_fragment, g_gpu.motion_layout, g_gpu.motion};
    s.cull = c.cull;
    s.depth.depthTestEnable = c.test, s.depth.depthWriteEnable = c.write, s.depth.depthCompareOp = c.compare;
    s.blend.colorWriteMask = 15;
    const VkSpecializationMapEntry entry{0, 0, sizeof slot};
    const VkSpecializationInfo constants{1, &entry, sizeof slot, &slot};
    return at->second = make_pipeline(s, &constants);
}

void drop(Target& t) {
    if (t.frame) on_complete([f = t.frame] { vkDestroyFramebuffer(R.device, f, nullptr); });
    if (t.image.image) retire_image(t.image);
    t = {};
}
void drop_pictures() {
    for (Target* t : {&g_pictures.scenes[0], &g_pictures.scenes[1], &g_pictures.objects[0], &g_pictures.objects[1], &g_pictures.motion}) drop(*t);
    for (auto& place : g_pictures.made)
        for (Target& t : place) drop(t);
    if (g_pictures.depth.image) retire_image(g_pictures.depth);
    g_pictures.depth = {};
    g_pictures.size = {};
}

void make_target(Target& t, VkFormat format, VkExtent2D size, VkImageUsageFlags more = 0) {
    if (t.image.image) return;
    if (!create_image(t.image, VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, format, size.width, size.height, 1, 1, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | more, false, false, false))
        fatal("no memory for a picture of %ux%u", size.width, size.height);
}
void frame_for(Target& t, VkRenderPass pass, Image* depth = nullptr) {
    if (t.frame) return;
    const VkImageView views[2] = {attachment_view(t.image, 0), depth ? attachment_view(*depth, 0) : VK_NULL_HANDLE};
    VkFramebufferCreateInfo i{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    i.renderPass = pass, i.attachmentCount = depth ? 2 : 1, i.pAttachments = views, i.width = t.image.width, i.height = t.image.height, i.layers = 1;
    VK_CHECK(vkCreateFramebuffer(R.device, &i, nullptr, &t.frame));
}
void read_from_now_on(Image& i) { i.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, i.use = Use::SAMPLED, i.writtenAs = Use::COLOR, i.readStages = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT; }

void begin(const Target& t, VkRenderPass pass, bool depth) {
    end_pass();
    const VkClearValue clear[2]{};
    VkRenderPassBeginInfo i{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    i.renderPass = pass, i.framebuffer = t.frame, i.renderArea = {{0, 0}, {t.image.width, t.image.height}};
    i.clearValueCount = depth ? 2 : 0, i.pClearValues = clear;
    vkCmdBeginRenderPass(command_buffer(), &i, VK_SUBPASS_CONTENTS_INLINE);
    R.pass = pass;
    prof_pass_begin(t.image.width, t.image.height, &t.image.format, 1, depth ? depth_picture().format : VK_FORMAT_UNDEFINED, 0);
    const VkViewport all{0, 0, float(t.image.width), float(t.image.height), 0, 1};
    vkCmdSetViewport(command_buffer(), 0, 1, &all);
    vkCmdSetScissor(command_buffer(), 0, 1, &i.renderArea);
}

VkDescriptorSet pictures(std::initializer_list<std::pair<Image*, VkSampler>> all) {
    const VkDescriptorSet set = alloc_descriptor_set(g_gpu.pictures);
    VkDescriptorImageInfo images[4];
    VkWriteDescriptorSet w[4];
    uint32_t n = 0;
    for (const auto& [image, sampler] : all) {
        prepare(*image, Use::SAMPLED);
        images[n] = {sampler, whole_view(*image), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        w[n] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, n, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &images[n], nullptr, nullptr};
        ++n;
    }
    vkUpdateDescriptorSets(R.device, n, w, 0, nullptr);
    return set;
}

void draw_motion(Target& to, float time) {
    Image &before = g_pictures.objects[g_pictures.now ^ 1].image, &now = time < 1 ? g_pictures.objects[g_pictures.now].image : before;
    const VkDescriptorSet objects = pictures({{&now, g_gpu.exact}, {&before, g_gpu.exact}});
    const ProfName name("movement");
    const Work work(false);
    begin(to, g_gpu.motion, true);
    const VkCommandBuffer cmd = command_buffer();
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_gpu.motion_layout, 2, 1, &objects, 0, nullptr);
    vkCmdBindIndexBuffer(cmd, g_indices, g_indices_at, VK_INDEX_TYPE_UINT32);
    VkPipeline bound = VK_NULL_HANDLE;
    VkDescriptorSet textures = VK_NULL_HANDLE;
    int own = -1;
    VkRect2D scissor{{-1, 0}, {}};
    for (Drawn& d : g_drawn) {
        if (d.pipeline != bound) vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bound = d.pipeline);
        if (int(d.own_vertices) != own) vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_gpu.motion_layout, 0, 1, &g_things[own = d.own_vertices], 0, nullptr);
        if (d.textures != textures) vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_gpu.motion_layout, 1, 1, &(textures = d.textures), 0, nullptr);
        if (std::memcmp(&scissor, &d.scissor, sizeof scissor)) vkCmdSetScissor(cmd, 0, 1, &(scissor = d.scissor));
        d.draw.time = time;
        vkCmdPushConstants(cmd, g_gpu.motion_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof d.draw, &d.draw);
        vkCmdDrawIndexed(cmd, d.index_count, 1, d.first_index, 0, 0);
    }
    end_pass();
    read_from_now_on(to.image);
}

}  // namespace

void set(int times) {
    const int now = times >= 2 && times <= kMostTimes ? times : 0;
    if (g_times.exchange(now) != now) g_fixed_ms = g_sized_ms = 0;
}
int times() { return g_times; }
bool on() { return g_times > 0; }
gx::Moves& moves() { return g_moves; }

Cost cost() { return {g_fixed_ms, g_sized_ms}; }
Work::Work(bool sized) : span(-1) {
    Watch& w = g_watches[g_watch];
    if (!g_clock || w.spans == kSpans) return;
    end_pass();
    w.sized[span = int(w.spans++)] = sized;
    vkCmdWriteTimestamp(command_buffer(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_clock, 2 * (kSpans * g_watch + uint32_t(span)));
}
Work::~Work() {
    if (span >= 0) vkCmdWriteTimestamp(command_buffer(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_clock, 2 * (kSpans * g_watch + uint32_t(span)) + 1);
}

Image& scene(VkExtent2D size, float lines) {
    watch(lines);
    if (size.width != g_pictures.size.width || size.height != g_pictures.size.height) {
        forget();
        drop_pictures();
        g_pictures.size = size;
        g_pictures.cell = std::max(2u, (size.height + kLines - 1) / kLines);
        g_pictures.small = {(size.width + g_pictures.cell - 1) / g_pictures.cell, (size.height + g_pictures.cell - 1) / g_pictures.cell};
    }
    g_pictures.now ^= 1;
    Target& t = g_pictures.scenes[g_pictures.now];
    make_target(t, kColor, size, VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    return t.image;
}
VkFramebuffer scene_frame(VkRenderPass pass) {
    Target& t = g_pictures.scenes[g_pictures.now];
    frame_for(t, pass);
    return t.frame;
}

void forget() { g_moves.forget(), g_ready = false; }

void take(const Scene& s, gx::Moves::Way way, bool covered) {
    g_ready = false;
    ++g_counts.pictures;
    if (!create()) return;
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
        const VkPipeline pipeline = scissor.extent.width && scissor.extent.height ? pipeline_for(p, d.slot, s.texture_layout) : VK_NULL_HANDLE;
        if (!pipeline) continue;
        g_drawn.push_back({{{float(g_pictures.size.width), float(g_pictures.size.height)}, 1, float(cell), d.first_thing, gx::layout_words(p.layout), gx::layout_offset(p.layout, gx::part::kPosition), d.coord, d.least,
                            d.channel, uint32_t(d.wraps_x) | uint32_t(d.wraps_y) << 1, d.from_position, d.slides}, pipeline, s.textures[call.textures], small(scissor), call.first_index, call.index_count, call.vertices_in_frame});
    }
    const gx::Moves::Counts& c = g_moves.counts;
    g_counts.things += c.things, g_counts.found += c.found, g_counts.jumped += c.jumped, g_counts.own += c.own_vertices, g_counts.own_found += c.own_found, g_counts.several += c.several_matrices, g_counts.draws += g_drawn.size();
    if (g_drawn.empty()) return forget();
    const auto buffer = [](const auto& v) { return upload(v.data(), std::max<VkDeviceSize>(v.size() * sizeof v[0], 4)); };
    const Upload things = buffer(g_moves.things), own = g_moves.vertices.empty() ? things : buffer(g_moves.vertices);
    const VkDescriptorBufferInfo objects{things.buf, things.offset, g_moves.things.size() * sizeof g_moves.things[0]};
    const VkDescriptorBufferInfo vertices[2] = {{s.vertices, 0, VK_WHOLE_SIZE}, {own.buf, own.offset, std::max<VkDeviceSize>(g_moves.vertices.size() * 4, 4)}};
    for (int n = 0; n < 2; ++n) {
        g_things[n] = alloc_descriptor_set(g_gpu.things);
        VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
        for (uint32_t k = 0; k < 2; ++k) w[k].dstSet = g_things[n], w[k].dstBinding = k, w[k].descriptorCount = 1, w[k].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, w[k].pBufferInfo = k ? &vertices[n] : &objects;
        vkUpdateDescriptorSets(R.device, 2, w, 0, nullptr);
    }
    g_indices = s.indices, g_indices_at = s.indices_at;
    g_covered = covered;

    if (!g_pictures.depth.image && !create_image(g_pictures.depth, VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, depth_picture().format, g_pictures.small.width, g_pictures.small.height, 1, 1, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, false, true, depth_picture().format == VK_FORMAT_D24_UNORM_S8_UINT, false))
        fatal("no memory for a picture of %ux%u", g_pictures.small.width, g_pictures.small.height);
    for (Target* t : {&g_pictures.objects[0], &g_pictures.objects[1], &g_pictures.motion}) make_target(*t, kMotion, g_pictures.small), frame_for(*t, g_gpu.motion, &g_pictures.depth);
    draw_motion(g_pictures.objects[g_pictures.now], 1);
    ++g_counts.repeated[int(way)];
    g_ready = way == gx::Moves::Way::Moves;
    g_commands = R.cmdSerial;
}

bool ready() { return g_ready && R.cmd && g_commands == R.cmdSerial; }

static int64_t clock_ns() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
Timed::Timed() : began(clock_ns()) {}
Timed::~Timed() { g_counts.cpu_ns += clock_ns() - began; }

Screen& make(int place, int n, float time, Screen& whole) {
    const Timed timed;
    draw_motion(g_pictures.motion, time);
    Target& to = g_pictures.made[place][n];
    make_target(to, kColor, g_pictures.size, VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    frame_for(to, g_gpu.color);
    Image &scene = g_pictures.scenes[g_pictures.now].image, &before = g_pictures.scenes[g_pictures.now ^ 1].image;
    const VkDescriptorSet set = pictures({{&g_pictures.motion.image, g_gpu.exact}, {&scene, R.linearClamp}, {&before, R.linearClamp}, {&whole.img, R.linearClamp}});
    const ProfName name("picture in between");
    const Work work(true);
    begin(to, g_gpu.color, false);
    const VkCommandBuffer cmd = command_buffer();
    const Step step{{whole.part.offset.x, whole.part.offset.y}, {int(g_pictures.size.width), int(g_pictures.size.height)}, time, int(g_pictures.cell), g_covered};
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_gpu.step);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_gpu.layout, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, g_gpu.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof step, &step);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    end_pass();
    read_from_now_on(to.image);
    ++g_counts.made;
    Screen& s = g_pictures.screens[place][n];
    s.img = to.image;
    s.part = {{0, 0}, g_pictures.size};
    s.shape = whole.shape, s.srgb = whole.srgb.load();
    return s;
}

void next_frame() {
    if (!on() && g_pictures.size.width) forget(), drop_pictures();
    if (g_counts.pictures < 300) return;
    const double n = double(g_counts.pictures), things = double(std::max<uint64_t>(g_counts.things, 1));
    if (platform::detailed_log())
        LOG("[between] last %.0f pictures: %llu made in between; %llu lead on, %llu first ones, %llu another room, %llu another view, %llu jumps; %.0f objects in %.0f draws, %.2f %% found again, %.3f %% of them jumped; vertices of their own %.1f (%.1f found), several matrices %.1f; processor %.3f ms for each picture of the game",
            n, (unsigned long long)g_counts.made, (unsigned long long)g_counts.repeated[0], (unsigned long long)g_counts.repeated[1], (unsigned long long)g_counts.repeated[2], (unsigned long long)g_counts.repeated[3], (unsigned long long)g_counts.repeated[4],
            things / n, double(g_counts.draws) / n, 100 * double(g_counts.found) / things, 100 * double(g_counts.jumped) / double(std::max<uint64_t>(g_counts.found, 1)), double(g_counts.own) / n, double(g_counts.own_found) / n, double(g_counts.several) / n, double(g_counts.cpu_ns) / n / 1e6);
    g_counts = {};
}

}  // namespace gfx::between
