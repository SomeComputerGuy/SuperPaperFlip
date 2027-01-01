// Vulkan renderer: device, submission, transient memory, image layouts, presentation into the
// window, copies and debug image dumps.
#include "frame_log.h"

#if defined(__aarch64__) && defined(__ANDROID__)
#include <adrenotools/driver.h>
#endif
#include <dlfcn.h>
#include <sys/stat.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <set>
#include <shared_mutex>
#include <string>
#include <thread>
#include <utility>

#include "native_window.h"
#include "first_picture.h"
#include "between.h"
#include "fg_pace.h"
#include "looks.h"
#include "lsfg.h"
#include "deep_thread.h"
#include "platform.h"
#include "runtime.h"
#include "vk.h"
#include "vk_window.h"
#include "vk_background_checkpoint.h"
#include "vk_compile_journal.h"
#include "vk_spirv_cache.h"
#include "vk_vsync.h"

namespace gfx {
Renderer R;
namespace { void count_present(); }

const char* backend_name() { return "Vulkan"; }
uint64_t current_frame() { return R.frame; }

// ---------------------------------------------------------------- transient memory
// Per-draw data comes from large host-visible buffers recycled once the GPU is done with them
// (Android GPUs can't import guest memory).
namespace {
struct Chunk {
    VkBuffer buf = VK_NULL_HANDLE;
    VmaAllocation alloc = nullptr;
    uint8_t* ptr = nullptr;
    VkDeviceSize size = 0;
};
constexpr VkDeviceSize kChunkSize = 32ull << 20, kSmallFirst = 2ull << 20, kSmallNext = 4ull << 20;
std::vector<Chunk*> g_chunk_free, g_chunk_used;
Chunk* g_chunk_cur = nullptr;
VkDeviceSize g_chunk_pos = 0;

Chunk* new_chunk(VkDeviceSize size) {
    auto* c = new Chunk();
    c->size = size;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
               VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VmaAllocationCreateInfo ai{};
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    // cached memory where the device has it coherent (mobile GPUs share memory with the CPU)
    ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    ai.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;  // written without explicit flushes
    ai.preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    VmaAllocationInfo info{};
    VK_CHECK(vmaCreateBuffer(R.vma, &bi, &ai, &c->buf, &c->alloc, &info));
    c->ptr = (uint8_t*)info.pMappedData;
    VkMemoryPropertyFlags mf = 0;
    vmaGetAllocationMemoryProperties(R.vma, c->alloc, &mf);
    static bool logged = false;
    if (!logged) {
        logged = true;
        R.uploadCached = (mf & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0;
        LOG("[vk] transient upload memory: %s", R.uploadCached ? "cached" : "uncached");
    }
    return c;
}

// descriptor pools, retired with the submission that used their sets
std::vector<VkDescriptorPool> g_pool_free, g_pool_used;
VkDescriptorPool g_pool_cur = VK_NULL_HANDLE;
}  // namespace

static VkDeviceSize chunk_size() { return !low_memory() ? kChunkSize : g_chunk_used.empty() ? kSmallFirst : kSmallNext; }

static void trim_upload_chunks() {
    const VkDeviceSize usual = low_memory() ? kSmallNext : kChunkSize, keep = 4 * usual;
    if (R.frame % 300) return;
    std::sort(g_chunk_free.begin(), g_chunk_free.end(), [](const Chunk* a, const Chunk* b) { return a->size < b->size; });
    size_t freed = 0;
    VkDeviceSize bytes = 0, held = 0;
    for (const Chunk* c : g_chunk_free) held += c->size;
    while (!g_chunk_free.empty() && (held > keep || g_chunk_free.back()->size > usual)) {
        Chunk* c = g_chunk_free.back();
        held -= c->size;
        g_chunk_free.pop_back();
        bytes += c->size;
        vmaDestroyBuffer(R.vma, c->buf, c->alloc);
        delete c;
        freed++;
    }
    if (freed) LOG("[vk] gave back %zu upload chunks (%llu MB)", freed, (unsigned long long)(bytes >> 20));
}

Upload upload_alloc(VkDeviceSize size, VkDeviceSize align) {
    align = std::max<VkDeviceSize>(align, 4);
    VkDeviceSize start = g_chunk_cur ? (g_chunk_pos + align - 1) & ~(align - 1) : 0;
    if (!g_chunk_cur || start + size > g_chunk_cur->size) {
        if (g_chunk_cur) g_chunk_used.push_back(g_chunk_cur);
        VkDeviceSize want = std::max(chunk_size(), size);
        g_chunk_cur = nullptr;
        size_t best = g_chunk_free.size();
        for (size_t i = 0; i < g_chunk_free.size(); i++)
            if (g_chunk_free[i]->size >= want && (best == g_chunk_free.size() || g_chunk_free[i]->size < g_chunk_free[best]->size)) best = i;
        if (best < g_chunk_free.size()) {
            g_chunk_cur = g_chunk_free[best];
            g_chunk_free.erase(g_chunk_free.begin() + best);
        }
        if (!g_chunk_cur) g_chunk_cur = new_chunk(want);
        start = 0;
    }
    g_chunk_pos = start + size;
    return Upload{g_chunk_cur->buf, start, g_chunk_cur->ptr + start};
}

void write_upload(uint8_t* to, const void* data, size_t size) {
    const uint8_t* from = static_cast<const uint8_t*>(data);
    size_t at = size & ~size_t(63);
    if (at) memcpy(to, from, at);
    auto put = [&](auto piece) {
        if (!(size & sizeof piece)) return;
        memcpy(&piece, from + at, sizeof piece);
        memcpy(to + at, &piece, sizeof piece);
        at += sizeof piece;
    };
    struct Half { uint64_t v[4]; };
    struct Quarter { uint64_t v[2]; };
    put(Half{}), put(Quarter{}), put(uint64_t{}), put(uint32_t{}), put(uint16_t{}), put(uint8_t{});
}

Upload upload(const void* data, VkDeviceSize size, VkDeviceSize align) {
    Upload u = upload_alloc(size, align);
    write_upload(u.ptr, data, size);
    return u;
}


VkDescriptorSet alloc_descriptor_set(VkDescriptorSetLayout layout) {
    for (int attempt = 0; attempt < 2; attempt++) {
        if (!g_pool_cur) {
            if (!g_pool_free.empty()) {
                g_pool_cur = g_pool_free.back();
                g_pool_free.pop_back();
            } else {
                VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8192},
                                                {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 8192},
                                                {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 64},
                                                {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2048}};
                VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
                pi.maxSets = 2048;
                pi.poolSizeCount = 4;
                pi.pPoolSizes = sizes;
                VK_CHECK(vkCreateDescriptorPool(R.device, &pi, nullptr, &g_pool_cur));
            }
        }
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = g_pool_cur;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &layout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        if (vkAllocateDescriptorSets(R.device, &ai, &set) == VK_SUCCESS) return set;
        g_pool_used.push_back(g_pool_cur);  // full
        g_pool_cur = VK_NULL_HANDLE;
    }
    fatal("cannot allocate a descriptor set");
}

// ---------------------------------------------------------------- submission
namespace {
struct InFlight {
    VkFence fence;
    VkCommandBuffer cmd;
    std::vector<Chunk*> chunks;
    std::vector<VkDescriptorPool> pools;
    std::vector<std::function<void()>> done;
};
std::deque<InFlight> g_inflight;
std::vector<std::function<void()>> g_pending_done;
std::vector<VkFence> g_fence_free;
std::vector<VkCommandBuffer> g_cmd_free;
uint32_t g_draws_since_commit_ = 0;
constexpr uint32_t kDrawsPerSubmit = 1024, kDrawsForIdleGpu = 80;

void retire(InFlight& f) {
    for (auto& fn : f.done) fn();
    for (Chunk* c : f.chunks) g_chunk_free.push_back(c);
    for (VkDescriptorPool p : f.pools) {
        vkResetDescriptorPool(R.device, p, 0);
        g_pool_free.push_back(p);
    }
    vkResetFences(R.device, 1, &f.fence);
    g_fence_free.push_back(f.fence);
    vkResetCommandBuffer(f.cmd, 0);
    g_cmd_free.push_back(f.cmd);
}

struct HandOver {
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    uint32_t image = 0, timingId = 0;
    VkSemaphore drawn = VK_NULL_HANDLE;
    uint64_t shownId = 0;
    int64_t desired = 0;
};
VkResult hand_over(const HandOver& p, const VkSubmitInfo* drawing = nullptr, VkFence fence = VK_NULL_HANDLE) {
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &p.drawn;
    pi.swapchainCount = 1;
    pi.pSwapchains = &p.swapchain;
    pi.pImageIndices = &p.image;
    const VkPresentTimeGOOGLE when{p.timingId, (uint64_t)(p.desired ? p.desired - native_window::slept() : 0)};
    const VkPresentTimesInfoGOOGLE times{VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE, nullptr, 1, &when};
    if (p.timingId) pi.pNext = &times;
    const VkPresentIdKHR shown{VK_STRUCTURE_TYPE_PRESENT_ID_KHR, pi.pNext, 1, &p.shownId};
    if (p.shownId) pi.pNext = &shown;
    std::lock_guard<std::mutex> sl(R.swapchainMutex);
    std::lock_guard<std::mutex> lk(R.queueMutex);
    if (drawing) VK_CHECK(vkQueueSubmit(R.queue, 1, drawing, fence));
    return vkQueuePresentKHR(R.queue, &pi);
}

// With deferred recording, the render thread owns transient allocations until it seals a stream.
// The record thread then records/submits that stream and returns the allocations only after its GPU
// fence signals. Completion callbacks remain on the render thread because they mutate renderer caches.
struct RecordJob {
    uint64_t id = 0;
    uint64_t presentId = 0, after = 0;
    bool countPresent = false;
    rec::Stream stream;
    std::vector<VkSemaphore> waits, signals;
    HandOver picture;
    std::atomic<VkResult>* presentFailed = nullptr;
    VkFence frameEnd = VK_NULL_HANDLE;
    std::vector<Chunk*> chunks;
    std::vector<VkDescriptorPool> pools;
    std::vector<std::function<void()>> done;
};
struct RecordDone {
    uint64_t id = 0;
    std::vector<Chunk*> chunks;
    std::vector<VkDescriptorPool> pools;
    std::vector<std::function<void()>> done;
};
struct RecordFlight {
    RecordJob job;
    VkFence fence = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
};
std::mutex g_record_mutex;
std::condition_variable g_record_cv;
std::deque<RecordJob> g_record_jobs;
std::deque<RecordDone> g_record_done;
uint64_t g_record_next_id = 0, g_record_submitted_id = 0, g_record_finished_id = 0, g_record_complete_id = 0;
uint64_t g_record_present_next = 0, g_record_present_done = 0;
std::chrono::steady_clock::time_point g_record_submitted_at[128];
std::atomic<uint64_t> g_record_cpu_ns{0}, g_record_stream_bytes{0}, g_record_streams{0};

uint64_t thread_cpu_ns() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return uint64_t(ts.tv_sec) * 1000000000ull + ts.tv_nsec;
}

void submit_frame_end(VkFence f);
void wait_for_gpu(VkFence f, uint64_t record, int64_t sent);
void start_frame_waiter();

void record_thread_main() {
    platform::set_thread_name("GPU record");
    platform::set_thread_high_priority();  // also joins the performance hint session (Android)
    std::deque<RecordFlight> flights;
    std::vector<VkFence> fences;
    std::vector<VkCommandBuffer> commands;
    for (;;) {
        RecordJob job;
        {
            std::unique_lock<std::mutex> lk(g_record_mutex);
            if (g_record_jobs.empty()) {
                g_record_cv.wait(lk, [&] {
                    return !g_record_jobs.empty() || (!flights.empty() && g_record_finished_id >= flights.front().job.id);
                });
            }
            if (!g_record_jobs.empty()) {
                job = std::move(g_record_jobs.front());
                g_record_jobs.pop_front();
            }
        }
        if (job.picture.swapchain) {
            {
                std::unique_lock<std::mutex> lk(g_record_mutex);
                g_record_cv.wait(lk, [&] { return g_record_finished_id >= job.after; });
            }
            const VkResult r = hand_over(job.picture);
            if ((r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_ERROR_SURFACE_LOST_KHR) && job.presentFailed)
                job.presentFailed->store(r, std::memory_order_release);
            else if (VkResult none = VK_SUCCESS; r == VK_SUBOPTIMAL_KHR && job.presentFailed)
                job.presentFailed->compare_exchange_strong(none, r);
            if (job.countPresent) count_present();
            {
                std::lock_guard<std::mutex> lk(g_record_mutex);
                g_record_present_done = job.presentId;
            }
            g_record_cv.notify_all();
        } else if (job.frameEnd) {
            submit_frame_end(job.frameEnd);
            {
                std::lock_guard<std::mutex> lk(g_record_mutex);
                g_record_present_done = job.presentId;
            }
            g_record_cv.notify_all();
        } else if (job.id) {
            const bool counts = platform::detailed_log();
            const uint64_t cpu0 = counts ? thread_cpu_ns() : 0;
            VkCommandBuffer cmd;
            if (!commands.empty()) {
                cmd = commands.back();
                commands.pop_back();
            } else {
                VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
                ai.commandPool = R.cmdPool;
                ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
                ai.commandBufferCount = 1;
                VK_CHECK(vkAllocateCommandBuffers(R.device, &ai, &cmd));
            }
            VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            VK_CHECK(vkBeginCommandBuffer(cmd, &bi));
            size_t streamBytes = job.stream.data.size();
            rec::replay(job.stream, cmd);
            rec::recycle(std::move(job.stream));
            VK_CHECK(vkEndCommandBuffer(cmd));
            VkFence fence;
            if (!fences.empty()) {
                fence = fences.back();
                fences.pop_back();
            } else {
                VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
                VK_CHECK(vkCreateFence(R.device, &fi, nullptr, &fence));
            }
            VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            const std::vector<VkPipelineStageFlags> stages(job.waits.size(), VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
            si.commandBufferCount = 1;
            si.pCommandBuffers = &cmd;
            si.waitSemaphoreCount = (uint32_t)job.waits.size();
            si.pWaitSemaphores = job.waits.data();
            si.pWaitDstStageMask = stages.data();
            si.signalSemaphoreCount = (uint32_t)job.signals.size();
            si.pSignalSemaphores = job.signals.data();
            {
                std::lock_guard<std::mutex> lk(R.queueMutex);
                VK_CHECK(vkQueueSubmit(R.queue, 1, &si, fence));
            }
            rec::crumbs_submitted();
            if (counts) {
                g_record_cpu_ns.fetch_add(thread_cpu_ns() - cpu0, std::memory_order_relaxed);
                g_record_stream_bytes.fetch_add(streamBytes, std::memory_order_relaxed);
                g_record_streams.fetch_add(1, std::memory_order_relaxed);
            }
            uint64_t id = job.id;
            flights.push_back(RecordFlight{std::move(job), fence, cmd});
            {
                std::lock_guard<std::mutex> lk(g_record_mutex);
                g_record_submitted_id = id;
                g_record_submitted_at[id % 128] = std::chrono::steady_clock::now();
            }
            g_record_cv.notify_all();
            wait_for_gpu(fence, id, 0);
        }
        while (!flights.empty()) {
            RecordFlight& f = flights.front();
            {
                std::unique_lock<std::mutex> lk(g_record_mutex);
                if (flights.size() > 16) g_record_cv.wait(lk, [&] { return g_record_finished_id >= f.job.id; });
                else if (g_record_finished_id < f.job.id) break;
            }
            RecordDone done;
            done.id = f.job.id;
            done.chunks = std::move(f.job.chunks);
            done.pools = std::move(f.job.pools);
            done.done = std::move(f.job.done);
            for (VkDescriptorPool p : done.pools) vkResetDescriptorPool(R.device, p, 0);
            vkResetFences(R.device, 1, &f.fence);
            vkResetCommandBuffer(f.cmd, 0);
            fences.push_back(f.fence);
            commands.push_back(f.cmd);
            flights.pop_front();
            {
                std::lock_guard<std::mutex> lk(g_record_mutex);
                g_record_complete_id = done.id;
                g_record_done.push_back(std::move(done));
            }
            g_record_cv.notify_all();
        }
    }
}

void start_record_thread() {
    static std::once_flag once;
    std::call_once(once, [] {
        start_frame_waiter();
        pthread_detach(platform::deep_thread(record_thread_main));
    });
}

void drain_record_done() {
    std::deque<RecordDone> done;
    {
        std::lock_guard<std::mutex> lk(g_record_mutex);
        done.swap(g_record_done);
    }
    for (auto& f : done) {
        for (auto& fn : f.done) fn();
        for (Chunk* c : f.chunks) g_chunk_free.push_back(c);
        for (VkDescriptorPool p : f.pools) g_pool_free.push_back(p);
    }
}

uint64_t enqueue_record(RecordJob job) {
    start_record_thread();
    std::unique_lock<std::mutex> lk(g_record_mutex);
    g_record_cv.wait(lk, [] { return g_record_next_id - g_record_complete_id < 16; });
    job.id = ++g_record_next_id;
    uint64_t id = job.id;
    g_record_jobs.push_back(std::move(job));
    lk.unlock();
    g_record_cv.notify_all();
    return id;
}

void enqueue_record_present(const HandOver& picture, uint64_t after, std::atomic<VkResult>* failed, bool count) {
    start_record_thread();
    RecordJob job;
    job.picture = picture;
    job.after = after;
    job.countPresent = count;
    job.presentFailed = failed;
    {
        std::lock_guard<std::mutex> lk(g_record_mutex);
        job.presentId = ++g_record_present_next;
        g_record_jobs.push_back(std::move(job));
    }
    g_record_cv.notify_all();
}

void enqueue_record_frame_end(VkFence f) {
    start_record_thread();
    RecordJob job;
    job.frameEnd = f;
    {
        std::lock_guard<std::mutex> lk(g_record_mutex);
        job.presentId = ++g_record_present_next;
        g_record_jobs.push_back(std::move(job));
    }
    g_record_cv.notify_all();
}

std::chrono::steady_clock::time_point wait_record_submitted(uint64_t id) {
    if (!id) return std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lk(g_record_mutex);
    g_record_cv.wait(lk, [=] { return g_record_submitted_id >= id; });
    return g_record_submitted_at[id % 128];
}

void wait_record_idle(bool drain = true) {
    uint64_t id, presentId;
    {
        std::lock_guard<std::mutex> lk(g_record_mutex);
        id = g_record_next_id;
        presentId = g_record_present_next;
    }
    if (id || presentId) {
        std::unique_lock<std::mutex> lk(g_record_mutex);
        g_record_cv.wait(lk, [=] { return g_record_complete_id >= id && g_record_present_done >= presentId; });
    }
    if (drain) drain_record_done();
}

// retire finished submissions; `wait` blocks for all of them
void poll(bool wait = false) {
    while (!g_inflight.empty()) {
        InFlight& f = g_inflight.front();
        if (wait) wait_fence(f.fence);
        else if (vkGetFenceStatus(R.device, f.fence) != VK_SUCCESS) break;
        InFlight done = std::move(f);
        g_inflight.pop_front();
        retire(done);
    }
}

uint64_t submit(std::vector<VkSemaphore> waits = {}, std::vector<VkSemaphore> signals = {}, bool goesOn = false) {
    end_pass();
    if (!R.cmd) {
        if (waits.empty() && signals.empty()) return 0;
        command_buffer();
    }
    prof_cmd_end();
    if (rec::enabled()) {
        RecordJob job;
        job.stream = rec::finish();
        job.waits = std::move(waits);
        job.signals = std::move(signals);
        R.cmd = VK_NULL_HANDLE;
        if (goesOn) return enqueue_record(std::move(job));
        if (g_chunk_cur) {
            g_chunk_used.push_back(g_chunk_cur);
            g_chunk_cur = nullptr;
        }
        job.chunks.swap(g_chunk_used);
        if (g_pool_cur) {
            g_pool_used.push_back(g_pool_cur);
            g_pool_cur = VK_NULL_HANDLE;
        }
        job.pools.swap(g_pool_used);
        job.done.swap(g_pending_done);
        g_draws_since_commit_ = 0;
        drain_record_done();
        return enqueue_record(std::move(job));
    }
    VK_CHECK(vkEndCommandBuffer(R.cmd));
    InFlight f;
    f.cmd = R.cmd;
    R.cmd = VK_NULL_HANDLE;
    if (!g_fence_free.empty()) {
        f.fence = g_fence_free.back();
        g_fence_free.pop_back();
    } else {
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK_CHECK(vkCreateFence(R.device, &fi, nullptr, &f.fence));
    }
    if (g_chunk_cur) {
        g_chunk_used.push_back(g_chunk_cur);
        g_chunk_cur = nullptr;
    }
    f.chunks.swap(g_chunk_used);
    if (g_pool_cur) {
        g_pool_used.push_back(g_pool_cur);
        g_pool_cur = VK_NULL_HANDLE;
    }
    f.pools.swap(g_pool_used);
    f.done.swap(g_pending_done);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    const std::vector<VkPipelineStageFlags> stages(waits.size(), VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    si.commandBufferCount = 1;
    si.pCommandBuffers = &f.cmd;
    si.waitSemaphoreCount = (uint32_t)waits.size();
    si.pWaitSemaphores = waits.data();
    si.pWaitDstStageMask = stages.data();
    si.signalSemaphoreCount = (uint32_t)signals.size();
    si.pSignalSemaphores = signals.data();
    {
        std::lock_guard<std::mutex> lk(R.queueMutex);
        VK_CHECK(vkQueueSubmit(R.queue, 1, &si, f.fence));
    }
    g_inflight.push_back(std::move(f));
    g_draws_since_commit_ = 0;
    // bound the work in flight (memory held by transient buffers)
    while (g_inflight.size() > 16) {
        wait_fence(g_inflight.front().fence);
        poll();
    }
    poll();
    return 0;
}
}  // namespace

static bool gpu_idle() {
    if (!rec::enabled()) return g_inflight.empty() || vkGetFenceStatus(R.device, g_inflight.back().fence) == VK_SUCCESS;
    std::lock_guard<std::mutex> lk(g_record_mutex);
    return g_record_finished_id >= g_record_next_id;
}

uint32_t& draws_since_commit() { return g_draws_since_commit_; }

VkCommandBuffer command_buffer() {
    if (R.cmd) return R.cmd;
    if (rec::enabled()) {
        drain_record_done();
        rec::begin();
        R.cmd = rec::virtual_command_buffer();
        R.cmdSerial++;
        prof_cmd_begin();
        return R.cmd;
    }
    if (!g_cmd_free.empty()) {
        R.cmd = g_cmd_free.back();
        g_cmd_free.pop_back();
    } else {
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = R.cmdPool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(R.device, &ai, &R.cmd));
    }
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(R.cmd, &bi));
    R.cmdSerial++;
    prof_cmd_begin();
    return R.cmd;
}

void on_complete(std::function<void()> fn) { g_pending_done.push_back(std::move(fn)); }

void end_pass() {
    if (!R.pass) return;
    vkCmdEndRenderPass(R.cmd);
    prof_pass_end();
    R.pass = VK_NULL_HANDLE;
    // submit work in chunks so the GPU starts while the frame is still being built, instead of all at
    // once on swap
    static const bool chunked = getenv("SUPERPAPERFLIP_NO_CHUNK") == nullptr;
    if (chunked && (g_draws_since_commit_ >= kDrawsPerSubmit || (g_draws_since_commit_ >= kDrawsForIdleGpu && gpu_idle()))) submit();
}

void flush() { submit(); }

void wait_idle() {
    submit();
    if (rec::enabled()) wait_record_idle();
    else poll(true);
}


// ---------------------------------------------------------------- image layouts
static VkImageLayout layout_for(Use u, const Image& img) {
    switch (u) {
    case Use::SAMPLED: return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    case Use::COLOR: return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    case Use::DEPTH: return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    case Use::DEPTH_READ: return VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT_OPTIMAL;
    case Use::COPY_SRC: return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    case Use::COPY_DST: return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    default: return VK_IMAGE_LAYOUT_GENERAL;
    }
}

static bool broad_barriers() {
    static const bool b = getenv("SUPERPAPERFLIP_BROAD_BARRIERS") != nullptr;
    return b;
}
static VkPipelineStageFlags use_stages(Use u) {
    switch (u) {
    case Use::SAMPLED: return VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    case Use::COLOR: return VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    case Use::DEPTH: return VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    case Use::DEPTH_READ: return VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    case Use::COPY_SRC: case Use::COPY_DST: return VK_PIPELINE_STAGE_TRANSFER_BIT;
    default: return VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    }
}
static VkAccessFlags use_writes(Use u) {
    switch (u) {
    case Use::COLOR: return VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    case Use::DEPTH: case Use::DEPTH_READ: return VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    case Use::COPY_DST: return VK_ACCESS_TRANSFER_WRITE_BIT;
    default: return 0;  // reads: an execution dependency is enough
    }
}
static VkAccessFlags use_accesses(Use u) {
    switch (u) {
    case Use::SAMPLED: return VK_ACCESS_SHADER_READ_BIT;
    case Use::COLOR: return VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    case Use::DEPTH: return VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    case Use::DEPTH_READ: return VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    case Use::COPY_SRC: return VK_ACCESS_TRANSFER_READ_BIT;
    case Use::COPY_DST: return VK_ACCESS_TRANSFER_WRITE_BIT;
    default: return 0;
    }
}

static void transition(Image& img, Use use, VkPipelineStageFlags readStages);

void prepare(Image& img, Use use) { transition(img, use, use == Use::SAMPLED ? use_stages(Use::SAMPLED) : 0); }

void prepare_read(Image& img, VkPipelineStageFlags stages) {
    transition(img, Use::SAMPLED, stages);
}

static void transition(Image& img, Use use, VkPipelineStageFlags readStages) {
    if (!img.image) return;
    // render passes order attachment writes among themselves (subpass dependencies); reads after reads need nothing
    if (img.use == use && (use == Use::COLOR || use == Use::DEPTH || use == Use::DEPTH_READ)) return;
    const bool broad = broad_barriers();
    if (img.use == use && use == Use::SAMPLED) {
        if ((img.readStages & readStages) == readStages || broad) return;
        // a reader in another stage: the last write must be made visible to it too (same layout)
        end_pass();
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcAccessMask = use_writes(img.writtenAs);
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b.oldLayout = b.newLayout = img.layout;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = img.image;
        b.subresourceRange = {img.aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
        vkCmdPipelineBarrier(command_buffer(), use_stages(img.writtenAs) | img.readStages, readStages & ~img.readStages, 0, 0, nullptr, 0, nullptr, 1, &b);
        img.readStages |= readStages;
        return;
    }
    wait_until_shown(img.image);
    end_pass();
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    VkPipelineStageFlags srcStage = broad ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT
                                    : img.use == Use::SAMPLED && img.readStages ? img.readStages
                                                                                : use_stages(img.use);
    VkPipelineStageFlags dstStage = broad ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : use == Use::SAMPLED ? readStages : use_stages(use);
    if (broad) {
        b.srcAccessMask = img.use == Use::NONE ? 0 : VK_ACCESS_MEMORY_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    } else {
        b.srcAccessMask = use_writes(img.use);
        b.dstAccessMask = use_accesses(use);
    }
    b.oldLayout = img.layout;
    b.newLayout = layout_for(use, img);
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img.image;
    b.subresourceRange = {img.aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    vkCmdPipelineBarrier(command_buffer(), srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
    img.layout = b.newLayout;
    if (use == Use::SAMPLED) {
        img.writtenAs = img.use;
        img.readStages = readStages;
    }
    img.use = use;
}

// ---------------------------------------------------------------- images
bool create_image(Image& img, VkImageType type, VkImageViewType viewType, VkFormat format, uint32_t w, uint32_t h, uint32_t depth,
                  uint32_t layers, uint32_t mips, VkImageUsageFlags usage, bool cube, bool isDepth, bool stencil,
                  bool dedicated) {
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = type;
    ci.format = format;
    ci.extent = {w, h, depth};
    ci.mipLevels = mips;
    ci.arrayLayers = layers;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (cube) ci.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    VmaAllocationCreateInfo ai{};
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    if (dedicated) ai.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
    if (usage & VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT) ai.preferredFlags |= VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT;
    if (vmaCreateImage(R.vma, &ci, &ai, &img.image, &img.alloc, nullptr) != VK_SUCCESS) {
        img.image = VK_NULL_HANDLE;
        return false;
    }
    img.format = format;
    img.type = type;
    img.viewType = viewType;
    img.width = w;
    img.height = h;
    img.depth = depth;
    img.layers = layers;
    img.mips = mips;
    img.cube = cube;
    img.aspect = isDepth ? (VK_IMAGE_ASPECT_DEPTH_BIT | (stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0)) : VK_IMAGE_ASPECT_COLOR_BIT;
    img.usage = usage;
    img.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    img.use = Use::NONE;
    img.attachViews.assign(layers, VK_NULL_HANDLE);
    return true;
}

VkImageView make_view(Image& img, VkImageViewType type, uint32_t baseLayer, uint32_t layers, VkComponentMapping sw,
                      VkImageAspectFlags aspect) {
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = img.image;
    vi.viewType = type;
    vi.format = img.format;
    vi.components = sw;
    vi.subresourceRange = {aspect, 0, img.mips, baseLayer, layers};
    VkImageView v = VK_NULL_HANDLE;
    if (vkCreateImageView(R.device, &vi, nullptr, &v) != VK_SUCCESS) return VK_NULL_HANDLE;
    return v;
}

VkImageView whole_view(Image& img) {
    if (!img.view) img.view = make_view(img, img.viewType, 0, img.layers, {}, img.aspect & ~VK_IMAGE_ASPECT_STENCIL_BIT);  // read by shaders, one part only
    return img.view;
}

VkImageView attachment_view(Image& img, uint32_t layer) {
    if (layer >= img.attachViews.size()) return VK_NULL_HANDLE;
    VkImageView& v = img.attachViews[layer];
    if (!v) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = img.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = img.format;
        vi.subresourceRange = {img.aspect, 0, 1, layer, 1};
        static const bool explicitUsage = [] {
            const char* e = getenv("SUPERPAPERFLIP_VK_ATTACHMENT_VIEW_USAGE");
            if (e && !strcmp(e, "1")) return true;
            if (e && !strcmp(e, "0")) return false;
            return R.props.vendorID == 0x8086;
        }();
        VkImageViewUsageCreateInfo vu{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
        if (explicitUsage) {
            const bool depth = (img.aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
            const VkImageUsageFlags want = depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            vu.usage = img.usage & want;
            if (vu.usage) vi.pNext = &vu;
        }
        VK_CHECK(vkCreateImageView(R.device, &vi, nullptr, &v));
    }
    return v;
}

// ---------------------------------------------------------------- device
static bool has_ext(const std::vector<VkExtensionProperties>& exts, const char* name) {
    for (auto& e : exts)
        if (!strcmp(e.extensionName, name)) return true;
    return false;
}

static std::string pipeline_cache_dir() {
    std::string dir = config::cache_dir.empty() ? "." : config::cache_dir;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}
static std::string pipeline_cache_path() {
    uint64_t h = 0xcbf29ce484222325ull;
    auto mix = [&](uint8_t byte) { h ^= byte; h *= 0x100000001b3ull; };
    for (unsigned i = 0; i < 4; ++i) mix(uint8_t(R.props.vendorID >> (i * 8)));
    for (unsigned i = 0; i < 4; ++i) mix(uint8_t(R.props.deviceID >> (i * 8)));
    for (auto byte : R.props.pipelineCacheUUID) mix(byte);
    char name[32];
    snprintf(name, sizeof name, "vk-%012llx.bin", (unsigned long long)(h >> 16));
    return pipeline_cache_dir() + "/" + name;
}
static bool compatible_pipeline_cache(const std::vector<uint8_t>& bytes) {
    if (bytes.size() < 16 + VK_UUID_SIZE) return false;
    auto word = [&](size_t offset) {
        return uint32_t(bytes[offset]) | uint32_t(bytes[offset + 1]) << 8 | uint32_t(bytes[offset + 2]) << 16 |
               uint32_t(bytes[offset + 3]) << 24;
    };
    uint32_t headerSize = word(0);
    return headerSize >= 16 + VK_UUID_SIZE && headerSize <= bytes.size() &&
           word(4) == VK_PIPELINE_CACHE_HEADER_VERSION_ONE && word(8) == R.props.vendorID &&
           word(12) == R.props.deviceID && !memcmp(bytes.data() + 16, R.props.pipelineCacheUUID, VK_UUID_SIZE);
}
static constexpr size_t kPcWrapperSize = 32;
static constexpr size_t kPcMaxBytes = 64u * 1024u * 1024u;
static std::vector<uint8_t> pipeline_cache_head(const std::vector<uint8_t>& bytes) {
    std::vector<uint8_t> out(kPcWrapperSize);
    memcpy(out.data(), "PSVKPC01", 8);
    auto put64 = [&](size_t at, uint64_t v) {
        for (unsigned i = 0; i < 8; ++i) out[at + i] = uint8_t(v >> (i * 8));
    };
    auto put32 = [&](size_t at, uint32_t v) {
        for (unsigned i = 0; i < 4; ++i) out[at + i] = uint8_t(v >> (i * 8));
    };
    put64(8, bytes.size());
    put64(16, spirv_cache::checksum(bytes.data(), bytes.size()));
    put32(24, R.props.driverVersion);
    put32(28, 1);
    return out;
}
static bool unpack_pipeline_cache(std::vector<uint8_t>& file) {
    if (file.size() < kPcWrapperSize || memcmp(file.data(), "PSVKPC01", 8)) return false;
    auto get64 = [&](size_t offset) {
        uint64_t v = 0;
        for (unsigned i = 0; i < 8; ++i) v |= uint64_t(file[offset + i]) << (i * 8);
        return v;
    };
    auto get32 = [&](size_t offset) {
        uint32_t v = 0;
        for (unsigned i = 0; i < 4; ++i) v |= uint32_t(file[offset + i]) << (i * 8);
        return v;
    };
    uint64_t size = get64(8);
    if (size < 16 + VK_UUID_SIZE || size > kPcMaxBytes || size != file.size() - kPcWrapperSize) return false;
    if (get64(16) != spirv_cache::checksum(file.data() + kPcWrapperSize, size_t(size))) return false;
    if (get32(24) != R.props.driverVersion || get32(28) != 1) return false;
    file.erase(file.begin(), file.begin() + (long)kPcWrapperSize);
    return compatible_pipeline_cache(file);
}
static bool read_whole_file(const std::string& path, std::vector<uint8_t>& data) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || (size_t)n > kPcMaxBytes + kPcWrapperSize) {
        fclose(f);
        return false;
    }
    data.resize(size_t(n));
    bool ok = fread(data.data(), 1, size_t(n), f) == (size_t)n;
    fclose(f);
    return ok;
}

static uint32_t qualcomm_driver_release(uint32_t version) { return (version >> 12) & 0x3FF; }

static bool serial_pipelines() {
    static const bool on = [] {
        if (const char* e = getenv("SUPERPAPERFLIP_SERIAL_PIPELINES")) {
            if (!strcmp(e, "0")) return false;
            if (!strcmp(e, "1")) return true;
        }
        return R.driverID == VK_DRIVER_ID_QUALCOMM_PROPRIETARY && qualcomm_driver_release(R.props.driverVersion) < 700;
    }();
    return on;
}
static std::shared_mutex g_pipeline_mutex;

VkResult create_graphics_pipeline(const VkGraphicsPipelineCreateInfo* ci, VkPipeline* out) {
    if (serial_pipelines()) {
        std::unique_lock lk(g_pipeline_mutex);
        return vkCreateGraphicsPipelines(R.device, R.pipelineCache, 1, ci, nullptr, out);
    }
    std::shared_lock lk(g_pipeline_mutex);
    return vkCreateGraphicsPipelines(R.device, R.pipelineCache, 1, ci, nullptr, out);
}

VkResult create_compute_pipelines(uint32_t count, const VkComputePipelineCreateInfo* ci, VkPipeline* out) {
    if (serial_pipelines()) {
        std::unique_lock lk(g_pipeline_mutex);
        return vkCreateComputePipelines(R.device, R.pipelineCache, count, ci, nullptr, out);
    }
    std::shared_lock lk(g_pipeline_mutex);
    return vkCreateComputePipelines(R.device, R.pipelineCache, count, ci, nullptr, out);
}

VkShaderModule create_module(const uint32_t* words, size_t bytes) {
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = bytes;
    ci.pCode = words;
    const uint64_t journalId = compile_journal::module_id(words, bytes);
    if (compile_journal::left_out(compile_journal::kModule, journalId)) return VK_NULL_HANDLE;
    VkShaderModule m = VK_NULL_HANDLE;
    compile_journal::Scope journal(compile_journal::kModule, journalId);
    return vkCreateShaderModule(R.device, &ci, nullptr, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

static size_t g_pipeline_cache_saved = 0;

static void load_pipeline_cache() {
    std::vector<uint8_t> data;
    if (const char* e = getenv("SUPERPAPERFLIP_SHADER_CACHE"); !(e && !strcmp(e, "0"))) {
        std::vector<uint8_t> file;
        if (read_whole_file(pipeline_cache_path(), file)) {
            if (unpack_pipeline_cache(file)) data = std::move(file);
            else LOG("[vk] pipeline cache failed its checks: starting empty");
        }
    }
    if (getenv("SUPERPAPERFLIP_NO_PIPELINE_CACHE")) {
        LOG("[vk] pipeline cache off (SUPERPAPERFLIP_NO_PIPELINE_CACHE)");
        return;
    }
    VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    ci.initialDataSize = data.size();
    ci.pInitialData = data.empty() ? nullptr : data.data();
    if (vkCreatePipelineCache(R.device, &ci, nullptr, &R.pipelineCache) != VK_SUCCESS) {
        ci.initialDataSize = 0;
        ci.pInitialData = nullptr;
        VK_CHECK(vkCreatePipelineCache(R.device, &ci, nullptr, &R.pipelineCache));
    }
    size_t held = 0;
    if (!data.empty() && vkGetPipelineCacheData(R.device, R.pipelineCache, &held, nullptr) == VK_SUCCESS) g_pipeline_cache_saved = held;
    if (!data.empty()) LOG("[vk] pipeline cache: %zu KiB", data.size() / 1024);
    if (serial_pipelines()) LOG("[vk] pipelines are created one at a time (%s)", R.driverInfo.c_str());
}

static void save_pipeline_cache_work() {
    if (!R.pipelineCache) return;
    if (const char* e = getenv("SUPERPAPERFLIP_SHADER_CACHE"); e && !strcmp(e, "0")) return;
    std::vector<uint8_t> data;
    {
        std::unique_lock lk(g_pipeline_mutex);
        size_t n = 0;
        if (vkGetPipelineCacheData(R.device, R.pipelineCache, &n, nullptr) != VK_SUCCESS || n < 16 + VK_UUID_SIZE || n > kPcMaxBytes || n == g_pipeline_cache_saved) return;
        data.resize(n);
        if (vkGetPipelineCacheData(R.device, R.pipelineCache, &n, data.data()) != VK_SUCCESS) return;
        data.resize(n);
        if (!compatible_pipeline_cache(data)) return;
    }
    platform::LowPriority low;
    std::string path = pipeline_cache_path(), tmp = path + ".tmp";
    const std::vector<uint8_t> head = pipeline_cache_head(data);
    if (FILE* f = fopen(tmp.c_str(), "wb")) {
        bool ok = fwrite(head.data(), 1, head.size(), f) == head.size() && fwrite(data.data(), 1, data.size(), f) == data.size() && fflush(f) == 0 && fsync(fileno(f)) == 0;
        ok = fclose(f) == 0 && ok;
        if (ok && rename(tmp.c_str(), path.c_str()) == 0) g_pipeline_cache_saved = data.size();
        else remove(tmp.c_str());
    }
}
static BackgroundCheckpoint& pipeline_saver() {
    static BackgroundCheckpoint saver(save_pipeline_cache_work);
    return saver;
}

void save_caches() {
    pipeline_saver().request();
    pipeline_saver().wait_idle();
    spirv_cache_save_and_wait();
}

static std::string g_driver_file;  // the installed driver asked for ("dir/lib"), or ""
static bool g_driver_fallback = false;  // ... but the system's runs (libadrenotools falls back when it can't load it)
namespace { ANativeWindow* present_window_snapshot(); ANativeWindow* drc_window_snapshot(); }

static void load_vulkan() {
    void* lib = nullptr;
#if defined(__aarch64__) && defined(__ANDROID__)
    const char* dir = getenv("SUPERPAPERFLIP_GPU_DRIVER_DIR");
    const char* name = getenv("SUPERPAPERFLIP_GPU_DRIVER_LIB");
    const char* hooks = getenv("SUPERPAPERFLIP_GPU_HOOK_DIR");
    if (dir && *dir && name && *name && hooks && *hooks && !g_driver_fallback) {
        g_driver_file = std::string(dir) + name;
        lib = adrenotools_open_libvulkan(RTLD_NOW | RTLD_LOCAL, ADRENOTOOLS_DRIVER_CUSTOM, nullptr, hooks, dir, name, nullptr, nullptr);
        if (!lib) g_driver_fallback = true;
        LOG("[vk] GPU driver %s%s: %s", dir, name, lib ? "loading" : "could not be loaded, using the system driver");
    }
#endif
    if (!lib) lib = dlopen(native_window::vulkan_library(), RTLD_NOW | RTLD_LOCAL);
    auto gipa = lib ? (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr") : nullptr;
    if (!gipa) fatal("Vulkan is not available");
    volkInitializeCustom(gipa);
}

// true if the installed driver's library is mapped into the process (the driver loads with the instance)
static bool driver_file_mapped() {
    // its directory and file name (the linker may report the path as /data/data/... or /data/user/0/...)
    std::string tail = g_driver_file.substr(g_driver_file.rfind('/', g_driver_file.rfind('/') - 1));
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return true;
    char line[512];
    bool found = false;
    while (!found && fgets(line, sizeof line, f)) found = strstr(line, tail.c_str()) != nullptr;
    fclose(f);
    return found;
}

// the driver's name and version for people: Qualcomm's own version number (as V@0762.24 in its
// build string) and date instead of its four-line build information
static std::string describe_driver(const VkPhysicalDeviceDriverProperties& dp) {
    std::string info = dp.driverInfo;
    if (dp.driverID == VK_DRIVER_ID_QUALCOMM_PROPRIETARY) {
        uint32_t v = R.props.driverVersion;
        char s[96];
        snprintf(s, sizeof s, "Qualcomm Adreno driver v%u.%02u", qualcomm_driver_release(v), v & 0xFFF);
        std::string out = s;
        size_t d = info.find("Date: ");
        if (d != std::string::npos) out += " (" + info.substr(d + 6, info.find('\n', d) - d - 6) + ")";
        return out;
    }
    return std::string(dp.driverName) + (info.empty() ? "" : " " + info.substr(0, info.find('\n')));
}

static bool custom_driver_runs() { return !g_driver_file.empty() && !g_driver_fallback; }

static std::string g_driver_failed_step;

static bool custom_driver_failed(const char* step, const std::string& cause) {
    g_driver_failed_step = step;
    LOG("[vk] GPU driver %s failed at %s (%s): switching to the system driver", g_driver_file.c_str(), step, cause.c_str());
    return false;
}

static std::string vk_result_text(VkResult r) { return "VkResult " + std::to_string((int)r); }

static bool g_display_timing = false, g_present_wait = false;
bool g_store_none = false;
static bool open_device() {
    R.mirrorClampToEdge = R.shaderFloat16 = R.dynamicState = R.pipelineStatistics = false;
    load_vulkan();
    uint32_t apiVersion = VK_API_VERSION_1_0;
    vkEnumerateInstanceVersion(&apiVersion);
    if (apiVersion < VK_API_VERSION_1_1 && custom_driver_runs())
        return custom_driver_failed("vkEnumerateInstanceVersion", "found Vulkan " + std::to_string(VK_API_VERSION_MAJOR(apiVersion)) + "." +
                                                                      std::to_string(VK_API_VERSION_MINOR(apiVersion)) + ", 1.1 required");
    if (apiVersion < VK_API_VERSION_1_1) fatal("Vulkan 1.1 is required (device has %u.%u)", VK_API_VERSION_MAJOR(apiVersion),
                                               VK_API_VERSION_MINOR(apiVersion));
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "SuperPaperFlip";
    app.apiVersion = VK_API_VERSION_1_1;
    const std::vector<const char*> instExts = native_window::instance_extensions();
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = (uint32_t)instExts.size();
    ici.ppEnabledExtensionNames = instExts.data();
    const char* layer = "VK_LAYER_KHRONOS_validation";
    if (getenv("SUPERPAPERFLIP_VK_VALIDATION")) {
        ici.enabledLayerCount = 1;
        ici.ppEnabledLayerNames = &layer;
    }
    if (vkCreateInstance(&ici, nullptr, &R.instance) != VK_SUCCESS) {
        ici.enabledLayerCount = 0;
        VkResult ir = vkCreateInstance(&ici, nullptr, &R.instance);
        if (ir != VK_SUCCESS && custom_driver_runs()) return custom_driver_failed("vkCreateInstance", vk_result_text(ir));
        if (ir != VK_SUCCESS) fatal("vkCreateInstance failed: VkResult %d", (int)ir);
    }
    volkLoadInstance(R.instance);

    uint32_t n = 0;
    VkResult er = vkEnumeratePhysicalDevices(R.instance, &n, nullptr);
    if (!n && custom_driver_runs()) return custom_driver_failed("vkEnumeratePhysicalDevices", er == VK_SUCCESS ? "no Vulkan device" : vk_result_text(er));
    if (!n) fatal("no Vulkan device");
    std::vector<VkPhysicalDevice> pds(n);
    vkEnumeratePhysicalDevices(R.instance, &n, pds.data());
    std::stable_partition(pds.begin(), pds.end(), [](VkPhysicalDevice pd) {
        VkPhysicalDeviceProperties pr{};
        vkGetPhysicalDeviceProperties(pd, &pr);
        return pr.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU;
    });
    std::stable_partition(pds.begin(), pds.end(), [](VkPhysicalDevice pd) {
        VkPhysicalDeviceProperties pr{};
        vkGetPhysicalDeviceProperties(pd, &pr);
        return pr.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    });
    VkSurfaceKHR probeSurface = VK_NULL_HANDLE;
    if (ANativeWindow* presentWindow = present_window_snapshot()) {
        if (native_window::create_surface(R.instance, presentWindow, &probeSurface) != VK_SUCCESS) {
            probeSurface = VK_NULL_HANDLE;
            LOG("[vk] probe surface creation failed: present support untested, the first graphics queue is accepted");
        }
        ANativeWindow_release(presentWindow);
    }
    VkSurfaceKHR drcProbeSurface = VK_NULL_HANDLE;
    if (ANativeWindow* drcWindow = drc_window_snapshot()) {
        if (native_window::create_surface(R.instance, drcWindow, &drcProbeSurface) != VK_SUCCESS) {
            drcProbeSurface = VK_NULL_HANDLE;
            LOG("[vk] probe surface creation failed: its present support is untested");
        }
        ANativeWindow_release(drcWindow);
    }
    const bool probeTested = probeSurface != VK_NULL_HANDLE;
    const bool drcProbeTested = drcProbeSurface != VK_NULL_HANDLE;
    R.queueFamily = UINT32_MAX;
    for (auto pd : pds) {
        VkPhysicalDeviceProperties pr{};
        vkGetPhysicalDeviceProperties(pd, &pr);
        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qf(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qf.data());
        uint32_t fam = UINT32_MAX;
        for (uint32_t i = 0; i < qn && fam == UINT32_MAX; i++) {
            if (!(qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
            if (drcProbeTested) {
                VkBool32 drcPresent = VK_FALSE;
                if (vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, drcProbeSurface, &drcPresent) != VK_SUCCESS || !drcPresent) continue;
            }
            if (probeTested) {
                VkBool32 present = VK_FALSE;
                if (vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, probeSurface, &present) != VK_SUCCESS || !present) continue;
            }
            fam = i;
        }
        LOG("[vk] device: %s (Vulkan %u.%u.%u, vendor %04X device %04X, driver %08X)%s", pr.deviceName,
            VK_API_VERSION_MAJOR(pr.apiVersion), VK_API_VERSION_MINOR(pr.apiVersion), VK_API_VERSION_PATCH(pr.apiVersion),
            pr.vendorID, pr.deviceID, pr.driverVersion,
            fam == UINT32_MAX ? ": no graphics queue with present support, skipped" : probeTested ? "" : ": present support untested");
        if (fam != UINT32_MAX && !R.pd) {
            R.pd = pd;
            R.props = pr;
            R.queueFamily = fam;
        }
    }
    if (!R.pd && custom_driver_runs()) {
        if (probeSurface) vkDestroySurfaceKHR(R.instance, probeSurface, nullptr);
        if (drcProbeSurface) vkDestroySurfaceKHR(R.instance, drcProbeSurface, nullptr);
        return custom_driver_failed("finding a graphics queue that can present", "no suitable queue");
    }
    if (!R.pd) fatal("no Vulkan device with a graphics queue that can present");
    if (probeSurface) vkDestroySurfaceKHR(R.instance, probeSurface, nullptr);
    if (drcProbeSurface) vkDestroySurfaceKHR(R.instance, drcProbeSurface, nullptr);
    LOG("[vk] using: %s, queue family %u", R.props.deviceName, R.queueFamily);
    // which driver actually runs (an installed one may have fallen back to the system's)
    R.driverInfo = R.props.deviceName;
    {
        uint32_t m = 0;
        vkEnumerateDeviceExtensionProperties(R.pd, nullptr, &m, nullptr);
        std::vector<VkExtensionProperties> e(m);
        vkEnumerateDeviceExtensionProperties(R.pd, nullptr, &m, e.data());
        if (R.props.apiVersion >= VK_API_VERSION_1_2 || has_ext(e, VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME)) {
            VkPhysicalDeviceDriverProperties dp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
            VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
            p2.pNext = &dp;
            vkGetPhysicalDeviceProperties2(R.pd, &p2);
            R.driverInfo = describe_driver(dp);
            R.driverID = dp.driverID;
        }
        if (!g_driver_file.empty() && !g_driver_fallback && !driver_file_mapped()) g_driver_fallback = true;
        if (g_driver_fallback && g_driver_failed_step.empty()) LOG("[vk] the installed GPU driver could not be loaded; the system driver runs");
        if (g_driver_fallback && !g_driver_failed_step.empty())
            LOG("[vk] the installed GPU driver failed at %s; the system driver runs", g_driver_failed_step.c_str());
        LOG("[vk] driver: %s (Vulkan %u.%u.%u)", R.driverInfo.c_str(), VK_API_VERSION_MAJOR(R.props.apiVersion),
            VK_API_VERSION_MINOR(R.props.apiVersion), VK_API_VERSION_PATCH(R.props.apiVersion));
    }

    VkPhysicalDeviceFeatures avail{};
    vkGetPhysicalDeviceFeatures(R.pd, &avail);
    VkPhysicalDeviceFeatures& en = R.features;
    en.textureCompressionBC = avail.textureCompressionBC;
    en.textureCompressionASTC_LDR = avail.textureCompressionASTC_LDR;
    en.samplerAnisotropy = avail.samplerAnisotropy;
    en.depthClamp = avail.depthClamp;
    en.depthBiasClamp = avail.depthBiasClamp;
    en.imageCubeArray = avail.imageCubeArray;
    en.independentBlend = avail.independentBlend;
    en.fullDrawIndexUint32 = avail.fullDrawIndexUint32;  // more objects in a draw call
    en.dualSrcBlend = avail.dualSrcBlend;
    en.logicOp = avail.logicOp;
    en.geometryShader = avail.geometryShader;
    en.largePoints = avail.largePoints;
    en.occlusionQueryPrecise = avail.occlusionQueryPrecise;
    en.wideLines = avail.wideLines;
    en.shaderClipDistance = avail.shaderClipDistance;
    en.fragmentStoresAndAtomics = avail.fragmentStoresAndAtomics;
    en.vertexPipelineStoresAndAtomics = avail.vertexPipelineStoresAndAtomics;
    en.shaderStorageImageExtendedFormats = avail.shaderStorageImageExtendedFormats;  // r8 for frame generation

    vkEnumerateDeviceExtensionProperties(R.pd, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> exts(n);
    vkEnumerateDeviceExtensionProperties(R.pd, nullptr, &n, exts.data());
    std::vector<const char*> devExts = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    {  // the device's extensions, once (what a driver offers decides workarounds; e.g. depth clip control)
        std::string all;
        for (auto& e : exts) all += std::string(all.empty() ? "" : " ") + e.extensionName;
        LOG("[vk] device extensions: %s", all.c_str());
    }
    if (has_ext(exts, VK_KHR_SAMPLER_MIRROR_CLAMP_TO_EDGE_EXTENSION_NAME)) {
        devExts.push_back(VK_KHR_SAMPLER_MIRROR_CLAMP_TO_EDGE_EXTENSION_NAME);
        R.mirrorClampToEdge = true;
    }
    g_store_none = has_ext(exts, VK_EXT_LOAD_STORE_OP_NONE_EXTENSION_NAME);
    if (g_store_none) devExts.push_back(VK_EXT_LOAD_STORE_OP_NONE_EXTENSION_NAME);
    g_display_timing = has_ext(exts, VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME);
    if (g_display_timing) devExts.push_back(VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME);
    if (has_ext(exts, "VK_KHR_portability_subset")) devExts.push_back("VK_KHR_portability_subset");

    // frame generation runs 16-bit float shaders where the GPU supports them
    VkPhysicalDeviceShaderFloat16Int8Features f16{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES};
    if (has_ext(exts, VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        f2.pNext = &f16;
        vkGetPhysicalDeviceFeatures2(R.pd, &f2);
        f16.pNext = nullptr;
        f16.shaderInt8 = VK_FALSE;
        if (f16.shaderFloat16) {
            devExts.push_back(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME);
            R.shaderFloat16 = true;
        }
    }

    VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR statistics{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR};
    if (const char* e = getenv("SUPERPAPERFLIP_PIPELINE_STATISTICS"); e && *e == '1' && has_ext(exts, VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &statistics};
        vkGetPhysicalDeviceFeatures2(R.pd, &f2);
        R.pipelineStatistics = statistics.pipelineExecutableInfo;
        if (R.pipelineStatistics) devExts.push_back(VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);
    }

    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT dynamicState{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT};
    if (const char* e = getenv("SUPERPAPERFLIP_NO_DYNAMIC_STATE"); !(e && *e == '1') && has_ext(exts, VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &dynamicState};
        vkGetPhysicalDeviceFeatures2(R.pd, &f2);
        R.dynamicState = dynamicState.extendedDynamicState;
        if (R.dynamicState) devExts.push_back(VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME);
    }

    VkPhysicalDevicePresentIdFeaturesKHR presentId{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR};
    VkPhysicalDevicePresentWaitFeaturesKHR presentWait{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR, &presentId};
    if (native_window::kHiddenBlocks && has_ext(exts, VK_KHR_PRESENT_ID_EXTENSION_NAME) && has_ext(exts, VK_KHR_PRESENT_WAIT_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &presentWait};
        vkGetPhysicalDeviceFeatures2(R.pd, &f2);
        g_present_wait = presentId.presentId && presentWait.presentWait;
    }
    if (g_present_wait) devExts.insert(devExts.end(), {VK_KHR_PRESENT_ID_EXTENSION_NAME, VK_KHR_PRESENT_WAIT_EXTENSION_NAME});

    const float prio = 1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = R.queueFamily;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    di.enabledExtensionCount = (uint32_t)devExts.size();
    di.ppEnabledExtensionNames = devExts.data();
    di.pEnabledFeatures = &en;
    if (R.shaderFloat16) di.pNext = &f16;
    if (g_present_wait) {
        presentId.pNext = (void*)di.pNext;
        di.pNext = &presentWait;
    }
    if (R.dynamicState) {
        dynamicState.pNext = const_cast<void*>(di.pNext);
        di.pNext = &dynamicState;
    }
    if (R.pipelineStatistics) {
        statistics.pNext = (void*)di.pNext;
        di.pNext = &statistics;
    }
    VkResult dr = vkCreateDevice(R.pd, &di, nullptr, &R.device);
    if (dr != VK_SUCCESS && custom_driver_runs()) return custom_driver_failed("vkCreateDevice", vk_result_text(dr));
    if (dr == VK_ERROR_DEVICE_LOST) vk_note_device_lost();
    if (dr != VK_SUCCESS) fatal("vkCreateDevice failed: VkResult %d", (int)dr);
    volkLoadDevice(R.device);
    vkGetDeviceQueue(R.device, R.queueFamily, 0, &R.queue);

    VmaVulkanFunctions vf{};
    vf.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    vf.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo vi{};
    vi.pVulkanFunctions = &vf;
    vi.vulkanApiVersion = VK_API_VERSION_1_1;
    vi.physicalDevice = R.pd;
    vi.device = R.device;
    vi.instance = R.instance;
    // 64 MB blocks instead of 256 MB: with textures freed (evict_unused_textures) most blocks stayed
    // partly used, and a block goes back to the system only when empty
    vi.preferredLargeHeapBlockSize = low_memory() ? 8ull << 20 : 64ull << 20;
    VK_CHECK(vmaCreateAllocator(&vi, &R.vma));

    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = R.queueFamily;
    VK_CHECK(vkCreateCommandPool(R.device, &pi, nullptr, &R.cmdPool));
    LOG("[vk] command recording: %s", rec::enabled() ? "record thread" : "direct");

    load_pipeline_cache();
    // an installed driver: note its pipeline cache in its folder, so removing the driver removes it too (GpuDrivers.java)
    if (!g_driver_file.empty() && !g_driver_fallback) {
        std::string note = g_driver_file.substr(0, g_driver_file.rfind('/') + 1) + ".pipeline_cache";
        if (FILE* f = fopen(note.c_str(), "w")) {
            fputs(pipeline_cache_path().c_str(), f);
            fclose(f);
        }
    }
    LOG("[vk] device: %s (Vulkan %u.%u.%u, driver %08X); BC %s, aniso %s, depth clamp %s, cube arrays %s, mirror-clamp %s, uniform range %u",
        R.props.deviceName, VK_API_VERSION_MAJOR(R.props.apiVersion), VK_API_VERSION_MINOR(R.props.apiVersion),
        VK_API_VERSION_PATCH(R.props.apiVersion), R.props.driverVersion, en.textureCompressionBC ? "yes" : "no (unpacked)",
        en.samplerAnisotropy ? "yes" : "no", en.depthClamp ? "yes" : "no", en.imageCubeArray ? "yes" : "no",
        R.mirrorClampToEdge ? "yes" : "no", R.props.limits.maxUniformBufferRange);
    return true;
}

static void create_device() {
    if (open_device()) return;
    if (R.instance) vkDestroyInstance(R.instance, nullptr);
    R.instance = VK_NULL_HANDLE;
    R.pd = VK_NULL_HANDLE;
    R.device = VK_NULL_HANDLE;
    R.driverID = (VkDriverId)0;
    g_driver_fallback = true;
    open_device();
}

// ---------------------------------------------------------------- presentation
namespace {
// Graphics > Advanced > VSync on: FIFO always (frames wait for the display's refresh), for devices whose
// mailbox presentation falls out of step with the display (a slideshow). Off: mailbox where offered
std::atomic<bool> g_vsync{false}, g_vsync_chosen{false}, g_has_mailbox{true}, g_has_immediate{false};
std::atomic<int> g_vsync_rate{0};     // the pictures a second for which it is on as long as the player has not chosen, 0: off
std::atomic<uint64_t> g_told_cycle{0};  // by gamescope, 0: nothing yet
bool vsync_by_rate() {
    const int rate = g_vsync_rate.load();
    const uint64_t cycle = g_told_cycle.load();
    return rate && (!cycle || 1e9 / (double)cycle >= rate * 0.998);
}
// runtime/shaders/present.vert and .frag, compiled to SPIR-V at build time
const uint32_t kPresentVS[] = {
#include "present.vert.inc"
};
const uint32_t kPresentFS[] = {
#include "present.frag.inc"
};
const uint32_t kPresentPlainFS[] = {
#include "present_plain.frag.inc"
};
const uint32_t kBetweenFS[] = {
#include "present_between.frag.inc"
};
const uint32_t kTilesVS[] = {
#include "present_tiles.vert.inc"
};
const uint32_t kBetweenPlainFS[] = {
#include "present_between_plain.frag.inc"
};

struct PresentPipelines {
    VkPipeline full = VK_NULL_HANDLE, plain = VK_NULL_HANDLE;  // plain: neither sharpens nor changes colours
    explicit operator bool() const { return full; }
    VkPipeline copy() const { return plain ? plain : full; }  // full can do it too, if the driver does not take the other
    struct Tiles {
        VkPipeline calm = VK_NULL_HANDLE, rough = VK_NULL_HANDLE;
    };
    Tiles between, betweenPlain;  // the same for the pictures of between.h, once there are any: see present_tiles.vert
};

struct Swapchain {
    ANativeWindow* window = nullptr;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR sc = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    VkExtent2D window_size{};  // larger than extent if the window system enlarges what is drawn
    bool page = false;         // one of the app is drawn, not the game
    VkExtent2D game{};         // the size of the game's picture
    float shape = 1;           // and its width / height as it is to be seen
    int turn = 0;
    bool turnOnly = false;
    std::vector<VkImage> images;
    std::vector<VkImageView> views;
    std::vector<VkFramebuffer> fbs;
    uint64_t life = 0;
    std::vector<VkSemaphore> renderDone;  // per image
    VkRenderPass pass = VK_NULL_HANDLE;
    PresentPipelines pipeline;
    VkRenderPass passNoClear = VK_NULL_HANDLE;
    PresentPipelines pipelineNoClear;
    std::vector<VkFramebuffer> fbsNoClear;
    uint64_t generation = 0;
    bool stale = false;  // out of date: recreate before the next present
    bool surfaceLost = false;
    bool fifo = false, covered = false;
    uint64_t shownId = 0, seenId = 0, drawnBefore = 0;
    int64_t seenAt = 0, wished[16] = {}, behind = INT64_MAX;
    uint32_t atOnce = 1;
    // the second window: an image acquired with a fence, drawn into only once the fence says it is free
    VkFence acquireFence = VK_NULL_HANDLE;
    bool acquirePending = false;
    uint32_t acquiredIdx = 0;
};
Swapchain g_sc;
Swapchain g_sc_drc;  // the second picture on a second display (dual-screen devices), if the app gives one
std::mutex g_window_mutex;  // g_sc, g_sc_drc and the layout; held by the render thread while presenting
std::unique_lock<std::mutex> window_for_drawing() {
    const frame_log::Timed timed(frame_log::g_window);
    return std::unique_lock<std::mutex>(g_window_mutex);
}
ANativeWindow* present_window_snapshot() {
    std::lock_guard<std::mutex> wl(g_window_mutex);
    if (g_sc.window) ANativeWindow_acquire(g_sc.window);
    return g_sc.window;
}
ANativeWindow* drc_window_snapshot() {
    std::lock_guard<std::mutex> wl(g_window_mutex);
    if (g_sc_drc.window) ANativeWindow_acquire(g_sc_drc.window);
    return g_sc_drc.window;
}
ScreenRect g_tv_rect, g_drc_rect;
bool g_drc_visible = false;
std::vector<VkSemaphore> g_acquire_free;
VkDescriptorSetLayout g_present_dsl = VK_NULL_HANDLE;
VkPipelineLayout g_present_layout = VK_NULL_HANDLE;
VkShaderModule g_present_vs = VK_NULL_HANDLE, g_present_fs = VK_NULL_HANDLE, g_present_plain_fs = VK_NULL_HANDLE;

template <size_t N> VkShaderModule make_module(const uint32_t (&spv)[N]) { return create_module(spv, sizeof spv); }

constexpr uint32_t kBetweenImages = 5;
// The push constants of present.vert and present.frag; what begins with `cells` only for a moment between two pictures.
struct PresentNumbers {
    float rect[4] = {0, 0, 1, 1};  // x, y, width, height within the window, 0..1
    float srgb = 0, sharpness = 0, unused[2] = {};
    float turn[2] = {1, 0}, unused_too[2] = {};  // cosine, sine
    float part[4] = {};  // x, y, width, height of the picture that are shown, in pixels
    float television = 0, lines = 0, shown[2] = {};
    float cells[2] = {}, step[2] = {};
    float time = 0, before[2] = {}, all_looked_up = 0;
};
constexpr uint32_t kPresentBytes = offsetof(PresentNumbers, cells);
static_assert(offsetof(PresentNumbers, turn) == 32 && offsetof(PresentNumbers, part) == 48 && offsetof(PresentNumbers, television) == 64 && kPresentBytes == 80 && sizeof(PresentNumbers) == 112);
struct {
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE, plain_fs = VK_NULL_HANDLE;
    VkSampler exact = VK_NULL_HANDLE;
} g_between_gpu;

void create_present_objects() {
    g_present_vs = make_module(kPresentVS);
    g_present_fs = make_module(kPresentFS);
    g_present_plain_fs = make_module(kPresentPlainFS);
    VkDescriptorSetLayoutBinding b{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = 1;
    dl.pBindings = &b;
    VK_CHECK(vkCreateDescriptorSetLayout(R.device, &dl, nullptr, &g_present_dsl));
    VkPushConstantRange pc{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, kPresentBytes};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &g_present_dsl;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &pc;
    VK_CHECK(vkCreatePipelineLayout(R.device, &pl, nullptr, &g_present_layout));
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = 0.25f;
    VK_CHECK(vkCreateSampler(R.device, &si, nullptr, &R.linearClamp));
}

VkPipeline create_present_pipeline(VkRenderPass pass, VkShaderModule fragment, uint64_t fragmentId, VkPipelineLayout layout, VkShaderModule tiles = VK_NULL_HANDLE, bool rough = false) {
    if (!g_present_vs || !fragment) return VK_NULL_HANDLE;
    const uint32_t numbers[2] = {between::kTile, rough};
    const VkSpecializationMapEntry entries[2] = {{0, 0, 4}, {1, 4, 4}};
    const VkSpecializationInfo constants{2, entries, sizeof numbers, numbers};
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                             {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = tiles ? tiles : g_present_vs;
    if (tiles) st[0].pSpecializationInfo = &constants;
    st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = fragment;
    st[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = tiles ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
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
    const VkPipelineDepthStencilStateCreateInfo zs{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    pi.pDepthStencilState = &zs;
    pi.pColorBlendState = &cb;
    pi.pDynamicState = &ds;
    pi.layout = layout;
    pi.renderPass = pass;
    const uint64_t ids[3]{tiles ? compile_journal::module_id(kTilesVS, sizeof kTilesVS) : compile_journal::module_id(kPresentVS, sizeof kPresentVS), fragmentId, rough};
    const uint64_t journalId = compile_journal::pipeline_id(ids, tiles ? 3 : 2);
    if (compile_journal::left_out(compile_journal::kPipeline, journalId)) return VK_NULL_HANDLE;
    VkPipeline p = VK_NULL_HANDLE;
    VkResult r;
    {
        compile_journal::Scope journal(compile_journal::kPipeline, journalId);
        r = create_graphics_pipeline(&pi, &p);
    }
    if (r != VK_SUCCESS) {
        LOG("[gfx] a pipeline for the screen could not be made: %d", (int)r);
        return VK_NULL_HANDLE;
    }
    return p;
}

PresentPipelines create_present_pipelines(VkRenderPass pass) {
    return {create_present_pipeline(pass, g_present_fs, compile_journal::module_id(kPresentFS, sizeof kPresentFS), g_present_layout),
            create_present_pipeline(pass, g_present_plain_fs, compile_journal::module_id(kPresentPlainFS, sizeof kPresentPlainFS), g_present_layout)};
}

bool create_between_pipelines(PresentPipelines& to, VkRenderPass pass) {
    auto& g = g_between_gpu;
    if (!g.layout) {
        g.vs = make_module(kTilesVS), g.fs = make_module(kBetweenFS), g.plain_fs = make_module(kBetweenPlainFS);
        VkDescriptorSetLayoutBinding b[kBetweenImages]{};
        for (uint32_t n = 0; n < kBetweenImages; ++n) b[n] = {n, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dl.bindingCount = kBetweenImages, dl.pBindings = b;
        VK_CHECK(vkCreateDescriptorSetLayout(R.device, &dl, nullptr, &g.dsl));
        const VkPushConstantRange pc{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PresentNumbers)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1, pl.pSetLayouts = &g.dsl, pl.pushConstantRangeCount = 1, pl.pPushConstantRanges = &pc;
        VK_CHECK(vkCreatePipelineLayout(R.device, &pl, nullptr, &g.layout));
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VK_CHECK(vkCreateSampler(R.device, &si, nullptr, &g.exact));
    }
    static const bool refused = getenv("SUPERPAPERFLIP_BETWEEN_NO_SHADERS") != nullptr;  // for tests: the driver takes all but one
    const uint64_t full = compile_journal::module_id(kPresentFS, sizeof kPresentFS), plain = compile_journal::module_id(kPresentPlainFS, sizeof kPresentPlainFS);
    const PresentPipelines::Tiles sharp = {create_present_pipeline(pass, g_present_fs, full, g.layout, g.vs, false),
                                           refused ? VK_NULL_HANDLE : create_present_pipeline(pass, g.fs, compile_journal::module_id(kBetweenFS, sizeof kBetweenFS), g.layout, g.vs, true)};
    const PresentPipelines::Tiles copied = {create_present_pipeline(pass, g_present_plain_fs, plain, g.layout, g.vs, false),
                                            create_present_pipeline(pass, g.plain_fs, compile_journal::module_id(kBetweenPlainFS, sizeof kBetweenPlainFS), g.layout, g.vs, true)};
    const bool all = g.vs && sharp.calm && sharp.rough && copied.calm && copied.rough;
    if (all) to.between = sharp, to.betweenPlain = copied;
    else
        for (const VkPipeline one : {sharp.calm, sharp.rough, copied.calm, copied.rough}) vkDestroyPipeline(R.device, one, nullptr);
    return all;
}

void destroy_swapchain_objects(Swapchain& sc) {
    if (sc.acquirePending) {  // (an image acquired, not drawn yet: its fence settles first)
        if (vkWaitForFences(R.device, 1, &sc.acquireFence, VK_TRUE, 200 * 1000000ull) == VK_SUCCESS) {
            vkResetFences(R.device, 1, &sc.acquireFence);
        } else {
            vkDestroyFence(R.device, sc.acquireFence, nullptr);
            sc.acquireFence = VK_NULL_HANDLE;
        }
        sc.acquirePending = false;
    }
    sc.life++;
    for (auto fb : sc.fbs) vkDestroyFramebuffer(R.device, fb, nullptr);
    for (auto fb : sc.fbsNoClear) vkDestroyFramebuffer(R.device, fb, nullptr);
    for (auto v : sc.views) vkDestroyImageView(R.device, v, nullptr);
    for (auto s : sc.renderDone) vkDestroySemaphore(R.device, s, nullptr);
    sc.fbs.clear();
    sc.fbsNoClear.clear();
    sc.views.clear();
    sc.renderDone.clear();
    sc.images.clear();
}

void swapchain_failed(Swapchain& sc, VkResult r) {
    sc.stale = true;
    if (r == VK_ERROR_SURFACE_LOST_KHR) sc.surfaceLost = true;
}

void destroy_swapchain(Swapchain& sc, bool keepSurface) {
    destroy_swapchain_objects(sc);
    if (sc.sc) vkDestroySwapchainKHR(R.device, sc.sc, nullptr);
    sc.sc = VK_NULL_HANDLE;
    if (!keepSurface && sc.surface) {
        vkDestroySurfaceKHR(R.instance, sc.surface, nullptr);
        sc.surface = VK_NULL_HANDLE;
        sc.surfaceLost = false;
    }
}

static bool no_60hz_request() {
    static const bool off = getenv("SUPERPAPERFLIP_NO_60HZ") != nullptr;
    return off;
}
static int g_between = 0;  // between::times() for this frame; not with Lossless.dll at once
static bool gen_on() { return g_between || fg::loaded(); }
static int gen_multiplier() { return g_between ? g_between : fg::config().multiplier; }
static bool gen_paced() { return gen_on() && (gen_multiplier() > 2 || native_window::kAsksTimes || native_window::mailbox_never_tears() || g_present_wait || g_display_timing); }
static std::atomic<int64_t> g_game_step{16'683'333};  // from one of the pictures of the game to the next
static float g_rate_requested = -1.0f;
static void request_display_rate(ANativeWindow* window, bool force) {
    if (!window) return;
    const int shown = (int)((1'000'000'000 / 60 + g_game_step / 2) / g_game_step) * 60;
    float rate;
    int8_t compat = ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT;
    if (gen_on()) {
        rate = (float)(shown * gen_multiplier());
        compat = ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_FIXED_SOURCE;
    } else {
        rate = no_60hz_request() ? 0.0f : (float)std::max(60, shown);
    }
    static const float testRate = getenv("SUPERPAPERFLIP_DISPLAY_RATE") ? (float)atof(getenv("SUPERPAPERFLIP_DISPLAY_RATE")) : 0.0f;
    if (testRate > 0) {
        rate = testRate;
        compat = ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_FIXED_SOURCE;
    }
    if (!force && rate == g_rate_requested) return;
    g_rate_requested = rate;
    ANativeWindow_setFrameRate(window, rate, compat);
    LOG("[vk] display rate requested: %.0f Hz%s", rate, gen_on() ? " (frame generation)" : "");
}

bool turned_here() {
    static const char* e = getenv("SUPERPAPERFLIP_DRC_TURN");
    return native_window::kTurned && !(e && *e && std::atoi(e) == 0);
}
int quarter_turns(const VkSurfaceCapabilitiesKHR& caps) {
    if (!(caps.supportedTransforms & caps.currentTransform)) return 0;
    return caps.currentTransform == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ? 1 : caps.currentTransform == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ? 2
         : caps.currentTransform == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR ? 3 : 0;
}
VkExtent2D turned(VkExtent2D e, int turn) { return turn & 1 ? VkExtent2D{e.height, e.width} : e; }
VkRect2D turned(const VkRect2D& r, VkExtent2D window, int turn) {
    const int32_t x = r.offset.x, y = r.offset.y;
    const int32_t right = (int32_t)(window.width - r.extent.width) - x, below = (int32_t)(window.height - r.extent.height) - y;
    const VkOffset2D at[4] = {{x, y}, {below, x}, {right, below}, {y, right}};
    return {at[turn], turned(r.extent, turn)};
}
void look_for_turn(Swapchain& sc) {
    if (!turned_here() || !sc.sc || sc.stale) return;
    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(R.pd, sc.surface, &caps) == VK_SUCCESS && quarter_turns(caps) != sc.turn) sc.stale = sc.turnOnly = true;
}

VkExtent2D drawn_size(const Swapchain& sc, VkExtent2D window);

// g_window_mutex held; true if a swapchain is ready. `main`: the game window (frame generation
// presents there); else the second display
bool ensure_swapchain(Swapchain& sc, bool main = true) {
    if (!sc.window) return false;
    if (main && sc.sc && !sc.stale) {
        const VkExtent2D size = drawn_size(sc, sc.window_size);
        sc.stale = size.width != sc.extent.width || size.height != sc.extent.height;
    }
    if (sc.sc && !sc.stale) return true;
    const bool turnOnly = std::exchange(sc.turnOnly, false);
    VkSwapchainKHR oldSc = VK_NULL_HANDLE;
    auto retireOld = [&] { if (oldSc) vkDestroySwapchainKHR(R.device, oldSc, nullptr); };
    if (sc.sc) {
        wait_record_idle(false);
        std::lock_guard<std::mutex> lk(R.queueMutex);
        vkQueueWaitIdle(R.queue);
        destroy_swapchain_objects(sc);
        oldSc = sc.sc;
        sc.sc = VK_NULL_HANDLE;
    }
    if (sc.surfaceLost) {
        if (oldSc) LOG("[vk] %ssurface lost: made again", main ? "" : "second display ");
        retireOld();
        oldSc = VK_NULL_HANDLE;
        destroy_swapchain(sc, false);
    }
    if (!sc.surface) {
        if (native_window::create_surface(R.instance, sc.window, &sc.surface) != VK_SUCCESS) { retireOld(); return false; }
        VkBool32 ok = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(R.pd, R.queueFamily, sc.surface, &ok);
        if (!ok) LOG("[vk] warning: queue family %u reports no present support", R.queueFamily);
    }
    if (main) request_display_rate(sc.window, true);
    VkSurfaceCapabilitiesKHR caps{};
    if (const VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(R.pd, sc.surface, &caps); r == VK_ERROR_SURFACE_LOST_KHR) {
        swapchain_failed(sc, r);
        retireOld();
        return false;
    }
    uint32_t n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(R.pd, sc.surface, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(R.pd, sc.surface, &n, fmts.data());
    if (fmts.empty()) { retireOld(); return false; }
    VkSurfaceFormatKHR fmt = fmts[0];
    for (auto& f : fmts)
        if ((f.format == VK_FORMAT_R8G8B8A8_UNORM || f.format == VK_FORMAT_B8G8R8A8_UNORM) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            fmt = f;
            if (sc.format == VK_FORMAT_UNDEFINED || f.format == sc.format) break;
        }
    // the window's size in its current orientation; the compositor applies any rotation not drawn here
    VkExtent2D ext = native_window::extent(sc.window, caps);
    if (!ext.width || !ext.height) { retireOld(); return false; }
    sc.window_size = ext;
    if (main) ext = drawn_size(sc, ext);
    vkGetPhysicalDeviceSurfacePresentModesKHR(R.pd, sc.surface, &n, nullptr);
    std::vector<VkPresentModeKHR> modes(n);
    vkGetPhysicalDeviceSurfacePresentModesKHR(R.pd, sc.surface, &n, modes.data());
    // the game paces itself: don't let presentation block it.
    // With frame generation the present thread paces the frames and each one must be shown: FIFO.
    const auto offers = [&](VkPresentModeKHR m) { return std::find(modes.begin(), modes.end(), m) != modes.end(); };
    if (main) {
        g_has_mailbox = offers(VK_PRESENT_MODE_MAILBOX_KHR);
        g_has_immediate = offers(VK_PRESENT_MODE_IMMEDIATE_KHR);
    }
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    const bool vsync = g_vsync_chosen.load() ? g_vsync.load() : vsync_by_rate();
    if (native_window::kCanTear && g_vsync_chosen.load() && !g_vsync.load() && !(main && gen_on()) && offers(VK_PRESENT_MODE_IMMEDIATE_KHR)) mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    for (auto m : modes)
        if (m == VK_PRESENT_MODE_MAILBOX_KHR && (native_window::mailbox_never_tears() || (!(main && gen_on()) && !(vsync && (main || !native_window::kHiddenBlocks))))) mode = m;

    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = sc.surface;
    ci.minImageCount = std::max(caps.minImageCount, !main || !gen_paced() || mode != VK_PRESENT_MODE_FIFO_KHR ? 3u : gen_multiplier() > 2 ? 10u : 6u);
    if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
    ci.imageFormat = fmt.format;
    ci.imageColorSpace = fmt.colorSpace;
    const int turn = !main && turned_here() ? quarter_turns(caps) : 0;
    ci.imageExtent = turned(ext, turn);
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                                                                                        : caps.currentTransform;
    if (turn) ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;  // Android often offers only INHERIT
    for (VkCompositeAlphaFlagBitsKHR a : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
                                          VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR})
        if (caps.supportedCompositeAlpha & a) {
            ci.compositeAlpha = a;
            break;
        }
    ci.presentMode = mode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = oldSc;
    if (const VkResult r = vkCreateSwapchainKHR(R.device, &ci, nullptr, &sc.sc); r != VK_SUCCESS) {
        sc.sc = VK_NULL_HANDLE;
        swapchain_failed(sc, r);
        retireOld();
        return false;
    }
    retireOld();
    if (!turnOnly || ext.width != sc.extent.width || ext.height != sc.extent.height) sc.generation++;
    if (sc.format != fmt.format) {
        if (sc.pass) vkDestroyRenderPass(R.device, sc.pass, nullptr);
        if (sc.passNoClear) vkDestroyRenderPass(R.device, sc.passNoClear, nullptr);
        for (const PresentPipelines& p : {sc.pipeline, sc.pipelineNoClear})
            for (VkPipeline one : {p.full, p.plain, p.between.calm, p.between.rough, p.betweenPlain.calm, p.betweenPlain.rough}) vkDestroyPipeline(R.device, one, nullptr);
        auto make_pass = [&](VkAttachmentLoadOp loadOp, VkRenderPass& pass, PresentPipelines& pipe) {
            VkAttachmentDescription a{};
            a.format = fmt.format; a.samples = VK_SAMPLE_COUNT_1_BIT;
            a.loadOp = loadOp; a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; a.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
            VkSubpassDescription sp{};
            sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount = 1; sp.pColorAttachments = &ref;
            VkSubpassDependency dep{VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0};
            VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
            rp.attachmentCount = 1; rp.pAttachments = &a; rp.subpassCount = 1; rp.pSubpasses = &sp; rp.dependencyCount = 1; rp.pDependencies = &dep;
            VK_CHECK(vkCreateRenderPass(R.device, &rp, nullptr, &pass));
            pipe = create_present_pipelines(pass);
        };
        make_pass(VK_ATTACHMENT_LOAD_OP_CLEAR, sc.pass, sc.pipeline);
        make_pass(VK_ATTACHMENT_LOAD_OP_DONT_CARE, sc.passNoClear, sc.pipelineNoClear);
        sc.format = fmt.format;
    }
    sc.extent = ext;
    sc.turn = turn;
    vkGetSwapchainImagesKHR(R.device, sc.sc, &n, nullptr);
    sc.images.resize(n);
    vkGetSwapchainImagesKHR(R.device, sc.sc, &n, sc.images.data());
    for (VkImage img : sc.images) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fmt.format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView v;
        VK_CHECK(vkCreateImageView(R.device, &vi, nullptr, &v));
        sc.views.push_back(v);
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = sc.pass;
        fi.attachmentCount = 1;
        fi.pAttachments = &v;
        fi.width = ci.imageExtent.width;
        fi.height = ci.imageExtent.height;
        fi.layers = 1;
        VkFramebuffer fb;
        VK_CHECK(vkCreateFramebuffer(R.device, &fi, nullptr, &fb));
        sc.fbs.push_back(fb);
        fi.renderPass = sc.passNoClear; VkFramebuffer fbNc;
        VK_CHECK(vkCreateFramebuffer(R.device, &fi, nullptr, &fbNc)); sc.fbsNoClear.push_back(fbNc);
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkSemaphore s;
        VK_CHECK(vkCreateSemaphore(R.device, &si, nullptr, &s));
        sc.renderDone.push_back(s);
    }
    sc.stale = sc.covered = false;
    sc.fifo = mode == VK_PRESENT_MODE_FIFO_KHR;
    sc.shownId = sc.seenId = 0;
    sc.behind = INT64_MAX;
    sc.seenAt = std::chrono::steady_clock::now().time_since_epoch() / std::chrono::nanoseconds(1);
    sc.atOnce = n > caps.minImageCount ? n - caps.minImageCount + 1 : 1;
    LOG("[vk] %sswapchain %ux%u, %u images, format %d, %s, display transform %d%s, generation %llu", main ? "" : "second display ", ext.width, ext.height, n, (int)fmt.format,
        mode == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox" : mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "immediate" : "fifo", (int)caps.currentTransform, turn ? " (drawn turned)" : "", (unsigned long long)sc.generation);
    return true;
}

constexpr uint64_t kCoveredAfter = 100 * 1000000ull;
// `mayWait`: so many pictures may still wait for the display
bool takes_picture(Swapchain& sc, uint64_t waitNs, uint64_t mayWait = 0) {
    if (native_window::covered(sc.window)) return false;
    if (!g_present_wait || !sc.fifo || sc.shownId <= mayWait) return true;
    const VkResult r = vkWaitForPresentKHR(R.device, sc.sc, sc.shownId - mayWait, sc.covered ? 0 : waitNs);
    if ((r == VK_TIMEOUT) != sc.covered && (waitNs || r != VK_TIMEOUT)) {
        sc.covered = r == VK_TIMEOUT;
        LOG("[vk] the window %s", sc.covered ? "is covered: the game goes on without it" : "is seen again");
    }
    return r != VK_TIMEOUT;
}
uint64_t next_shown_id(Swapchain& sc) { return g_present_wait ? ++sc.shownId : 0; }
uint64_t show_drawn(Swapchain& sc, uint32_t image, uint64_t submission, std::atomic<VkResult>& failed, bool count, uint32_t timingId = 0, int64_t desired = 0) {
    const uint64_t before = std::exchange(sc.drawnBefore, submission), after = native_window::kAsksTimes ? before : 0;
    enqueue_record_present({sc.sc, image, timingId, sc.renderDone[image], next_shown_id(sc), desired}, after, &failed, count);
    return after;
}

// how the picture fills its rect (the app's setting): 0 keeps its aspect ratio with bars,
// 1 stretches it over the rect, 2 fills the rect keeping the aspect ratio (the overflow is cut)
// 3 shows more of the game (seen()): what is left of the rect has bars
std::atomic<int> g_tv_aspect{0};
int fit_mode() { return g_tv_aspect % 3; }
// rect for an image of aspect `a` in the given pixel rect, in 0..1 units of a window of `ext`
void fit(const ScreenRect& r, float a, float out[4], VkExtent2D ext, int mode = 0) {
    float W = (float)ext.width, H = (float)ext.height;
    float x = r.x, y = r.y, w = r.w, h = r.h;
    if (w <= 0 || h <= 0) { x = 0; y = 0; w = W; h = H; }
    bool wider = w / h > a;
    if (mode == 0 ? wider : mode == 2 ? !wider : false) { x += (w - h * a) / 2; w = h * a; }
    else if (mode != 1) { y += (h - w / a) / 2; h = w / a; }
    out[0] = x / W; out[1] = y / H; out[2] = w / W; out[3] = h / H;
}

bool raspberry_pi4() { return R.props.vendorID == 0x14E4 && R.props.deviceID == 0xBE485FD3; }

// The Raspberry Pi 4 needs about as long to enlarge the game's picture as to draw it. The window system can do it on the way to
// the display, a little softer than our shader.
// So the window's picture is as large as the game's there, with the same bars beside it.
VkExtent2D drawn_size(const Swapchain& sc, VkExtent2D window) {
    const VkExtent2D game = sc.game;
    if (!raspberry_pi4() || looks::enlarges() || looks::television() > 0 || !native_window::window_system_enlarges(sc.window) || sc.page || fg::loaded() || g_drc_visible || g_tv_rect.w || !game.width) return window;
    float at[4];
    fit({}, sc.shape, at, window, fit_mode());
    const auto with_bars = [](uint32_t size, float share) { return uint32_t(int(size) + 2 * int(std::lround(size * (1 / share - 1) / 2))); };
    const VkExtent2D size{with_bars(game.width, at[2]), with_bars(game.height, at[3])};
    return size.width <= window.width && size.height <= window.height ? size : window;
}
void note_game(Swapchain& sc) { sc.game = R.tv.img.image ? R.tv.part.extent : VkExtent2D{}, sc.shape = R.tv.shape; }
// of the game's picture, in the pixels of the window's
float picture_shape(const Swapchain& sc, VkExtent2D drawn) {
    return R.tv.shape * drawn.width / sc.window_size.width * sc.window_size.height / drawn.height;
}
float picture_shape(const Swapchain& sc) { return picture_shape(sc, sc.extent); }

float own_shape(const Screen& scr) { return (float)scr.part.extent.width / scr.part.extent.height; }

struct TrimRect { int x0 = 0, y0 = 0, x1 = 0, y1 = 0; };
TrimRect trim_pixels(float x, float y, float w, float h, const TrimRect& scissor) {
    constexpr float e = 5e-3f;
    if (!(w > 0) || !(h > 0) || !std::isfinite(x + y + w + h)) return {};
    TrimRect r{int(std::floor(x - 0.5f + e)) + 1, int(std::floor(y - 0.5f + e)) + 1, int(std::ceil(x + w - 0.5f - e)),
               int(std::ceil(y + h - 0.5f - e))};
    r.x0 = std::max(r.x0, scissor.x0), r.y0 = std::max(r.y0, scissor.y0);
    r.x1 = std::min(r.x1, scissor.x1), r.y1 = std::min(r.y1, scissor.y1);
    if (r.x1 <= r.x0 || r.y1 <= r.y0) return {};
    return r;
}
TrimRect trim_outer(float x, float y, float w, float h, const TrimRect& scissor) {
    if (!(w > 0) || !(h > 0) || !std::isfinite(x + y + w + h)) return {};
    TrimRect r{int(std::floor(x)) - 1, int(std::floor(y)) - 1, int(std::ceil(x + w)) + 1, int(std::ceil(y + h)) + 1};
    r.x0 = std::max(r.x0, scissor.x0), r.y0 = std::max(r.y0, scissor.y0);
    r.x1 = std::min(r.x1, scissor.x1), r.y1 = std::min(r.y1, scissor.y1);
    if (r.x1 <= r.x0 || r.y1 <= r.y0) return {};
    return r;
}
bool trim_covers(const std::vector<TrimRect>& opaque, const TrimRect& region) {
    if (region.x1 <= region.x0 || region.y1 <= region.y0) return true;
    if (opaque.empty()) return false;
    std::vector<int> xs{region.x0, region.x1}, ys{region.y0, region.y1};
    for (const auto& r : opaque) {
        if (r.x1 <= r.x0 || r.y1 <= r.y0) continue;
        xs.push_back(std::clamp(r.x0, region.x0, region.x1)), xs.push_back(std::clamp(r.x1, region.x0, region.x1));
        ys.push_back(std::clamp(r.y0, region.y0, region.y1)), ys.push_back(std::clamp(r.y1, region.y0, region.y1));
    }
    std::sort(xs.begin(), xs.end()), xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::sort(ys.begin(), ys.end()), ys.erase(std::unique(ys.begin(), ys.end()), ys.end());
    for (size_t j = 0; j + 1 < ys.size(); ++j)
        for (size_t i = 0; i + 1 < xs.size(); ++i) {
            bool in = false;
            for (const auto& r : opaque)
                if (xs[i] >= r.x0 && xs[i] < r.x1 && ys[j] >= r.y0 && ys[j] < r.y1) { in = true; break; }
            if (!in) return false;
        }
    return true;
}
TrimRect quad_pixels(float shape, const ScreenRect& r, VkExtent2D ext, int mode, bool outer) {
    float pc[4];
    fit(r, shape, pc, ext, mode);
    TrimRect scissor{0, 0, (int)ext.width, (int)ext.height};
    if (mode == 2 && r.w > 0 && r.h > 0) {
        int32_t x0 = std::max(0, (int32_t)r.x), y0 = std::max(0, (int32_t)r.y);
        int32_t x1 = std::min((int32_t)ext.width, (int32_t)(r.x + r.w)), y1 = std::min((int32_t)ext.height, (int32_t)(r.y + r.h));
        scissor = {x0, y0, std::max(x0, x1), std::max(y0, y1)};
    }
    float W = (float)ext.width, H = (float)ext.height;
    return outer ? trim_outer(pc[0] * W, pc[1] * H, pc[2] * W, pc[3] * H, scissor)
                 : trim_pixels(pc[0] * W, pc[1] * H, pc[2] * W, pc[3] * H, scissor);
}

constexpr float kUpscaleSharpness = 0.5f;

// The picture to draw instead of `scr`, before the pass that draws it: enlarged by FSR 1, if it is drawn larger than it is
Screen& enlarged(Screen& scr, float shape, const ScreenRect& r, VkExtent2D ext, int mode, int place) {
    static Screen large[looks::kPlaces];
    if (!looks::enlarges() || !scr.img.image || scr.srgb) return scr;
    float at[4];
    fit(r, shape, at, ext, mode);
    const float w = at[2] * (float)ext.width, h = at[3] * (float)ext.height, most = (float)R.props.limits.maxImageDimension2D;
    if (w < (float)scr.part.extent.width * 1.05f || h < (float)scr.part.extent.height * 1.05f || w > most || h > most) return scr;
    const VkExtent2D size{(uint32_t)std::lround(w), (uint32_t)std::lround(h)};
    const looks::Enlarged made = looks::enlarge(scr.img, scr.part, size.width, size.height, place);
    if (!made.img) return scr;
    Screen& to = large[place];
    to.img = *made.img;
    to.img.view = made.view;
    to.part = {{0, 0}, size};
    return to;
}

// What draw_screen() needs of a picture; for the present thread, which has no Screen.
struct Shot {
    VkImageView view = VK_NULL_HANDLE;
    VkRect2D part{};  // empty: it is as large as the window and finished
    float shape = 1;
    bool srgb = false;
    // for a moment between the picture before (0) and this one (1), see between.h
    float time = 1;
    VkImageView before = VK_NULL_HANDLE, motion = VK_NULL_HANDLE, motion_before = VK_NULL_HANDLE, rough = VK_NULL_HANDLE;
    uint32_t tiles = 0;
    VkOffset2D offset_before{};
    float cells[2] = {}, size[2] = {};
    explicit operator bool() const { return view; }
    bool operator==(const Shot& o) const { return view == o.view && time == o.time; }
};
void draw_shot(VkCommandBuffer cmd, const PresentPipelines& pipelines, const Shot& scr, VkDescriptorSet set, float shape, const ScreenRect& r, VkExtent2D ext, int mode, int turn, bool game) {
    PresentNumbers pc;
    const bool between = scr.time < 1;
    fit(r, shape, pc.rect, ext, mode);
    if (mode == 2) {  // the picture is larger than its rect: cut at the rect
        VkRect2D sc{{0, 0}, ext};
        if (r.w > 0 && r.h > 0) {
            int32_t x0 = std::max(0, (int32_t)r.x), y0 = std::max(0, (int32_t)r.y);
            int32_t x1 = std::min((int32_t)ext.width, (int32_t)(r.x + r.w)), y1 = std::min((int32_t)ext.height, (int32_t)(r.y + r.h));
            sc = {{x0, y0}, {(uint32_t)std::max(0, x1 - x0), (uint32_t)std::max(0, y1 - y0)}};
        }
        sc = turned(sc, ext, turn);
        vkCmdSetScissor(cmd, 0, 1, &sc);
    }
    pc.srgb = scr.srgb ? 1.0f : 0.0f;
    constexpr float kTurn[4] = {1, 0, -1, 0};
    pc.turn[0] = kTurn[turn], pc.turn[1] = turn ? kTurn[turn - 1] : 0;
    pc.part[0] = (float)scr.part.offset.x, pc.part[1] = (float)scr.part.offset.y;
    pc.part[2] = (float)scr.part.extent.width, pc.part[3] = (float)scr.part.extent.height;
    if (game && looks::television() > 0) {
        pc.television = looks::television();
        pc.shown[0] = pc.rect[2] * (float)ext.width, pc.shown[1] = pc.rect[3] * (float)ext.height;
        pc.lines = std::min(240.0f, std::floor(pc.shown[1] / 3));
    }
    const bool enlarged = std::max(pc.part[2] / (pc.rect[2] * ext.width), pc.part[3] / (pc.rect[3] * ext.height)) < 0.95f;  // as in present.frag
    const bool sharpened = enlarged && !raspberry_pi4();  // the sampler alone enlarges too, softer and four times faster
    pc.sharpness = sharpened ? kUpscaleSharpness : 0;
    if (between) {
        pc.cells[0] = scr.cells[0], pc.cells[1] = scr.cells[1];
        pc.step[0] = 1 / (16 * scr.size[0]), pc.step[1] = 1 / (16 * scr.size[1]);
        pc.time = scr.time, pc.before[0] = (float)scr.offset_before.x, pc.before[1] = (float)scr.offset_before.y;
        pc.all_looked_up = pc.television > 0;  // the lines of a television stay where they are
    }
    const bool full = sharpened || scr.srgb || pc.television > 0;
    const VkPipelineLayout layout = between ? g_between_gpu.layout : g_present_layout;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, between ? sizeof pc : kPresentBytes, &pc);
    if (between) {
        const PresentPipelines::Tiles& p = full ? pipelines.between : pipelines.betweenPlain;
        for (const VkPipeline one : {p.calm, p.rough}) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, one);
            vkCmdDraw(cmd, 6 * scr.tiles, 1, 0, 0);
        }
    } else {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, full ? pipelines.full : pipelines.copy());
        vkCmdDraw(cmd, 4, 1, 0, 0);
    }
    if (mode == 2) {
        VkRect2D full{{0, 0}, turned(ext, turn)};
        vkCmdSetScissor(cmd, 0, 1, &full);
    }
}
void show_in(VkDescriptorSet set, VkImageView view, VkImageLayout layout) {
    const VkDescriptorImageInfo ii{R.linearClamp, view, layout};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(R.device, 1, &w, 0, nullptr);
}
void show_between_in(VkDescriptorSet set, const Shot& s) {
    const VkDescriptorImageInfo images[kBetweenImages] = {{R.linearClamp, s.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {R.linearClamp, s.before, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                             {g_between_gpu.exact, s.motion, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {g_between_gpu.exact, s.motion_before, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                                          {R.linearClamp, s.rough, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    VkWriteDescriptorSet all[kBetweenImages];
    for (uint32_t n = 0; n < kBetweenImages; ++n) all[n] = w, all[n].dstBinding = n, all[n].pImageInfo = &images[n];
    vkUpdateDescriptorSets(R.device, kBetweenImages, all, 0, nullptr);
}
void draw_screen(VkCommandBuffer cmd, const PresentPipelines& pipelines, Screen& scr, float shape, const ScreenRect& r, VkExtent2D ext, int mode = 0, int turn = 0, bool game = false) {
    if (!scr.img.image) return;
    const VkDescriptorSet set = alloc_descriptor_set(g_present_dsl);
    const Shot shot{whole_view(scr.img), scr.part, shape, scr.srgb};
    show_in(set, shot.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    draw_shot(cmd, pipelines, shot, set, shape, r, ext, mode, turn, game);
}

// performance overlay: frames presented (game frames, or with frame generation all presented frames)
std::atomic<uint64_t> g_presents{0};
void count_present() { g_presents.fetch_add(1, std::memory_order_relaxed); }
std::atomic<VkResult> g_present_failed{VK_SUCCESS}, g_drc_present_failed{VK_SUCCESS};

constexpr uint32_t kMainWindow = 1, kDrcWindow = 2;
std::atomic<uint32_t> g_unshown{0};
std::atomic<int> g_show_tries{0};

std::atomic<DrcPage*> g_page{nullptr};
DrcPage* page_over_game() {
    DrcPage* const page = g_page.load(std::memory_order_acquire);
    if (!page) return nullptr;
    page->changed();
    return page->covers() ? page : nullptr;
}

struct WindowPicture {
    uint32_t image = 0;
    uint64_t life = 0, submitId = 0;
    VkSemaphore free = VK_NULL_HANDLE;
    const Image* own = nullptr;
};
bool take_window_picture(WindowPicture& to, uint64_t waitNs) {
    VkSemaphore acquire;
    if (!g_acquire_free.empty()) {
        acquire = g_acquire_free.back();
        g_acquire_free.pop_back();
    } else {
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(R.device, &si, nullptr, &acquire));
    }
    uint32_t idx = 0;
    // a short timeout: a window that isn't being composited must not stall the game
    VkResult r;
    {
        std::lock_guard<std::mutex> sl(R.swapchainMutex);
        r = vkAcquireNextImageKHR(R.device, g_sc.sc, waitNs, acquire,
                                  VK_NULL_HANDLE, &idx);
    }
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_TIMEOUT || r == VK_NOT_READY || r < 0) {
        if (r != VK_TIMEOUT && r != VK_NOT_READY) swapchain_failed(g_sc, r);
        g_acquire_free.push_back(acquire);  // unsignaled
        return false;
    }
    // SUBOPTIMAL is normal on Android when the compositor rotates the image (identity pre-transform):
    // recreate only when the window size changed
    if (r == VK_SUBOPTIMAL_KHR && ((uint32_t)ANativeWindow_getWidth(g_sc.window) != g_sc.window_size.width ||
                                   (uint32_t)ANativeWindow_getHeight(g_sc.window) != g_sc.window_size.height))
        g_sc.stale = true;
    to = {idx, g_sc.life, 0, acquire};
    return true;
}

// gamescope tells a new refresh rate or a limit only here, not to the window
void look_at_refresh(Swapchain& sc) {
    constexpr uint64_t kNotToldYet = 16666666;  // what the layer says of a new swapchain; before 3.17.4 gamescope tells it only a rate that has changed
    static uint32_t pictures = 0;
    if (!native_window::kCanTear || !g_display_timing || ++pictures % 64) return;
    VkRefreshCycleDurationGOOGLE cycle{};
    {
        std::unique_lock<std::mutex> sl(R.swapchainMutex, std::try_to_lock);
        if (!sl || vkGetRefreshCycleDurationGOOGLE(R.device, sc.sc, &cycle) != VK_SUCCESS) return;
    }
    if (cycle.refreshDuration == kNotToldYet || !cycle.refreshDuration) return;
    const bool before = vsync_by_rate();
    g_told_cycle = cycle.refreshDuration;
    if (vsync_by_rate() != before && !g_vsync_chosen.load()) g_present_failed = VK_ERROR_OUT_OF_DATE_KHR;
}

// record the window image and submit the frame; false if there is no window to present to
bool draw_window(WindowPicture& to, uint64_t waitNs, const char* what, DrcPage* page = nullptr) {
    if (const VkResult r = g_present_failed.exchange(VK_SUCCESS, std::memory_order_acquire); r < 0) swapchain_failed(g_sc, r);
    g_sc.page = page;
    note_game(g_sc);
    if (!ensure_swapchain(g_sc)) return false;
    request_display_rate(g_sc.window, false);
    if (native_window::covered(g_sc.window) || ((waitNs || g_sc.covered) && !takes_picture(g_sc, waitNs ? kCoveredAfter : 0, 1))) return false;
    look_at_refresh(g_sc);
    if (!take_window_picture(to, waitNs)) return false;
    const uint32_t idx = to.image;
    if (R.tv.img.image) prepare(R.tv.img, Use::SAMPLED);
    if (R.drc.img.image) prepare(R.drc.img, Use::SAMPLED);
    if (page) page->prepare();
    const int tvMode = fit_mode();
    Screen& game = page ? R.tv : enlarged(R.tv, picture_shape(g_sc), g_tv_rect, g_sc.extent, tvMode, 0);
    end_pass();
    VkCommandBuffer cmd = command_buffer();
    VkClearValue clear{};
    clear.color = {{0, 0, 0, 1}};
    const bool secondDrawn = g_drc_visible && R.drc.img.image;
    const TrimRect secondPx = secondDrawn ? quad_pixels(own_shape(R.drc), g_drc_rect, g_sc.extent, 0, false) : TrimRect{};
    const bool tvDrawn = g_tv_rect.w >= 0 && R.tv.img.image && !(secondDrawn && trim_covers({secondPx}, quad_pixels(picture_shape(g_sc), g_tv_rect, g_sc.extent, tvMode, true)));
    const TrimRect tvPx = tvDrawn ? quad_pixels(picture_shape(g_sc), g_tv_rect, g_sc.extent, tvMode, false) : TrimRect{};
    std::vector<TrimRect> drawnPx;
    if (tvDrawn) drawnPx.push_back(tvPx);
    if (secondDrawn) drawnPx.push_back(secondPx);
    const bool covered = !page && g_sc.passNoClear && trim_covers(drawnPx, TrimRect{0, 0, (int)g_sc.extent.width, (int)g_sc.extent.height});
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = covered ? g_sc.passNoClear : g_sc.pass;
    bi.framebuffer = covered ? g_sc.fbsNoClear[idx] : g_sc.fbs[idx];
    bi.renderArea = {{0, 0}, g_sc.extent};
    bi.clearValueCount = 1;
    bi.pClearValues = &clear;
    const ProfName name(what);
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp{0, 0, (float)g_sc.extent.width, (float)g_sc.extent.height, 0, 1};
    VkRect2D sc{{0, 0}, g_sc.extent};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    if (page) page->draw(cmd, g_sc.pass, g_sc.format, g_sc.extent);
    else if (const PresentPipelines& pipe = covered ? g_sc.pipelineNoClear : g_sc.pipeline) {
        if (tvDrawn) draw_screen(cmd, pipe, game, picture_shape(g_sc), g_tv_rect, g_sc.extent, tvMode, 0, true);
        if (secondDrawn) draw_screen(cmd, pipe, R.drc, own_shape(R.drc), g_drc_rect, g_sc.extent);
    }
    vkCmdEndRenderPass(cmd);
    on_complete([free = to.free] { g_acquire_free.push_back(free); });
    to.submitId = submit({to.free}, {g_sc.renderDone[idx]});
    return true;
}

bool present_frame(DrcPage* page = nullptr) {
    const std::unique_lock<std::mutex> wl = window_for_drawing();
    WindowPicture picture;
    if (!draw_window(picture, 100 * 1000000ull, "to the display", page)) return false;
    show_drawn(g_sc, picture.image, picture.submitId, g_present_failed, true);
    g_unshown &= ~kMainWindow;
    return true;
}

// The second picture on its own display (dual-screen devices): once per game frame, after the main
// window. It must never hold up the game: a short acquire timeout, mailbox where offered, and a
// frame that can't be shown is skipped.
std::atomic<uint64_t> g_extra_acquire_ns{0}, g_extra_present_ns{0}, g_extra_skipped{0}, g_extra_shown{0};
std::atomic<DrcPage*> g_drc_page{nullptr};

std::atomic<int> g_shared{-1};  // pictures of the game on the second display since it was asked for; -1: it is not

void present_drc_window() {
    const bool shares = g_shared.load(std::memory_order_relaxed) >= 0;
    if (!shares && !g_drc_page.load(std::memory_order_acquire)) {
        g_unshown &= ~kDrcWindow;
        return;
    }
    const std::unique_lock<std::mutex> wl = window_for_drawing();
    Swapchain& sc = g_sc_drc;
    Screen& game = shares ? R.tv : R.drc;
    const float shape = shares ? R.tv.shape : game.img.image ? own_shape(game) : 1;
    if (const VkResult r = g_drc_present_failed.exchange(VK_SUCCESS, std::memory_order_acquire); r < 0) swapchain_failed(sc, r);
    else if (r == VK_SUBOPTIMAL_KHR) look_for_turn(sc);
    DrcPage* const page = g_drc_page.load(std::memory_order_acquire);
    if (page && !page->changed() && !sc.stale && !(g_unshown & kDrcWindow)) return;
    if (!sc.window || !(page || game.img.image) || !ensure_swapchain(sc, false)) return;
    if (!sc.acquireFence) {
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK_CHECK(vkCreateFence(R.device, &fi, nullptr, &sc.acquireFence));
    }
    uint32_t idx = 0;
    VkResult r;
    const auto clock = [counts = platform::detailed_log()] { return counts ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}; };
    auto t0 = clock();
    if (!sc.acquirePending) {
        if (!takes_picture(sc, 0)) {
            g_extra_skipped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        // no waiting: without a free image this picture is skipped
        {
            std::lock_guard<std::mutex> sl(R.swapchainMutex);
            r = vkAcquireNextImageKHR(R.device, sc.sc, 0, VK_NULL_HANDLE, sc.acquireFence, &idx);
        }
        if (r == VK_TIMEOUT || r == VK_NOT_READY) {
            g_extra_skipped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r < 0) {
            swapchain_failed(sc, r);
            return;
        }
        if (r == VK_SUBOPTIMAL_KHR && ((uint32_t)ANativeWindow_getWidth(sc.window) != sc.extent.width ||
                                       (uint32_t)ANativeWindow_getHeight(sc.window) != sc.extent.height))
            sc.stale = true;
        sc.acquirePending = true;
        sc.acquiredIdx = idx;
    }
    // the image is ours once its fence is signalled; until then later frames look again
    r = vkGetFenceStatus(R.device, sc.acquireFence);
    auto t1 = clock();
    g_extra_acquire_ns.fetch_add((uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count(), std::memory_order_relaxed);
    if (r != VK_SUCCESS) {
        g_extra_skipped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    vkResetFences(R.device, 1, &sc.acquireFence);
    sc.acquirePending = false;
    idx = sc.acquiredIdx;
    g_extra_shown.fetch_add(1, std::memory_order_relaxed);
    if (game.img.image) prepare(game.img, Use::SAMPLED);
    if (page) page->prepare();
    end_pass();
    VkCommandBuffer cmd = command_buffer();
    VkClearValue clear{};
    clear.color = {{0, 0, 0, 1}};
    const VkExtent2D out = turned(sc.extent, sc.turn);
    const bool covered = !page && sc.passNoClear && sc.pipelineNoClear && trim_covers({quad_pixels(shape, ScreenRect{}, sc.extent, 0, false)}, {0, 0, (int)sc.extent.width, (int)sc.extent.height});
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = covered ? sc.passNoClear : sc.pass;
    bi.framebuffer = covered ? sc.fbsNoClear[idx] : sc.fbs[idx];
    bi.renderArea = {{0, 0}, out};
    bi.clearValueCount = 1;
    bi.pClearValues = &clear;
    const ProfName name("to the second display");
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp{0, 0, (float)out.width, (float)out.height, 0, 1};
    VkRect2D scissor{{0, 0}, out};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    if (sc.pipeline && !(page && page->covers())) {
        draw_screen(cmd, covered ? sc.pipelineNoClear : sc.pipeline, game, shape, ScreenRect{}, sc.extent, 0, sc.turn);
    }
    if (page) page->draw(cmd, sc.pass, sc.format, sc.extent);
    vkCmdEndRenderPass(cmd);
    show_drawn(sc, idx, submit({}, {sc.renderDone[idx]}), g_drc_present_failed, false);
    g_unshown &= ~kDrcWindow;
    if (int n = g_shared.load(std::memory_order_relaxed); n >= 0) g_shared.compare_exchange_strong(n, n + 1, std::memory_order_relaxed);
    g_extra_present_ns.fetch_add((uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock() - t1).count(), std::memory_order_relaxed);
}

// ---------------------------------------------------------------- frame generation
// The render thread composes the window image off screen and runs the frame generation network on
// it (lsfg.cpp); a present thread shows the generated frames and the game frame evenly spaced over
// the game's frame interval. This delays the game frame by about one interval.
struct Composite {
    VkRenderPass pass = VK_NULL_HANDLE, passNoClear = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> fbs;
    uint32_t w = 0, h = 0;
    PresentPipelines pipeline;
};
Composite g_comp;

using Clock = std::chrono::steady_clock;
constexpr int64_t kFgBlit = 1'000'000;
struct FgJob {
    std::vector<Shot> images;
    Clock::time_point arrival;
    bool paced = false;
    int real = 0;
    uint64_t frame = 0, submission = 0;
    bool timed = false, planned = false;
    int64_t at[FgPacer::kMaxSlots] = {};
    refresh_clock::Clock clock;
    struct Held {
        VkImage image;
        int until;  // the last of its pictures that shows it
    };
    std::vector<Held> held;
};
std::atomic<uint64_t> g_frames_completed{0}, g_frames_submitted{0};
std::atomic<int64_t> g_frame_done_ns[16], g_record_done_ns[128];
int64_t ns_of(Clock::time_point t) { return std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count(); }
std::mutex g_fgq_mutex;
std::condition_variable g_fgq_cv;
std::deque<FgJob> g_fgq;
bool g_fg_busy = false;
std::vector<VkImage> g_fg_held;  // of all jobs: what the present thread has yet to draw into the window. One may be there twice

// present thread
struct PresentSlot {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore acquire = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE, between = VK_NULL_HANDLE;
    float timed = -1;  // times the picture in between that it had; the `area` of between::took()
};
VkQueryPool g_fg_clock = VK_NULL_HANDLE;
std::atomic<bool> g_between_refused{false};
VkCommandPool g_fg_cmdpool = VK_NULL_HANDLE;
PresentSlot g_fg_slots[12];
uint32_t g_fg_next = 0;
VkDescriptorPool g_fg_dpool = VK_NULL_HANDLE;

void fg_present_init() {
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = R.queueFamily;
    VK_CHECK(vkCreateCommandPool(R.device, &pi, nullptr, &g_fg_cmdpool));
    for (auto& s : g_fg_slots) {
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = g_fg_cmdpool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(R.device, &ai, &s.cmd));
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VK_CHECK(vkCreateFence(R.device, &fi, nullptr, &s.fence));
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(R.device, &si, nullptr, &s.acquire));
    }
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, (1 + kBetweenImages) * std::size(g_fg_slots)};
    VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = 2 * std::size(g_fg_slots);
    dp.poolSizeCount = 1;
    dp.pPoolSizes = &size;
    VK_CHECK(vkCreateDescriptorPool(R.device, &dp, nullptr, &g_fg_dpool));
}

// present thread: show `img` (GENERAL layout, written by compute or as an attachment) in the window
enum class FgShow { SHOWN, BUSY, FAILED };
struct FgSpread {
    double sum = 0, squares = 0;
    int count = 0;
    void add(int64_t ns) { sum += ns / 1e6, squares += ns / 1e6 * (ns / 1e6), count++; }
    double mean() const { return sum / std::max(count, 1); }
    double around() const { return std::sqrt(std::max(0.0, squares / std::max(count, 1) - mean() * mean())); }
};
struct FgShown {
    uint32_t id = 0;
    int64_t at = 0;
    uint64_t count = 0, one = 0, two = 0, more = 0;
    FgSpread real, made, delay, drawn, tookReal, tookMade;
} g_fg_shown;
struct FgSent {
    bool real = true, near = false;
    int64_t arrival = 0;
    const std::atomic<int64_t>* finished = nullptr;
    int64_t blit = 0, called = 0;
    const std::atomic<int64_t>* after = nullptr;
    uint32_t id = 0;
    uint64_t record = 0;
};
uint32_t g_fg_present_id = 0;
FgSent g_fg_sent[64];

// when the pictures of a window were on the display, each told once
uint32_t past_times(VkSwapchainKHR of, VkPastPresentationTimingGOOGLE (&t)[16]) {
    // never room for more than there are: gamescope's layer before 3.17 removes as many as there is room for and destroys memory
    uint32_t n = 0;
    if (vkGetPastPresentationTimingGOOGLE(R.device, of, &n, nullptr) != VK_SUCCESS || !n) return 0;
    n = std::min<uint32_t>(n, std::size(t));
    const VkResult r = vkGetPastPresentationTimingGOOGLE(R.device, of, &n, t);
    return r == VK_SUCCESS || r == VK_INCOMPLETE ? n : 0;
}

void fg_read_shown() {
    std::lock_guard<std::mutex> wl(g_window_mutex);
    if (!g_display_timing || !g_sc.sc || g_sc.stale) return;
    VkPastPresentationTimingGOOGLE t[16];
    uint32_t n = 0;
    refresh_clock::Clock v;
    {
        std::lock_guard<std::mutex> sl(R.swapchainMutex);
        if (!(n = past_times(g_sc.sc, t))) return;
    }
    const bool clock = refresh_clock::read(v);
    const int64_t slept = native_window::slept();
    for (uint32_t i = 0; i < n; i++) {
        if (!t[i].actualPresentTime) continue;
        const int64_t at = (int64_t)t[i].actualPresentTime + slept;
        FgSent sent = g_fg_sent[t[i].presentID % 64];
        if (sent.id != t[i].presentID) sent = {};
        if (sent.record) sent.arrival = ns_of(wait_record_submitted(sent.record));
        const int64_t finished = sent.finished ? sent.finished->load() : 0;
        if (finished > sent.arrival && t[i].presentMargin) {
            const int64_t took = (int64_t)(t[i].earliestPresentTime - t[i].presentMargin) + slept - std::max({finished, sent.called, sent.after ? sent.after->load() : 0}) - sent.blit;
            refresh_clock::took(took);
            (sent.real ? g_fg_shown.tookReal : g_fg_shown.tookMade).add(took);
        }
        if (sent.near && sent.real) {
            g_fg_shown.delay.add(at - sent.arrival);
            if (finished > sent.arrival) g_fg_shown.drawn.add(finished - sent.arrival);
        }
        if (clock && sent.near && t[i].presentID == g_fg_shown.id + 1 && at > g_fg_shown.at && at - g_fg_shown.at < 1'000'000'000) {
            (sent.real ? g_fg_shown.real : g_fg_shown.made).add(at - g_fg_shown.at);
            const int64_t d = (at - g_fg_shown.at + v.period / 2) / v.period;
            g_fg_shown.count++;
            (d <= 1 ? g_fg_shown.one : d == 2 ? g_fg_shown.two : g_fg_shown.more)++;
        }
        g_fg_shown.id = t[i].presentID;
        g_fg_shown.at = at;
    }
    if (n) refresh_clock::shown_at(g_fg_shown.at);
}

void fg_show(uint32_t idx, bool paced, int64_t desired, FgSent sent, const VkSubmitInfo* drawn = nullptr, VkFence fence = VK_NULL_HANDLE) {
    sent.id = ++g_fg_present_id;
    g_fg_sent[sent.id % 64] = sent;
    const uint64_t shownId = next_shown_id(g_sc);
    g_sc.wished[shownId % 16] = desired;
    const VkResult r = hand_over({g_sc.sc, idx, paced && g_display_timing ? sent.id : 0, g_sc.renderDone[idx], shownId, desired}, drawn, fence);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_ERROR_SURFACE_LOST_KHR) swapchain_failed(g_sc, r);
    count_present();
    g_unshown &= ~kMainWindow;
}


FgShow fg_present(const Shot& img, bool timed, bool paced = false, int64_t desired = 0, const FgSent& sent = {}) {
    std::lock_guard<std::mutex> wl(g_window_mutex);
    if (img.part.extent.width) g_sc.game = img.part.extent, g_sc.shape = img.shape;
    if (!ensure_swapchain(g_sc)) return FgShow::FAILED;
    request_display_rate(g_sc.window, false);
    if (!img) return FgShow::FAILED;
    const bool between = img.time < 1;
    const auto made = [](PresentPipelines& p, VkRenderPass pass) { return p.between.calm || create_between_pipelines(p, pass); };
    if (between && (g_between_refused || !made(g_sc.pipeline, g_sc.pass) || !made(g_sc.pipelineNoClear, g_sc.passNoClear))) {
        g_between_refused = true;
        return FgShow::FAILED;
    }
    const uint32_t ring = paced ? 12 : 3;
    g_fg_next %= ring;
    const uint32_t slot = g_fg_next;
    PresentSlot& ps = g_fg_slots[slot];
    if (paced && vkGetFenceStatus(R.device, ps.fence) == VK_NOT_READY) return FgShow::BUSY;
    wait_fence(ps.fence);
    if ((!paced || g_sc.covered) && !takes_picture(g_sc, paced ? 0 : kCoveredAfter)) return FgShow::BUSY;
    uint32_t idx = 0;
    VkResult r;
    {
        std::lock_guard<std::mutex> sl(R.swapchainMutex);
        r = vkAcquireNextImageKHR(R.device, g_sc.sc, !paced ? 100 * 1000000ull : native_window::mailbox_never_tears() ? 2 * 1000000ull : 0,
                                  ps.acquire, VK_NULL_HANDLE, &idx);  // (Fast Forward: as present_frame)
    }
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_TIMEOUT || r == VK_NOT_READY || r < 0) {
        if (r != VK_TIMEOUT && r != VK_NOT_READY) swapchain_failed(g_sc, r);
        return r == VK_TIMEOUT || r == VK_NOT_READY ? FgShow::BUSY : FgShow::FAILED;
    }
    if (r == VK_SUBOPTIMAL_KHR && ((uint32_t)ANativeWindow_getWidth(g_sc.window) != g_sc.window_size.width ||
                                   (uint32_t)ANativeWindow_getHeight(g_sc.window) != g_sc.window_size.height))
        g_sc.stale = true;
    g_fg_next = (g_fg_next + 1) % ring;
    vkResetFences(R.device, 1, &ps.fence);
    VkDescriptorSet& set = between ? ps.between : ps.set;
    if (!set) {
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = g_fg_dpool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = between ? &g_between_gpu.dsl : &g_present_dsl;
        VK_CHECK(vkAllocateDescriptorSets(R.device, &ai, &set));
    }
    if (uint64_t t[2]; ps.timed >= 0 && vkGetQueryPoolResults(R.device, g_fg_clock, 2 * slot, 2, sizeof t, t, sizeof t[0], VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && t[1] > t[0])
        between::took(float(double(t[1] - t[0]) * R.props.limits.timestampPeriod * 1e-6), ps.timed);
    ps.timed = -1;
    const bool finished = !img.part.extent.width;
    if (between) show_between_in(set, img);
    else show_in(set, img.view, finished ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    VkCommandBuffer cmd = ps.cmd;
    vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cmd, &bi));
    prof_shown_begin(cmd, slot, timed, between ? "picture in between" : "picture", g_sc.extent.width, g_sc.extent.height);
    // the image was written by work submitted earlier on this queue
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    const float shape = img.shape * (float)g_sc.extent.width / (float)g_sc.window_size.width * (float)g_sc.window_size.height / (float)g_sc.extent.height;
    const bool noClear = g_sc.passNoClear && g_sc.pipelineNoClear && idx < g_sc.fbsNoClear.size() && (finished || trim_covers({quad_pixels(shape, g_tv_rect, g_sc.extent, fit_mode(), false)}, {0, 0, (int)g_sc.extent.width, (int)g_sc.extent.height}));
    VkClearValue clear{};
    clear.color = {{0, 0, 0, 1}};
    VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rb.renderPass = noClear ? g_sc.passNoClear : g_sc.pass;
    rb.framebuffer = noClear ? g_sc.fbsNoClear[idx] : g_sc.fbs[idx];
    rb.renderArea = {{0, 0}, g_sc.extent};
    if (!noClear) {
        rb.clearValueCount = 1;
        rb.pClearValues = &clear;
    }
    if (between && gpu_timestamps()) {
        if (!g_fg_clock) {
            VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qi.queryType = VK_QUERY_TYPE_TIMESTAMP, qi.queryCount = 2 * std::size(g_fg_slots);
            VK_CHECK(vkCreateQueryPool(R.device, &qi, nullptr, &g_fg_clock));
        }
        const bool follows = g_sc.extent.width != g_sc.window_size.width || g_sc.extent.height != g_sc.window_size.height;
        ps.timed = follows ? (float)(img.part.extent.height * img.part.extent.height) / (480 * 480) : 0.0f;
        vkCmdResetQueryPool(cmd, g_fg_clock, 2 * slot, 2);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_fg_clock, 2 * slot);
    }
    vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp{0, 0, (float)g_sc.extent.width, (float)g_sc.extent.height, 0, 1};
    VkRect2D sc{{0, 0}, g_sc.extent};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    if (!finished) {
        if (g_tv_rect.w >= 0) draw_shot(cmd, noClear ? g_sc.pipelineNoClear : g_sc.pipeline, img, set, shape, g_tv_rect, g_sc.extent, fit_mode(), 0, true);
    } else if (VkPipeline pipe = (noClear ? g_sc.pipelineNoClear : g_sc.pipeline).copy()) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    PresentNumbers pc;  // the whole window; already display encoded
    pc.part[2] = (float)g_sc.extent.width, pc.part[3] = (float)g_sc.extent.height;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_present_layout, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, g_present_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, kPresentBytes, &pc);
    vkCmdDraw(cmd, 4, 1, 0, 0);
    }
    vkCmdEndRenderPass(cmd);
    if (ps.timed >= 0) vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_fg_clock, 2 * slot + 1);
    prof_shown_end(cmd, slot);
    VK_CHECK(vkEndCommandBuffer(cmd));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &ps.acquire;
    si.pWaitDstStageMask = &stage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &g_sc.renderDone[idx];
    fg_show(idx, paced, desired, sent, &si, ps.fence);
    return FgShow::SHOWN;
}

std::atomic<uint64_t> g_fg_dropped{0};
void fg_count_present(bool generatedFrame) {
    static Clock::time_point statStart = Clock::now(), prev{};
    static int count = 0, generated = 0;
    static double sum = 0, sumSq = 0;
    Clock::time_point t = Clock::now();
    if (prev != Clock::time_point{}) {
        double d = std::chrono::duration<double, std::milli>(t - prev).count();
        sum += d;
        sumSq += d * d;
    }
    prev = t;
    count++;
    generated += generatedFrame;
    double el = std::chrono::duration<double>(t - statStart).count();
    if (el >= 10) {
        double mean = sum / std::max(count - 1, 1);
        LOG("[fg] presented %.1f fps (%.1f generated), %llu left out late, interval %.1f ms +- %.1f", count / el, generated / el,
            (unsigned long long)g_fg_dropped.exchange(0), mean, std::sqrt(std::max(0.0, sumSq / std::max(count - 1, 1) - mean * mean)));
        refresh_clock::Clock v;
        if (g_fg_shown.count && refresh_clock::read(v))
            LOG("[fg] on the display: %llu measured, %llu one refresh after the one before, %llu two, %llu three or more; generated %.1f ms +- %.1f after the one before, real %.1f ms +- %.1f, real on the display %.1f ms +- %.1f after its hand-over, finished after %.1f ms +- %.1f, taken %.1f ms ahead (real %.1f +- %.1f, generated %.1f +- %.1f)",
                (unsigned long long)g_fg_shown.count, (unsigned long long)g_fg_shown.one, (unsigned long long)g_fg_shown.two,
                (unsigned long long)g_fg_shown.more, g_fg_shown.made.mean(), g_fg_shown.made.around(), g_fg_shown.real.mean(), g_fg_shown.real.around(),
                g_fg_shown.delay.mean(), g_fg_shown.delay.around(), g_fg_shown.drawn.mean(), g_fg_shown.drawn.around(), v.lead / 1e6, g_fg_shown.tookReal.mean(), g_fg_shown.tookReal.around(), g_fg_shown.tookMade.mean(), g_fg_shown.tookMade.around());
        g_fg_shown.count = g_fg_shown.one = g_fg_shown.two = g_fg_shown.more = 0;
        g_fg_shown.real = g_fg_shown.made = g_fg_shown.delay = g_fg_shown.drawn = g_fg_shown.tookReal = g_fg_shown.tookMade = {};
        statStart = t;
        count = generated = 0;
        sum = sumSq = 0;
    }
}

struct FgPaced {
    struct Waiting {
        uint64_t frame, record, early;
        int64_t arrival, real, first, made, moved, spare;
    };
    FgPacer pacer;
    FgLatency real, first, whole;
    std::deque<Waiting> waiting;
};

bool fg_plan(FgPaced& s, int64_t arrival, uint64_t frame, uint64_t record, int64_t blit, int n, int real, int64_t* at, float* time, refresh_clock::Clock& v) {
    if (!refresh_clock::read(v)) return false;
    const uint64_t done = g_frames_completed.load();
    while (!s.waiting.empty() && s.waiting.front().frame < done) {
        const FgPaced::Waiting w = s.waiting.front();
        s.waiting.pop_front();
        if (w.frame + 12 <= done) continue;
        const int64_t whole = g_frame_done_ns[w.frame % 16].load(), real = w.record ? g_record_done_ns[w.record % 128].load() : whole;
        const int64_t early = w.early ? g_record_done_ns[w.early % 128].load() : whole;
        s.whole.add(whole - w.arrival);
        s.first.add(early - w.arrival);
        s.real.add(real - w.arrival);
        s.pacer.finished(std::min({w.real - real, w.first - early, w.made - whole}) - blit - v.lead, w.spare, w.moved);
    }
    const int64_t ahead = g_game_step, first = s.pacer.made(ahead, v.period, n, real ? -real : 1), made = real + 1 < n ? s.pacer.made(ahead, v.period, n, 1) : first;
    s.pacer.plan(arrival + std::max({s.real.typical(), s.first.typical() - first, s.whole.typical() - made}) + blit + v.lead, ahead, v.at, v.period, n, real, at, time);
    s.waiting.push_back({frame, record, 0, arrival, s.pacer.due, s.pacer.due + first, s.pacer.due + made, s.pacer.moved, s.pacer.slack});
    return true;
}

std::atomic<bool> g_fg_behind{false};
bool g_showing_again = false;
bool fg_gives_way(FgPaced& s, Clock::time_point now, int64_t blit, const refresh_clock::Clock& v) {
    if (!g_fg_behind.exchange(false) && !s.pacer.crowded(ns_of(now) + s.real.typical() + blit + v.lead, v.at, v.period)) return false;
    s.pacer.skip(g_game_step);
    g_fg_dropped++;
    g_unshown |= kMainWindow;
    g_show_tries = 100;
    return true;
}

bool fg_seen_within(uint64_t id, uint64_t life, int64_t ns) {
    std::lock_guard<std::mutex> wl(g_window_mutex);
    std::lock_guard<std::mutex> sl(R.swapchainMutex);
    if (!g_sc.sc || g_sc.life != life || g_sc.seenId >= id || vkWaitForPresentKHR(R.device, g_sc.sc, id, (uint64_t)ns) != VK_SUCCESS) return false;
    g_sc.seenId = id;
    return true;
}

void fg_seen(Clock::time_point until) {
    static int rest = 0;
    static bool asked = false, first = false, again = false, missed = false;
    static int64_t tried = 0;
    static int vain = 0, held = 0;
    constexpr int64_t kSlack = 2'000'000, kLongest = 40'000'000;
    if (!g_present_wait) return;
    uint64_t id, last, life;
    {
        std::lock_guard<std::mutex> wl(g_window_mutex);
        if (!g_sc.sc) return;
        id = g_sc.seenId, last = g_sc.shownId, life = g_sc.life;
    }
    const uint64_t before = id;
    if (fg_seen_within(last, life, 0)) id = last;
    while (id < last && fg_seen_within(id + 1, life, 0)) id++;
    refresh_clock::Clock v;
    const bool ticking = refresh_clock::read(v);
    int64_t now = ns_of(Clock::now()), wished, behind;
    bool fifo;
    {
        std::lock_guard<std::mutex> wl(g_window_mutex);
        if (!g_sc.sc || g_sc.life != life) return;
        if (const int64_t by = g_sc.wished[id % 16]; ticking && id > before && by && g_sc.behind != INT64_MAX) g_sc.behind = std::min(g_sc.behind, now - by - v.period / 2);
        if (id > before || id == last) g_sc.seenAt = now;
        else if (g_sc.fifo && !g_sc.covered && now - g_sc.seenAt > (int64_t)kCoveredAfter) {
            g_sc.covered = true;
            LOG("[vk] the window is covered: the game goes on without it");
        }
        if (g_sc.covered || g_display_timing || id == last || rest-- > 0) return;
        wished = g_sc.wished[(id + 1) % 16], behind = g_sc.behind, fifo = g_sc.fifo;
    }
    const bool known = ticking && wished, sure = known && !missed;
    const int64_t expected = wished + v.period / 2 + (behind == INT64_MAX ? 0 : behind), end = std::min(ns_of(until) + kSlack, sure ? expected + kSlack : now + kLongest);
    if (sure && expected > end) return;
    if (sure) std::this_thread::sleep_until(Clock::time_point(std::chrono::nanoseconds(expected - kSlack)));
    bool seen = false;
    while (!(seen = fg_seen_within(id + 1, life, std::clamp<int64_t>(end - ns_of(Clock::now()), 0, 2 * kSlack))) && ns_of(Clock::now()) < end) std::this_thread::sleep_for(std::chrono::microseconds(200));
    if (!seen) {
        rest = missed ? 30 : 0;
        missed = !missed;
        return;
    }
    rest = 30;
    missed = false;
    const int64_t at = ns_of(Clock::now()), late = at - wished - v.period / 2;
    refresh_clock::shown_at(at);
    if (!fifo || !known) return;
    const bool fresh = behind == INT64_MAX;
    if (fresh) asked = false, vain = held = 0;
    const bool less = asked && tried - late > v.period * 3 / 4, more = late - std::min(behind, late) > v.period * 3 / 4;
    if (asked && !less) held = 1 << std::min(++vain, 8);
    if (!more) vain = 0;
    first = fresh || (first && less);
    asked = first || (more && again && held-- <= 0);
    again = more;
    if (asked) {
        g_fg_behind = true;
        tried = late;
    }
    std::lock_guard<std::mutex> wl(g_window_mutex);
    if (g_sc.life == life) g_sc.behind = std::min(behind, late);
}

void fg_present_by(const Shot& img, bool timed, int64_t desired, int64_t giveUp, FgSent sent) {
    for (;;) {
        sent.called = ns_of(Clock::now());
        const FgShow r = fg_present(img, timed, true, desired, sent);
        if (r == FgShow::SHOWN) fg_count_present(!sent.real);
        if (r != FgShow::BUSY) return;
        if (ns_of(Clock::now()) >= giveUp) {
            g_fg_dropped++;
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

// Its pictures up to `until` are with the graphics chip: what is drawn into their images from now on comes after them.
void fg_give_back(FgJob& job, int until) {
    if (job.held.empty()) return;
    {
        std::lock_guard<std::mutex> lk(g_fgq_mutex);
        std::erase_if(job.held, [&](const FgJob::Held& h) {
            if (h.until > until) return false;
            g_fg_held.erase(std::ranges::find(g_fg_held, h.image));
            return true;
        });
    }
    g_fgq_cv.notify_all();
}

void fg_present_paced(FgJob& job) {
    fg_read_shown();
    const int n = (int)std::min(job.images.size(), (size_t)FgPacer::kMaxSlots);
    const int64_t* const at = job.at;
    const refresh_clock::Clock& v = job.clock;
    const bool made = n - std::count(job.images.begin(), job.images.end(), Shot{}) > 1;
    for (int k = 0; k < n; k++) {
        if (!job.images[k]) continue;
        if (at[k] == FgPacer::kDrop) {
            g_fg_dropped++;
            continue;
        }
        if (!g_display_timing) {
            const Clock::time_point call{std::chrono::nanoseconds(at[k] - v.lead - v.period / 2)};
            fg_seen(call);
            std::this_thread::sleep_until(call);
        }
        fg_present_by(job.images[k], job.timed, at[k] - v.period / 2, at[k] + (k == job.real ? 3 : 0) * v.period,
                      {k == job.real, made, ns_of(job.arrival), &g_frame_done_ns[job.frame % 16], kFgBlit});
        fg_give_back(job, k);
    }
}

// For tests: every so many pictures one gives way, and in the present thread, at others, one comes late.
int between_late() {
    static const int n = getenv("SUPERPAPERFLIP_BETWEEN_LATE") ? atoi(getenv("SUPERPAPERFLIP_BETWEEN_LATE")) : 0;
    return n;
}

void fg_present_thread() {
    platform::set_thread_name("present");
    platform::set_thread_high_priority();
    double interval = 1.0 / 60;  // the game's frame interval, smoothed
    Clock::time_point last{};
    for (;;) {
        FgJob job;
        {
            std::unique_lock<std::mutex> lk(g_fgq_mutex);
            g_fgq_cv.wait(lk, [] { return !g_fgq.empty(); });
            job = std::move(g_fgq.front());
            g_fgq.pop_front();
            g_fg_busy = true;
        }
        if (job.submission) job.arrival = wait_record_submitted(job.submission);
        if (static uint64_t jobs = 0; between_late() && ++jobs % (between_late() + 1) == 0) std::this_thread::sleep_for(std::chrono::milliseconds(40));
        if (last != Clock::time_point{}) {
            double d = std::chrono::duration<double>(job.arrival - last).count();
            if (d > 0.24e-9 * g_game_step && d < 0.2) interval += (d - interval) * 0.1;
        }
        last = job.arrival;
        if (job.planned) {
            fg_present_paced(job);
        } else {
            const Shot real = job.real >= 0 && (size_t)job.real < job.images.size() ? job.images[job.real] : Shot{};
            std::erase(job.images, Shot{});
            size_t n = job.images.size();
            for (size_t k = 0; k < n; k++) {
                if (k) std::this_thread::sleep_until(job.arrival + std::chrono::duration<double>(interval * k / n));
                if (k && job.images[k] == job.images[k - 1]) continue;
                if (fg_present(job.images[k], job.timed) == FgShow::SHOWN) fg_count_present(!(job.images[k] == real));
            }
        }
        fg_give_back(job, INT_MAX);
        refresh_clock::Clock known;
        if (job.paced && !refresh_clock::read(known)) fg_seen(Clock::now() + std::chrono::milliseconds(40));
        std::lock_guard<std::mutex> lk(g_fgq_mutex);
        g_fg_busy = false;
        g_fgq_cv.notify_all();
    }
}

// wait until the present thread has taken every job (and with `idle`, finished them)
void fg_wait_present(bool idle) {
    std::unique_lock<std::mutex> lk(g_fgq_mutex);
    auto ready = [idle] { return g_fgq.empty() && !(idle && g_fg_busy); };
    if (!idle) {
        g_fgq_cv.wait_for(lk, std::chrono::milliseconds(250), ready);
        return;
    }
    while (!g_fgq_cv.wait_for(lk, std::chrono::seconds(2), ready)) LOG("[fg] waiting for the present thread to finish");
}

Shot shot_between(const Shot& real, const between::Pair& pair, float time) {
    Shot s = real;
    s.time = time;
    s.before = whole_view(*pair.picture), s.motion = whole_view(*pair.motion), s.motion_before = whole_view(*pair.motion_before), s.rough = whole_view(*pair.rough);
    s.tiles = pair.rough->width * pair.rough->height;
    s.offset_before = pair.part.offset;
    std::copy_n(pair.cells, 2, s.cells), std::copy_n(pair.size, 2, s.size);
    return s;
}

void fg_wait_images() {
    std::unique_lock<std::mutex> lk(g_fgq_mutex);
    while (!g_fgq_cv.wait_for(lk, std::chrono::seconds(2), [] { return g_fgq.size() + g_fg_busy <= 1; })) LOG("[fg] waiting for the present thread");
}

void destroy_composite() {
    for (VkFramebuffer fb : g_comp.fbs) vkDestroyFramebuffer(R.device, fb, nullptr);
    g_comp.fbs.clear();
    g_comp.w = g_comp.h = 0;
}

bool create_composite(uint32_t w, uint32_t h) {
    if (!g_comp.pass) {
        VkAttachmentDescription a{};
        a.format = VK_FORMAT_R8G8B8A8_UNORM;
        a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        a.finalLayout = VK_IMAGE_LAYOUT_GENERAL;  // read by compute and the present thread
        VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sp{};
        sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sp.colorAttachmentCount = 1;
        sp.pColorAttachments = &ref;
        // earlier reads of the image (the network's copy) before it's overwritten
        VkSubpassDependency deps[2] = {
            {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0},
            {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
             VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT, 0}};
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount = 1;
        rp.pAttachments = &a;
        rp.subpassCount = 1;
        rp.pSubpasses = &sp;
        rp.dependencyCount = 2;
        rp.pDependencies = deps;
        VK_CHECK(vkCreateRenderPass(R.device, &rp, nullptr, &g_comp.pass));
        a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        VK_CHECK(vkCreateRenderPass(R.device, &rp, nullptr, &g_comp.passNoClear));
        g_comp.pipeline = create_present_pipelines(g_comp.pass);
    }
    fg::resize(w, h);
    std::vector<VkImageView> views = fg::inputs();
    g_comp.w = w;
    g_comp.h = h;
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = g_comp.pass;
    fi.attachmentCount = 1;
    fi.width = w;
    fi.height = h;
    fi.layers = 1;
    for (VkImageView& v : views) {
        fi.pAttachments = &v;
        VK_CHECK(vkCreateFramebuffer(R.device, &fi, nullptr, &g_comp.fbs.emplace_back()));
    }
    return true;
}

// ---- frame generation settings changed in the app: applied at the next frame boundary
struct FgRequest {
    bool on = false;
    fg::Config cfg;
    bool same(const FgRequest& o) const {
        const fg::Config &a = cfg, &b = o.cfg;
        return on == o.on && (!on || (a.dll == b.dll && a.performance == b.performance && a.flowScale == b.flowScale && a.multiplier == b.multiplier && a.uiDetection == b.uiDetection));
    }
};
std::mutex g_fg_req_mutex;
bool g_fg_req_pending = false;
FgRequest g_fg_req;

void drop_composed() {
    // the present thread finishes what it has; then nothing uses the network's images
    wait_idle();
    fg_wait_present(true);
    {
        std::lock_guard<std::mutex> lk(R.queueMutex);
        vkQueueWaitIdle(R.queue);
    }
    if (!rec::enabled()) poll();
    destroy_composite();
}

void apply_between() {
    if (g_between_refused.exchange(false)) between::fail(between::Trouble::Driver);
    if (!between::changes(!fg::loaded())) return;
    if (g_between) wait_idle(), fg_wait_present(true);
    between::use(!fg::loaded());
    g_between = between::times();
    LOG("[between] pictures in between: %d for each of the game's", std::max(g_between - 1, 0));
    refresh_clock::want(gen_paced());
    std::lock_guard<std::mutex> wl(g_window_mutex);
    request_display_rate(g_sc.window, true);
    g_sc.stale = true;
}

void apply_frame_generation() {
    FgRequest r;
    {
        std::lock_guard<std::mutex> lk(g_fg_req_mutex);
        if (!g_fg_req_pending) return;
        r = g_fg_req;
        g_fg_req_pending = false;
    }
    if (fg::loaded()) {
        drop_composed();
        fg::unload();
    }
    if (r.on) fg::load(r.cfg);  // logs why if the DLL can't be used
    refresh_clock::want(gen_paced());
    // present mode (FIFO with frame generation) and the display rate hint differ: new swapchain
    std::lock_guard<std::mutex> wl(g_window_mutex);
    request_display_rate(g_sc.window, true);
    g_sc.stale = true;
}

void start_present_thread() {
    static std::once_flag once;
    std::call_once(once, [] {
        fg_present_init();
        pthread_detach(platform::deep_thread(fg_present_thread));
    });
}



// swap with frame generation; false if there is no window
bool present_frame_fg() {
    start_present_thread();
    uint32_t w, h;
    {
        const std::unique_lock<std::mutex> wl = window_for_drawing();
        if (!g_sc.window) return false;
        w = (uint32_t)ANativeWindow_getWidth(g_sc.window);
        h = (uint32_t)ANativeWindow_getHeight(g_sc.window);
        request_display_rate(g_sc.window, false);
    }
    if (!w || !h) return false;
    if (w != g_comp.w || h != g_comp.h) {
        wait_idle();
        fg_wait_present(true);
        {
            std::lock_guard<std::mutex> lk(R.queueMutex);
            vkQueueWaitIdle(R.queue);
        }
        if (!rec::enabled()) poll();
        std::lock_guard<std::mutex> lk(g_fgq_mutex);  // the present thread is idle
        destroy_composite();
        if (!create_composite(w, h)) return false;
    }
    // the game's frame interval decides if generated frames fit the display's refresh rate
    static Clock::time_point last{};
    static double interval = 1.0 / 60;
    Clock::time_point now = Clock::now();
    if (last != Clock::time_point{}) {
        double d = std::chrono::duration<double>(now - last).count();
        if (d > 0.24e-9 * g_game_step && d < 0.2) interval += (d - interval) * 0.1;
    }
    last = now;
    bool generate = !g_showing_again && gen_multiplier() / interval <= native_window::display_rate() * 1.1;
    FgJob job;
    job.paced = gen_paced();
    refresh_clock::want(job.paced);
    static FgPaced pacing;
    if (!job.paced) pacing = {};
    refresh_clock::Clock clock;
    const bool plans = job.paced && !g_showing_again && refresh_clock::read(clock);
    if (plans && fg_gives_way(pacing, now, kFgBlit, clock)) return false;

    ScreenRect tvRect, drcRect;
    bool drcVisible;
    {
        const std::unique_lock<std::mutex> wl = window_for_drawing();
        tvRect = g_tv_rect;
        drcRect = g_drc_rect;
        drcVisible = g_drc_visible;
    }
    const int tvMode = fit_mode();
    const bool secondDrawn = drcVisible && R.drc.img.image;
    const TrimRect secondPx = secondDrawn ? quad_pixels(own_shape(R.drc), drcRect, {w, h}, 0, false) : TrimRect{};
    const bool tvDrawn = tvRect.w >= 0 && R.tv.img.image && !(secondDrawn && trim_covers({secondPx}, quad_pixels(R.tv.shape, tvRect, {w, h}, tvMode, true)));
    std::vector<TrimRect> drawnPx;
    if (tvDrawn) drawnPx.push_back(quad_pixels(R.tv.shape, tvRect, {w, h}, tvMode, false));
    if (secondDrawn) drawnPx.push_back(secondPx);
    const bool covered = g_comp.pipeline && trim_covers(drawnPx, {0, 0, (int)w, (int)h});
    if (R.tv.img.image) prepare(R.tv.img, Use::SAMPLED);
    if (R.drc.img.image) prepare(R.drc.img, Use::SAMPLED);
    Screen& game = enlarged(R.tv, R.tv.shape, tvRect, {w, h}, tvMode, 1);
    end_pass();
    VkCommandBuffer cmd = command_buffer();
    VkClearValue clear{};
    clear.color = {{0, 0, 0, 1}};
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = covered ? g_comp.passNoClear : g_comp.pass;
    bi.framebuffer = g_comp.fbs[fg::input()];
    bi.renderArea = {{0, 0}, {w, h}};
    bi.clearValueCount = 1;
    bi.pClearValues = &clear;
    {
        const ProfName name("real picture");
        vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    }
    VkViewport vp{0, 0, (float)w, (float)h, 0, 1};
    VkRect2D sc{{0, 0}, {w, h}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    if (g_comp.pipeline) {
        if (tvDrawn) draw_screen(cmd, g_comp.pipeline, game, R.tv.shape, tvRect, {w, h}, tvMode, 0, true);
        if (secondDrawn) draw_screen(cmd, g_comp.pipeline, R.drc, own_shape(R.drc), drcRect, {w, h});
    }
    vkCmdEndRenderPass(cmd);
    job.timed = prof_timed();
    {
        const frame_log::Timed timed(frame_log::g_display);
        fg_wait_images();
    }
    const int slots = gen_multiplier();
    float time[FgPacer::kMaxSlots];
    for (int k = 0; k < slots; k++) time[k] = (float)(k + 1 - slots) / (float)slots;
    if (plans) job.planned = fg_plan(pacing, ns_of(Clock::now()), job.frame = g_frames_submitted.load(), 0, kFgBlit, slots, slots - 1, job.at, time, job.clock);
    {
        const ProfName name("Lossless");
        for (const Image* i : fg::record(cmd, generate, time)) job.images.push_back({fg::view_of(i)});
        job.real = (int)job.images.size() - 1;
        if (job.paced && job.images.size() == 1) {
            job.images.insert(job.images.begin(), gen_multiplier() - 1, Shot{});
            job.real = gen_multiplier() - 1;
        }
    }
    job.submission = submit();
    job.arrival = Clock::now();
    {
        const frame_log::Timed timed(frame_log::g_display);
        fg_wait_present(false);  // at most one frame waiting: the images are reused two frames later
    }
    {
        std::lock_guard<std::mutex> lk(g_fgq_mutex);
        g_fgq.push_back(std::move(job));
    }
    g_fgq_cv.notify_all();
    return true;
}
// The same with the pictures of between.h: they and the game's own are drawn into the window by the present thread.
bool present_frame_between() {
    start_present_thread();
    ScreenRect rect;
    VkExtent2D window;
    {
        const std::unique_lock<std::mutex> wl = window_for_drawing();
        if (!g_sc.window) return false;
        window = {(uint32_t)ANativeWindow_getWidth(g_sc.window), (uint32_t)ANativeWindow_getHeight(g_sc.window)};
        rect = g_tv_rect;
        request_display_rate(g_sc.window, false);
    }
    if (!window.width || !window.height || !R.tv.img.image) return false;
    static Clock::time_point last{};
    static double interval = 1.0 / 60;
    const Clock::time_point now = Clock::now();
    if (last != Clock::time_point{}) {
        const double d = std::chrono::duration<double>(now - last).count();
        if (d > 0.24e-9 * g_game_step && d < 0.2) interval += (d - interval) * 0.1;
    }
    last = now;
    const int slots = gen_multiplier();
    between::Pair pair;
    if (!g_showing_again && slots / interval <= native_window::display_rate() * 1.1) pair = between::pair();
    FgJob job;
    job.paced = gen_paced();
    refresh_clock::want(job.paced);
    static FgPaced pacing;
    if (!job.paced) pacing = {};
    refresh_clock::Clock clock;
    const bool plans = job.paced && !g_showing_again && refresh_clock::read(clock);
    if (plans && (fg_gives_way(pacing, now, kFgBlit, clock) || (between_late() && R.frame % (uint64_t)between_late() == 0))) return false;
    float time[FgPacer::kMaxSlots];
    for (int k = 0; k < slots; k++) time[k] = (float)(k + 1 - slots) / (float)slots;
    if (plans) job.planned = fg_plan(pacing, ns_of(Clock::now()), job.frame = g_frames_submitted.load(), 0, kFgBlit, slots, slots - 1, job.at, time, job.clock);
    job.timed = prof_timed();
    job.images.resize((size_t)slots);
    job.real = slots - 1;

    // with FSR what is moved is the enlarged picture, which stays for the next one
    static struct {
        Image* img = nullptr;
        VkRect2D part{};
        uint64_t frame = 0;
    } before;
    static int turn = 0;
    turn = (turn + 1) % looks::kBetweenPlaces;
    prepare(R.tv.img, Use::SAMPLED);
    Screen& shown = enlarged(R.tv, R.tv.shape, rect, window, fit_mode(), looks::kPlaces - looks::kBetweenPlaces + turn);
    if (&shown != &R.tv) {
        const auto large = std::exchange(before, {&shown.img, shown.part, R.frame});
        if (pair && (large.frame + 1 != R.frame || large.part.extent.width != shown.part.extent.width || large.part.extent.height != shown.part.extent.height)) pair = {};
        if (pair) pair.picture = large.img, pair.part = large.part;
    } else if (pair) {
        prepare(*pair.picture, Use::SAMPLED);
    }

    Shot& real = job.images[(size_t)job.real];
    real = {whole_view(shown.img), shown.part, R.tv.shape, shown.srgb};
    job.held.push_back({shown.img.image, job.real});
    int made = -1;
    for (int k = 0; pair && k < job.real; k++) {
        if (job.planned && job.at[k] == FgPacer::kDrop) continue;
        Shot& s = job.images[(size_t)(made = k)];
        s = shot_between(real, pair, 1 + time[k]);
    }
    if (made >= 0)
        for (const Image* i : {pair.picture, pair.motion, pair.motion_before, pair.rough}) job.held.push_back({i->image, made});
    job.submission = submit();
    job.arrival = Clock::now();
    {
        const frame_log::Timed timed(frame_log::g_display);
        fg_wait_present(false);
    }
    {
        std::lock_guard<std::mutex> lk(g_fgq_mutex);
        for (const FgJob::Held& h : job.held) g_fg_held.push_back(h.image);
        g_fgq.push_back(std::move(job));
    }
    g_fgq_cv.notify_all();
    return true;
}
bool present() { return g_between ? present_frame_between() : gen_on() ? present_frame_fg() : present_frame(); }
}  // namespace

bool vsync() { return g_vsync.load(std::memory_order_relaxed); }
void share_picture(bool on) {
    if (on != (g_shared.load(std::memory_order_relaxed) >= 0)) g_shared.store(on ? 0 : -1, std::memory_order_relaxed);
}
bool picture_shared() {
    constexpr int kUntilSeen = 3;  // the first ones are still on their way to the display
    return g_shared.load(std::memory_order_relaxed) >= kUntilSeen;
}
void set_drc_page(DrcPage* page) { g_drc_page.store(page, std::memory_order_release); }
void set_page(DrcPage* page) { g_page.store(page, std::memory_order_release); }
bool vsync_usual() { return native_window::kCanTear && (!g_has_mailbox.load() || vsync_by_rate()); }
bool vsync_off_tears() { return native_window::kCanTear && !g_has_mailbox.load(); }
void set_vsync_by_rate(int rate) {
    const bool before = vsync_by_rate();
    g_vsync_rate = rate;
    if (vsync_by_rate() != before && !g_vsync_chosen.load()) g_present_failed = VK_ERROR_OUT_OF_DATE_KHR;
}
void forget_vsync() {
    if (!g_vsync_chosen.exchange(false)) return;
    g_vsync = false;
    g_present_failed = g_drc_present_failed = VK_ERROR_OUT_OF_DATE_KHR;
}
bool vsync_matters() { return g_has_mailbox.load() ? !native_window::mailbox_never_tears() : native_window::kCanTear && g_has_immediate.load(); }
void set_vsync(bool v) {
    const bool chosen = g_vsync_chosen.exchange(true);
    if (g_vsync.exchange(v) == v && (chosen || v || !vsync_usual())) return;
    LOG("[vk] VSync %s", v ? "on" : "automatic");
    g_present_failed = VK_ERROR_OUT_OF_DATE_KHR;  // the swapchains are made again with the new mode
    g_drc_present_failed = VK_ERROR_OUT_OF_DATE_KHR;
}


static first_picture::First g_first_picture;
static void show_soon(uint32_t window) {
    g_unshown |= window;
    g_show_tries = 100;
}

static void replace_window(ANativeWindow* w) {
    std::lock_guard<std::mutex> wl(g_window_mutex);
    if (w == g_sc.window) {
        g_sc.stale = true;  // same window, new size
        return;
    }
    if (g_sc.sc || g_sc.surface) {
        wait_record_idle(false);
        std::lock_guard<std::mutex> lk(R.queueMutex);
        vkQueueWaitIdle(R.queue);
        destroy_swapchain(g_sc, false);
    }
    if (g_sc.window) ANativeWindow_release(g_sc.window);
    g_sc.window = w;
    g_first_picture.again();
    if (w) ANativeWindow_acquire(w);
}

void set_window(ANativeWindow* w) {
    replace_window(w);
    if (w) show_soon(kMainWindow);
    else g_unshown &= ~kMainWindow;
}

static void attach_drc_window(ANativeWindow* w) {
    std::lock_guard<std::mutex> wl(g_window_mutex);
    Swapchain& sc = g_sc_drc;
    if (w == sc.window) {
        sc.stale = true;  // same window, new size
        return;
    }
    if (sc.sc || sc.surface) {
        wait_record_idle(false);
        std::lock_guard<std::mutex> lk(R.queueMutex);
        vkQueueWaitIdle(R.queue);
        destroy_swapchain(sc, false);
    }
    if (sc.window) ANativeWindow_release(sc.window);
    sc.window = w;
    if (w) ANativeWindow_acquire(w);
    LOG("[vk] second display %s", w ? "attached" : "detached");
    // the main window's swapchain made again after it: on a Tegra X1 (Nvidia) one made before an extra window's
    // held the game at 20 fps (vsync off, a second display joining while playing) until it was made again (the
    // VSync switch, a restart: 28-30 fps); not understood, but this is what helped
    if (w) g_present_failed = VK_ERROR_OUT_OF_DATE_KHR;
}

void set_drc_window(ANativeWindow* w) {
    attach_drc_window(w);
    if (w) show_soon(kDrcWindow);
    else g_unshown &= ~kDrcWindow;
}

void request_frame_generation(bool on, const char* dll, bool quality, float flowScale, int multiplier, bool uiDetection) {
    FgRequest r;
    r.on = on && dll && *dll;
    r.cfg.dll = dll ? dll : "";
    r.cfg.performance = !quality;
    r.cfg.flowScale = flowScale;
    r.cfg.multiplier = multiplier;
    r.cfg.uiDetection = uiDetection;
    std::lock_guard<std::mutex> lk(g_fg_req_mutex);
    if (r.same(g_fg_req)) return;  // the network would be made again
    g_fg_req = r;
    g_fg_req_pending = true;
}

void set_tv_aspect(int mode) { g_tv_aspect = std::clamp(mode, 0, 3); }
int tv_aspect() { return g_tv_aspect.load(); }
void set_layout(ScreenRect tv, ScreenRect drc, bool drcVisible) {
    {
        std::lock_guard<std::mutex> wl(g_window_mutex);
        auto same = [](const ScreenRect& a, const ScreenRect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; };
        if (same(tv, g_tv_rect) && same(drc, g_drc_rect) && drcVisible == g_drc_visible) return;
        g_tv_rect = tv;
        g_drc_rect = drc;
        g_drc_visible = drcVisible;
        if (!g_sc.window) return;
    }
    show_soon(kMainWindow);
}

bool picture_area(double& width, double& height) {
    const std::lock_guard<std::mutex> wl(g_window_mutex);
    if (!g_sc.window) return false;
    const bool all = g_tv_rect.w <= 0 || g_tv_rect.h <= 0;
    width = all ? ANativeWindow_getWidth(g_sc.window) : g_tv_rect.w, height = all ? ANativeWindow_getHeight(g_sc.window) : g_tv_rect.h;
    return width >= 1 && height >= 1;
}

// ---------------------------------------------------------------- init
void init() {
    shader_compiler_init();
    create_device();
    create_present_objects();
    if (const char* e = getenv("SUPERPAPERFLIP_BETWEEN")) between::set(atoi(e));
    if (const char* dll = getenv("SUPERPAPERFLIP_LSFG_DLL"); dll && *dll) {
        fg::Config c;
        c.dll = dll;
        if (const char* e = getenv("SUPERPAPERFLIP_LSFG_QUALITY")) c.performance = !atoi(e);
        if (const char* e = getenv("SUPERPAPERFLIP_LSFG_FLOW_SCALE")) c.flowScale = (float)atof(e);
        if (const char* e = getenv("SUPERPAPERFLIP_LSFG_MULTIPLIER")) c.multiplier = atoi(e);
        if (const char* e = getenv("SUPERPAPERFLIP_LSFG_UI_DETECTION")) c.uiDetection = atoi(e) != 0;
        g_fg_req.on = fg::load(c);
        g_fg_req.cfg = c;
    }
}

// ---------------------------------------------------------------- pictures
void wait_until_shown(VkImage image) {
    if (!g_between) return;
    const frame_log::Timed timed(frame_log::g_display);
    std::unique_lock<std::mutex> lk(g_fgq_mutex);
    while (!g_fgq_cv.wait_for(lk, std::chrono::seconds(2), [image] { return std::ranges::find(g_fg_held, image) == g_fg_held.end(); })) LOG("[fg] waiting for a picture that is still to be shown");
}

void retire_image(const Image& old) {
    wait_until_shown(old.image);
    end_pass();
    on_complete([old] {
        for (VkImageView v : old.attachViews)
            if (v) vkDestroyImageView(R.device, v, nullptr);
        if (old.view) vkDestroyImageView(R.device, old.view, nullptr);
        vmaDestroyImage(R.vma, old.image, old.alloc);
    });
}

void set_game_step(int64_t ns) { g_game_step = ns; }
bool game_shown() { return g_first_picture.shown(frames_finished()); }

void show_own(Image& from, bool srgb, const VkRect2D& part) {
    if (!from.image) return;
    R.tv.srgb = srgb;
    R.tv.part = part;
    std::swap(R.tv.img, from);
}

// ---------------------------------------------------------------- debug image dumps (PNG)
static void png_chunk(FILE* f, const char* type, const uint8_t* data, uint32_t len) {
    uint8_t be[4] = {(uint8_t)(len >> 24), (uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len};
    fwrite(be, 1, 4, f);
    fwrite(type, 1, 4, f);
    if (len) fwrite(data, 1, len, f);
    uLong crc = crc32(0, (const Bytef*)type, 4);
    if (len) crc = crc32(crc, data, len);
    uint8_t c[4] = {(uint8_t)(crc >> 24), (uint8_t)(crc >> 16), (uint8_t)(crc >> 8), (uint8_t)crc};
    fwrite(c, 1, 4, f);
}

static std::atomic<int> g_pictures_writing{0};
static std::atomic<unsigned> g_png_parts{0};
int pictures_pending() { return g_pictures_writing.load(); }

static bool write_png(const char* path, const uint8_t* rgba, uint32_t w, uint32_t h) {
    std::vector<uint8_t> raw((size_t)(w * 4 + 1) * h);
    for (uint32_t y = 0; y < h; y++) {
        raw[(size_t)y * (w * 4 + 1)] = 0;
        memcpy(&raw[(size_t)y * (w * 4 + 1) + 1], rgba + (size_t)y * w * 4, (size_t)w * 4);
    }
    uLongf clen = compressBound(raw.size());
    std::vector<uint8_t> comp(clen);
    if (compress2(comp.data(), &clen, raw.data(), raw.size(), 6) != Z_OK) return false;
    std::string part = std::string(path) + ".part" + std::to_string(++g_png_parts);
    FILE* f = fopen(part.c_str(), "wb");
    if (!f) return false;
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    fwrite(sig, 1, 8, f);
    uint8_t ihdr[13] = {(uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
                        (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h, 8, 6, 0, 0, 0};
    png_chunk(f, "IHDR", ihdr, 13);
    png_chunk(f, "IDAT", comp.data(), (uint32_t)clen);
    png_chunk(f, "IEND", nullptr, 0);
    bool ok = !ferror(f);
    ok = fclose(f) == 0 && ok;
    if (ok) ok = rename(part.c_str(), path) == 0;
    if (!ok) remove(part.c_str());
    return ok;
}

static float half_to_float(uint16_t h) {
    uint32_t s = (h >> 15) & 1, e = (h >> 10) & 0x1F, m = h & 0x3FF;
    float v = e ? ldexpf(1.0f + m / 1024.0f, (int)e - 15) : ldexpf(m / 1024.0f, -14);
    return s ? -v : v;
}

// what the commands so far have copied there, for the processor once they are done
static void copied_for_host(VkBuffer buffer) {
    VkBufferMemoryBarrier b{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.buffer = buffer, b.size = VK_WHOLE_SIZE;
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, b.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(command_buffer(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &b, 0, nullptr);
}

void dump_texture(Image& src, const char* name, bool async, bool srgbEncode, const VkRect2D* part) {
    if (!src.image) return;
    uint32_t w = part ? part->extent.width : src.width, h = part ? part->extent.height : src.height;
    VkFormat f = src.format;
    bool depth = (src.aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
    uint32_t layers = depth ? std::max(src.layers, 1u) : 1;  // depth: all array slices side by side
    uint32_t bpp;
    switch (f) {
    case VK_FORMAT_R8_UNORM: bpp = 1; break;
    case VK_FORMAT_D16_UNORM: bpp = 2; break;
    case VK_FORMAT_R16G16B16A16_SFLOAT: bpp = 8; break;
    case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB: case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
    case VK_FORMAT_B10G11R11_UFLOAT_PACK32: case VK_FORMAT_D32_SFLOAT: case VK_FORMAT_D32_SFLOAT_S8_UINT:
    case VK_FORMAT_D24_UNORM_S8_UINT: case VK_FORMAT_X8_D24_UNORM_PACK32: bpp = 4; break;
    default: LOG("[gfx] dump: unsupported format %d", (int)f); return;
    }
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = (VkDeviceSize)w * h * bpp * layers;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo ai{};
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VkBuffer buf;
    VmaAllocation alloc;
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(R.vma, &bi, &ai, &buf, &alloc, &info) != VK_SUCCESS) return;
    prepare(src, Use::COPY_SRC);
    std::vector<VkBufferImageCopy> regions;
    for (uint32_t z = 0; z < layers; z++) {
        VkBufferImageCopy c{};
        c.bufferOffset = (VkDeviceSize)z * w * h * bpp;
        c.imageSubresource = {depth ? (VkImageAspectFlags)VK_IMAGE_ASPECT_DEPTH_BIT : (VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT,
                              0, z, 1};
        if (part) c.imageOffset = {part->offset.x, part->offset.y, 0};
        c.imageExtent = {w, h, 1};
        regions.push_back(c);
    }
    vkCmdCopyImageToBuffer(command_buffer(), src.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, (uint32_t)regions.size(),
                           regions.data());
    copied_for_host(buf);
    std::string file = name;
    // the pixels are copied out on the render thread; converting and encoding the PNG (tens of ms for
    // a full-size picture) runs on a thread of its own when async
    auto write = [=]() {
        vmaInvalidateAllocation(R.vma, alloc, 0, VK_WHOLE_SIZE);
        auto copy = std::make_shared<std::vector<uint8_t>>((const uint8_t*)info.pMappedData,
                                                           (const uint8_t*)info.pMappedData + bi.size);
        vmaDestroyBuffer(R.vma, buf, alloc);
        auto encode = [=]() {
            const uint8_t* raw = copy->data();
            uint32_t W = w * layers;
            std::vector<uint8_t> px((size_t)W * h * 4);
            if (depth) {
                // grey image, contrast-stretched to the range of values present
                for (uint32_t z = 0; z < layers; z++) {
                    std::vector<float> v((size_t)w * h);
                    for (size_t i = 0; i < v.size(); i++) {
                        size_t k = (size_t)z * w * h + i;
                        if (f == VK_FORMAT_D16_UNORM) v[i] = ((const uint16_t*)raw)[k] / 65535.0f;
                        else if (f == VK_FORMAT_D24_UNORM_S8_UINT || f == VK_FORMAT_X8_D24_UNORM_PACK32)
                            v[i] = (((const uint32_t*)raw)[k] & 0xFFFFFF) / 16777215.0f;
                        else v[i] = ((const float*)raw)[k];
                    }
                    float lo = 1, hi = 0;
                    for (float x : v) if (x < 1.0f) { lo = std::min(lo, x); hi = std::max(hi, x); }
                    for (uint32_t y = 0; y < h; y++)
                        for (uint32_t x = 0; x < w; x++) {
                            float d = v[(size_t)y * w + x];
                            uint8_t g = d >= 1.0f ? 255 : (uint8_t)std::clamp((d - lo) / std::max(hi - lo, 1e-6f) * 230.0f, 0.0f, 230.0f);
                            uint8_t* o = &px[((size_t)y * W + z * w + x) * 4];
                            o[0] = o[1] = o[2] = g;
                            o[3] = 255;
                        }
                }
            } else {
                for (size_t i = 0; i < (size_t)w * h; i++) {
                    uint8_t* o = &px[i * 4];
                    uint32_t v = 0;
                    if (bpp == 4) memcpy(&v, raw + i * 4, 4);
                    if (f == VK_FORMAT_A2B10G10R10_UNORM_PACK32) {
                        o[0] = (v & 0x3FF) >> 2; o[1] = ((v >> 10) & 0x3FF) >> 2; o[2] = ((v >> 20) & 0x3FF) >> 2;
                    } else if (f == VK_FORMAT_R8G8B8A8_UNORM || f == VK_FORMAT_R8G8B8A8_SRGB) {
                        memcpy(o, raw + i * 4, 3);
                    } else if (f == VK_FORMAT_R8_UNORM) {
                        o[0] = o[1] = o[2] = raw[i];
                    } else if (f == VK_FORMAT_B10G11R11_UFLOAT_PACK32) {
                        auto f11 = [](uint32_t m, uint32_t e) { return e ? ldexpf(1.0f + m / 64.0f, (int)e - 15) : ldexpf(m / 64.0f, -14); };
                        float r = f11(v & 0x3F, (v >> 6) & 0x1F), g = f11((v >> 11) & 0x3F, (v >> 17) & 0x1F),
                              b = ldexpf(1.0f + ((v >> 22) & 0x1F) / 32.0f, (int)((v >> 27) & 0x1F) - 15);
                        o[0] = (uint8_t)std::min(255.0f, r * 255); o[1] = (uint8_t)std::min(255.0f, g * 255); o[2] = (uint8_t)std::min(255.0f, b * 255);
                    } else {  // RGBA16F
                        for (int c = 0; c < 3; c++) {
                            uint16_t hv;
                            memcpy(&hv, raw + i * 8 + c * 2, 2);
                            o[c] = (uint8_t)std::clamp(half_to_float(hv) * 255.0f, 0.0f, 255.0f);
                        }
                    }
                    o[3] = 255;
                    if (srgbEncode)
                        for (int c = 0; c < 3; c++) {
                            float x = o[c] / 255.0f;
                            x = x <= 0.0031308f ? x * 12.92f : 1.055f * powf(x, 1 / 2.4f) - 0.055f;
                            o[c] = (uint8_t)std::clamp(x * 255.0f + 0.5f, 0.0f, 255.0f);
                        }
                }
            }
            if (write_png(file.c_str(), px.data(), W, h)) LOG("[gfx] wrote %s (%ux%u)", file.c_str(), W, h);
            if (async) g_pictures_writing--;
        };
        if (async) std::thread([encode] {
            platform::set_thread_name("picture file");
            encode();
        }).detach();
        else encode();
    };
    if (async) {
        g_pictures_writing++;
        on_complete(write);
    } else {
        wait_idle();
        write();
    }
}

static std::set<uint64_t> g_dump_frames = [] {
    std::set<uint64_t> f;
    if (const char* e = getenv("SUPERPAPERFLIP_DUMP_FRAMES"))
        for (const char* p = e; *p;) {
            f.insert(strtoull(p, (char**)&p, 10));
            while (*p == ',') p++;
        }
    return f;
}();

static void dump_tv(uint64_t frame) {
    char name[64];
    snprintf(name, sizeof name, "frame_%llu.png", (unsigned long long)frame);
    dump_texture(R.tv.img, name, true, R.tv.srgb, &R.tv.part);
    if (R.drc.img.image) {
        snprintf(name, sizeof name, "frame_%llu_second.png", (unsigned long long)frame);
        dump_texture(R.drc.img, name, true, R.drc.srgb);
    }
}

// SUPERPAPERFLIP_BETWEEN=2 to 4 makes the pictures in between also without a window
Screen* picture_between(float time, VkExtent2D window) {
    const between::Pair pair = between::pair();
    if (!pair) return nullptr;
    static Screen made;
    static VkRenderPass pass = VK_NULL_HANDLE;
    static PresentPipelines pipelines;
    static VkFramebuffer frame = VK_NULL_HANDLE;
    if (!pass) {
        VkAttachmentDescription a{};
        a.format = VK_FORMAT_R8G8B8A8_UNORM, a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = a.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sp{};
        sp.colorAttachmentCount = 1, sp.pColorAttachments = &ref;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount = 1, rp.pAttachments = &a, rp.subpassCount = 1, rp.pSubpasses = &sp;
        VK_CHECK(vkCreateRenderPass(R.device, &rp, nullptr, &pass));
        if (!create_between_pipelines(pipelines, pass)) fatal("no pipelines for pictures in between");
    }
    const VkExtent2D size = window.width ? window : R.tv.part.extent;
    if (made.img.width != size.width || made.img.height != size.height) {
        if (made.img.image) retire_image(made.img), on_complete([f = frame] { vkDestroyFramebuffer(R.device, f, nullptr); });
        made.img = {};
        if (!create_image(made.img, VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, size.width, size.height, 1, 1, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, false, false, false)) fatal("no memory for a picture in between");
        const VkImageView view = attachment_view(made.img, 0);
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = pass, fi.attachmentCount = 1, fi.pAttachments = &view, fi.width = size.width, fi.height = size.height, fi.layers = 1;
        VK_CHECK(vkCreateFramebuffer(R.device, &fi, nullptr, &frame));
        made.part = {{0, 0}, size};
    }
    prepare(R.tv.img, Use::SAMPLED);
    prepare(*pair.picture, Use::SAMPLED);
    prepare(made.img, Use::COLOR);
    end_pass();
    const Shot shot = shot_between({whole_view(R.tv.img), R.tv.part, R.tv.shape, R.tv.srgb}, pair, time);
    const VkDescriptorSet set = alloc_descriptor_set(g_between_gpu.dsl);
    show_between_in(set, shot);
    const VkCommandBuffer cmd = command_buffer();
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = pass, bi.framebuffer = frame, bi.renderArea = {{0, 0}, size};
    const ProfName name("picture in between");
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport vp{0, 0, (float)size.width, (float)size.height, 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &bi.renderArea);
    draw_shot(cmd, pipelines, shot, set, (float)size.width / size.height, {}, size, 1, 0, true);
    vkCmdEndRenderPass(cmd);
    return &made;
}

static void dump_between() {
    for (int k = 1; k < between::times(); k++)
        if (Screen* const s = picture_between((float)k / (float)between::times())) {
            char name[64];
            snprintf(name, sizeof name, "frame_%llu_%d.png", (unsigned long long)R.frame, k);
            dump_texture(s->img, name, true, false, &s->part);
        }
}

// ---------------------------------------------------------------- swap
uint64_t frames_submitted() { return g_frames_submitted.load(); }

uint64_t frames_finished() { return g_frames_completed.load(); }

uint64_t frames_completed() {
    static const bool strict = getenv("SUPERPAPERFLIP_STRICT_FLIPS") != nullptr;
    uint64_t done = g_frames_completed.load();
    return strict ? done : std::min<uint64_t>(g_frames_submitted.load(), done + 1);
}

static std::mutex g_completed_mutex;
static std::condition_variable g_completed_cv;
void wait_frames_completed(uint64_t frames, std::chrono::microseconds longest) {
    std::unique_lock<std::mutex> lk(g_completed_mutex);
    g_completed_cv.wait_for(lk, longest, [=] { return frames_completed() >= frames; });
}
static void count_frame(std::atomic<uint64_t>& frames) {
    {
        std::lock_guard<std::mutex> lk(g_completed_mutex);
        frames++;
    }
    g_completed_cv.notify_all();
}

// The game paces itself on frames finishing on the GPU (flips wait for them). Submissions are only
// polled when the render thread submits again, which can be most of a frame later while the game
// waits, serializing CPU and GPU. Instead each frame ends with an empty submission signalling a
// fence of its own, and a thread waits on those and reports completion right away.
namespace {
std::mutex g_fw_mutex;
std::condition_variable g_fw_cv;
struct GpuWait { VkFence fence; uint64_t record; int64_t sent; };
std::deque<GpuWait> g_fw_pending;
std::vector<VkFence> g_fw_free;

void frame_waiter_thread() {
    platform::set_thread_name("GPU frame wait");
    for (;;) {
        VkFence f;
        uint64_t record;
        int64_t sent;
        {
            std::unique_lock<std::mutex> lk(g_fw_mutex);
            g_fw_cv.wait(lk, [] { return !g_fw_pending.empty(); });
            f = g_fw_pending.front().fence;
            record = g_fw_pending.front().record;
            sent = g_fw_pending.front().sent;
            g_fw_pending.pop_front();
        }
        wait_fence(f);
        if (record) {
            {
                std::lock_guard<std::mutex> lk(g_record_mutex);
                g_record_done_ns[record % 128] = ns_of(Clock::now());
                g_record_finished_id = record;
            }
            g_record_cv.notify_all();
            continue;
        }
        vkResetFences(R.device, 1, &f);
        g_frame_done_ns[g_frames_completed.load() % 16] = ns_of(Clock::now());
        frame_log::g_finished += ns_of(Clock::now()) - sent;
        count_frame(g_frames_completed);
        std::lock_guard<std::mutex> lk(g_fw_mutex);
        g_fw_free.push_back(f);
    }
}

void start_frame_waiter() {
    static std::once_flag once;
    std::call_once(once, [] { std::thread(frame_waiter_thread).detach(); });
}

void wait_for_gpu(VkFence f, uint64_t record, int64_t sent) {
    std::lock_guard<std::mutex> lk(g_fw_mutex);
    g_fw_pending.push_back({f, record, sent});
    g_fw_cv.notify_one();
}

void submit_frame_end(VkFence f) {
    {
        std::lock_guard<std::mutex> lk(R.queueMutex);
        VK_CHECK(vkQueueSubmit(R.queue, 0, nullptr, f));
    }
    wait_for_gpu(f, 0, ns_of(wait_record_submitted(g_record_submitted_id)));
}

// after the frame's work has been submitted: queue order makes this fence signal once it is done
void signal_frame_end() {
    start_frame_waiter();
    VkFence f = VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> lk(g_fw_mutex);
        if (!g_fw_free.empty()) {
            f = g_fw_free.back();
            g_fw_free.pop_back();
        }
    }
    if (!f) {
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK_CHECK(vkCreateFence(R.device, &fi, nullptr, &f));
    }
    if (rec::enabled()) enqueue_record_frame_end(f);
    else submit_frame_end(f);
}
}  // namespace

// dumps of the picture requested ahead of time (thumbnails and checks)
uint64_t frame_count() { return __atomic_load_n(&R.frame, __ATOMIC_RELAXED); }
void save_picture(const std::string& path) {
    if (!R.tv.img.image) return;
    dump_texture(R.tv.img, path.c_str(), true, R.tv.srgb, &R.tv.part);
    wait_idle();  // no other frame may come to look whether it is done: the game may stand still
}

// performance overlay: game frame times over one-second windows, and running totals for the average
static std::mutex g_perf_mu;
static float g_perf[kPerfStats];
static void perf_frame() {
    using clk = std::chrono::steady_clock;
    static clk::time_point last{}, windowStart{};
    static double sumMs = 0, maxMs = 0;
    static int frames = 0, late = 0;
    static uint64_t presents0 = 0;
    static double totalFrames = 0, totalSec = 0;
    clk::time_point now = clk::now();
    if (last != clk::time_point{}) {
        double ms = std::chrono::duration<double, std::milli>(now - last).count();
        sumMs += ms;
        maxMs = std::max(maxMs, ms);
        if (ms > 25) late++;
        frames++;
        // gaps over a second are the app paused or in the background, not game frames
        if (ms <= 1000) {
            std::lock_guard<std::mutex> lk(g_perf_mu);
            totalFrames++;
            totalSec += ms / 1000;
            g_perf[5] = (float)totalFrames;
            g_perf[6] = (float)totalSec;
        }
    } else {
        windowStart = now;
    }
    last = now;
    double el = std::chrono::duration<double>(now - windowStart).count();
    if (el >= 1.0 && frames) {
        uint64_t p = g_presents.load(std::memory_order_relaxed);
        std::lock_guard<std::mutex> lk(g_perf_mu);
        g_perf[0] = (float)(frames / el);
        g_perf[1] = (float)(sumMs / frames);
        g_perf[2] = (float)maxMs;
        g_perf[3] = (float)((p - presents0) / el);
        g_perf[7] = (float)R.tv.part.extent.width;
        g_perf[8] = (float)R.tv.part.extent.height;
        g_perf[4] = fg::loaded() ? fg::gpu_ms() : 0.0f;
        if (platform::detailed_log()) LOG("[perf] game %.1f fps, frame %.1f ms, max %.1f, late %d", g_perf[0], g_perf[1], g_perf[2], late);
        late = 0;
        presents0 = p;
        windowStart = now;
        sumMs = maxMs = 0;
        frames = 0;
    }
}
const char* driver_info() { return R.driverInfo.c_str(); }
const char* gpu_name() { return R.device ? R.props.deviceName : ""; }

// `gpu_lost` in the working directory (the app's files folder, jni_main.cpp): the GPU and the driver
// that lost the device; MainActivity offers another GPU driver at the next start.
void vk_note_device_lost() {
    static std::atomic<bool> noted{false};
    if (noted.exchange(true)) return;
    if (FILE* f = fopen("gpu_lost", "w")) {
        const char* custom = getenv("SUPERPAPERFLIP_GPU_DRIVER_DIR");
        fprintf(f, "%s\n%s\n%s\n", R.device ? R.props.deviceName : "", R.driverInfo.c_str(), custom ? custom : "");
        fclose(f);
    }
    LOG("[vk] device lost (%s, %s): the next start offers another GPU driver", R.device ? R.props.deviceName : "?", R.driverInfo.c_str());
    rec::crumbs_report();
}
bool driver_fallback() { return g_driver_fallback; }

void wait_fence(VkFence f) {
    // (10 s: far beyond any frame's work; Mali's own job timeout, when it fires, reports a lost device)
    VkResult r = vkWaitForFences(R.device, 1, &f, VK_TRUE, 10'000'000'000ull);
    if (r == VK_SUCCESS) return;
    if (r == VK_TIMEOUT) LOG("[vk] GPU hang: a submission didn't finish in 10 s%s", fg::loaded() ? " (frame generation on)" : "");
    vk_note_device_lost();
    fatal("vkWaitForFences failed: VkResult %d (%s)", (int)r, r == VK_TIMEOUT ? "GPU hang" : "device lost");
}

void perf_stats(float out[kPerfStats]) {
    {
        std::lock_guard<std::mutex> lk(g_perf_mu);
        memcpy(out, g_perf, sizeof g_perf);
    }
}

bool picture_wanted() { return g_unshown.load() && g_show_tries.load() > 0; }

// The game's first pictures are black. The page over the game stays until there is something to see, but not for ever.
static std::atomic<bool> g_game_drawn{false};

// The picture made small by the GPU, half as large each time, so that all of it counts; then the last one is read.
struct Glance {
    static constexpr uint32_t kWide = 96;  // at most
    std::vector<Image> smaller;
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
    const uint8_t* points = nullptr;
    bool waits = false;

    bool make(const Image& of) {
        drop();
        uint32_t w = of.width, h = of.height;
        do {
            w = std::max(1u, w / 2), h = std::max(1u, h / 2);
            if (!create_image(smaller.emplace_back(), VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, of.format, w, h, 1, 1, 1,
                              VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, false, false, false)) return false;
        } while (w > kWide);
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = (VkDeviceSize)w * h * 4;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo ai{};
        ai.usage = VMA_MEMORY_USAGE_AUTO;
        ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo info{};
        if (vmaCreateBuffer(R.vma, &bi, &ai, &buffer, &memory, &info) != VK_SUCCESS) return false;
        points = (const uint8_t*)info.pMappedData;
        return true;
    }
    void drop() {
        for (const Image& i : smaller)
            if (i.image) retire_image(i);
        smaller.clear();
        if (buffer) vmaDestroyBuffer(R.vma, buffer, memory);
        buffer = VK_NULL_HANDLE;
    }
};

static void look_for_light() {
    constexpr int kLongest = 600, kEach = 4, kDark = 24, kLit = 4;  // pictures; a channel's value; points of the small picture
    static int looked = 0;
    static Glance glance;
    if (glance.waits || (g_game_drawn && glance.smaller.empty())) return;
    if (g_game_drawn) return glance.drop();
    Image& picture = R.tv.img;
    if (++looked > kLongest || (picture.image && picture.format != VK_FORMAT_R8G8B8A8_UNORM && picture.format != VK_FORMAT_R8G8B8A8_SRGB)) {
        g_game_drawn = true;
        return;
    }
    if (!picture.image || looked % kEach) return;
    if ((glance.smaller.empty() || glance.smaller[0].width != picture.width / 2 || glance.smaller[0].height != picture.height / 2) && !glance.make(picture)) {
        g_game_drawn = true;
        return;
    }
    Image* from = &picture;
    for (Image& to : glance.smaller) {
        prepare(*from, Use::COPY_SRC);
        prepare(to, Use::COPY_DST);
        VkImageBlit whole{};
        whole.srcSubresource = whole.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        whole.srcOffsets[1] = {(int)from->width, (int)from->height, 1};
        whole.dstOffsets[1] = {(int)to.width, (int)to.height, 1};
        vkCmdBlitImage(command_buffer(), from->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &whole, VK_FILTER_LINEAR);
        from = &to;
    }
    prepare(*from, Use::COPY_SRC);
    VkBufferImageCopy all{};
    all.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    all.imageExtent = {from->width, from->height, 1};
    vkCmdCopyImageToBuffer(command_buffer(), from->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, glance.buffer, 1, &all);
    copied_for_host(glance.buffer);
    glance.waits = true;
    on_complete([size = (size_t)from->width * from->height * 4] {
        vmaInvalidateAllocation(R.vma, glance.memory, 0, VK_WHOLE_SIZE);
        int lit = 0;
        for (size_t i = 0; i < size; i += 4) lit += std::max({glance.points[i], glance.points[i + 1], glance.points[i + 2]}) > kDark;
        if (lit >= kLit) g_game_drawn = true;
        glance.waits = false;
    });
}

namespace {
struct StillWindow {
    Image img;
    VkImageView view = VK_NULL_HANDLE;
    VkFramebuffer fb = VK_NULL_HANDLE;
    uint64_t life = 0;
    VkExtent2D size{};
} g_still;

// the work that the window's picture is, without the window
void draw_still_window() {
    const std::unique_lock<std::mutex> wl = window_for_drawing();
    if (!g_sc.sc || !g_sc.pass || !g_sc.pipeline || !R.tv.img.image) return;
    const bool page = std::exchange(g_sc.page, false);  // the menu's may be in the window now
    note_game(g_sc);
    const VkExtent2D size = drawn_size(g_sc, g_sc.window_size);
    g_sc.page = page;
    if (!g_still.fb || g_still.life != g_sc.life || g_still.size.width != size.width || g_still.size.height != size.height) {
        drop_still_window();
        if (!create_image(g_still.img, VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, g_sc.format, size.width, size.height, 1, 1, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, false, false, false)) return;
        g_still.view = make_view(g_still.img, VK_IMAGE_VIEW_TYPE_2D, 0, 1, {}, VK_IMAGE_ASPECT_COLOR_BIT);
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = g_sc.pass;
        fi.attachmentCount = 1;
        fi.pAttachments = &g_still.view;
        fi.width = size.width;
        fi.height = size.height;
        fi.layers = 1;
        VK_CHECK(vkCreateFramebuffer(R.device, &fi, nullptr, &g_still.fb));
        g_still.life = g_sc.life;
        g_still.size = size;
    }
    prepare(R.tv.img, Use::SAMPLED);
    const int mode = fit_mode();
    const float shape = picture_shape(g_sc, size);
    Screen& game = enlarged(R.tv, shape, g_tv_rect, size, mode, 0);
    end_pass();
    const VkCommandBuffer cmd = command_buffer();
    const VkClearValue clear{};
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = g_sc.pass;
    bi.framebuffer = g_still.fb;
    bi.renderArea = {{0, 0}, size};
    bi.clearValueCount = 1;
    bi.pClearValues = &clear;
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport vp{0, 0, (float)size.width, (float)size.height, 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &bi.renderArea);
    draw_screen(cmd, g_sc.pipeline, game, shape, g_tv_rect, size, mode, 0, true);
    vkCmdEndRenderPass(cmd);
}
}  // namespace

void drop_still_window() {
    if (g_still.fb)
        on_complete([fb = g_still.fb, view = g_still.view] {
            vkDestroyFramebuffer(R.device, fb, nullptr);
            vkDestroyImageView(R.device, view, nullptr);
        });
    if (g_still.img.image) retire_image(g_still.img);
    g_still = {};
}

void close_still_picture() {
    static uint64_t before = 0;
    end_pass();
    R.frame++;
    looks::next_frame();
    draw_still_window();
    const uint64_t id = submit();
    if (rec::enabled()) {
        // as in play, the next picture is recorded while the graphics chip draws this one
        const uint64_t done = std::exchange(before, id);
        std::unique_lock<std::mutex> lk(g_record_mutex);
        g_record_cv.wait(lk, [done] { return g_record_finished_id >= done; });
    } else {
        wait_idle();
    }
    trim_upload_chunks();
}

void show_page() {
    DrcPage* const page = page_over_game();
    if (!page) return;
    if (gen_on()) fg_wait_present(true);
    if (!present_frame(page)) submit();
}

void show_again() {
    g_show_tries--;
    if (page_over_game()) g_unshown &= ~kMainWindow;
    if (g_unshown & kMainWindow) {
        const unsigned window = g_first_picture.window();
        g_showing_again = true;
        if (!present()) submit();
        else {
            std::lock_guard<std::mutex> wl(g_window_mutex);
            g_first_picture.presented(frames_submitted(), g_game_drawn, true, window);
        }
        g_showing_again = false;
    }
    if (g_unshown & kDrcWindow) present_drc_window();
}



void swap() {
    perf_frame();
    platform::perf_hint_frame(g_game_step);
    apply_frame_generation();
    apply_between();
    static bool sync_gpu = getenv("SUPERPAPERFLIP_SYNC_GPU") != nullptr;
    if (sync_gpu) wait_idle();
    end_pass();
    R.frame++;
    looks::next_frame();
    between::next_frame();
    // an installed GPU driver ran the game for a few seconds: its start marker goes (MainActivity
    // switches back to the system driver if it finds one); not if the system driver runs instead
    if (R.frame == 120 && !g_driver_fallback)
        if (const char* probe = getenv("SUPERPAPERFLIP_GPU_DRIVER_PROBE"); probe && *probe) remove(probe);
    look_for_light();
    if (g_dump_frames.count(R.frame)) dump_tv(R.frame), dump_between();
    present_drc_window();
    const unsigned window = g_first_picture.window();
    if (page_over_game() || !present()) submit();
    else {
        const std::unique_lock<std::mutex> wl = window_for_drawing();
        g_first_picture.presented(frames_submitted() + 1, g_game_drawn, true, window);
    }
    signal_frame_end();
    count_frame(g_frames_submitted);
    prof_frame();
    static bool detailed = false;
    static uint64_t reported = 0;
    if (!platform::detailed_log()) detailed = false;
    else if (!detailed || R.frame % 300 == 1) {
        const double frames = (double)std::max<uint64_t>(R.frame - reported, 1);
        detailed = true;
        reported = R.frame;
        LOG("[gfx] frame %llu, %llu draws so far", (unsigned long long)R.frame, (unsigned long long)R.drawCount);
        if (uint64_t shown = g_extra_shown.exchange(0), skipped = g_extra_skipped.exchange(0); shown || skipped)
            LOG("[gfx] extra windows, last %.0f frames: %llu pictures, %llu skipped (no free image); waiting %.2f ms/frame, handing over %.2f ms/frame",
                frames, (unsigned long long)shown, (unsigned long long)skipped, g_extra_acquire_ns.exchange(0) / frames / 1e6,
                g_extra_present_ns.exchange(0) / frames / 1e6);
        else g_extra_acquire_ns = g_extra_present_ns = 0;
        uint64_t ns = g_record_cpu_ns.exchange(0), bytes = g_record_stream_bytes.exchange(0), streams = g_record_streams.exchange(0);
        if (streams)
            LOG("[gfx] last %.0f frames: record %.1f ms/frame, stream %.1f KiB/frame, %.1f submits/frame", frames,
                ns / frames / 1e6, bytes / frames / 1024.0, streams / frames);
        frame_log::report(frames);
    }
    if (R.frame % 3600 == 0) {  // once a minute: the trend shows in the log a crash log carries
        char pn[200];
        platform::process_numbers(pn, sizeof pn);
        LOG("[proc] %s", pn);
        VmaTotalStatistics vs{};
        vmaCalculateStatistics(R.vma, &vs);
        LOG("[gfx] all Vulkan memory %.0f MB in %u blocks", vs.total.statistics.blockBytes / 1048576.0, vs.total.statistics.blockCount);
    }
    // keep the driver's compiled pipelines across launches (the app can be killed at any time)
    if (R.frame % 3600 == 0) {
        if (spirv_cache_pending()) spirv_cache_request_save();
        pipeline_saver().request();
    }
    trim_upload_chunks();
}

}  // namespace gfx
