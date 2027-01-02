// SPDX-License-Identifier: MPL-2.0
#include "gx_pipelines.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <utility>

#include <unistd.h>

#include <spirv-tools/libspirv.h>
#include <spirv-tools/optimizer.hpp>
#include <zstd.h>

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
const uint32_t kVertexLayers[] = {
#include "gx_fast_layers.vert.inc"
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
const uint32_t kSmallDepth[] = {
#include "gx_fast_small_depth.frag.inc"
};
const uint32_t kSmallEarly[] = {
#include "gx_fast_small_early.frag.inc"
};
const uint32_t kLayers[] = {
#include "gx_fast_layers.frag.inc"
};
const uint32_t kStub[] = {
#include "gx_stub.frag.inc"
};
const uint32_t kLarge4[] = {
#include "gx_fast_4.frag.inc"
};
const uint32_t kLarge4Early[] = {
#include "gx_fast_4_early.frag.inc"
};
const uint32_t kLarge4Depth[] = {
#include "gx_fast_4_depth.frag.inc"
};
const uint32_t kLarge8[] = {
#include "gx_fast_8.frag.inc"
};
const uint32_t kLarge8Early[] = {
#include "gx_fast_8_early.frag.inc"
};
const uint32_t kLarge8Depth[] = {
#include "gx_fast_8_depth.frag.inc"
};
const uint32_t kLarge16[] = {
#include "gx_fast_16.frag.inc"
};
const uint32_t kLarge16Early[] = {
#include "gx_fast_16_early.frag.inc"
};
const uint32_t kLarge16Depth[] = {
#include "gx_fast_16_depth.frag.inc"
};

using gx::Pipeline;
constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }

static_assert(std::has_unique_object_representations_v<GxPipelines::Key>);
static_assert(GxPipelines::kWords == 87);  // k0 to k86 in gx_state.glsl

enum ShaderKind : uint32_t { kPlain, kEarly, kDepth };
uint32_t shader_kind(const Pipeline& p, bool rounds) {
    // a frozen depth has to be written, so the test cannot come first
    return p.flags & Pipeline::kFlatDepth || rounds ? kDepth : bits(p.pixel_format, 6, 1) ? kEarly : p.depth_texture >> 2 ? kDepth : kPlain;
}
// Whether the shader has to round the depth of such draws if the picture of the depth is a float. One case stays as it
// is: pixels that write their depth although the alpha test drops them. A shader that drops a pixel writes no depth.
bool finer_as_float(const Pipeline& p) {
    const bool dropped_ones_write = bits(p.pixel_format, 6, 1) && p.alpha_test != 0x3F && p.depth & 16;
    return p.depth & 1 && shader_kind(p, false) != kDepth && !dropped_ones_write;
}
bool rounds_depth(const Pipeline& p) { return depth_picture().shader_rounds() && finer_as_float(p); }
uint32_t texture_kinds(const gx::TextureSet& textures) {
    uint32_t kinds = 0;
    for (unsigned i = 0; i < 8; ++i) {
        if (!(textures.used >> i & 1)) continue;
        const uint32_t mode = textures.slot[i].mode0;
        if (bits(mode, 5, 2) == 0 && bits(mode, 4, 1) == bits(mode, 7, 1)) kinds |= (mode >> 4 & 1 ? 1u : 2u) << 2 * i;
    }
    return kinds;
}
bool has_alpha(const Pipeline& p) { return bits(p.pixel_format, 0, 3) == 1; }

double milliseconds_since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }

// The states of the game's pictures that are known: only settings of the graphics chip, each a Key in words.
constexpr uint32_t kKnown[][GxPipelines::kWords] = {
#include "gx_states.inc"
};

// ---- the list of states
constexpr char kMagic[8] = {'S', 'P', 'F', 'G', 'X', 'P', '0', '1'};  // another number when the meaning of a word changes
constexpr size_t kMostStates = 4096;
struct ListHead {
    char magic[8];
    uint32_t words, count;
    uint64_t hash;
};

std::string cache_file(const char* name) { return (config::cache_dir.empty() ? "." : config::cache_dir) + "/" + name; }
std::string list_path() { return cache_file("gx-pipelines.bin"); }
bool lists_on() {
    const char* e = getenv("SUPERPAPERFLIP_SHADER_CACHE");
    return !(e && !strcmp(e, "0"));
}
bool sane(const GxPipelines::Key& k) {
    using Key = GxPipelines::Key;
    const Pipeline& p = k.state;
    return p.stages >= 1 && p.stages <= 16 && p.coords <= 8 && p.colors <= 2 && p.indirect_stages <= 4 && uint32_t(p.topology) <= 2 && p.cull <= 3 && k.textures < 0x10000 && !(k.options & ~(Key::kSixBits | Key::kRoundsDepth | 31 * Key::kLayers | Key::kShort | 255 * Key::kInSteps));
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

using Words = std::vector<uint32_t>;

// Lets the graphics chip work out the colours of pixels in 16-bit floats, which many do twice as fast: everything that comes from a
// texture or from the colour of a corner. Only for the short way, where all of it lies between -4 and 4. Texture coordinates, depth
// and what decides whether a pixel is drawn stay as they are.
void relax_colours(Words& shader) {
    struct Reader {
        std::unordered_set<uint32_t> floats, inputs, textures, colours;  // types; variables and pointers into them; values
        std::unordered_map<uint32_t, std::vector<uint32_t>> from;        // what a value is made of
        std::vector<uint32_t> exact;
    } reader;
    const auto read = [](void* user, const spv_parsed_instruction_t* in) -> spv_result_t {
        Reader& r = *(Reader*)user;
        const uint32_t* w = in->words;
        std::vector<uint32_t> used;
        for (uint32_t i = 0; i < in->num_operands; ++i)
            if (in->operands[i].type == SPV_OPERAND_TYPE_ID) used.push_back(w[in->operands[i].offset]);
        const bool colour = std::ranges::any_of(used, [&](uint32_t id) { return r.colours.contains(id); });
        switch (in->opcode) {
        case 15: return w[1] == 4 ? SPV_SUCCESS : SPV_REQUESTED_TERMINATION;             // OpEntryPoint: only pixels
        case 22: r.floats.insert(w[1]); break;                                           // OpTypeFloat
        case 23: if (r.floats.contains(w[2])) r.floats.insert(w[1]); break;              // OpTypeVector
        case 71: if (w[2] == 30 && w[3] == 0) r.inputs.insert(w[1]); break;              // OpDecorate Location 0, and
        case 59:                                                                         // OpVariable
            if (w[3] != 1) r.inputs.erase(w[2]);  // an output
            if (w[3] == 0) r.textures.insert(w[2]);
            break;
        case 65: case 66: if (r.inputs.contains(w[3])) r.inputs.insert(w[2]); break;     // OpAccessChain
        case 61: if (r.inputs.contains(w[3])) r.colours.insert(w[2]); break;             // OpLoad
        case 87: case 88: r.colours.insert(w[2]), r.from[w[2]]; break;                   // OpImageSample...Lod
        case 12: case 79: case 80: case 81: case 82: case 83: case 127: case 129: case 131: case 133: case 136: case 142: case 169: case 245:
            // OpExtInst, vectors put together and taken apart, a copy, sums and products, OpSelect, OpPhi
            if (r.floats.contains(in->type_id) && colour) r.colours.insert(in->result_id);
            r.from[in->result_id] = std::move(used);
            break;
        default:
            if (in->opcode >= 180 && in->opcode <= 191) r.exact.insert(r.exact.end(), used.begin(), used.end());  // OpFOrdEqual to OpFUnordGreaterThanEqual
        }
        return SPV_SUCCESS;
    };
    const spv_context context = spvContextCreate(SPV_ENV_VULKAN_1_1);
    const bool good = spvBinaryParse(context, &reader, shader.data(), shader.size(), nullptr, read, nullptr) == SPV_SUCCESS;
    spvContextDestroy(context);
    if (!good) return;
    bool textures = true;
    while (!reader.exact.empty()) {
        const uint32_t v = reader.exact.back();
        reader.exact.pop_back();
        const auto from = reader.from.find(v);
        if (from == reader.from.end()) continue;
        textures &= !from->second.empty();
        reader.colours.erase(v);
        reader.exact.insert(reader.exact.end(), from->second.begin(), from->second.end());
        reader.from.erase(from);
    }
    if (textures) reader.colours.insert(reader.textures.begin(), reader.textures.end());
    std::vector<uint32_t> values(reader.colours.begin(), reader.colours.end());
    std::ranges::sort(values);
    size_t at = 5;  // the first decoration
    while (at < shader.size() && (shader[at] & 0xFFFF) != 71 && (shader[at] & 0xFFFF) != 72) at += shader[at] >> 16;
    if (at >= shader.size()) return;
    Words decorations;
    for (const uint32_t v : values) decorations.insert(decorations.end(), {3u << 16 | 71, v, 0});  // OpDecorate RelaxedPrecision
    shader.insert(shader.begin() + ptrdiff_t(at), decorations.begin(), decorations.end());
}

// The shader with the key's words as plain constants, and without everything that they switch off: Qualcomm's compiler
// (E031.41.03.47) crashes over most states when it has to work out the constants itself. Empty if it cannot be done.
Words made_for(std::span<const uint32_t> shader, const GxPipelines::Key& key) {
    spvtools::Optimizer::PassToken (*set)(const std::unordered_map<uint32_t, std::vector<uint32_t>>&) = spvtools::CreateSetSpecConstantDefaultValuePass;
    std::unordered_map<uint32_t, std::vector<uint32_t>> values;
    const uint32_t* words = reinterpret_cast<const uint32_t*>(&key);
    for (uint32_t i = 0; i < GxPipelines::kWords; ++i) values[i] = {words[i]};
    spvtools::Optimizer o(SPV_ENV_VULKAN_1_1);
    o.RegisterPass(set(values)).RegisterPass(spvtools::CreateFreezeSpecConstantValuePass()).RegisterPass(spvtools::CreateFoldSpecConstantOpAndCompositePass());
    // most of the shader goes with these, which halves the time of the rest
    o.RegisterPass(spvtools::CreateCCPPass()).RegisterPass(spvtools::CreateDeadBranchElimPass()).RegisterPass(spvtools::CreateBlockMergePass()).RegisterPass(spvtools::CreateAggressiveDCEPass());
    o.RegisterPerformancePasses();
    o.RegisterPass(spvtools::CreateStripDebugInfoPass());
    spvtools::OptimizerOptions options;
    options.set_run_validator(false);
    Words made;
    if (!o.Run(shader.data(), shader.size(), &made, options)) made.clear();
    if (key.options & GxPipelines::Key::kShort) relax_colours(made);
    return made;
}

using Code = std::span<const uint32_t>;

// All that are made into those for one state. The names are part of what the finished ones are found by.
struct Source {
    std::string_view name;
    Code code;
};
constexpr Source kSources[] = {
    {"VertexSmall", kVertexSmall}, {"VertexLayers", kVertexLayers}, {"VertexLarge", kVertexLarge}, {"Small", kSmall}, {"SmallAll", kSmallAll}, {"SmallDepth", kSmallDepth},
    {"SmallEarly", kSmallEarly}, {"Large4", kLarge4}, {"Large4Early", kLarge4Early}, {"Large4Depth", kLarge4Depth}, {"Large8", kLarge8},
    {"Large8Early", kLarge8Early}, {"Large8Depth", kLarge8Depth}, {"Large16", kLarge16}, {"Large16Early", kLarge16Early},
    {"Large16Depth", kLarge16Depth}, {"Layers", kLayers}, {"Stub", kStub},
};

// the shaders that are made into those for one state
std::pair<Code, Code> shaders_for(const GxPipelines::Key& key) {
    using Key = GxPipelines::Key;
    const Pipeline& p = key.state;
    bool moves = p.indirect_stages != 0;
    for (uint32_t i : p.indirect) moves |= i != 0;
    const uint32_t kind = shader_kind(p, key.options & Key::kRoundsDepth);
    Code vertex, fragment;
    if (p.stages <= 4 && p.coords <= 2 && !moves && shader_kind(p, false) != kDepth && !(p.flags & Pipeline::kDestinationAlpha)) {
        vertex = kVertexSmall;
        fragment = kind == kDepth ? Code(kSmallDepth) : p.alpha_test == 0x3F ? Code(kSmallAll) : kind == kEarly ? Code(kSmallEarly) : Code(kSmall);
    } else {
        vertex = kVertexLarge;
        const Code large[3][3] = {{kLarge4, kLarge4Early, kLarge4Depth}, {kLarge8, kLarge8Early, kLarge8Depth}, {kLarge16, kLarge16Early, kLarge16Depth}};
        fragment = large[p.stages <= 4 ? 0 : p.stages <= 8 ? 1 : 2][kind == kPlain ? 0 : kind == kEarly ? 1 : 2];
    }
    if (key.options / Key::kLayers & 31) vertex = kVertexLayers, fragment = kLayers;
    if (key.options & Key::kStub) {
        vertex = kVertexSmall;
        fragment = kStub;
    }
    return {vertex, fragment};
}

// The part of a state that a shader reads, the rest is 0. Many states differ only in what the graphics chip is set to, such as
// blending, and have the same shaders. write_known() checks it.
GxPipelines::Key read_part(const GxPipelines::Key& key, bool vertex) {
    using Key = GxPipelines::Key;
    Key part;
    std::memset(static_cast<void*>(&part), 0, sizeof part);
    Pipeline& p = part.state;
    const Pipeline& from = key.state;
    if (vertex) {
        p.layout = from.layout;
        p.topology = from.topology;
        p.coords = from.coords;
        p.colors = from.colors;
        p.vertex_flags = from.vertex_flags;
        std::ranges::copy(from.coord_source, p.coord_source);
        p.normalize = from.normalize;
        std::ranges::copy(from.color_control, p.color_control);
        std::ranges::copy(from.alpha_control, p.alpha_control);
        if (key.options & 16 * Key::kLayers) part.options = key.options & 31 * Key::kLayers;
        part.options |= key.options & (Key::kShort | 255 * Key::kInSteps);
        return part;
    }
    const Pipeline none = p;
    part = key;
    part.options &= Key::kSixBits | 31 * Key::kLayers | Key::kShort | 255 * Key::kInSteps;
    p.layout = none.layout;
    p.topology = none.topology;
    p.colors = p.cull = p.depth = 0;
    p.normalize = 0;
    p.blend &= key.options & Key::kSixBits ? 5 : 0;  // for dithering
    p.pixel_format &= 0x40;
    for (uint32_t& source : p.coord_source) source &= 0x72;  // whether it has a third number
    std::ranges::fill(p.color_control, 0);
    std::ranges::fill(p.alpha_control, 0);
    return part;
}

// `part`: from read_part(). The same whoever compiled the shaders of the app: compilers differ in their words.
uint64_t shader_id(Code shader, const GxPipelines::Key& part) {
    const auto source = std::ranges::find_if(kSources, [&](const Source& s) { return s.code.data() == shader.data(); });
    if (source == std::end(kSources)) fatal("a shader is not in the list of those for one state");
    const uint64_t both[2] = {gx::hash64(source->name.data(), source->name.size()), gx::hash64(&part, sizeof part)};
    return gx::hash64(both, sizeof both);
}

// A shader without its numbering: types and constants stand for what they say, everything else is numbered in its order.
// Two shaders that do the same with the same values are the same here, in whatever order their constants are listed.
Words unnumbered(const Words& shader) {
    spvtools::Optimizer o(SPV_ENV_VULKAN_1_1);
    o.RegisterPass(spvtools::CreateEliminateDeadConstantPass());
    spvtools::OptimizerOptions options;
    options.set_run_validator(false);
    struct Reader {
        std::map<uint32_t, uint32_t> names;  // of the ids
        uint32_t next = 0;
        bool second = false;  // the first time over only names the ids: some are used before they are made
        Words all;
    } reader;
    Words used;
    if (!o.Run(shader.data(), shader.size(), &used, options)) return {};
    const auto read = [](void* user, const spv_parsed_instruction_t* in) -> spv_result_t {
        Reader& r = *(Reader*)user;
        const bool says = in->opcode >= 19 && in->opcode <= 52;  // OpTypeVoid to OpSpecConstantOp
        Words what{in->opcode};
        for (uint32_t i = 0; i < in->num_operands; i++) {
            const spv_parsed_operand_t& o = in->operands[i];
            const uint32_t* words = in->words + o.offset;
            const bool is_id = o.type == SPV_OPERAND_TYPE_ID || o.type == SPV_OPERAND_TYPE_TYPE_ID || o.type == SPV_OPERAND_TYPE_MEMORY_SEMANTICS_ID || o.type == SPV_OPERAND_TYPE_SCOPE_ID;
            if (o.type == SPV_OPERAND_TYPE_RESULT_ID && !r.second) {
                if (!says) r.names[*words] = r.next++;
            } else if (o.type == SPV_OPERAND_TYPE_RESULT_ID ? !says : is_id) what.push_back(r.names[*words]);
            else if (o.type != SPV_OPERAND_TYPE_RESULT_ID) what.insert(what.end(), words, words + o.num_words);
        }
        if (!r.second && says) r.names[in->result_id] = uint32_t(gx::hash64(what.data(), what.size() * 4)) | 1u << 31;
        if (r.second && !says) r.all.push_back(uint32_t(what.size())), r.all.insert(r.all.end(), what.begin(), what.end());
        return SPV_SUCCESS;
    };
    const spv_context context = spvContextCreate(SPV_ENV_VULKAN_1_1);
    bool good = spvBinaryParse(context, &reader, used.data(), used.size(), nullptr, read, nullptr) == SPV_SUCCESS;
    reader.second = true;
    good = good && spvBinaryParse(context, &reader, used.data(), used.size(), nullptr, read, nullptr) == SPV_SUCCESS;
    spvContextDestroy(context);
    return good ? reader.all : Words{};
}

// Making a shader for one state takes a slow processor much longer than its driver takes to build it. So the
// app brings those of the known states along: few are different, and they hold nothing of the game.
class ShippedShaders {
public:
    static constexpr uint64_t kSource = uint64_t(SUPERPAPERFLIP_SHADER_SOURCE) + 4;  // + another number when the layout of this or shader_id() changes
    struct Head {
        uint64_t source;
        uint32_t ids, shaders;
    };
    struct Id {
        uint64_t id, shader;
    };

    ShippedShaders() {
        static const uint8_t packed[] = {
#include "gx_known_shaders.inc"
        };
        const unsigned long long size = ZSTD_getFrameContentSize(packed, sizeof packed);
        if (size < sizeof(Head) || size > 1 << 26) return;
        words_.resize(size / 4);
        Head head;
        if (ZSTD_decompress(words_.data(), words_.size() * 4, packed, sizeof packed) != size) return;
        std::memcpy(&head, words_.data(), sizeof head);
        if (head.source != kSource) {
            LOG("[gx] the finished shaders in the app are older than their source: all are made here (tools/shaders/known.sh)");
            return;
        }
        const uint32_t* at = words_.data() + sizeof head / 4;
        const uint32_t *ids = at, *sizes = ids + head.ids * sizeof(Id) / 4;
        std::vector<Code> shaders(head.shaders);
        const uint32_t* code = sizes + head.shaders;
        for (uint32_t i = 0; i < head.shaders; code += sizes[i++]) shaders[i] = {code, sizes[i]};
        for (uint32_t i = 0; i < head.ids; ++i) {
            Id s;
            std::memcpy(&s, ids + i * sizeof s / 4, sizeof s);
            made_[s.id] = shaders[s.shader];
        }
    }
    bool find(uint64_t id, Words& made) const {
        const auto at = made_.find(id);
        if (at == made_.end()) return false;
        made.assign(at->second.begin(), at->second.end());
        return true;
    }

private:
    std::vector<uint32_t> words_;
    std::unordered_map<uint64_t, Code> made_;
};
const ShippedShaders& shipped() {
    static const ShippedShaders s;
    return s;
}

std::string journal_key() {
    std::string build = std::to_string(R.props.vendorID) + "/" + std::to_string(R.props.deviceID) + "/" + std::to_string(R.props.driverVersion);
    for (const Source& s : kSources)
        build += "/" + std::to_string(gx::hash64(s.code.data(), s.code.size_bytes()));
    build += "/" + std::to_string(ShippedShaders::kSource);
    return build;
}
}  // namespace

// Notes what is being built, so that a state that kills the driver is left to the general shader from the next
// start on. Other shaders or another driver: everything is tried again.
size_t open_compile_journal() {
    return lists_on() ? compile_journal::open(config::cache_dir.empty() ? "." : config::cache_dir, journal_key()) : 0;
}

bool GxPipelines::write_known(const char* path) {
    std::vector<Key> keys;
    for (const auto& words : kKnown) {
        Key& key = keys.emplace_back();
        std::memcpy(static_cast<void*>(&key), words, sizeof key);
        const uint32_t layers = key.options / Key::kLayers & 15;
        if (layers && layers != uint32_t(std::popcount((key.textures | key.textures >> 1) & 0x5555))) {
            std::fprintf(stderr, "state %zu: for %u layers, but not with as many textures\n", size_t(&words - kKnown), layers);
            return false;
        }
        key.options |= short_options(key);
        if (!finer_as_float(key.state)) continue;
        Key rounds = key;
        rounds.options |= Key::kRoundsDepth;
        keys.push_back(rounds);
    }
    const size_t count = keys.size();
    std::vector<Words> made(count * 2);
    std::vector<uint64_t> ids(count * 2);
    std::atomic<size_t> next = 0;
    std::atomic<bool> failed = false;
    std::vector<std::thread> threads;
    for (unsigned n = std::max(std::thread::hardware_concurrency(), 1u); threads.size() < n;) {
        threads.emplace_back([&] {
            for (size_t i; (i = next++) < count;) {
                const auto [vertex, fragment] = shaders_for(keys[i]);
                for (size_t k = 0; k < 2; ++k) {
                    const Code from = k ? fragment : vertex;
                    const Key part = read_part(keys[i], !k);
                    ids[2 * i + k] = shader_id(from, part);
                    made[2 * i + k] = made_for(from, part);
                    if (const Words has = unnumbered(made[2 * i + k]); !has.empty() && has == unnumbered(made_for(from, keys[i]))) continue;
                    std::fprintf(stderr, "state %zu: read_part() leaves out something that its %s shader reads\n", i, k ? "fragment" : "vertex");
                    failed = true;
                }
            }
        });
    }
    for (std::thread& t : threads) t.join();
    if (failed) return false;
    std::map<Words, uint32_t> numbers;
    for (const Words& w : made) {
        if (w.empty()) return false;
        numbers.emplace(w, 0);
    }
    uint32_t n = 0;
    std::vector<uint32_t> sizes;
    for (auto& [words, number] : numbers) number = n++, sizes.push_back(uint32_t(words.size()));
    std::map<uint64_t, uint32_t> shader_of;
    for (size_t i = 0; i < made.size(); ++i) shader_of[ids[i]] = numbers[made[i]];
    const ShippedShaders::Head head{ShippedShaders::kSource, uint32_t(shader_of.size()), n};
    std::FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    std::fwrite(&head, sizeof head, 1, f);
    for (const auto& [id, number] : shader_of) {
        const ShippedShaders::Id one{id, number};
        std::fwrite(&one, sizeof one, 1, f);
    }
    std::fwrite(sizes.data(), 4, sizes.size(), f);
    for (const auto& [words, number] : numbers) std::fwrite(words.data(), 4, words.size(), f);
    std::printf("%zu states, %zu parts of them that shaders read, %u different shaders\n", count, shader_of.size(), n);
    return std::fclose(f) == 0;
}

VkPipeline make_pipeline(const FixedState& s, const VkSpecializationInfo* constants, const char* name) {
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
    const VkDynamicState changing[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_CULL_MODE_EXT, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE_EXT,
                                       VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE_EXT, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP_EXT};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = s.dynamic ? 6 : 2;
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
    if (R.pipelineStatistics) log_statistics(p, name);
    return p;
}

// ---- the finished shaders
// The file: the hash of what they are made from, then for each shader {shader_id(), number of words, hash of the words} and the
// words. It only grows; a start that was cut off leaves a broken end, which the next one cuts away.
void ShaderFile::open(const std::string& path, uint64_t source) {
    file_ = std::fopen(path.c_str(), "r+b");
    uint64_t was = 0;
    if (!file_ || std::fread(&was, sizeof was, 1, file_) != 1 || was != source) {
        if (file_) std::fclose(file_);
        file_ = std::fopen(path.c_str(), "w+b");
        if (file_) std::fwrite(&source, sizeof source, 1, file_), std::fflush(file_);
        return;
    }
    Head h;
    long good = std::ftell(file_);
    while (std::fread(&h, sizeof h, 1, file_) == 1 && h.words && h.words < kMost) {
        std::vector<uint32_t> words(h.words);
        if (std::fread(words.data(), 4, words.size(), file_) != words.size() || gx::hash64(words.data(), words.size() * 4) != h.hash) break;
        made_[h.shader] = std::move(words);
        good = std::ftell(file_);
    }
    std::error_code error;
    std::filesystem::resize_file(path, uint64_t(good), error);
    std::fseek(file_, good, SEEK_SET);
}

ShaderFile::~ShaderFile() {
    if (file_) std::fclose(file_);
}

bool ShaderFile::find(uint64_t shader, std::vector<uint32_t>& made) const {
    std::lock_guard lock(mutex_);
    const auto it = made_.find(shader);
    if (it == made_.end()) return false;
    made = it->second;
    return true;
}

void ShaderFile::add(uint64_t shader, const std::vector<uint32_t>& made) {
    std::lock_guard lock(mutex_);
    if (!file_ || !made_.emplace(shader, made).second) return;
    const Head h{shader, made.size(), gx::hash64(made.data(), made.size() * 4)};
    std::fwrite(&h, sizeof h, 1, file_);
    std::fwrite(made.data(), 4, made.size(), file_);
    std::fflush(file_);
}

GxPipelines::GxPipelines(VkPipelineLayout layout, VkRenderPass pass) : layout_(layout), pass_(pass) {
    auto module = [](const auto& words) {
        const VkShaderModule m = create_module(words, sizeof words);
        if (!m) fatal("the driver does not take the shaders of the graphics chip");
        return m;
    };
    vertex_ = module(kVertex);
    general_[kPlain] = module(kGeneral);
    general_[kEarly] = module(kGeneralEarly);
    general_[kDepth] = module(kGeneralDepth);
    const char* plain = getenv("SUPERPAPERFLIP_PLAIN_CONSTANTS");
    plain_ = plain && *plain == '1';
    if (lists_on()) {
        const std::string build = journal_key();
        no_fast_ = open_compile_journal() >= 3;
        shaders_.open(cache_file("gx-shaders.bin"), gx::hash64(build.data(), build.size()));
        if (no_fast_) LOG("[gx] the driver crashed over several fast shaders: only the general ones draw");
        read_list();
    }
    queue_usual();
    // Tegra X1: every picture with the general one takes up to 2 s, the fast one is built once
    slow_general_ = R.props.vendorID == 0x10DE && R.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    // where draws wait, they build as well
    const unsigned n = std::clamp(std::thread::hardware_concurrency() / 4, slow_general_ ? 2u : 1u, 3u);
    for (unsigned i = 0; i < n; ++i) threads_.emplace_back([this] { work(false); });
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
    vkDestroyShaderModule(R.device, vertex_, nullptr);
    for (VkShaderModule m : general_) vkDestroyShaderModule(R.device, m, nullptr);
}

// ---------------------------------------------------------------- building

uint64_t GxPipelines::general_key(const Pipeline& p) {
    // everything that is fixed in a general pipeline; not dithering, which the shader does
    const uint64_t cull_and_depth = R.dynamicState ? 0 : uint64_t(p.depth) << 16 | uint64_t(p.cull) << 24;
    return (p.blend & ~4u) | cull_and_depth | uint64_t(shader_kind(p, rounds_depth(p))) << 28 | uint64_t(has_alpha(p)) << 32 | uint64_t(p.flags & Pipeline::kDestinationAlpha ? 1 : 0) << 33;
}

static DepthForm g_depth_form = DepthForm::Best;
void choose_depth(DepthForm form) { g_depth_form = form; }

const DepthPicture& depth_picture() {
    static const DepthPicture kept = [] {
        const auto has = [](DepthForm form, VkFormat format) {
            if (g_depth_form != DepthForm::Best && g_depth_form != form) return false;
            VkFormatProperties p;
            vkGetPhysicalDeviceFormatProperties(R.pd, format, &p);
            constexpr VkFormatFeatureFlags kBoth = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
            return (p.optimalTilingFeatures & kBoth) == kBoth;
        };
        DepthPicture d{VK_FORMAT_D32_SFLOAT, 16777216};  // each whole depth is a float
        const char* name = "32 bits, float";
        if (has(DepthForm::Bits24, VK_FORMAT_X8_D24_UNORM_PACK32)) d = {VK_FORMAT_X8_D24_UNORM_PACK32, 16777215}, name = "24 bits";
        else if (has(DepthForm::Bits24Stencil, VK_FORMAT_D24_UNORM_S8_UINT)) d = {VK_FORMAT_D24_UNORM_S8_UINT, 16777215}, name = "24 bits, with stencil";
        LOG("[gx] depth: %s", name);
        return d;
    }();
    return kept;
}

rec::CullAndDepth GxPipelines::cull_and_depth(const Pipeline& p) {
    constexpr VkCullModeFlags kCull[4] = {VK_CULL_MODE_NONE, VK_CULL_MODE_BACK_BIT, VK_CULL_MODE_FRONT_BIT, VK_CULL_MODE_FRONT_AND_BACK};
    // the same numbers, but depth is turned round: less and greater change places
    const uint32_t how = bits(p.depth, 1, 3);
    return {kCull[p.cull & 3], VkBool32(p.depth & 1), VkBool32(p.depth >> 4 & 1), VkCompareOp((how & 2) | (how & 1) << 2 | how >> 2)};
}

FixedState GxPipelines::fixed_state(const Pipeline& p) const {
    const bool alpha = has_alpha(p), own_alpha = p.flags & Pipeline::kDestinationAlpha;
    const bool two_alphas = own_alpha && R.features.dualSrcBlend;  // one to blend with, one to write
    FixedState s{vertex_, general_[shader_kind(p, rounds_depth(p))], layout_, pass_};
    const rec::CullAndDepth c = cull_and_depth(p);
    s.cull = c.cull;
    s.depth.depthTestEnable = c.test;
    s.depth.depthWriteEnable = c.write;
    s.depth.depthCompareOp = c.compare;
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
            s.logic = false;
            if (s.logic_op == VK_LOGIC_OP_OR) {  // right where one of them is 0 or full, and close elsewhere
                b.blendEnable = VK_TRUE;
                b.colorBlendOp = b.alphaBlendOp = VK_BLEND_OP_ADD;
                b.srcColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR, b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
                b.dstColorBlendFactor = b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            } else if (s.logic_op != VK_LOGIC_OP_COPY) LOG("[gx] this graphics chip has no logic operations: %u is drawn as a plain copy", s.logic_op);
        }
    }
    return s;
}

VkPipeline GxPipelines::build_general(const Pipeline& p) const {
    FixedState s = fixed_state(p);
    s.dynamic = R.dynamicState;
    const VkPipeline pipeline = make_pipeline(s);
    rec::crumb_pipeline(pipeline, "general", general_key(p));
    return pipeline;
}

VkPipeline GxPipelines::build_fast(const Key& key, double* made_ms) const {
    // if the driver dies of it, the next start leaves it out, and all of them if that is not the end of it
    const uint64_t id = gx::hash64(&key, sizeof key);
    if (no_fast_ || compile_journal::left_out(compile_journal::kFast, id)) return VK_NULL_HANDLE;
    FixedState s = fixed_state(key.state);
    auto [vertex, fragment] = shaders_for(key);
    Words made[2];
    if (!plain_) {
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 2; ++i) {
            const Code from = i ? fragment : vertex;
            const Key part = read_part(key, !i);
            const uint64_t shader = shader_id(from, part);
            if (shipped().find(shader, made[i]) || shaders_.find(shader, made[i])) continue;
            made[i] = made_for(from, part);
            if (!made[i].empty()) shaders_.add(shader, made[i]);
        }
        if (made_ms) *made_ms = milliseconds_since(start);
        if (made[0].empty() || made[1].empty()) return VK_NULL_HANDLE;
        vertex = made[0];
        fragment = made[1];
    }
    std::array<VkSpecializationMapEntry, kWords> entries;
    for (uint32_t i = 0; i < kWords; ++i) entries[i] = {i, i * 4, 4};
    const VkSpecializationInfo constants{kWords, entries.data(), sizeof key, &key};
    s.vertex = create_module(vertex.data(), vertex.size_bytes(), true);
    s.fragment = create_module(fragment.data(), fragment.size_bytes(), true);
    compile_journal::Scope journal(compile_journal::kFast, id);
    const VkPipeline pipeline = s.vertex && s.fragment ? make_pipeline(s, plain_ ? &constants : nullptr, "fast") : VK_NULL_HANDLE;
    rec::crumb_pipeline(pipeline, "fast", id);
    vkDestroyShaderModule(R.device, s.vertex, nullptr);
    vkDestroyShaderModule(R.device, s.fragment, nullptr);
    return pipeline;
}

void GxPipelines::work(bool until_empty) {
    platform::set_thread_name("shaders");
    std::optional<platform::LowPriority> low(std::in_place);
    std::unique_lock lock(mutex_);
    for (;;) {
        wake_.wait(lock, [&] { return stop_ || until_empty || !queue_.empty() || !general_queue_.empty() || (list_changed_ && !writing_list_) || (caches_changed_ && !building_); });
        if (stop_ || (until_empty && queue_.empty() && general_queue_.empty())) return;
        const auto start = std::chrono::steady_clock::now();
        const bool idle = queue_.empty() && general_queue_.empty();
        if (list_changed_ && !writing_list_ && (idle || start - list_written_ > std::chrono::seconds(2))) {  // soon: an app may end at any time
            list_changed_ = false;
            writing_list_ = true;
            list_written_ = start;
            std::vector<Key> keys;
            std::vector<const Fast*> order;
            for (const auto& [hash, f] : fast_)
                if (!(f->key.options & (Key::kStub | Key::kExact))) order.push_back(f.get());
            std::sort(order.begin(), order.end(), [](const Fast* a, const Fast* b) { return a->place < b->place; });
            for (const Fast* f : order)
                if (keys.size() < kMostStates) keys.push_back(f->key);
            lock.unlock();
            write_list(std::move(keys));
            lock.lock();
            writing_list_ = false;
            wake_.notify_all();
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
            f.taken = true;
            ++building_;
            const bool awaited = f.asked && slow_general_;
            lock.unlock();
            if (awaited) low.reset();
            const VkPipeline made = build_fast(f.key);
            if (awaited) low.emplace();
            lock.lock();
            finished(f, made, milliseconds_since(start));
        } else {
            caches_changed_ = false;
            lock.unlock();
            save_caches();
            lock.lock();
        }
    }
}

// with the lock
void GxPipelines::finished(Fast& f, VkPipeline made, double ms) {
    f.built = made;
    f.done = caches_changed_ = true;
    fresh_.push_back(&f);
    ++counts_.fast;
    counts_.fast_ms += ms;
    counts_.slowest_ms = std::max(counts_.slowest_ms, ms);
    --building_;
    built_.notify_all();
    wake_.notify_one();  // the caches have to be saved
}

void GxPipelines::build_known(const std::function<void(float)>& progress) {
    std::vector<std::thread> more;
    for (unsigned n = std::thread::hardware_concurrency(); more.size() + threads_.size() + 1 < n;) more.emplace_back([this] { work(true); });
    {
        std::unique_lock lock(mutex_);
        const size_t all = queue_.size() + general_queue_.size() + building_;
        for (;;) {
            const size_t left = queue_.size() + general_queue_.size() + building_;
            if (progress && all) progress(1 - float(left) / float(all));
            if (!left) break;
            built_.wait(lock);
        }
    }
    for (std::thread& t : more) t.join();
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

bool GxPipelines::busy() {
    std::lock_guard lock(mutex_);
    return !queue_.empty() || !general_queue_.empty() || building_ || !fresh_.empty();
}

uint32_t GxPipelines::short_options(const Key& key) {
    const Pipeline& p = key.state;
    if (key.options & (Key::kStub | Key::kExact) || p.indirect_stages || p.depth_texture >> 2) return 0;
    // registers whose value may be used as one from 0 to 255: those that a draw begins with (their low bits come ready), and what is limited to that
    uint32_t color = 15, alpha = 15, textures[2] = {};
    for (uint32_t i = 0; i < p.stages; ++i) {
        const uint32_t cc = p.color_in[i], ac = p.alpha_in[i];
        if (p.indirect[i] || (cc >> 16 & 3) == 3 || (ac >> 16 & 3) == 3) return 0;
        for (const uint32_t low : {12u, 8u, 4u})
            if (const uint32_t n = cc >> low & 15; n < 8 && !((n & 1 ? alpha : color) >> (n >> 1) & 1)) return 0;
        for (const uint32_t low : {13u, 10u, 7u})
            if (const uint32_t n = ac >> low & 7; n < 4 && !(alpha >> n & 1)) return 0;
        const uint32_t to_color = cc >> 22 & 3, to_alpha = ac >> 22 & 3;
        color = (color & ~(1u << to_color)) | (cc >> 19 & 1) << to_color;
        alpha = (alpha & ~(1u << to_alpha)) | (ac >> 19 & 1) << to_alpha;
        if (i + 1u == p.stages && !(cc >> 19 & ac >> 19 & 1)) return 0;
        if (!(p.order[i] >> 6 & 1)) continue;
        uint32_t coord = p.order[i] >> 3 & 7;
        if (coord >= p.coords) coord = 0;
        if (coord < 2) textures[coord] |= 1u << (p.order[i] & 7);
    }
    const auto kind = [&](uint32_t texture) { return key.textures >> 2 * texture & 3; };
    uint32_t options = Key::kShort;
    if (const uint32_t layers = key.options / Key::kLayers & 15) {
        for (uint32_t i = 0; i < layers; ++i)
            if (!kind(i) || kind(i) != kind(0)) return options;
        return options | 8 * Key::kInSteps;
    }
    for (uint32_t i = 0; i < 2 && i < p.coords; ++i) {
        const uint32_t source = p.coord_source[i], from = source >> 4 & 7;
        const bool divided = from ? from == 1 : p.vertex_flags & Pipeline::kSecondMatrices || source & 2;
        const uint32_t texture = uint32_t(std::countr_zero(textures[i]));
        if (std::has_single_bit(textures[i]) && kind(texture) && !divided) options |= (8 | texture) * Key::kInSteps << 4 * i;
    }
    return options;
}

GxPipelines::Key GxPipelines::key_of(const Pipeline& state, const gx::TextureSet& textures, bool six_bits) {
    Key key;
    std::memset(static_cast<void*>(&key), 0, sizeof key);
    key.state = state;
    if (!six_bits) key.state.blend &= ~4;  // dithering
    key.textures = texture_kinds(textures);
    key.options = (six_bits ? Key::kSixBits : 0) | (rounds_depth(state) ? Key::kRoundsDepth : 0);
    key.options |= short_options(key);
    return key;
}

bool GxPipelines::try_fast(const Key& key, double& made_ms) const {
    const VkPipeline p = build_fast(key, &made_ms);
    vkDestroyPipeline(R.device, p, nullptr);
    return p != VK_NULL_HANDLE;
}

GxPipelines::Fast& GxPipelines::used(uint32_t number, const Pipeline& state, const gx::TextureSet& textures, bool six_bits, Shaders shaders, uint32_t layers, When when, bool queue) {
    const uint32_t kinds = texture_kinds(textures);
    const uint32_t options = (six_bits ? Key::kSixBits : 0) | (shaders == Shaders::Stub ? Key::kStub : shaders == Shaders::Exact ? Key::kExact : 0) | (rounds_depth(state) ? Key::kRoundsDepth : 0) | layers * Key::kLayers;
    if (number >= by_number_.size()) by_number_.resize(number + 1);
    std::vector<Used>& used = by_number_[number];
    auto u = std::find_if(used.begin(), used.end(), [&](const Used& x) { return x.textures == kinds && x.options == options; });
    if (u == used.end()) {
        Key key = key_of(state, textures, six_bits);
        key.options = options;
        key.options |= short_options(key);
        used.push_back({kinds, options, &fast(key, when, queue), when == When::Now});
        u = used.end() - 1;
    } else if (when == When::Now && !u->drawn) {
        u->drawn = true;
        fast(u->fast->key, when, queue);
    }
    return *u->fast;
}

void GxPipelines::expect(uint32_t number, const Pipeline& state, const gx::TextureSet& textures, bool six_bits, Shaders shaders, uint32_t layers) {
    if (waits(shaders)) used(number, state, textures, six_bits, shaders, layers, When::Now, true);
}

void GxPipelines::expect_later(uint32_t number, const Pipeline& state, const gx::TextureSet& textures, bool six_bits, Shaders shaders) {
    if (shaders != Shaders::General) used(number, state, textures, six_bits, shaders, 0, When::Later, true);
}

VkPipeline GxPipelines::find(uint32_t number, const Pipeline& state, const gx::TextureSet& textures, bool six_bits, Shaders shaders, bool& is_general, uint32_t layers) {
    is_general = shaders == Shaders::General;
    if (is_general) return layers ? VK_NULL_HANDLE : general(state);
    const bool waits = this->waits(shaders);
    Fast& f = used(number, state, textures, six_bits, shaders, layers, When::Now, !waits);
    if (!f.pipeline && waits) {
        const auto start = std::chrono::steady_clock::now();
        double made_ms = 0;
        std::unique_lock lock(mutex_);
        const bool ready = f.done;
        if (!ready && shaders == Shaders::Game) ++counts_.waits;
        if (!f.taken) {  // here and at once: the only thread of a small device may be saving the caches
            std::erase(queue_, &f);
            f.taken = true;
            ++building_;
            lock.unlock();
            const VkPipeline made = build_fast(f.key, &made_ms);
            lock.lock();
            finished(f, made, milliseconds_since(start));
        }
        built_.wait(lock, [&] { return f.done; });
        if (!ready && shaders == Shaders::Game) LOG("[gx] a draw waited %.0f ms for a shader that was not known, %.0f of them before the driver", milliseconds_since(start), made_ms);
        f.pipeline = f.built;
        if (!f.pipeline && shaders != Shaders::Game) fatal("the driver does not take a fast shader");
    }
    if (f.pipeline || layers) return f.pipeline;
    ++counts_.general_draws;
    is_general = true;
    return general(state);
}

GxPipelines::Fast& GxPipelines::fast(const Key& key, When when, bool queue) {
    const bool now = when == When::Now;
    std::lock_guard lock(mutex_);
    uint64_t hash = gx::hash64(&key, sizeof key);
    for (;; ++hash) {
        std::unique_ptr<Fast>& f = fast_[hash];
        if (f && std::memcmp(&f->key, &key, sizeof key)) continue;
        if (!f) {
            f = std::make_unique<Fast>();
            f->key = key;
            f->place = uint32_t(fast_.size());
            if (queue && now) queue_.push_front(f.get());
            else if (queue) queue_.push_back(f.get());
            if (when != When::Known) list_changed_ = lists_on();
        } else if (now && !f->taken) {  // before the others in the list
            std::erase(queue_, f.get());
            if (queue) queue_.push_front(f.get());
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

void GxPipelines::add_known(Key key) {
    if (!sane(key)) return;
    key.options &= ~Key::kRoundsDepth;  // the list may come from another graphics chip
    if (rounds_depth(key.state)) key.options |= Key::kRoundsDepth;
    key.options &= Key::kSixBits | Key::kRoundsDepth | 31 * Key::kLayers;
    key.options |= short_options(key);
    queue_general(key.state);
    fast(key, When::Known);
}

void GxPipelines::read_list() {
    ListHead head{};
    std::vector<Key> keys;
    std::FILE* file = std::fopen(list_path().c_str(), "rb");
    if (file && std::fread(&head, sizeof head, 1, file) == 1 && !std::memcmp(head.magic, kMagic, sizeof kMagic) && head.words == kWords && head.count <= kMostStates) {
        keys.resize(head.count);
        if (std::fread(static_cast<void*>(keys.data()), sizeof(Key), keys.size(), file) != keys.size() || gx::hash64(keys.data(), keys.size() * sizeof(Key)) != head.hash) keys.clear();
    }
    if (file) std::fclose(file);
    for (const Key& k : keys) add_known(k);
    const size_t own = queue_.size();
    for (const auto& words : kKnown) {
        Key k;
        std::memcpy(static_cast<void*>(&k), words, sizeof k);
        add_known(k);
    }
    LOG("[gx] shaders to build before the first picture: %zu from the last time, %zu more that are known, %zu general ones", own, queue_.size() - own, general_queue_.size());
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
    bool ok = std::fwrite(&head, sizeof head, 1, file) == 1 && std::fwrite(keys.data(), sizeof(Key), keys.size(), file) == keys.size() &&
              std::fflush(file) == 0 && fsync(fileno(file)) == 0;
    ok = std::fclose(file) == 0 && ok;
    if (ok) std::filesystem::rename(part, path, error);
    if (!ok || error) std::remove(part.c_str());
}

}  // namespace gfx
