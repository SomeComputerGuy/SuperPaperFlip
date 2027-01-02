// SPDX-License-Identifier: MPL-2.0
// The pipelines for the draws of the graphics chip. For each there are two that draw the same picture: a general one,
// whose shader looks up the state at every pixel and which fits all draws with the same fixed state, and a fast one,
// made for one state only (runtime/shaders/gx_state.glsl). Threads in the background build the fast ones; until one
// is ready the general one draws. The states are noted in a file, so that the next start builds them before the first
// picture, together with those that are known to come (gx_states.inc). The driver keeps its results itself (the
// pipeline cache in vk_device.cpp).
#pragma once
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "gx/frame.h"
#include "vk.h"
#include "vk_record.h"

namespace gfx {

// Our picture of the console's depth, which has 24 whole bits, 0 the nearest. It is turned round: the nearest is the
// largest number, the farthest 0, because floats are finest at 0 (see clip_position() in gx.vert).
// What is equal on the console is to be equal here. A picture with 24 bits rounds each depth by itself, one of floats
// would keep the parts of a step, so there the shader rounds (Key::kRoundsDepth). Which way a depth between two steps goes
// is up to the chip in both, so a few pixels may differ.
struct DepthPicture {
    VkFormat format;
    float steps;  // whole depths from 0 to 1
    bool shader_rounds() const { return format == VK_FORMAT_D32_SFLOAT; }
    float at(float depth) const { return (16777215.0f - depth) / steps; }
};
const DepthPicture& depth_picture();
size_t open_compile_journal();
enum class DepthForm { Best, Bits24, Bits24Stencil, Float };
void choose_depth(DepthForm form);  // for tests, before the first use of depth_picture()

struct FixedState {
    VkShaderModule vertex, fragment;
    VkPipelineLayout layout;
    VkRenderPass pass;
    VkCullModeFlags cull = VK_CULL_MODE_NONE;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState blend{};
    bool logic = false;
    VkLogicOp logic_op = VK_LOGIC_OP_COPY;
    bool dynamic = false;  // cull and depth are set in the command buffer (rec::CmdSetCullAndDepth)
};
// VK_NULL_HANDLE if the driver refuses. `constants` for both shaders.
VkPipeline make_pipeline(const FixedState& s, const VkSpecializationInfo* constants = nullptr, const char* name = "general or copy");

// The shaders of the fast pipelines after our work on them, which takes longer than the driver's (with its cache).
class ShaderFile {
public:
    ~ShaderFile();
    void open(const std::string& path, uint64_t source);
    bool find(uint64_t shader, std::vector<uint32_t>& made) const;
    void add(uint64_t shader, const std::vector<uint32_t>& made);

private:
    struct Head {
        uint64_t shader, words, hash;
    };
    static constexpr uint32_t kMost = 1 << 18;
    mutable std::mutex mutex_;
    std::FILE* file_ = nullptr;
    std::unordered_map<uint64_t, std::vector<uint32_t>> made_;
};

class GxPipelines {
public:
    enum class Shaders { Game, General, Fast, Stub, Exact };  // the others for tests. Fast waits until each is built, so do Stub (only one texture) and Exact (without the short way)

    // What a fast pipeline is made for, only numbers: the words that gx_state.glsl gets as constants, in this order.
    struct Key {
        gx::Pipeline state;
        uint32_t textures;  // two bits each: 0 anything, 1 linear and 2 nearest, both without smaller levels
        uint32_t options;
        static constexpr uint32_t kSixBits = 1, kStub = 2, kRoundsDepth = 4, kLayers = 16;  // times gx::Layers::number()
        static constexpr uint32_t kShort = 1 << 9, kInSteps = 1 << 10, kExact = 1 << 20;    // see short_options()
    };
    static constexpr uint32_t kWords = sizeof(Key) / 4;

    struct Counts {
        uint32_t fast = 0, general = 0;  // built
        uint32_t used = 0;               // different fast ones that draws have asked for
        uint32_t waits = 0;              // a draw had to wait for a pipeline
        uint32_t general_draws = 0;      // draws with a general one because the fast one was not ready
        double fast_ms = 0, slowest_ms = 0, general_ms = 0;
    };

    GxPipelines(VkPipelineLayout layout, VkRenderPass pass);
    ~GxPipelines();

    // Before the draws of a frame: from now on they get what has become ready.
    void next_frame();
    // `number`: that of the state in FrameBuilder::pipelines()
    // `is_general`: with R.dynamicState the draw has to set cull_and_depth() too.
    // `layers`: gx::Layers::number() of draws that are one. There is no general one for them: VK_NULL_HANDLE until the fast one is ready.
    VkPipeline find(uint32_t number, const gx::Pipeline& state, const gx::TextureSet& textures, bool six_bits, Shaders shaders, bool& is_general, uint32_t layers = 0);
    // whether draws wait for their fast pipeline
    bool waits(Shaders shaders) const { return shaders == Shaders::Game ? slow_general_ && !no_fast_ : shaders != Shaders::General; }
    // Before the first find() of a frame, for each of its draws: where draws wait for their fast pipeline, the threads begin
    // with all the unknown ones at once.
    void expect(uint32_t number, const gx::Pipeline& state, const gx::TextureSet& textures, bool six_bits, Shaders shaders, uint32_t layers = 0);
    // For what may be drawn soon: made when nothing else is to be made.
    void expect_later(uint32_t number, const gx::Pipeline& state, const gx::TextureSet& textures, bool six_bits, Shaders shaders);
    static rec::CullAndDepth cull_and_depth(const gx::Pipeline& p);
    Counts counts();
    bool busy();  // some are still being built, or wait for next_frame()
    // Builds what is known from the start, with more threads than later; `progress` gets the share that is done. Without
    // this the general pipelines draw at first.
    void build_known(const std::function<void(float)>& progress = {});

    // The options of a state whose colours can be worked out as fractions from 0 to 1, without rounding in between (is_short_way()
    // in gx_state.glsl), which takes about half of the instructions; else 0. A colour then differs by up to 2 of 255, in a few pixels by 3.
    static uint32_t short_options(const Key& key);
    static Key key_of(const gx::Pipeline& state, const gx::TextureSet& textures, bool six_bits);
    // The shaders of the known states, finished, for the app to bring along (tools/shaders/known.sh). Needs no graphics chip.
    static bool write_known(const char* path);
    // For tests: the driver builds the fast one and it is thrown away. False if the driver refuses. `made_ms`: the part before the driver.
    bool try_fast(const Key& key, double& made_ms) const;

private:
    struct Fast {
        Key key;
        VkPipeline pipeline = VK_NULL_HANDLE;  // for the draws; set in next_frame()
        VkPipeline built = VK_NULL_HANDLE;     // under mutex_, as the next one
        bool taken = false;                    // somebody builds it, or has done so
        bool done = false;                     // built, or refused by the driver
        bool asked = false;                    // by a draw
        uint32_t place = 0;                    // in the list: the order in which they were first needed
    };
    struct Used {
        uint32_t textures, options;
        Fast* fast;
        bool drawn;  // false: only announced with expect_later()
    };
    struct General {
        gx::Pipeline state;  // the first one with this fixed state
        VkPipeline pipeline = VK_NULL_HANDLE;
        bool done = false;
    };

    static uint64_t general_key(const gx::Pipeline& p);
    FixedState fixed_state(const gx::Pipeline& p) const;
    VkPipeline build_general(const gx::Pipeline& p) const;
    VkPipeline build_fast(const Key& key, double* made_ms = nullptr) const;
    enum class When { Known, Later, Now };  // from the list of states; expect_later(); a draw needs it
    // `queue`: for the threads; if not, the caller builds it
    Fast& fast(const Key& key, When when, bool queue = true);
    Fast& used(uint32_t number, const gx::Pipeline& state, const gx::TextureSet& textures, bool six_bits, Shaders shaders, uint32_t layers, When when, bool queue);
    VkPipeline general(const gx::Pipeline& p);
    void finished(Fast& f, VkPipeline made, double ms);
    void work(bool until_empty);
    void queue_general(const gx::Pipeline& p);
    void queue_usual();
    void read_list();
    void add_known(Key key);
    void write_list(std::vector<Key> keys);

    VkPipelineLayout layout_;
    VkRenderPass pass_;
    VkShaderModule vertex_ = VK_NULL_HANDLE, general_[3]{};
    mutable ShaderFile shaders_;
    bool no_fast_ = false;
    bool slow_general_ = false;  // a draw waits for its fast one instead
    bool plain_ = false;  // for tests: the driver works out the constants

    std::mutex mutex_;
    std::condition_variable wake_, built_;
    std::deque<Fast*> queue_;
    std::deque<uint64_t> general_queue_;
    std::vector<Fast*> fresh_;  // built since the last frame
    std::unordered_map<uint64_t, std::unique_ptr<Fast>> fast_;     // by hash; one whose hash is taken by another state stays general
    std::unordered_map<uint64_t, std::unique_ptr<General>> generals_;
    uint32_t building_ = 0;
    bool stop_ = false;
    bool list_changed_ = false;    // states that are not in the file
    bool writing_list_ = false;
    bool caches_changed_ = false;  // pipelines that the driver has not written to its file
    std::chrono::steady_clock::time_point list_written_{};
    Counts counts_;
    std::vector<std::thread> threads_;

    // only for the render thread
    std::vector<std::vector<Used>> by_number_;
    std::unordered_map<uint64_t, VkPipeline> general_ready_;
};

}  // namespace gfx
