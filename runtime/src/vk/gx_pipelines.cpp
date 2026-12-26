// SPDX-License-Identifier: MPL-2.0
#include "gx_pipelines.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <type_traits>

#include "gx/hash.h"
#include "platform.h"
#include "runtime.h"
#include "vk_compile_journal.h"
#include "vk_window.h"

namespace gfx {
namespace {

// runtime/shaders, compiled to SPIR-V at build time
const uint32_t kVertex[] = {
#include "gx.vert.inc"
};
const uint32_t kVertexSmall[] = {
#include "gx_fast_small.vert.inc"
};
const uint32_t kVertexLarge[] = {
#include "gx_fast.vert.inc"
};
const uint32_t kGeneral[] = {
#include "gx.frag.inc"
};
const uint32_t kGeneralEarly[] = {
#include "gx_early.frag.inc"
};
const uint32_t kGeneralDepth[] = {
#include "gx_depth.frag.inc"
};
const uint32_t kSmallAll[] = {
#include "gx_fast_all.frag.inc"
};
const uint32_t kSmall[] = {
#include "gx_fast_small.frag.inc"
};
const uint32_t kSmallEarly[] = {
#include "gx_fast_small_early.frag.inc"
};
const uint32_t kStub[] = {
#include "gx_stub.frag.inc"
};
const uint32_t kLarge[] = {
#include "gx_fast.frag.inc"
};
const uint32_t kLargeEarly[] = {
#include "gx_fast_early.frag.inc"
};
const uint32_t kLargeDepth[] = {
#include "gx_fast_depth.frag.inc"
};

using gx::Pipeline;
constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }

static_assert(std::has_unique_object_representations_v<GxPipelines::Key>);
static_assert(GxPipelines::kWords == 87);  // k0 to k86 in gx_state.glsl

enum ShaderKind : uint32_t { kPlain, kEarly, kDepth };
uint32_t shader_kind(const Pipeline& p) {
    // a frozen depth has to be written, so the test cannot come first
    return p.flags & Pipeline::kFlatDepth ? kDepth : bits(p.pixel_format, 6, 1) ? kEarly : p.depth_texture >> 2 ? kDepth : kPlain;
}
bool has_alpha(const Pipeline& p) { return bits(p.pixel_format, 0, 3) == 1; }

double milliseconds_since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }

// ---- the list of states
constexpr char kMagic[8] = {'S', 'P', 'F', 'G', 'X', 'P', '0', '1'};  // another number when the meaning of a word changes
constexpr size_t kMostStates = 4096;
struct ListHead {
    char magic[8];
    uint32_t words, count;
    uint64_t hash;
};

std::string list_path() { return (config::cache_dir.empty() ? "." : config::cache_dir) + "/gx-pipelines.bin"; }
bool lists_on() {
    const char* e = getenv("SUPERPAPERFLIP_SHADER_CACHE");
    return !(e && !strcmp(e, "0"));
}
bool sane(const GxPipelines::Key& k) {
    const Pipeline& p = k.state;
    return p.stages >= 1 && p.stages <= 16 && p.coords <= 8 && p.colors <= 2 && p.indirect_stages <= 4 && uint32_t(p.topology) <= 2 && p.cull <= 3 && k.textures < 0x10000 && k.options <= 1;
}

// what the driver says about the program that it made: instructions, registers, memory for what does not fit in them
void log_statistics(VkPipeline pipeline, const char* what) {
    const VkPipelineInfoKHR whole{VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR, nullptr, pipeline};
    uint32_t n = 0;
    vkGetPipelineExecutablePropertiesKHR(R.device, &whole, &n, nullptr);
    std::vector<VkPipelineExecutablePropertiesKHR> parts(n, {VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_PROPERTIES_KHR});
    vkGetPipelineExecutablePropertiesKHR(R.device, &whole, &n, parts.data());
    for (uint32_t i = 0; i < n; ++i) {
        const VkPipelineExecutableInfoKHR part{VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR, nullptr, pipeline, i};
        uint32_t count = 0;
        vkGetPipelineExecutableStatisticsKHR(R.device, &part, &count, nullptr);
        std::vector<VkPipelineExecutableStatisticKHR> values(count, {VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR});
        vkGetPipelineExecutableStatisticsKHR(R.device, &part, &count, values.data());
        std::string line;
        for (const VkPipelineExecutableStatisticKHR& v : values) {
            char text[64] = "";
            switch (v.format) {
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_BOOL32_KHR: std::snprintf(text, sizeof text, "%s", v.value.b32 ? "yes" : "no"); break;
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_INT64_KHR: std::snprintf(text, sizeof text, "%lld", (long long)v.value.i64); break;
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_UINT64_KHR: std::snprintf(text, sizeof text, "%llu", (unsigned long long)v.value.u64); break;
            default: std::snprintf(text, sizeof text, "%g", v.value.f64);
            }
            line += std::string(line.empty() ? "" : ", ") + v.name + " " + text;
        }
        LOG("[gx] %s pipeline, %s: %s", what, parts[i].name, line.c_str());
    }
}

}  // namespace

VkPipeline make_pipeline(const FixedState& s, const VkSpecializationInfo* constants) {
    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = s.vertex;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = s.fragment;
    stages[0].pName = stages[1].pName = "main";
    stages[0].pSpecializationInfo = stages[1].pSpecializationInfo = constants;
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
    VkPipeline p = VK_NULL_HANDLE;
    if (R.pipelineStatistics) i.flags = VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR;
    if (create_graphics_pipeline(&i, &p) != VK_SUCCESS) return VK_NULL_HANDLE;
    if (R.pipelineStatistics) log_statistics(p, constants ? "fast" : "general or copy");
    return p;
}

GxPipelines::GxPipelines(VkPipelineLayout layout, VkRenderPass pass) : layout_(layout), pass_(pass) {
    auto module = [](const auto& words) {
        const VkShaderModule m = create_module(words, sizeof words);
        if (!m) fatal("the driver does not take the shaders of the graphics chip");
        return m;
    };
    vertex_[0] = module(kVertex);
    vertex_[1] = module(kVertexSmall);
    vertex_[2] = module(kVertexLarge);
    general_[kPlain] = module(kGeneral);
    general_[kEarly] = module(kGeneralEarly);
    general_[kDepth] = module(kGeneralDepth);
    small_[0] = module(kSmallAll);
    small_[1] = module(kSmall);
    small_[2] = module(kSmallEarly);
    small_[3] = module(kStub);
    large_[kPlain] = module(kLarge);
    large_[kEarly] = module(kLargeEarly);
    large_[kDepth] = module(kLargeDepth);
    if (lists_on()) read_list();
    queue_usual();
    const unsigned n = std::clamp(std::thread::hardware_concurrency() / 4, 1u, 3u);
    for (unsigned i = 0; i < n; ++i) threads_.emplace_back([this] { work(); });
}

GxPipelines::~GxPipelines() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    for (std::thread& t : threads_) t.join();
    for (auto& [hash, f] : fast_) vkDestroyPipeline(R.device, f->built, nullptr);
    for (auto& [key, g] : generals_) vkDestroyPipeline(R.device, g->pipeline, nullptr);
    auto drop = [](const auto&... modules) { (std::for_each(std::begin(modules), std::end(modules), [](VkShaderModule m) { vkDestroyShaderModule(R.device, m, nullptr); }), ...); };
    drop(vertex_, general_, small_, large_);
}

// ---------------------------------------------------------------- building

uint64_t GxPipelines::general_key(const Pipeline& p) {
    // everything that fixed_state() looks at; not dithering, which the shader does
    return (p.blend & ~4u) | uint64_t(p.depth) << 16 | uint64_t(p.cull) << 24 | uint64_t(shader_kind(p)) << 28 | uint64_t(has_alpha(p)) << 32 | uint64_t(p.flags & Pipeline::kDestinationAlpha ? 1 : 0) << 33;
}

FixedState GxPipelines::fixed_state(const Pipeline& p) const {
    const bool alpha = has_alpha(p), own_alpha = p.flags & Pipeline::kDestinationAlpha;
    const bool two_alphas = own_alpha && R.features.dualSrcBlend;  // one to blend with, one to write
    FixedState s{vertex_[0], general_[shader_kind(p)], layout_, pass_};
    s.cull = p.cull == 1 ? VK_CULL_MODE_BACK_BIT : p.cull == 2 ? VK_CULL_MODE_FRONT_BIT : p.cull == 3 ? VK_CULL_MODE_FRONT_AND_BACK : VK_CULL_MODE_NONE;
    s.depth.depthTestEnable = p.depth & 1;
    s.depth.depthWriteEnable = p.depth >> 4 & 1;
    // the same numbers, but depth is turned round (gx.vert): less and greater change places
    const uint32_t how = bits(p.depth, 1, 3);
    s.depth.depthCompareOp = VkCompareOp((how & 2) | (how & 1) << 2 | how >> 2);
    VkPipelineColorBlendAttachmentState& b = s.blend;
    b.colorWriteMask = (p.blend & 8 ? 7 : 0) | (p.blend & 16 && alpha ? 8 : 0);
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
                case 6: return alpha ? VK_BLEND_FACTOR_DST_ALPHA : VK_BLEND_FACTOR_ONE;
                default: return alpha ? VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : VK_BLEND_FACTOR_ZERO;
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
    return s;
}

VkPipeline GxPipelines::build_general(const Pipeline& p) const { return make_pipeline(fixed_state(p)); }

VkPipeline GxPipelines::build_fast(const Key& key) const {
    const Pipeline& p = key.state;
    bool moves = p.indirect_stages != 0;
    for (uint32_t i : p.indirect) moves |= i != 0;
    const uint32_t kind = shader_kind(p);
    FixedState s = fixed_state(p);
    if (p.stages <= 4 && p.coords <= 2 && !moves && kind != kDepth && !(p.flags & Pipeline::kDestinationAlpha)) {
        s.vertex = vertex_[1];
        s.fragment = small_[p.alpha_test == 0x3F ? 0 : kind == kEarly ? 2 : 1];
    } else {
        s.vertex = vertex_[2];
        s.fragment = large_[kind];
    }
    if (key.options & Key::kStub) {
        s.vertex = vertex_[1];
        s.fragment = small_[3];
    }
    std::array<VkSpecializationMapEntry, kWords> entries;
    for (uint32_t i = 0; i < kWords; ++i) entries[i] = {i, i * 4, 4};
    const VkSpecializationInfo constants{kWords, entries.data(), sizeof key, &key};
    // if the driver dies of it, the next start leaves it out
    const uint64_t id = gx::hash64(&key, sizeof key);
    if (compile_journal::left_out(compile_journal::kPipeline, id)) return VK_NULL_HANDLE;
    compile_journal::Scope journal(compile_journal::kPipeline, id);
    return make_pipeline(s, &constants);
}

void GxPipelines::work() {
    platform::LowPriority low;
    std::unique_lock lock(mutex_);
    for (;;) {
        wake_.wait(lock, [&] { return stop_ || !queue_.empty() || !general_queue_.empty() || list_changed_ || (caches_changed_ && !building_); });
        if (stop_) return;
        const auto start = std::chrono::steady_clock::now();
        const bool idle = queue_.empty() && general_queue_.empty();
        if (list_changed_ && (idle || start - list_written_ > std::chrono::seconds(2))) {  // soon: an app may end at any time
            list_changed_ = false;
            list_written_ = start;
            std::vector<Key> keys;
            for (const auto& [hash, f] : fast_)
                if (keys.size() < kMostStates && !(f->key.options & Key::kStub)) keys.push_back(f->key);
            lock.unlock();
            write_list(std::move(keys));
            lock.lock();
        } else if (!general_queue_.empty()) {
            General& g = *generals_.at(general_queue_.front());
            general_queue_.pop_front();
            ++building_;
            lock.unlock();
            const VkPipeline made = build_general(g.state);
            const double ms = milliseconds_since(start);
            lock.lock();
            g.pipeline = made;
            g.done = caches_changed_ = true;
            ++counts_.general;
            counts_.general_ms += ms;
            --building_;
            built_.notify_all();
        } else if (!queue_.empty()) {
            Fast& f = *queue_.front();
            queue_.pop_front();
            ++building_;
            lock.unlock();
            const VkPipeline made = build_fast(f.key);
            const double ms = milliseconds_since(start);
            lock.lock();
            f.built = made;
            f.done = caches_changed_ = true;
            fresh_.push_back(&f);
            ++counts_.fast;
            counts_.fast_ms += ms;
            counts_.slowest_ms = std::max(counts_.slowest_ms, ms);
            --building_;
            built_.notify_all();
        } else {
            caches_changed_ = false;
            lock.unlock();
            save_caches();
            lock.lock();
        }
    }
}

void GxPipelines::wait_until_general_ready() {
    std::unique_lock lock(mutex_);
    built_.wait(lock, [&] { return std::all_of(generals_.begin(), generals_.end(), [](const auto& g) { return g.second->done; }); });
}

// ---------------------------------------------------------------- for the draws

void GxPipelines::next_frame() {
    std::lock_guard lock(mutex_);
    for (Fast* f : fresh_) f->pipeline = f->built;
    fresh_.clear();
}

GxPipelines::Counts GxPipelines::counts() {
    std::lock_guard lock(mutex_);
    return counts_;
}

VkPipeline GxPipelines::find(uint32_t number, const Pipeline& state, const gx::TextureSet& textures, bool six_bits, Shaders shaders) {
    if (shaders == Shaders::General) return general(state);
    uint32_t kinds = 0;
    for (unsigned i = 0; i < 8; ++i) {
        if (!(textures.used >> i & 1)) continue;
        const uint32_t mode = textures.slot[i].mode0;
        if (bits(mode, 5, 2) == 0 && bits(mode, 4, 1) == bits(mode, 7, 1)) kinds |= (mode >> 4 & 1 ? 1u : 2u) << 2 * i;
    }
    const uint32_t options = (six_bits ? Key::kSixBits : 0) | (shaders == Shaders::Stub ? Key::kStub : 0);
    if (number >= by_number_.size()) by_number_.resize(number + 1);
    std::vector<Used>& used = by_number_[number];
    auto u = std::find_if(used.begin(), used.end(), [&](const Used& x) { return x.textures == kinds && x.options == options; });
    if (u == used.end()) {
        Key key;
        std::memset(static_cast<void*>(&key), 0, sizeof key);
        key.state = state;
        if (!six_bits) key.state.blend &= ~4;  // dithering
        key.textures = kinds;
        key.options = options;
        used.push_back({kinds, options, &fast(key, true)});
        u = used.end() - 1;
    }
    Fast& f = *u->fast;
    if (shaders != Shaders::Game && !f.pipeline) {
        std::unique_lock lock(mutex_);
        built_.wait(lock, [&] { return f.done; });
        f.pipeline = f.built;
        if (!f.pipeline) fatal("the driver does not take a fast shader");
    }
    if (f.pipeline) return f.pipeline;
    ++counts_.general_draws;
    return general(state);
}

GxPipelines::Fast& GxPipelines::fast(const Key& key, bool now) {
    std::lock_guard lock(mutex_);
    uint64_t hash = gx::hash64(&key, sizeof key);
    for (;; ++hash) {
        std::unique_ptr<Fast>& f = fast_[hash];
        if (f && std::memcmp(&f->key, &key, sizeof key)) continue;
        if (!f) {
            f = std::make_unique<Fast>();
            f->key = key;
            if (now) queue_.push_front(f.get());
            else queue_.push_back(f.get());
            if (now) list_changed_ = lists_on();
        } else if (now && !f->done) {  // before the others in the list
            if (const auto at = std::find(queue_.begin(), queue_.end(), f.get()); at != queue_.end()) {
                queue_.erase(at);
                queue_.push_front(f.get());
            }
        }
        if (now && !f->asked) {
            f->asked = true;
            ++counts_.used;
        }
        wake_.notify_one();
        return *f;
    }
}

VkPipeline GxPipelines::general(const Pipeline& p) {
    const uint64_t key = general_key(p);
    if (const auto ready = general_ready_.find(key); ready != general_ready_.end()) return ready->second;
    std::unique_lock lock(mutex_);
    std::unique_ptr<General>& g = generals_[key];
    General* const place = g ? g.get() : (g = std::make_unique<General>()).get();
    if (!place->done) {
        ++counts_.waits;
        const auto queued = std::find(general_queue_.begin(), general_queue_.end(), key);
        const bool elsewhere = place->state.stages && queued == general_queue_.end();  // a thread is at it
        if (queued != general_queue_.end()) general_queue_.erase(queued);
        if (elsewhere) {
            built_.wait(lock, [&] { return place->done; });
        } else {
            place->state = p;
            lock.unlock();
            const auto start = std::chrono::steady_clock::now();
            const VkPipeline made = build_general(p);
            const double ms = milliseconds_since(start);
            lock.lock();
            place->pipeline = made;
            place->done = true;
            ++counts_.general;
            counts_.general_ms += ms;
        }
    }
    if (!place->pipeline) fatal("the driver does not take the general shader");
    return general_ready_[key] = place->pipeline;
}

// ---------------------------------------------------------------- the list

void GxPipelines::queue_general(const Pipeline& p) {
    std::unique_ptr<General>& g = generals_[general_key(p)];
    if (g) return;
    g = std::make_unique<General>();
    g->state = p;
    general_queue_.push_back(general_key(p));
}

// The fixed states that a game may ask for first: usual ways to blend with every usual depth test and side to leave out,
// so that a general pipeline is there when a new kind of draw comes.
void GxPipelines::queue_usual() {
    auto add = [&](uint16_t blend, uint8_t depth, uint8_t cull, uint8_t format) {
        Pipeline p;
        std::memset(static_cast<void*>(&p), 0, sizeof p);
        p.stages = 1;
        p.blend = blend;
        p.depth = depth;
        p.cull = cull;
        p.pixel_format = format;
        queue_general(p);
    };
    constexpr uint16_t kCopy = 0x08, kCopyWithAlpha = 0x18, kAlpha = 0x4A9, kAlphaWithAlpha = 0x4B9, kAdd = 0x429;
    constexpr uint8_t kTest = 7, kTestAndWrite = 0x17;  // nearer or equal
    for (uint16_t blend : {kCopy, kCopyWithAlpha, kAlpha, kAlphaWithAlpha, kAdd})
        for (uint8_t depth : {uint8_t(0), kTest, kTestAndWrite})
            for (uint8_t cull : {0, 1, 2}) add(blend, depth, cull, 1);
    add(0x10, kTest, 2, 1);         // only the alpha
    add(0x3002, 0x1F, 0, 0x41);     // logic operations: only the depth, and
    add(0x7012, kTest, 1, 1);       // bits of the alpha
    add(0x6E9, kTest, 1, 1);        // a colour times the picture's alpha
}

// The general ones first: a frame that comes before the fast ones are ready needs them.
void GxPipelines::read_list() {
    std::FILE* file = std::fopen(list_path().c_str(), "rb");
    if (!file) return;
    ListHead head{};
    std::vector<Key> keys;
    if (std::fread(&head, sizeof head, 1, file) == 1 && !std::memcmp(head.magic, kMagic, sizeof kMagic) && head.words == kWords && head.count <= kMostStates) {
        keys.resize(head.count);
        if (std::fread(static_cast<void*>(keys.data()), sizeof(Key), keys.size(), file) != keys.size() || gx::hash64(keys.data(), keys.size() * sizeof(Key)) != head.hash) keys.clear();
    }
    std::fclose(file);
    for (const Key& k : keys) {
        if (!sane(k)) continue;
        queue_general(k.state);
        fast(k, false);
    }
    LOG("[gx] %zu fast shaders and %zu general ones to build from the last time", queue_.size(), general_queue_.size());
}

void GxPipelines::write_list(std::vector<Key> keys) {
    ListHead head{};
    std::memcpy(head.magic, kMagic, sizeof kMagic);
    head.words = kWords;
    head.count = uint32_t(keys.size());
    head.hash = gx::hash64(keys.data(), keys.size() * sizeof(Key));
    const std::string path = list_path(), part = path + ".tmp";
    std::error_code error;
    if (!config::cache_dir.empty()) std::filesystem::create_directories(config::cache_dir, error);
    std::FILE* file = std::fopen(part.c_str(), "wb");
    if (!file) return;
    bool ok = std::fwrite(&head, sizeof head, 1, file) == 1 && std::fwrite(keys.data(), sizeof(Key), keys.size(), file) == keys.size();
    ok = std::fclose(file) == 0 && ok;
    if (ok) std::filesystem::rename(part, path, error);
    if (!ok || error) std::remove(part.c_str());
}

}  // namespace gfx
