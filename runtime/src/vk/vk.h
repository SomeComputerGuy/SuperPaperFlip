// Vulkan renderer internals.
#pragma once
#include <volk.h>  // Vulkan through function pointers (no prototypes; see create_device)

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "vk_mem_alloc.h"
#include "vk_record.h"

namespace gfx {

// the GPU driver lost the device (it hung or crashed): leaves a note for the app's next start, which
// offers to load another GPU driver (vk_device.cpp)
void vk_note_device_lost();
// vkWaitForFences for one fence without a time limit, but a submission that doesn't finish in 10 s
// counts as a GPU hang (a lost device the driver doesn't report): noted as above, then fatal, so the
// app shows its crash dialog at the next start instead of staying frozen (vk_device.cpp)
void wait_fence(VkFence f);
// vkCreateGraphicsPipelines with the pipeline cache, one at a time where the driver needs it (vk_device.cpp)
VkResult create_graphics_pipeline(const VkGraphicsPipelineCreateInfo* ci, VkPipeline* out);
VkResult create_compute_pipelines(uint32_t count, const VkComputePipelineCreateInfo* ci, VkPipeline* out);
VkShaderModule create_module(const uint32_t* words, size_t bytes);  // null: the driver does not take it (vk_device.cpp)
#define VK_CHECK(x)                                                                     \
    do {                                                                                \
        VkResult r_ = (x);                                                              \
        if (r_ == VK_ERROR_DEVICE_LOST) ::gfx::vk_note_device_lost();                   \
        if (r_ != VK_SUCCESS) fatal("%s failed: VkResult %d (%s:%d)", #x, (int)r_, __FILE__, __LINE__); \
    } while (0)

// what an image is about to be used for; decides its layout and the barrier before that use
enum class Use : uint8_t { NONE, SAMPLED, COLOR, DEPTH, DEPTH_READ, COPY_SRC, COPY_DST };

// A Vulkan image with its tracked layout (one layout for all subresources).
struct Image {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation alloc = nullptr;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageType type = VK_IMAGE_TYPE_2D;
    VkImageViewType viewType = VK_IMAGE_VIEW_TYPE_2D;  // natural view type
    uint32_t width = 0, height = 0, depth = 1, layers = 1, mips = 1;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    Use use = Use::NONE;
    // while sampled: the shader stages its last write was made visible to, and the use that wrote it
    // (a reader in another stage needs a barrier of its own)
    VkPipelineStageFlags readStages = 0;
    Use writtenAs = Use::NONE;
    bool cube = false;  // created cube compatible
    std::vector<VkImageView> attachViews;  // per layer, for rendering
    VkImageView view = VK_NULL_HANDLE;     // of all of it, for shaders (whole_view)
    VkImageUsageFlags usage = 0;
};

struct Screen {
    Image img;  // the last finished picture (show)
    VkRect2D part{};  // what is shown of it
    float shape = 16.0f / 9;  // width / height as it is to be seen
    std::atomic<bool> srgb{false};      // linear values: presentation applies the encoding
};

// a page of the app (menu, map) drawn instead of the second picture (set_drc_page) or over the game (set_page)
struct DrcPage {
    virtual ~DrcPage() = default;
    virtual bool changed() = 0;
    virtual void prepare() = 0;
    virtual bool covers() const = 0;
    virtual void draw(VkCommandBuffer cmd, VkRenderPass pass, VkFormat format, VkExtent2D size) = 0;
};
void set_drc_page(DrcPage* page);
void set_page(DrcPage* page);
void show_page();  // graphics thread: draws that of set_page() now, without a picture of the game

struct Upload {
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    uint8_t* ptr = nullptr;  // mapped
};

struct Renderer {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queueFamily = 0;
    VmaAllocator vma = nullptr;
    VkPhysicalDeviceProperties props{};
    std::string driverInfo;  // the running driver's name and version
    VkDriverId driverID = (VkDriverId)0;  // VkPhysicalDeviceDriverProperties::driverID (0: unknown)
    VkPhysicalDeviceFeatures features{};  // enabled features
    bool mirrorClampToEdge = false;
    bool uploadCached = false;   // transient upload memory is CPU-cached
    bool dynamicState = false;        // VK_EXT_extended_dynamic_state
    bool pipelineStatistics = false;  // SUPERPAPERFLIP_PIPELINE_STATISTICS=1: what the driver says about its shaders, to the log
    bool shaderFloat16 = false;  // 16-bit float arithmetic in shaders (frame generation)
    VkPipelineCache pipelineCache = VK_NULL_HANDLE;
    std::mutex queueMutex;  // vkQueueSubmit/Present from the render thread, waits from the UI thread
    // vkAcquireNextImageKHR (render thread) and vkQueuePresentKHR (record thread) on the same swapchain
    // need external synchronization; taken before queueMutex
    std::mutex swapchainMutex;

    VkCommandPool cmdPool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;  // recording, or null
    uint64_t cmdSerial = 0;                // increments with every command buffer begun
    // open render pass
    VkRenderPass pass = VK_NULL_HANDLE;
    Screen tv, drc;  // the main picture, and the one for a second screen
    VkSampler linearClamp = VK_NULL_HANDLE;

    uint64_t frame = 0;
    uint64_t drawCount = 0;
};
extern Renderer R;

VkCommandBuffer command_buffer();  // begins one if needed
void end_pass();                   // close the open render pass, if any
// run `fn` once the GPU finished everything recorded so far (on the render thread, during a later poll)
void on_complete(std::function<void()> fn);
// descriptor sets live until the command buffer they are used in has completed
VkDescriptorSet alloc_descriptor_set(VkDescriptorSetLayout layout);
uint32_t& draws_since_commit();  // draws recorded since the last submission
// make an image ready for `use` (records a barrier; ends the render pass if needed)
void prepare(Image& img, Use use);
void prepare_read(Image& img, VkPipelineStageFlags stages);
void retire_image(const Image& old);  // destroyed once the GPU is done with it
// The pictures of between.h: `image` may be drawn into, freed or change its layout from here on. For what does not go through prepare() or retire_image()
void wait_until_shown(VkImage image);
Screen* picture_between(float time, VkExtent2D window = {});  // for tests: the one at this moment between the last two (0 to 1) as an image, null: there is none; as large as the game's picture or as this window

// The seam for the graphics layer: it hands over the frame's finished picture, then ends the frame with swap (vk_window.h).
// The main screen keeps the picture itself and gives back the one that it had. That one may be empty or of another kind.
void show_own(Image& picture, bool srgb, const VkRect2D& part);
void close_still_picture();  // in place of swap() for a picture of still_picture.h: nothing is shown or counted
void drop_still_window();

void prof_cmd_begin();
void prof_cmd_end();
void prof_pass_begin(uint32_t w, uint32_t h, const VkFormat* colors, uint32_t nColors, VkFormat depth, uint32_t addr);
void prof_pass_end();
void prof_draw(uint32_t ps);
void prof_op_begin(VkCommandBuffer cmd, const char* kind, uint32_t w = 0, uint32_t h = 0);
void prof_op_end(VkCommandBuffer cmd);
bool prof_timed();
void prof_shown_begin(VkCommandBuffer cmd, uint32_t slot, bool timed, const char* kind, uint32_t w, uint32_t h);
void prof_shown_end(VkCommandBuffer cmd, uint32_t slot);
struct ProfName {
    explicit ProfName(const char* name, uint32_t addr = 0);
    ~ProfName();
    const char* before;
    uint32_t beforeAddr;
};
void prof_frame();
bool gpu_timestamps();  // the GPU can time command buffers

Upload upload_alloc(VkDeviceSize size, VkDeviceSize align = 256);
// Into memory of upload_alloc(). Its bytes are written once and in order: a copy whose last piece overlaps the one before,
// as memcpy() makes it, waits about 10 us in the uncached memory of small chips.
void write_upload(uint8_t* to, const void* data, size_t size);
Upload upload(const void* data, VkDeviceSize size, VkDeviceSize align = 256);

// ---- images
bool create_image(Image& img, VkImageType type, VkImageViewType viewType, VkFormat format, uint32_t w, uint32_t h,
                  uint32_t depth, uint32_t layers, uint32_t mips, VkImageUsageFlags usage, bool cube, bool isDepth, bool stencil,
                  bool dedicated = false);
VkImageView attachment_view(Image& img, uint32_t layer);
VkImageView whole_view(Image& img);  // lives as long as the picture
VkImageView make_view(Image& img, VkImageViewType type, uint32_t baseLayer, uint32_t layers, VkComponentMapping sw,
                      VkImageAspectFlags aspect);

// ---- memory and dynamic resolution (vk_dynres.cpp)
bool low_memory();
int memory_line();      // MB above the low-memory line that stay free
int memory_room();      // what is free above it, read now; -1 when not known
int memory_headroom();  // MB above Android's low-memory line (set_memory_headroom), -1 when not known
void set_dynamic_resolution_min(float min);
float dynamic_resolution_min();
bool dynamic_resolution_on();
void hold_dynamic_resolution(bool on);
float dynamic_resolution_busy();      // GPU busy share 0..1 over the last half second, -1 when off
void dynres_gpu_interval(double startNs, double endNs);
float dynres_scale(float setting, double fps);  // the scale to draw the next frame at (once per frame), 1 = 720 lines; fps: that the game wants
int dynamic_resolution_level();
int dynamic_resolution_lowest();
float dynamic_resolution_level_factor(int level);

// ---- shaders (vk_shader.cpp)
void shader_compiler_init();
// GLSL (Vulkan flavour) -> SPIR-V; false and a log message on errors
bool compile_glsl(const char* src, bool vertex, std::vector<uint32_t>& spirv, std::string& log);

// ---- debugging (vk_device.cpp)
void dump_texture(Image& img, const char* name, bool async, bool srgbEncode, const VkRect2D* part = nullptr);

}  // namespace gfx
