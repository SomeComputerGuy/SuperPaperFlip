#include "cut_guard.h"

#include <span>

#include "runtime.h"
#include "vk_compile_journal.h"

namespace gfx::cut {
namespace {
const uint32_t kCompare[] = {
#include "cut_compare.comp.inc"
};

const uint32_t kCopy[] = {
#include "cut_copy.comp.inc"
};

struct Program {
    VkDescriptorSetLayout sets = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
};

struct State {
    Program compare, copy;
    bool tried = false;
    VkBuffer groups = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> compareSets, copySets;
    size_t frames = 0;
} S;

bool make(Program& p, std::span<const uint32_t> shader, const std::vector<VkDescriptorType>& types) {
    std::vector<VkDescriptorSetLayoutBinding> b;
    for (size_t i = 0; i < types.size(); i++) b.push_back({(uint32_t)i, types[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = (uint32_t)b.size();
    dl.pBindings = b.data();
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &p.sets;
    if (vkCreateDescriptorSetLayout(R.device, &dl, nullptr, &p.sets) != VK_SUCCESS || vkCreatePipelineLayout(R.device, &pl, nullptr, &p.layout) != VK_SUCCESS)
        return false;
    const uint64_t moduleId = compile_journal::module_id(shader.data(), shader.size_bytes()), pipelineId = compile_journal::pipeline_id(&moduleId, 1);
    if (compile_journal::left_out(compile_journal::kPipeline, pipelineId)) return false;
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.pName = "main";
    ci.layout = p.layout;
    ci.stage.module = create_module(shader.data(), shader.size_bytes());
    if (!ci.stage.module) return false;
    VkResult r;
    {
        compile_journal::Scope journal(compile_journal::kPipeline, pipelineId);
        r = create_compute_pipelines(1, &ci, &p.pipe);
    }
    vkDestroyShaderModule(R.device, ci.stage.module, nullptr);
    if (r != VK_SUCCESS) p.pipe = VK_NULL_HANDLE;
    return p.pipe != VK_NULL_HANDLE;
}

bool make_programs() {
    if (!S.tried) {
        S.tried = true;
        const VkDescriptorType picture = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        const VkPhysicalDeviceLimits& l = R.props.limits;
        if (l.maxComputeWorkGroupInvocations < 128 || l.maxComputeWorkGroupSize[0] < 128 ||
            !make(S.compare, kCompare, {picture, picture, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}) ||
            !make(S.copy, kCopy, {picture, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE}))
            LOG("[fg] scene cuts cannot be found on this GPU");
    }
    return S.compare.pipe && S.copy.pipe;
}

VkDescriptorSet new_set(const Program& p) {
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = S.pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &p.sets;
    VkDescriptorSet set;
    VK_CHECK(vkAllocateDescriptorSets(R.device, &ai, &set));
    return set;
}

void bind(VkDescriptorSet set, uint32_t binding, VkDescriptorType type, VkImageView view) {
    const VkDescriptorImageInfo image{R.linearClamp, view, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorBufferInfo buffer{S.groups, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.dstBinding = binding;
    w.descriptorCount = 1;
    w.descriptorType = type;
    w.pImageInfo = &image;
    w.pBufferInfo = &buffer;
    vkUpdateDescriptorSets(R.device, 1, &w, 0, nullptr);
}

void wait(VkCommandBuffer cmd, VkPipelineStageFlags from, VkAccessFlags wrote, VkPipelineStageFlags to, VkAccessFlags reads) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = wrote;
    b.dstAccessMask = reads;
    vkCmdPipelineBarrier(cmd, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
}
}

void resize(const std::vector<VkImageView>& frames, const std::vector<VkImageView>& made) {
    release();
    if (!make_programs()) return;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = 12;
    bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    VmaAllocationCreateInfo ai{};
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    if (vmaCreateBuffer(R.vma, &bi, &ai, &S.groups, &S.memory, nullptr) != VK_SUCCESS) {
        S.groups = VK_NULL_HANDLE;
        return;
    }
    const size_t n = frames.size(), pairs = n * n, copies = n * made.size();
    const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, (uint32_t)(2 * pairs + copies)},
                                          {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, (uint32_t)pairs},
                                          {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, (uint32_t)copies}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = (uint32_t)(pairs + copies);
    pi.poolSizeCount = 3;
    pi.pPoolSizes = sizes;
    VK_CHECK(vkCreateDescriptorPool(R.device, &pi, nullptr, &S.pool));
    for (size_t before = 0; before < n; before++) {
        for (size_t now = 0; now < n; now++) {
            S.compareSets.push_back(new_set(S.compare));
            bind(S.compareSets.back(), 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, frames[before]);
            bind(S.compareSets.back(), 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, frames[now]);
            bind(S.compareSets.back(), 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_NULL_HANDLE);
        }
        for (VkImageView out : made) {
            S.copySets.push_back(new_set(S.copy));
            bind(S.copySets.back(), 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, frames[before]);
            bind(S.copySets.back(), 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, out);
        }
    }
    S.frames = n;
}

void compare(VkCommandBuffer cmd, size_t now, size_t before) {
    if (!S.frames) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, S.compare.pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, S.compare.layout, 0, 1, &S.compareSets[before * S.frames + now], 0, nullptr);
    vkCmdDispatch(cmd, 1, 1, 1);
}

void hold(VkCommandBuffer cmd, size_t before, const std::vector<size_t>& made) {
    if (!S.frames) return;
    wait(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
         VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, S.copy.pipe);
    const size_t outs = S.copySets.size() / S.frames;
    for (size_t k : made) {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, S.copy.layout, 0, 1, &S.copySets[before * outs + k], 0, nullptr);
        vkCmdDispatchIndirect(cmd, S.groups, 0);
    }
}

void release() {
    if (S.pool) vkDestroyDescriptorPool(R.device, S.pool, nullptr);
    if (S.groups) vmaDestroyBuffer(R.vma, S.groups, S.memory);
    S.pool = VK_NULL_HANDLE;
    S.groups = VK_NULL_HANDLE;
    S.compareSets.clear();
    S.copySets.clear();
    S.frames = 0;
}

void destroy() {
    release();
    for (Program* p : {&S.compare, &S.copy}) {
        if (p->pipe) vkDestroyPipeline(R.device, p->pipe, nullptr);
        if (p->layout) vkDestroyPipelineLayout(R.device, p->layout, nullptr);
        if (p->sets) vkDestroyDescriptorSetLayout(R.device, p->sets, nullptr);
        *p = Program{};
    }
    S.tried = false;
}
}
