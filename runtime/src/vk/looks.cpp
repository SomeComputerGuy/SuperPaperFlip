#include "looks.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <utility>

#include "../../third_party/smaa/AreaTex.h"
#include "../../third_party/smaa/SearchTex.h"
#include "runtime.h"
#include "vk_compile_journal.h"

namespace gfx {
namespace looks {
namespace {

const uint32_t kCoverVS[] = {
#include "cover.vert.inc"
};
const uint32_t kEdgeVS[] = {
#include "smaa_edge.vert.inc"
};
const uint32_t kEdgeFS[] = {
#include "smaa_edge.frag.inc"
};
const uint32_t kWeightVS[] = {
#include "smaa_weight.vert.inc"
};
const uint32_t kWeightFS[] = {
#include "smaa_weight.frag.inc"
};
const uint32_t kBlendVS[] = {
#include "smaa_blend.vert.inc"
};
const uint32_t kBlendFS[] = {
#include "smaa_blend.frag.inc"
};
const uint32_t kColoursFS[] = {
#include "colours.frag.inc"
};
const uint32_t kPaperFS[] = {
#include "paper.frag.inc"
};
const uint32_t kEasuFS[] = {
#include "fsr_easu.frag.inc"
};
const uint32_t kRcasFS[] = {
#include "fsr_rcas.frag.inc"
};

enum Step { EDGE, WEIGHT, BLEND, PAPER, COLOURS, EASU, RCAS, STEPS };
struct Code {
    const uint32_t *vs, *fs;
    size_t vsSize, fsSize;
    const char* name;
};
#define CODE(vs, fs, name) {vs, fs, sizeof vs, sizeof fs, name}
constexpr Code kCode[STEPS] = {CODE(kEdgeVS, kEdgeFS, "SMAA edges"), CODE(kWeightVS, kWeightFS, "SMAA weights"), CODE(kBlendVS, kBlendFS, "SMAA"),
                               CODE(kCoverVS, kPaperFS, "paper shadows"), CODE(kCoverVS, kColoursFS, "colours"), CODE(kCoverVS, kEasuFS, "FSR 1"), CODE(kCoverVS, kRcasFS, "FSR 1 sharpening")};

struct Push {
    float size[4] = {}, look[4] = {1, 1, 1, 1}, how[4] = {};
};
constexpr uint32_t kInputs = 3;

struct Target {
    Image img;
    VkImageView view = VK_NULL_HANDLE;
    VkFramebuffer fb = VK_NULL_HANDLE;
    uint64_t frame = 0;
};

struct Made {
    VkRenderPass pass = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
};
std::map<std::pair<int, VkFormat>, Made> g_made;
VkDescriptorSetLayout g_dsl = VK_NULL_HANDLE;
VkPipelineLayout g_layout = VK_NULL_HANDLE;
Target g_edges, g_weights, g_area, g_search, g_large[kPlaces][2];

struct Look {
    const char* name;
    int least, most, usual;
    std::atomic<int> value{usual};
    int now() const { return value.load(std::memory_order_relaxed); }
    bool on() const { return now() != usual; }
};
Look g_smaa{"smaa", 0, 1, 0}, g_paper{"paper_shadows", 0, 2, 0}, g_sharp{"sharpening", 0, 100, 0}, g_saturation{"saturation", 0, 200, 100}, g_brightness{"brightness", 50, 150, 100},
    g_contrast{"contrast", 50, 150, 100}, g_gamma{"gamma", 50, 200, 100}, g_apart{"colours_apart", 0, 3, 0}, g_fsr{"fsr", 0, 1, 0}, g_old_tv{"old_tv", 0, 2, 0};
bool recolours() { return g_sharp.on() || g_saturation.on() || g_brightness.on() || g_contrast.on() || g_gamma.on() || g_apart.on(); }

VkRenderPass make_pass(VkFormat format, bool cleared) {
    VkAttachmentDescription a{0, format, VK_SAMPLE_COUNT_1_BIT, cleared ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE,
                              VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = 1;
    sp.pColorAttachments = &ref;
    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = ci.subpassCount = 1;
    ci.pAttachments = &a;
    ci.pSubpasses = &sp;
    VkRenderPass pass = VK_NULL_HANDLE;
    VK_CHECK(vkCreateRenderPass(R.device, &ci, nullptr, &pass));
    return pass;
}

void make_layout() {
    if (g_layout) return;
    VkDescriptorSetLayoutBinding b[kInputs];
    for (uint32_t i = 0; i < kInputs; i++) b[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    di.bindingCount = kInputs;
    di.pBindings = b;
    VK_CHECK(vkCreateDescriptorSetLayout(R.device, &di, nullptr, &g_dsl));
    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    li.setLayoutCount = 1;
    li.pSetLayouts = &g_dsl;
    li.pushConstantRangeCount = 1;
    li.pPushConstantRanges = &push;
    VK_CHECK(vkCreatePipelineLayout(R.device, &li, nullptr, &g_layout));
}

VkShaderModule make_module(const uint32_t* code, size_t size, uint64_t& id) {
    id = compile_journal::module_id(code, size);
    if (compile_journal::left_out(compile_journal::kModule, id)) return VK_NULL_HANDLE;
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = size;
    ci.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    compile_journal::Scope journal(compile_journal::kModule, id);
    return vkCreateShaderModule(R.device, &ci, nullptr, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

const Made& made(Step step, VkFormat format) {
    const auto [it, fresh] = g_made.try_emplace({step, format});
    Made& m = it->second;
    if (!fresh) return m;
    make_layout();
    m.pass = make_pass(format, step == EDGE);
    const Code& code = kCode[step];
    uint64_t ids[2];
    const VkShaderModule vs = make_module(code.vs, code.vsSize, ids[0]), fs = make_module(code.fs, code.fsSize, ids[1]);
    const uint64_t journalId = compile_journal::pipeline_id(ids, 2);
    if (vs && fs && !compile_journal::left_out(compile_journal::kPipeline, journalId)) {
        VkPipelineShaderStageCreateInfo st[2]{};
        for (int i = 0; i < 2; i++) st[i] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT, i ? fs : vs, "main", nullptr};
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask = 15;
        VkPipelineColorBlendStateCreateInfo bs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        bs.attachmentCount = 1;
        bs.pAttachments = &blend;
        const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        ds.dynamicStateCount = 2;
        ds.pDynamicStates = dyn;
        VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pi.stageCount = 2;
        pi.pStages = st;
        pi.pVertexInputState = &vi;
        pi.pInputAssemblyState = &ia;
        pi.pViewportState = &vp;
        pi.pRasterizationState = &rs;
        pi.pMultisampleState = &ms;
        pi.pColorBlendState = &bs;
        pi.pDynamicState = &ds;
        pi.layout = g_layout;
        pi.renderPass = m.pass;
        compile_journal::Scope journal(compile_journal::kPipeline, journalId);
        if (create_graphics_pipeline(&pi, &m.pipe) != VK_SUCCESS) m.pipe = VK_NULL_HANDLE;
    }
    if (vs) vkDestroyShaderModule(R.device, vs, nullptr);
    if (fs) vkDestroyShaderModule(R.device, fs, nullptr);
    if (!m.pipe) LOG("[looks] %s cannot be used on this graphics chip", code.name);
    return m;
}

void give_back(Target& t) {
    if (!t.img.image) return;
    const Target old = std::exchange(t, Target{});
    on_complete([old] {
        if (old.fb) vkDestroyFramebuffer(R.device, old.fb, nullptr);
        if (old.view) vkDestroyImageView(R.device, old.view, nullptr);
    });
    retire_image(old.img);
}

bool ensure(Target& t, uint32_t w, uint32_t h, VkFormat format, VkRenderPass pass) {
    t.frame = R.frame;
    if (t.img.image && t.img.width == w && t.img.height == h && t.img.format == format) return true;
    give_back(t);
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | (pass ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    if (!create_image(t.img, VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, format, w, h, 1, 1, 1, usage, false, false, false)) return t.img = Image{}, false;
    t.frame = R.frame;
    t.view = make_view(t.img, VK_IMAGE_VIEW_TYPE_2D, 0, 1, {}, VK_IMAGE_ASPECT_COLOR_BIT);
    if (!pass) return true;
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = pass;
    fi.attachmentCount = 1;
    fi.pAttachments = &t.view;
    fi.width = w;
    fi.height = h;
    fi.layers = 1;
    VK_CHECK(vkCreateFramebuffer(R.device, &fi, nullptr, &t.fb));
    return true;
}

bool table(Target& t, const unsigned char* bytes, size_t size, uint32_t w, uint32_t h, VkFormat format) {
    if (t.img.image) return true;
    if (!ensure(t, w, h, format, VK_NULL_HANDLE)) return false;
    const Upload u = upload(bytes, size);
    prepare(t.img, Use::COPY_DST);
    VkBufferImageCopy c{};
    c.bufferOffset = u.offset;
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(command_buffer(), u.buf, t.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    return true;
}

// every image in `in` is ready to be sampled and `to` ready to be drawn into
void run(Step step, const Made& m, VkFramebuffer fb, uint32_t w, uint32_t h, std::initializer_list<VkImageView> in, const Push& push) {
    const ProfName name(kCode[step].name);
    end_pass();
    VkCommandBuffer cmd = command_buffer();
    const VkClearValue clear{};
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = m.pass;
    bi.framebuffer = fb;
    bi.renderArea = {{0, 0}, {w, h}};
    bi.clearValueCount = 1;
    bi.pClearValues = &clear;
    const VkDescriptorSet set = alloc_descriptor_set(g_dsl);
    VkDescriptorImageInfo ii[kInputs];
    VkWriteDescriptorSet wr[kInputs]{};
    for (uint32_t i = 0; i < kInputs; i++) {
        ii[i] = {R.linearClamp, in.begin()[i < in.size() ? i : 0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        wr[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, i, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii[i], nullptr, nullptr};
    }
    vkUpdateDescriptorSets(R.device, kInputs, wr, 0, nullptr);
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport vp{0, 0, (float)w, (float)h, 0, 1};
    const VkRect2D all{{0, 0}, {w, h}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &all);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_layout, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, g_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);
}

// `to` gets the picture anew: a framebuffer for this pass only
void over(Step step, const Made& m, Image& to, std::initializer_list<VkImageView> in, const Push& push) {
    prepare(to, Use::COLOR);
    const VkImageView view = attachment_view(to, 0);
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = m.pass;
    fi.attachmentCount = 1;
    fi.pAttachments = &view;
    fi.width = to.width, fi.height = to.height, fi.layers = 1;
    VkFramebuffer fb = VK_NULL_HANDLE;
    VK_CHECK(vkCreateFramebuffer(R.device, &fi, nullptr, &fb));
    run(step, m, fb, to.width, to.height, in, push);
    on_complete([fb] { vkDestroyFramebuffer(R.device, fb, nullptr); });
}

Push sized(uint32_t w, uint32_t h) {
    Push p;
    p.size[0] = 1.0f / (float)w, p.size[1] = 1.0f / (float)h, p.size[2] = (float)w, p.size[3] = (float)h;
    return p;
}

bool smooth(Image& from, Image& to) {
    const uint32_t w = from.width, h = from.height;
    const Made &edge = made(EDGE, VK_FORMAT_R8G8_UNORM), &weight = made(WEIGHT, VK_FORMAT_R8G8B8A8_UNORM), &blend = made(BLEND, to.format);
    if (!edge.pipe || !weight.pipe || !blend.pipe || !table(g_area, areaTexBytes, sizeof areaTexBytes, AREATEX_WIDTH, AREATEX_HEIGHT, VK_FORMAT_R8G8_UNORM) ||
        !table(g_search, searchTexBytes, sizeof searchTexBytes, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, VK_FORMAT_R8_UNORM) || !ensure(g_edges, w, h, VK_FORMAT_R8G8_UNORM, edge.pass) ||
        !ensure(g_weights, w, h, VK_FORMAT_R8G8B8A8_UNORM, weight.pass))
        return false;
    const Push push = sized(w, h);
    for (Image* i : {&from, &g_area.img, &g_search.img}) prepare(*i, Use::SAMPLED);
    prepare(g_edges.img, Use::COLOR);
    run(EDGE, edge, g_edges.fb, w, h, {whole_view(from)}, push);
    prepare(g_edges.img, Use::SAMPLED);
    prepare(g_weights.img, Use::COLOR);
    run(WEIGHT, weight, g_weights.fb, w, h, {g_edges.view, g_area.view, g_search.view}, push);
    prepare(g_weights.img, Use::SAMPLED);
    over(BLEND, blend, to, {whole_view(from), g_weights.view}, push);
    return true;
}

bool paper(Image& from, Image& depth, const Distance& distance, Image& to) {
    const Made& m = made(PAPER, to.format);
    if (!distance || !m.pipe) return false;
    Push push = sized(from.width, from.height);
    push.look[0] = distance.a, push.look[1] = distance.b, push.look[2] = distance.steps, push.look[3] = g_paper.now() > 1 ? 0.6f : 0.35f;
    push.how[0] = (float)from.height / 88, push.how[1] = (float)from.height / 132, push.how[2] = distance.flat;
    prepare(from, Use::SAMPLED);
    prepare_read(depth, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    over(PAPER, m, to, {whole_view(from), whole_view(depth)}, push);
    return true;
}

bool colour(Image& from, Image& to) {
    const Made& m = made(COLOURS, to.format);
    if (!m.pipe) return false;
    Push push = sized(from.width, from.height);
    push.look[0] = (float)g_saturation.now() / 100, push.look[1] = (float)g_brightness.now() / 100, push.look[2] = (float)g_contrast.now() / 100, push.look[3] = 100 / (float)g_gamma.now();
    push.how[0] = (float)g_sharp.now() / 100, push.how[1] = (float)g_apart.now();
    prepare(from, Use::SAMPLED);
    over(COLOURS, m, to, {whole_view(from)}, push);
    return true;
}

}  // namespace

constexpr std::array<Look*, 10> kAll = {&g_smaa, &g_paper, &g_sharp, &g_saturation, &g_brightness, &g_contrast, &g_gamma, &g_apart, &g_fsr, &g_old_tv};

std::array<int, 10> chosen() {
    std::array<int, 10> values;
    for (size_t i = 0; i < kAll.size(); i++) values[i] = kAll[i]->now();
    return values;
}

bool set(const std::string& name, int value) {
    for (Look* l : kAll) {
        if (name != l->name) continue;
        value = std::clamp(value, l->least, l->most);
        if (l->value.exchange(value) != value) LOG("[gfx] %s %d", l->name, value);
        return true;
    }
    return false;
}

bool over_scene() { return g_smaa.on() || g_paper.on() || recolours(); }
float television() { return g_old_tv.now() == 1 ? 0.5f : (float)g_old_tv.now() / 2; }
bool enlarges() { return g_fsr.on(); }

bool scene(Image& picture, Image& other, Image& depth, const Distance& distance) {
    bool changed = false;
    const auto then = [&](bool done) { if (done) std::swap(picture, other), changed = !changed; };
    if (g_paper.on()) then(paper(picture, depth, distance, other));
    if (g_smaa.on()) then(smooth(picture, other));
    if (recolours()) then(colour(picture, other));
    return changed;
}

Enlarged enlarge(Image& from, const VkRect2D& part, uint32_t width, uint32_t height, int place) {
    const Made &easu = made(EASU, VK_FORMAT_R8G8B8A8_UNORM), &rcas = made(RCAS, VK_FORMAT_R8G8B8A8_UNORM);
    Target &first = g_large[std::min(place, kPlaces - kBetweenPlaces)][0], &last = g_large[place][1];
    if (!easu.pipe || !rcas.pipe || !ensure(first, width, height, VK_FORMAT_R8G8B8A8_UNORM, easu.pass) || !ensure(last, width, height, VK_FORMAT_R8G8B8A8_UNORM, rcas.pass)) return {};
    Push push;
    push.size[0] = (float)part.extent.width, push.size[1] = (float)part.extent.height, push.size[2] = (float)width, push.size[3] = (float)height;
    push.look[0] = (float)part.offset.x, push.look[1] = (float)part.offset.y;
    prepare(from, Use::SAMPLED);
    prepare(first.img, Use::COLOR);
    run(EASU, easu, first.fb, width, height, {whole_view(from)}, push);
    prepare(first.img, Use::SAMPLED);
    prepare(last.img, Use::COLOR);
    run(RCAS, rcas, last.fb, width, height, {first.view}, push);
    prepare(last.img, Use::SAMPLED);
    return {&last.img, last.view};
}

void next_frame() {
    constexpr uint64_t kUnused = 120;
    const auto look = [](Target& t) {
        if (t.img.image && R.frame - t.frame > kUnused) give_back(t);
    };
    for (Target* t : {&g_edges, &g_weights}) look(*t);
    for (auto& place : g_large)
        for (Target& t : place) look(t);
}

}  // namespace looks
}  // namespace gfx
