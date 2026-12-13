#include "vk_upscaler.hpp"
#include "vk_upscaler_shaders.hpp"
#include "logger.hpp"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <memory>
#include <mutex>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace pqb {

namespace {

constexpr const char* TAG = "VkUpscaler";
constexpr uint32_t kRingSize = 6;
constexpr uint32_t kMaxDescSetsPerSlot = 16;
constexpr uint32_t kMaxViewsPerBatch = kMaxDescSetsPerSlot / 2;

struct UpscalerPushConstants {
    float src_uv_rect[4];   // u0, v0, u_scale, v_scale
    float src_tex_size[4];  // src_w, src_h, 1/src_w, 1/src_h
    float color_row0[4];    // m00, m01, m02, gamma
    float color_row1[4];    // m10, m11, m12, contrast
    float color_row2[4];    // m20, m21, m22, sharpness
    float flags[4];         // array_layer, flip_y (0 or 1), dst_w, dst_h
};
static_assert(sizeof(UpscalerPushConstants) == 96,
              "UpscalerPushConstants must be exactly 96 bytes");

enum class PipelineKind : size_t {
    SGSR_2D = 0,
    SGSR_ARRAY = 1,
    FSR_EASU_2D = 2,
    FSR_EASU_ARRAY = 3,
    FSR_RCAS_2D = 4,
    COLOR_BLIT_2D = 5,
    COLOR_BLIT_ARRAY = 6,
    COUNT = 7
};

constexpr size_t kPipelineCount = static_cast<size_t>(PipelineKind::COUNT);

template <typename T>
inline T u64_to_handle(uint64_t handle) {
    if constexpr (std::is_pointer_v<T>) {
        return reinterpret_cast<T>(static_cast<uintptr_t>(handle));
    } else {
        return static_cast<T>(handle);
    }
}

inline VkImage u64_to_vk_image(uint64_t handle) {
    return u64_to_handle<VkImage>(handle);
}

struct ImageViewKey {
    uint64_t image = 0;
    int32_t format = 0;
    int32_t view_type = 0;
    uint32_t base_layer = 0;
    uint32_t layer_count = 1;

    bool operator==(const ImageViewKey& o) const = default;
};

struct ImageViewKeyHash {
    size_t operator()(const ImageViewKey& k) const noexcept {
        size_t h = std::hash<uint64_t>{}(k.image);
        h ^= std::hash<int32_t>{}(k.format) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        h ^= std::hash<int32_t>{}(k.view_type) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        h ^= std::hash<uint32_t>{}(k.base_layer) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        h ^= std::hash<uint32_t>{}(k.layer_count) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return h;
    }
};

struct FramebufferKey {
    uint64_t render_pass = 0;
    uint64_t image_view = 0;
    uint32_t width = 0;
    uint32_t height = 0;

    bool operator==(const FramebufferKey& o) const = default;
};

struct FramebufferKeyHash {
    size_t operator()(const FramebufferKey& k) const noexcept {
        size_t h = std::hash<uint64_t>{}(k.render_pass);
        h ^= std::hash<uint64_t>{}(k.image_view) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        h ^= std::hash<uint32_t>{}(k.width) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        h ^= std::hash<uint32_t>{}(k.height) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return h;
    }
};

template <typename HandleT>
inline uint64_t vk_handle_to_u64(HandleT h) {
    if constexpr (std::is_pointer_v<HandleT>) {
        return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(h));
    } else {
        return static_cast<uint64_t>(h);
    }
}

struct FormatPipelineCache {
    VkRenderPass rp_dont_care = VK_NULL_HANDLE;
    VkRenderPass rp_load = VK_NULL_HANDLE;
    std::array<VkPipeline, kPipelineCount> pipelines{};
};

struct IntermediateTarget {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0;
    uint32_t height = 0;
};

struct RingSlot {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    bool fence_in_flight = false;
    std::array<VkDescriptorSet, kMaxDescSetsPerSlot> desc_sets{};
    IntermediateTarget intermediate{};
};

struct VkProcs {
    PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkGetDeviceQueue vkGetDeviceQueue = nullptr;
    PFN_vkCreateImage vkCreateImage = nullptr;
    PFN_vkDestroyImage vkDestroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements vkGetImageMemoryRequirements = nullptr;
    PFN_vkBindImageMemory vkBindImageMemory = nullptr;
    PFN_vkAllocateMemory vkAllocateMemory = nullptr;
    PFN_vkFreeMemory vkFreeMemory = nullptr;
    PFN_vkCreateImageView vkCreateImageView = nullptr;
    PFN_vkDestroyImageView vkDestroyImageView = nullptr;
    PFN_vkCreateSampler vkCreateSampler = nullptr;
    PFN_vkDestroySampler vkDestroySampler = nullptr;
    PFN_vkCreateRenderPass vkCreateRenderPass = nullptr;
    PFN_vkDestroyRenderPass vkDestroyRenderPass = nullptr;
    PFN_vkCreateFramebuffer vkCreateFramebuffer = nullptr;
    PFN_vkDestroyFramebuffer vkDestroyFramebuffer = nullptr;
    PFN_vkCreateDescriptorSetLayout vkCreateDescriptorSetLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout vkDestroyDescriptorSetLayout = nullptr;
    PFN_vkCreateDescriptorPool vkCreateDescriptorPool = nullptr;
    PFN_vkDestroyDescriptorPool vkDestroyDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets vkAllocateDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets vkUpdateDescriptorSets = nullptr;
    PFN_vkCreateShaderModule vkCreateShaderModule = nullptr;
    PFN_vkDestroyShaderModule vkDestroyShaderModule = nullptr;
    PFN_vkCreatePipelineLayout vkCreatePipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout vkDestroyPipelineLayout = nullptr;
    PFN_vkCreatePipelineCache vkCreatePipelineCache = nullptr;
    PFN_vkDestroyPipelineCache vkDestroyPipelineCache = nullptr;
    PFN_vkCreateGraphicsPipelines vkCreateGraphicsPipelines = nullptr;
    PFN_vkDestroyPipeline vkDestroyPipeline = nullptr;
    PFN_vkCreateCommandPool vkCreateCommandPool = nullptr;
    PFN_vkDestroyCommandPool vkDestroyCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers vkAllocateCommandBuffers = nullptr;
    PFN_vkCreateFence vkCreateFence = nullptr;
    PFN_vkDestroyFence vkDestroyFence = nullptr;
    PFN_vkWaitForFences vkWaitForFences = nullptr;
    PFN_vkResetFences vkResetFences = nullptr;
    PFN_vkBeginCommandBuffer vkBeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer vkEndCommandBuffer = nullptr;
    PFN_vkResetCommandBuffer vkResetCommandBuffer = nullptr;
    PFN_vkCmdPipelineBarrier vkCmdPipelineBarrier = nullptr;
    PFN_vkCmdBeginRenderPass vkCmdBeginRenderPass = nullptr;
    PFN_vkCmdEndRenderPass vkCmdEndRenderPass = nullptr;
    PFN_vkCmdBindPipeline vkCmdBindPipeline = nullptr;
    PFN_vkCmdBindDescriptorSets vkCmdBindDescriptorSets = nullptr;
    PFN_vkCmdPushConstants vkCmdPushConstants = nullptr;
    PFN_vkCmdSetViewport vkCmdSetViewport = nullptr;
    PFN_vkCmdSetScissor vkCmdSetScissor = nullptr;
    PFN_vkCmdDraw vkCmdDraw = nullptr;
    PFN_vkQueueSubmit vkQueueSubmit = nullptr;
    PFN_vkDeviceWaitIdle vkDeviceWaitIdle = nullptr;
};

struct VkUpscalerSession {
    bool initialized = false;
    bool failed = false;

    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice phys_device = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    uint32_t queue_family = 0;
    uint32_t queue_index = 0;
    VkQueue queue = VK_NULL_HANDLE;

    VkProcs fn{};

    VkSampler linear_sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout desc_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool desc_pool = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipelineCache pipeline_cache = VK_NULL_HANDLE;
    VkCommandPool cmd_pool = VK_NULL_HANDLE;

    VkShaderModule vert_shader = VK_NULL_HANDLE;
    std::array<VkShaderModule, kPipelineCount> frag_shaders{};

    std::array<RingSlot, kRingSize> ring{};
    uint32_t ring_index = 0;

    std::unordered_map<int32_t, FormatPipelineCache> format_caches;
    std::unordered_map<ImageViewKey, VkImageView, ImageViewKeyHash> view_cache;
    std::unordered_map<FramebufferKey, VkFramebuffer, FramebufferKeyHash> fb_cache;
};

std::mutex g_vk_mutex;
std::unordered_map<XrSession, std::unique_ptr<VkUpscalerSession>> g_vk_sessions;

std::mutex g_queue_map_mutex;
std::unordered_map<uint64_t, std::mutex> g_queue_mutexes;

bool load_vk_procs(VkUpscalerSession& s) {
    void* vk_lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_NOLOAD);
    if (!vk_lib) {
        vk_lib = dlopen("libvulkan.so", RTLD_NOW);
    }
    if (!vk_lib) {
        PQB_ERROR(TAG, "Failed to dlopen libvulkan.so");
        return false;
    }

    auto vk_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        dlsym(vk_lib, "vkGetInstanceProcAddr"));
    auto vk_gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
        dlsym(vk_lib, "vkGetDeviceProcAddr"));
    if (!vk_gipa || !vk_gdpa) {
        PQB_ERROR(TAG, "Failed to resolve vkGetInstanceProcAddr / vkGetDeviceProcAddr");
        return false;
    }

    s.fn.vkGetPhysicalDeviceMemoryProperties =
        reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
            vk_gipa(s.instance, "vkGetPhysicalDeviceMemoryProperties"));

    auto load = [&](const char* name, auto& out_fn) {
        out_fn = reinterpret_cast<std::decay_t<decltype(out_fn)>>(
            vk_gdpa(s.device, name));
        if (!out_fn) {
            PQB_ERROR(TAG, "Missing Vulkan device proc: %s", name);
            return false;
        }
        return true;
    };

    return s.fn.vkGetPhysicalDeviceMemoryProperties != nullptr &&
           load("vkGetDeviceQueue", s.fn.vkGetDeviceQueue) &&
           load("vkCreateImage", s.fn.vkCreateImage) &&
           load("vkDestroyImage", s.fn.vkDestroyImage) &&
           load("vkGetImageMemoryRequirements", s.fn.vkGetImageMemoryRequirements) &&
           load("vkBindImageMemory", s.fn.vkBindImageMemory) &&
           load("vkAllocateMemory", s.fn.vkAllocateMemory) &&
           load("vkFreeMemory", s.fn.vkFreeMemory) &&
           load("vkCreateImageView", s.fn.vkCreateImageView) &&
           load("vkDestroyImageView", s.fn.vkDestroyImageView) &&
           load("vkCreateSampler", s.fn.vkCreateSampler) &&
           load("vkDestroySampler", s.fn.vkDestroySampler) &&
           load("vkCreateRenderPass", s.fn.vkCreateRenderPass) &&
           load("vkDestroyRenderPass", s.fn.vkDestroyRenderPass) &&
           load("vkCreateFramebuffer", s.fn.vkCreateFramebuffer) &&
           load("vkDestroyFramebuffer", s.fn.vkDestroyFramebuffer) &&
           load("vkCreateDescriptorSetLayout", s.fn.vkCreateDescriptorSetLayout) &&
           load("vkDestroyDescriptorSetLayout", s.fn.vkDestroyDescriptorSetLayout) &&
           load("vkCreateDescriptorPool", s.fn.vkCreateDescriptorPool) &&
           load("vkDestroyDescriptorPool", s.fn.vkDestroyDescriptorPool) &&
           load("vkAllocateDescriptorSets", s.fn.vkAllocateDescriptorSets) &&
           load("vkUpdateDescriptorSets", s.fn.vkUpdateDescriptorSets) &&
           load("vkCreateShaderModule", s.fn.vkCreateShaderModule) &&
           load("vkDestroyShaderModule", s.fn.vkDestroyShaderModule) &&
           load("vkCreatePipelineLayout", s.fn.vkCreatePipelineLayout) &&
           load("vkDestroyPipelineLayout", s.fn.vkDestroyPipelineLayout) &&
           load("vkCreatePipelineCache", s.fn.vkCreatePipelineCache) &&
           load("vkDestroyPipelineCache", s.fn.vkDestroyPipelineCache) &&
           load("vkCreateGraphicsPipelines", s.fn.vkCreateGraphicsPipelines) &&
           load("vkDestroyPipeline", s.fn.vkDestroyPipeline) &&
           load("vkCreateCommandPool", s.fn.vkCreateCommandPool) &&
           load("vkDestroyCommandPool", s.fn.vkDestroyCommandPool) &&
           load("vkAllocateCommandBuffers", s.fn.vkAllocateCommandBuffers) &&
           load("vkCreateFence", s.fn.vkCreateFence) &&
           load("vkDestroyFence", s.fn.vkDestroyFence) &&
           load("vkWaitForFences", s.fn.vkWaitForFences) &&
           load("vkResetFences", s.fn.vkResetFences) &&
           load("vkBeginCommandBuffer", s.fn.vkBeginCommandBuffer) &&
           load("vkEndCommandBuffer", s.fn.vkEndCommandBuffer) &&
           load("vkResetCommandBuffer", s.fn.vkResetCommandBuffer) &&
           load("vkCmdPipelineBarrier", s.fn.vkCmdPipelineBarrier) &&
           load("vkCmdBeginRenderPass", s.fn.vkCmdBeginRenderPass) &&
           load("vkCmdEndRenderPass", s.fn.vkCmdEndRenderPass) &&
           load("vkCmdBindPipeline", s.fn.vkCmdBindPipeline) &&
           load("vkCmdBindDescriptorSets", s.fn.vkCmdBindDescriptorSets) &&
           load("vkCmdPushConstants", s.fn.vkCmdPushConstants) &&
           load("vkCmdSetViewport", s.fn.vkCmdSetViewport) &&
           load("vkCmdSetScissor", s.fn.vkCmdSetScissor) &&
           load("vkCmdDraw", s.fn.vkCmdDraw) &&
           load("vkQueueSubmit", s.fn.vkQueueSubmit) &&
           load("vkDeviceWaitIdle", s.fn.vkDeviceWaitIdle);
}

uint32_t find_memory_type(const VkUpscalerSession& s, uint32_t type_bits,
                          VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mem_props{};
    s.fn.vkGetPhysicalDeviceMemoryProperties(s.phys_device, &mem_props);
    for (uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
        if ((type_bits & (1u << i)) &&
            (mem_props.memoryTypes[i].propertyFlags & props) == props) {
            return i;
        }
    }
    return UINT32_MAX;
}

VkShaderModule create_shader_module(const VkUpscalerSession& s,
                                    const uint32_t* code, size_t byte_size) {
    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = byte_size;
    ci.pCode = code;
    VkShaderModule mod = VK_NULL_HANDLE;
    if (s.fn.vkCreateShaderModule(s.device, &ci, nullptr, &mod) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return mod;
}

void destroy_intermediate(const VkUpscalerSession& s, IntermediateTarget& inter) {
    if (!s.device) return;
    if (inter.framebuffer && s.fn.vkDestroyFramebuffer) {
        s.fn.vkDestroyFramebuffer(s.device, inter.framebuffer, nullptr);
        inter.framebuffer = VK_NULL_HANDLE;
    }
    if (inter.view && s.fn.vkDestroyImageView) {
        s.fn.vkDestroyImageView(s.device, inter.view, nullptr);
        inter.view = VK_NULL_HANDLE;
    }
    if (inter.image && s.fn.vkDestroyImage) {
        s.fn.vkDestroyImage(s.device, inter.image, nullptr);
        inter.image = VK_NULL_HANDLE;
    }
    if (inter.memory && s.fn.vkFreeMemory) {
        s.fn.vkFreeMemory(s.device, inter.memory, nullptr);
        inter.memory = VK_NULL_HANDLE;
    }
    inter.format = VK_FORMAT_UNDEFINED;
    inter.width = 0;
    inter.height = 0;
}

void wait_all_ring_fences(VkUpscalerSession& s) {
    VkFence fences[kRingSize]{};
    uint32_t count = 0;
    for (uint32_t i = 0; i < kRingSize; ++i) {
        if (s.ring[i].fence != VK_NULL_HANDLE && s.ring[i].fence_in_flight) {
            fences[count++] = s.ring[i].fence;
        }
    }
    if (count > 0 && s.fn.vkWaitForFences) {
        s.fn.vkWaitForFences(s.device, count, fences, VK_TRUE, UINT64_MAX);
        for (uint32_t i = 0; i < kRingSize; ++i) {
            s.ring[i].fence_in_flight = false;
        }
    }
}

void destroy_session_resources(VkUpscalerSession& s) {
    if (!s.device) return;

    if (s.initialized && s.fn.vkDeviceWaitIdle) {
        s.fn.vkDeviceWaitIdle(s.device);
    }

    for (auto& slot : s.ring) {
        destroy_intermediate(s, slot.intermediate);
    }

    for (auto& [k, fb] : s.fb_cache) {
        if (fb && s.fn.vkDestroyFramebuffer) {
            s.fn.vkDestroyFramebuffer(s.device, fb, nullptr);
        }
    }
    s.fb_cache.clear();

    for (auto& [k, iv] : s.view_cache) {
        if (iv && s.fn.vkDestroyImageView) {
            s.fn.vkDestroyImageView(s.device, iv, nullptr);
        }
    }
    s.view_cache.clear();

    for (auto& [fmt, cache] : s.format_caches) {
        for (VkPipeline pipe : cache.pipelines) {
            if (pipe && s.fn.vkDestroyPipeline) {
                s.fn.vkDestroyPipeline(s.device, pipe, nullptr);
            }
        }
        if (cache.rp_dont_care && s.fn.vkDestroyRenderPass) {
            s.fn.vkDestroyRenderPass(s.device, cache.rp_dont_care, nullptr);
        }
        if (cache.rp_load && s.fn.vkDestroyRenderPass) {
            s.fn.vkDestroyRenderPass(s.device, cache.rp_load, nullptr);
        }
    }
    s.format_caches.clear();

    for (VkShaderModule& mod : s.frag_shaders) {
        if (mod && s.fn.vkDestroyShaderModule) {
            s.fn.vkDestroyShaderModule(s.device, mod, nullptr);
            mod = VK_NULL_HANDLE;
        }
    }
    if (s.vert_shader && s.fn.vkDestroyShaderModule) {
        s.fn.vkDestroyShaderModule(s.device, s.vert_shader, nullptr);
        s.vert_shader = VK_NULL_HANDLE;
    }

    for (auto& slot : s.ring) {
        if (slot.fence && s.fn.vkDestroyFence) {
            s.fn.vkDestroyFence(s.device, slot.fence, nullptr);
            slot.fence = VK_NULL_HANDLE;
        }
        slot.fence_in_flight = false;
        slot.cmd = VK_NULL_HANDLE;
        slot.desc_sets.fill(VK_NULL_HANDLE);
    }

    if (s.cmd_pool && s.fn.vkDestroyCommandPool) {
        s.fn.vkDestroyCommandPool(s.device, s.cmd_pool, nullptr);
        s.cmd_pool = VK_NULL_HANDLE;
    }
    if (s.pipeline_cache && s.fn.vkDestroyPipelineCache) {
        s.fn.vkDestroyPipelineCache(s.device, s.pipeline_cache, nullptr);
        s.pipeline_cache = VK_NULL_HANDLE;
    }
    if (s.pipeline_layout && s.fn.vkDestroyPipelineLayout) {
        s.fn.vkDestroyPipelineLayout(s.device, s.pipeline_layout, nullptr);
        s.pipeline_layout = VK_NULL_HANDLE;
    }
    if (s.desc_pool && s.fn.vkDestroyDescriptorPool) {
        s.fn.vkDestroyDescriptorPool(s.device, s.desc_pool, nullptr);
        s.desc_pool = VK_NULL_HANDLE;
    }
    if (s.desc_set_layout && s.fn.vkDestroyDescriptorSetLayout) {
        s.fn.vkDestroyDescriptorSetLayout(s.device, s.desc_set_layout, nullptr);
        s.desc_set_layout = VK_NULL_HANDLE;
    }
    if (s.linear_sampler && s.fn.vkDestroySampler) {
        s.fn.vkDestroySampler(s.device, s.linear_sampler, nullptr);
        s.linear_sampler = VK_NULL_HANDLE;
    }

    s.initialized = false;
}

VkRenderPass create_render_pass(const VkUpscalerSession& s, VkFormat format, bool load_existing) {
    VkAttachmentDescription att{};
    att.format = format;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = load_existing ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = load_existing
                            ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                            : VK_IMAGE_LAYOUT_UNDEFINED;
    att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference color_ref{};
    color_ref.attachment = 0;
    color_ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color_ref;

    VkSubpassDependency dep{};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.srcAccessMask = load_existing ? VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : 0;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    VkRenderPassCreateInfo rp_ci{};
    rp_ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rp_ci.attachmentCount = 1;
    rp_ci.pAttachments = &att;
    rp_ci.subpassCount = 1;
    rp_ci.pSubpasses = &subpass;
    rp_ci.dependencyCount = 1;
    rp_ci.pDependencies = &dep;

    VkRenderPass rp = VK_NULL_HANDLE;
    if (s.fn.vkCreateRenderPass(s.device, &rp_ci, nullptr, &rp) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return rp;
}

FormatPipelineCache* get_or_create_format_cache(VkUpscalerSession& s, VkFormat format) {
    auto it = s.format_caches.find(static_cast<int32_t>(format));
    if (it != s.format_caches.end()) {
        return &it->second;
    }

    FormatPipelineCache cache{};
    cache.rp_dont_care = create_render_pass(s, format, false);
    cache.rp_load = create_render_pass(s, format, true);
    if (!cache.rp_dont_care || !cache.rp_load) {
        if (cache.rp_dont_care) s.fn.vkDestroyRenderPass(s.device, cache.rp_dont_care, nullptr);
        if (cache.rp_load) s.fn.vkDestroyRenderPass(s.device, cache.rp_load, nullptr);
        PQB_ERROR(TAG, "Failed to create render passes for VkFormat %d", static_cast<int>(format));
        return nullptr;
    }

    auto [inserted_it, _] = s.format_caches.emplace(static_cast<int32_t>(format), cache);
    return &inserted_it->second;
}

VkPipeline get_or_create_pipeline(VkUpscalerSession& s, FormatPipelineCache& cache,
                                  PipelineKind kind) {
    const size_t idx = static_cast<size_t>(kind);
    if (cache.pipelines[idx] != VK_NULL_HANDLE) {
        return cache.pipelines[idx];
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = s.vert_shader;
    stages[0].pName = "main";

    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = s.frag_shaders[idx];
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vps{};
    vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vps.viewportCount = 1;
    vps.scissorCount = 1;

    VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{};
    dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dyn_states;

    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState cba{};
    cba.blendEnable = VK_FALSE;
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;

    VkGraphicsPipelineCreateInfo gp{};
    gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gp.stageCount = 2;
    gp.pStages = stages;
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vps;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pColorBlendState = &cb;
    gp.pDynamicState = &dyn;
    gp.layout = s.pipeline_layout;
    gp.renderPass = cache.rp_dont_care;
    gp.subpass = 0;

    VkPipeline pipe = VK_NULL_HANDLE;
    if (s.fn.vkCreateGraphicsPipelines(s.device, s.pipeline_cache, 1, &gp, nullptr, &pipe) !=
        VK_SUCCESS) {
        PQB_ERROR(TAG, "Failed to create graphics pipeline kind=%zu", idx);
        return VK_NULL_HANDLE;
    }

    cache.pipelines[idx] = pipe;
    return pipe;
}

VkImageView get_or_create_image_view(VkUpscalerSession& s, uint64_t image_u64, VkFormat format,
                                     VkImageViewType view_type, uint32_t base_layer,
                                     uint32_t layer_count) {
    ImageViewKey key{image_u64, static_cast<int32_t>(format), static_cast<int32_t>(view_type),
                     base_layer, layer_count};
    auto it = s.view_cache.find(key);
    if (it != s.view_cache.end()) {
        return it->second;
    }

    VkImageViewCreateInfo iv_ci{};
    iv_ci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    iv_ci.image = u64_to_vk_image(image_u64);
    iv_ci.viewType = view_type;
    iv_ci.format = format;
    iv_ci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, base_layer, layer_count};

    VkImageView view = VK_NULL_HANDLE;
    if (s.fn.vkCreateImageView(s.device, &iv_ci, nullptr, &view) != VK_SUCCESS) {
        PQB_ERROR(TAG, "Failed to create VkImageView for image=0x%llx",
                  static_cast<unsigned long long>(image_u64));
        return VK_NULL_HANDLE;
    }

    s.view_cache.emplace(key, view);
    return view;
}

VkFramebuffer get_or_create_framebuffer(VkUpscalerSession& s, VkRenderPass rp, VkImageView view,
                                        uint32_t width, uint32_t height) {
    FramebufferKey key{vk_handle_to_u64(rp), vk_handle_to_u64(view), width, height};
    auto it = s.fb_cache.find(key);
    if (it != s.fb_cache.end()) {
        return it->second;
    }

    VkFramebufferCreateInfo fb_ci{};
    fb_ci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fb_ci.renderPass = rp;
    fb_ci.attachmentCount = 1;
    fb_ci.pAttachments = &view;
    fb_ci.width = width;
    fb_ci.height = height;
    fb_ci.layers = 1;

    VkFramebuffer fb = VK_NULL_HANDLE;
    if (s.fn.vkCreateFramebuffer(s.device, &fb_ci, nullptr, &fb) != VK_SUCCESS) {
        PQB_ERROR(TAG, "Failed to create VkFramebuffer (%ux%u)", width, height);
        return VK_NULL_HANDLE;
    }

    s.fb_cache.emplace(key, fb);
    return fb;
}

bool ensure_intermediate_target(const VkUpscalerSession& s, IntermediateTarget& inter,
                                VkFormat format, uint32_t width, uint32_t height,
                                VkRenderPass rp_dont_care) {
    if (inter.image != VK_NULL_HANDLE &&
        inter.format == format &&
        inter.width == width &&
        inter.height == height) {
        return true;
    }

    destroy_intermediate(s, inter);

    VkImageCreateInfo img_ci{};
    img_ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    img_ci.imageType = VK_IMAGE_TYPE_2D;
    img_ci.format = format;
    img_ci.extent = {width, height, 1};
    img_ci.mipLevels = 1;
    img_ci.arrayLayers = 1;
    img_ci.samples = VK_SAMPLE_COUNT_1_BIT;
    img_ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    img_ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    img_ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    img_ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (s.fn.vkCreateImage(s.device, &img_ci, nullptr, &inter.image) != VK_SUCCESS) {
        PQB_ERROR(TAG, "Failed to create intermediate VkImage (%ux%u, fmt=%d)",
                  width, height, static_cast<int>(format));
        return false;
    }

    VkMemoryRequirements mem_req{};
    s.fn.vkGetImageMemoryRequirements(s.device, inter.image, &mem_req);
    uint32_t mem_idx = find_memory_type(s, mem_req.memoryTypeBits,
                                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mem_idx == UINT32_MAX) {
        mem_idx = find_memory_type(s, mem_req.memoryTypeBits, 0);
    }
    if (mem_idx == UINT32_MAX) {
        destroy_intermediate(s, inter);
        return false;
    }

    VkMemoryAllocateInfo alloc_ci{};
    alloc_ci.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc_ci.allocationSize = mem_req.size;
    alloc_ci.memoryTypeIndex = mem_idx;
    if (s.fn.vkAllocateMemory(s.device, &alloc_ci, nullptr, &inter.memory) != VK_SUCCESS ||
        s.fn.vkBindImageMemory(s.device, inter.image, inter.memory, 0) != VK_SUCCESS) {
        destroy_intermediate(s, inter);
        return false;
    }

    VkImageViewCreateInfo iv_ci{};
    iv_ci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    iv_ci.image = inter.image;
    iv_ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    iv_ci.format = format;
    iv_ci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (s.fn.vkCreateImageView(s.device, &iv_ci, nullptr, &inter.view) != VK_SUCCESS) {
        destroy_intermediate(s, inter);
        return false;
    }

    VkFramebufferCreateInfo fb_ci{};
    fb_ci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fb_ci.renderPass = rp_dont_care;
    fb_ci.attachmentCount = 1;
    fb_ci.pAttachments = &inter.view;
    fb_ci.width = width;
    fb_ci.height = height;
    fb_ci.layers = 1;
    if (s.fn.vkCreateFramebuffer(s.device, &fb_ci, nullptr, &inter.framebuffer) != VK_SUCCESS) {
        destroy_intermediate(s, inter);
        return false;
    }

    inter.format = format;
    inter.width = width;
    inter.height = height;
    return true;
}

void update_sampled_image_descriptor(const VkUpscalerSession& s, VkDescriptorSet desc_set,
                                     VkImageView view) {
    VkDescriptorImageInfo img_info{};
    img_info.sampler = s.linear_sampler;
    img_info.imageView = view;
    img_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = desc_set;
    write.dstBinding = 0;
    write.dstArrayElement = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &img_info;

    s.fn.vkUpdateDescriptorSets(s.device, 1, &write, 0, nullptr);
}

void cmd_transition_image(const VkUpscalerSession& s, VkCommandBuffer cmd, VkImage image,
                          uint32_t layer_count, VkImageLayout old_layout, VkImageLayout new_layout,
                          VkAccessFlags src_access, VkAccessFlags dst_access,
                          VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage) {
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.srcAccessMask = src_access;
    barrier.dstAccessMask = dst_access;
    barrier.oldLayout = old_layout;
    barrier.newLayout = new_layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layer_count};

    s.fn.vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

void cmd_draw_fullscreen_pass(const VkUpscalerSession& s, VkCommandBuffer cmd, VkRenderPass rp,
                              VkFramebuffer fb, uint32_t fb_w, uint32_t fb_h, VkPipeline pipeline,
                              VkDescriptorSet desc_set, const UpscalerPushConstants& pc,
                              int32_t vp_x, int32_t vp_y, uint32_t vp_w, uint32_t vp_h) {
    const int32_t ra_x = std::clamp(vp_x, 0, static_cast<int32_t>(fb_w));
    const int32_t ra_y = std::clamp(vp_y, 0, static_cast<int32_t>(fb_h));
    const uint32_t ra_w = std::min(vp_w, fb_w - static_cast<uint32_t>(ra_x));
    const uint32_t ra_h = std::min(vp_h, fb_h - static_cast<uint32_t>(ra_y));
    if (ra_w == 0 || ra_h == 0) {
        return;
    }

    VkRenderPassBeginInfo rp_bi{};
    rp_bi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp_bi.renderPass = rp;
    rp_bi.framebuffer = fb;
    rp_bi.renderArea.offset = {ra_x, ra_y};
    rp_bi.renderArea.extent = {ra_w, ra_h};

    s.fn.vkCmdBeginRenderPass(cmd, &rp_bi, VK_SUBPASS_CONTENTS_INLINE);
    s.fn.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    s.fn.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.pipeline_layout, 0, 1,
                                 &desc_set, 0, nullptr);
    s.fn.vkCmdPushConstants(cmd, s.pipeline_layout,
                            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                            sizeof(UpscalerPushConstants), &pc);

    VkViewport vp{};
    vp.x = static_cast<float>(vp_x);
    vp.y = static_cast<float>(vp_y);
    vp.width = static_cast<float>(vp_w);
    vp.height = static_cast<float>(vp_h);
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    s.fn.vkCmdSetViewport(cmd, 0, 1, &vp);

    VkRect2D sc{};
    sc.offset = {ra_x, ra_y};
    sc.extent = {ra_w, ra_h};
    s.fn.vkCmdSetScissor(cmd, 0, 1, &sc);

    s.fn.vkCmdDraw(cmd, 3, 1, 0, 0);
    s.fn.vkCmdEndRenderPass(cmd);
}

void fill_identity_color(UpscalerPushConstants& pc, float sharpness) {
    pc.color_row0[0] = 1.0f;
    pc.color_row0[1] = 0.0f;
    pc.color_row0[2] = 0.0f;
    pc.color_row0[3] = 1.0f; // gamma
    pc.color_row1[0] = 0.0f;
    pc.color_row1[1] = 1.0f;
    pc.color_row1[2] = 0.0f;
    pc.color_row1[3] = 1.0f; // contrast
    pc.color_row2[0] = 0.0f;
    pc.color_row2[1] = 0.0f;
    pc.color_row2[2] = 1.0f;
    pc.color_row2[3] = sharpness;
}

void fill_params_color(UpscalerPushConstants& pc, const UpscalerPassParams& p) {
    pc.color_row0[0] = p.color_row0[0];
    pc.color_row0[1] = p.color_row0[1];
    pc.color_row0[2] = p.color_row0[2];
    pc.color_row0[3] = p.gamma;
    pc.color_row1[0] = p.color_row1[0];
    pc.color_row1[1] = p.color_row1[1];
    pc.color_row1[2] = p.color_row1[2];
    pc.color_row1[3] = p.contrast;
    pc.color_row2[0] = p.color_row2[0];
    pc.color_row2[1] = p.color_row2[1];
    pc.color_row2[2] = p.color_row2[2];
    pc.color_row2[3] = p.sharpness;
}

} // namespace

bool vk_upscaler_init(XrSession session, const XrGraphicsBindingVulkanKHR* binding) {
    if (session == XR_NULL_HANDLE || !binding || !binding->instance ||
        !binding->physicalDevice || !binding->device) {
        PQB_ERROR(TAG, "Invalid arguments to vk_upscaler_init");
        return false;
    }

    std::lock_guard<std::mutex> lock(g_vk_mutex);

    auto existing = g_vk_sessions.find(session);
    if (existing != g_vk_sessions.end()) {
        destroy_session_resources(*existing->second);
        g_vk_sessions.erase(existing);
    }

    auto state = std::make_unique<VkUpscalerSession>();
    state->instance = reinterpret_cast<VkInstance>(binding->instance);
    state->phys_device = reinterpret_cast<VkPhysicalDevice>(binding->physicalDevice);
    state->device = reinterpret_cast<VkDevice>(binding->device);
    state->queue_family = binding->queueFamilyIndex;
    state->queue_index = binding->queueIndex;

    if (!load_vk_procs(*state)) {
        state->failed = true;
        return false;
    }

    state->fn.vkGetDeviceQueue(state->device, state->queue_family, state->queue_index,
                               &state->queue);
    if (!state->queue) {
        PQB_ERROR(TAG, "vkGetDeviceQueue returned null queue");
        return false;
    }

    // Linear clamp-to-edge sampler
    VkSamplerCreateInfo samp_ci{};
    samp_ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samp_ci.magFilter = VK_FILTER_LINEAR;
    samp_ci.minFilter = VK_FILTER_LINEAR;
    samp_ci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samp_ci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samp_ci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samp_ci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samp_ci.minLod = 0.0f;
    samp_ci.maxLod = 0.0f;
    if (state->fn.vkCreateSampler(state->device, &samp_ci, nullptr, &state->linear_sampler) !=
        VK_SUCCESS) {
        destroy_session_resources(*state);
        return false;
    }

    // Descriptor set layout: binding 0 = combined image sampler
    VkDescriptorSetLayoutBinding dsl_binding{};
    dsl_binding.binding = 0;
    dsl_binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    dsl_binding.descriptorCount = 1;
    dsl_binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo dsl_ci{};
    dsl_ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dsl_ci.bindingCount = 1;
    dsl_ci.pBindings = &dsl_binding;
    if (state->fn.vkCreateDescriptorSetLayout(state->device, &dsl_ci, nullptr,
                                              &state->desc_set_layout) != VK_SUCCESS) {
        destroy_session_resources(*state);
        return false;
    }

    // Descriptor pool: kMaxDescSetsPerSlot descriptor sets per ring slot
    VkDescriptorPoolSize pool_size{};
    pool_size.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    pool_size.descriptorCount = kRingSize * kMaxDescSetsPerSlot;

    VkDescriptorPoolCreateInfo dp_ci{};
    dp_ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dp_ci.maxSets = kRingSize * kMaxDescSetsPerSlot;
    dp_ci.poolSizeCount = 1;
    dp_ci.pPoolSizes = &pool_size;
    if (state->fn.vkCreateDescriptorPool(state->device, &dp_ci, nullptr, &state->desc_pool) !=
        VK_SUCCESS) {
        destroy_session_resources(*state);
        return false;
    }

    // Pipeline layout with 96-byte push constants
    VkPushConstantRange pc_range{};
    pc_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pc_range.offset = 0;
    pc_range.size = sizeof(UpscalerPushConstants);

    VkPipelineLayoutCreateInfo pl_ci{};
    pl_ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl_ci.setLayoutCount = 1;
    pl_ci.pSetLayouts = &state->desc_set_layout;
    pl_ci.pushConstantRangeCount = 1;
    pl_ci.pPushConstantRanges = &pc_range;
    if (state->fn.vkCreatePipelineLayout(state->device, &pl_ci, nullptr,
                                         &state->pipeline_layout) != VK_SUCCESS) {
        destroy_session_resources(*state);
        return false;
    }

    // Reusable pipeline cache to avoid redundant shader compilation stalls across formats
    VkPipelineCacheCreateInfo pc_ci{};
    pc_ci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    if (state->fn.vkCreatePipelineCache(state->device, &pc_ci, nullptr,
                                        &state->pipeline_cache) != VK_SUCCESS) {
        state->pipeline_cache = VK_NULL_HANDLE;
    }

    // Create SPIR-V shader modules (FSR_RCAS_2D only; RCAS always samples 2D intermediate)
    state->vert_shader = create_shader_module(
        *state, pqb::shaders::kFullscreenTriVertSpv, sizeof(pqb::shaders::kFullscreenTriVertSpv));
    state->frag_shaders[static_cast<size_t>(PipelineKind::SGSR_2D)] = create_shader_module(
        *state, pqb::shaders::kSgsrV1Frag2dSpv, sizeof(pqb::shaders::kSgsrV1Frag2dSpv));
    state->frag_shaders[static_cast<size_t>(PipelineKind::SGSR_ARRAY)] = create_shader_module(
        *state, pqb::shaders::kSgsrV1FragArraySpv, sizeof(pqb::shaders::kSgsrV1FragArraySpv));
    state->frag_shaders[static_cast<size_t>(PipelineKind::FSR_EASU_2D)] = create_shader_module(
        *state, pqb::shaders::kFsr1EasuFrag2dSpv, sizeof(pqb::shaders::kFsr1EasuFrag2dSpv));
    state->frag_shaders[static_cast<size_t>(PipelineKind::FSR_EASU_ARRAY)] = create_shader_module(
        *state, pqb::shaders::kFsr1EasuFragArraySpv, sizeof(pqb::shaders::kFsr1EasuFragArraySpv));
    state->frag_shaders[static_cast<size_t>(PipelineKind::FSR_RCAS_2D)] = create_shader_module(
        *state, pqb::shaders::kFsr1RcasFrag2dSpv, sizeof(pqb::shaders::kFsr1RcasFrag2dSpv));
    state->frag_shaders[static_cast<size_t>(PipelineKind::COLOR_BLIT_2D)] = create_shader_module(
        *state, pqb::shaders::kColorBlitFrag2dSpv, sizeof(pqb::shaders::kColorBlitFrag2dSpv));
    state->frag_shaders[static_cast<size_t>(PipelineKind::COLOR_BLIT_ARRAY)] = create_shader_module(
        *state, pqb::shaders::kColorBlitFragArraySpv, sizeof(pqb::shaders::kColorBlitFragArraySpv));

    bool shaders_ok = state->vert_shader != VK_NULL_HANDLE;
    for (VkShaderModule mod : state->frag_shaders) {
        if (mod == VK_NULL_HANDLE) {
            shaders_ok = false;
            break;
        }
    }
    if (!shaders_ok) {
        PQB_ERROR(TAG, "Failed to create one or more SPIR-V shader modules");
        destroy_session_resources(*state);
        return false;
    }

    // Command pool + ring of kRingSize command buffers, signaled fences, and per-slot descriptor sets
    VkCommandPoolCreateInfo cp_ci{};
    cp_ci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cp_ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cp_ci.queueFamilyIndex = state->queue_family;
    if (state->fn.vkCreateCommandPool(state->device, &cp_ci, nullptr, &state->cmd_pool) !=
        VK_SUCCESS) {
        destroy_session_resources(*state);
        return false;
    }

    VkCommandBuffer cmds[kRingSize]{};
    VkCommandBufferAllocateInfo cb_ai{};
    cb_ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cb_ai.commandPool = state->cmd_pool;
    cb_ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cb_ai.commandBufferCount = kRingSize;
    if (state->fn.vkAllocateCommandBuffers(state->device, &cb_ai, cmds) != VK_SUCCESS) {
        destroy_session_resources(*state);
        return false;
    }

    constexpr uint32_t kTotalDescSets = kRingSize * kMaxDescSetsPerSlot;
    std::array<VkDescriptorSetLayout, kTotalDescSets> layouts{};
    layouts.fill(state->desc_set_layout);
    std::array<VkDescriptorSet, kTotalDescSets> desc_sets{};
    VkDescriptorSetAllocateInfo ds_ai{};
    ds_ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ds_ai.descriptorPool = state->desc_pool;
    ds_ai.descriptorSetCount = kTotalDescSets;
    ds_ai.pSetLayouts = layouts.data();
    if (state->fn.vkAllocateDescriptorSets(state->device, &ds_ai, desc_sets.data()) != VK_SUCCESS) {
        destroy_session_resources(*state);
        return false;
    }

    VkFenceCreateInfo fence_ci{};
    fence_ci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_ci.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (uint32_t i = 0; i < kRingSize; ++i) {
        state->ring[i].cmd = cmds[i];
        state->ring[i].fence_in_flight = false;
        for (uint32_t d = 0; d < kMaxDescSetsPerSlot; ++d) {
            state->ring[i].desc_sets[d] = desc_sets[i * kMaxDescSetsPerSlot + d];
        }
        if (state->fn.vkCreateFence(state->device, &fence_ci, nullptr, &state->ring[i].fence) !=
            VK_SUCCESS) {
            destroy_session_resources(*state);
            return false;
        }
    }

    state->initialized = true;
    g_vk_sessions.emplace(session, std::move(state));
    PQB_INFO(TAG, "Vulkan upscaler initialized for session 0x%llx (queueFamily=%u, queueIndex=%u, ring=%u)",
             static_cast<unsigned long long>(session), binding->queueFamilyIndex,
             binding->queueIndex, kRingSize);
    return true;
}

void vk_upscaler_destroy(XrSession session) {
    std::lock_guard<std::mutex> lock(g_vk_mutex);
    auto it = g_vk_sessions.find(session);
    if (it == g_vk_sessions.end()) {
        return;
    }
    destroy_session_resources(*it->second);
    g_vk_sessions.erase(it);
    PQB_INFO(TAG, "Vulkan upscaler destroyed for session 0x%llx",
             static_cast<unsigned long long>(session));
}

bool vk_upscaler_is_ready(XrSession session) {
    std::lock_guard<std::mutex> lock(g_vk_mutex);
    auto it = g_vk_sessions.find(session);
    return it != g_vk_sessions.end() && it->second->initialized && !it->second->failed;
}

std::mutex& vk_get_queue_mutex(uint64_t vk_queue) {
    std::lock_guard<std::mutex> lock(g_queue_map_mutex);
    return g_queue_mutexes[vk_queue];
}

void vk_upscaler_evict_images(XrSession session, const uint64_t* images, uint32_t count) {
    if (session == XR_NULL_HANDLE || images == nullptr || count == 0) {
        return;
    }

    std::lock_guard<std::mutex> lock(g_vk_mutex);
    auto it = g_vk_sessions.find(session);
    if (it == g_vk_sessions.end() || !it->second->device) {
        return;
    }

    VkUpscalerSession& s = *it->second;
    // Wait for in-flight upscaler submits before destroying views/framebuffers.
    wait_all_ring_fences(s);

    auto matches_any = [images, count](uint64_t img) {
        for (uint32_t i = 0; i < count; ++i) {
            if (images[i] != 0 && images[i] == img) {
                return true;
            }
        }
        return false;
    };

    for (auto vit = s.view_cache.begin(); vit != s.view_cache.end();) {
        if (matches_any(vit->first.image)) {
            const uint64_t view_u64 = vk_handle_to_u64(vit->second);
            for (auto fit = s.fb_cache.begin(); fit != s.fb_cache.end();) {
                if (fit->first.image_view == view_u64) {
                    if (fit->second && s.fn.vkDestroyFramebuffer) {
                        s.fn.vkDestroyFramebuffer(s.device, fit->second, nullptr);
                    }
                    fit = s.fb_cache.erase(fit);
                } else {
                    ++fit;
                }
            }
            if (vit->second && s.fn.vkDestroyImageView) {
                s.fn.vkDestroyImageView(s.device, vit->second, nullptr);
            }
            vit = s.view_cache.erase(vit);
        } else {
            ++vit;
        }
    }
}

bool vk_upscaler_run_passes(XrSession session, const UpscalerPassParams* passes, uint32_t count) {
    if (passes == nullptr || count == 0) {
        return false;
    }

    std::lock_guard<std::mutex> lock(g_vk_mutex);
    auto it = g_vk_sessions.find(session);
    if (it == g_vk_sessions.end() || !it->second->initialized || it->second->failed) {
        return false;
    }

    VkUpscalerSession& s = *it->second;

    struct ResolvedPass {
        const UpscalerPassParams* params = nullptr;
        VkFormat vk_format = VK_FORMAT_UNDEFINED;
        int32_t src_rx = 0;
        int32_t src_ry = 0;
        int32_t src_rw = 0;
        int32_t src_rh = 0;
        int32_t dst_rx = 0;
        int32_t dst_ry = 0;
        uint32_t dst_rw = 0;
        uint32_t dst_rh = 0;
        uint32_t layer_count = 1;
        uint32_t array_idx = 0;
        bool two_pass = false;
        FormatPipelineCache* fmt_cache = nullptr;
        VkRenderPass dst_rp = VK_NULL_HANDLE;
        VkPipeline pass1_pipe = VK_NULL_HANDLE;
        VkPipeline pass2_pipe = VK_NULL_HANDLE;
        VkImageView src_view = VK_NULL_HANDLE;
        VkFramebuffer dst_fb = VK_NULL_HANDLE;
    };

    struct SrcTransition {
        VkImage image = VK_NULL_HANDLE;
        uint32_t layer_count = 1;
    };

    for (uint32_t base = 0; base < count; base += kMaxViewsPerBatch) {
        const uint32_t batch_count = std::min(kMaxViewsPerBatch, count - base);
        ResolvedPass resolved[kMaxViewsPerBatch]{};
        SrcTransition unique_srcs[kMaxViewsPerBatch]{};
        uint32_t unique_src_count = 0;

        bool any_two_pass = false;
        VkFormat inter_fmt = VK_FORMAT_UNDEFINED;
        uint32_t inter_w = 0;
        uint32_t inter_h = 0;
        VkRenderPass inter_rp = VK_NULL_HANDLE;

        for (uint32_t i = 0; i < batch_count; ++i) {
            const UpscalerPassParams& p = passes[base + i];
            if (p.src_image == 0 || p.dst_image == 0 ||
                p.src_width == 0 || p.src_height == 0 ||
                p.dst_width == 0 || p.dst_height == 0) {
                return false;
            }
            const VkFormat vk_format = static_cast<VkFormat>(p.format);
            if (vk_format == VK_FORMAT_UNDEFINED) {
                return false;
            }

            ResolvedPass& rp_info = resolved[i];
            rp_info.params = &p;
            rp_info.vk_format = vk_format;
            rp_info.src_rx = p.src_rect_x;
            rp_info.src_ry = p.src_rect_y;
            rp_info.src_rw = p.src_rect_w > 0 ? p.src_rect_w : static_cast<int32_t>(p.src_width);
            rp_info.src_rh = p.src_rect_h > 0 ? p.src_rect_h : static_cast<int32_t>(p.src_height);
            rp_info.dst_rx = p.dst_rect_x;
            rp_info.dst_ry = p.dst_rect_y;
            rp_info.dst_rw = p.dst_rect_w > 0 ? static_cast<uint32_t>(p.dst_rect_w) : p.dst_width;
            rp_info.dst_rh = p.dst_rect_h > 0 ? static_cast<uint32_t>(p.dst_rect_h) : p.dst_height;

            const bool is_array = p.array_size > 1;
            rp_info.layer_count = std::max(1u, p.array_size);
            rp_info.array_idx = std::min(p.array_index, rp_info.layer_count - 1);

            const bool full_dst_cover =
                (rp_info.dst_rx == 0 && rp_info.dst_ry == 0 &&
                 rp_info.dst_rw == p.dst_width && rp_info.dst_rh == p.dst_height);

            rp_info.fmt_cache = get_or_create_format_cache(s, vk_format);
            if (!rp_info.fmt_cache) {
                return false;
            }
            rp_info.dst_rp =
                full_dst_cover ? rp_info.fmt_cache->rp_dont_care : rp_info.fmt_cache->rp_load;

            rp_info.two_pass = (p.mode == UpscalerMode::FSR_1_EASU_RCAS);
            PipelineKind pass1_kind = PipelineKind::COLOR_BLIT_2D;
            switch (p.mode) {
                case UpscalerMode::SGSR_V1:
                    pass1_kind = is_array ? PipelineKind::SGSR_ARRAY : PipelineKind::SGSR_2D;
                    break;
                case UpscalerMode::FSR_1_EASU_ONLY:
                case UpscalerMode::FSR_1_EASU_RCAS:
                    pass1_kind = is_array ? PipelineKind::FSR_EASU_ARRAY : PipelineKind::FSR_EASU_2D;
                    break;
                case UpscalerMode::OFF:
                default:
                    pass1_kind =
                        is_array ? PipelineKind::COLOR_BLIT_ARRAY : PipelineKind::COLOR_BLIT_2D;
                    break;
            }

            rp_info.pass1_pipe = get_or_create_pipeline(s, *rp_info.fmt_cache, pass1_kind);
            if (!rp_info.pass1_pipe) {
                return false;
            }

            if (rp_info.two_pass) {
                rp_info.pass2_pipe =
                    get_or_create_pipeline(s, *rp_info.fmt_cache, PipelineKind::FSR_RCAS_2D);
                if (!rp_info.pass2_pipe) {
                    return false;
                }
                any_two_pass = true;
                inter_fmt = vk_format;
                inter_w = std::max(inter_w, p.dst_width);
                inter_h = std::max(inter_h, p.dst_height);
                inter_rp = rp_info.fmt_cache->rp_dont_care;
            }

            rp_info.src_view = get_or_create_image_view(
                s, p.src_image, vk_format,
                is_array ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D,
                0, rp_info.layer_count);
            VkImageView dst_view = get_or_create_image_view(
                s, p.dst_image, vk_format, VK_IMAGE_VIEW_TYPE_2D, rp_info.array_idx, 1);
            if (!rp_info.src_view || !dst_view) {
                return false;
            }
            rp_info.dst_fb = get_or_create_framebuffer(
                s, rp_info.dst_rp, dst_view, p.dst_width, p.dst_height);
            if (!rp_info.dst_fb) {
                return false;
            }

            const VkImage src_vk_img = u64_to_vk_image(p.src_image);
            bool found_src = false;
            for (uint32_t u = 0; u < unique_src_count; ++u) {
                if (unique_srcs[u].image == src_vk_img) {
                    unique_srcs[u].layer_count =
                        std::max(unique_srcs[u].layer_count, rp_info.layer_count);
                    found_src = true;
                    break;
                }
            }
            if (!found_src) {
                unique_srcs[unique_src_count++] = {src_vk_img, rp_info.layer_count};
            }
        }

        // Acquire next ring slot and wait ONLY on its own fence (never hold queue mutex across wait)
        RingSlot& slot = s.ring[s.ring_index];
        if (slot.fence_in_flight) {
            if (s.fn.vkWaitForFences(s.device, 1, &slot.fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS) {
                PQB_ERROR(TAG, "vkWaitForFences failed on ring slot %u", s.ring_index);
                return false;
            }
            slot.fence_in_flight = false;
        }

        if (any_two_pass) {
            if (!ensure_intermediate_target(s, slot.intermediate, inter_fmt, inter_w, inter_h,
                                            inter_rp)) {
                return false;
            }
        }

        // Update descriptors while this ring slot is guaranteed idle
        for (uint32_t i = 0; i < batch_count; ++i) {
            update_sampled_image_descriptor(s, slot.desc_sets[i * 2], resolved[i].src_view);
            if (resolved[i].two_pass) {
                update_sampled_image_descriptor(s, slot.desc_sets[i * 2 + 1],
                                                slot.intermediate.view);
            }
        }

        if (s.fn.vkResetCommandBuffer(slot.cmd, 0) != VK_SUCCESS) {
            return false;
        }

        VkCommandBufferBeginInfo begin_ci{};
        begin_ci.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin_ci.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (s.fn.vkBeginCommandBuffer(slot.cmd, &begin_ci) != VK_SUCCESS) {
            return false;
        }

        // Transition each unique src_image once: COLOR_ATTACHMENT_OPTIMAL -> SHADER_READ_ONLY_OPTIMAL
        for (uint32_t u = 0; u < unique_src_count; ++u) {
            cmd_transition_image(s, slot.cmd, unique_srcs[u].image, unique_srcs[u].layer_count,
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                 VK_ACCESS_SHADER_READ_BIT,
                                 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        }

        bool inter_read_pending = false;
        for (uint32_t i = 0; i < batch_count; ++i) {
            const ResolvedPass& r = resolved[i];
            const UpscalerPassParams& p = *r.params;
            const float inv_src_w = 1.0f / static_cast<float>(p.src_width);
            const float inv_src_h = 1.0f / static_cast<float>(p.src_height);

            UpscalerPushConstants pc1{};
            pc1.src_uv_rect[0] = static_cast<float>(r.src_rx) * inv_src_w;
            pc1.src_uv_rect[1] = static_cast<float>(r.src_ry) * inv_src_h;
            pc1.src_uv_rect[2] = static_cast<float>(r.src_rw) * inv_src_w;
            pc1.src_uv_rect[3] = static_cast<float>(r.src_rh) * inv_src_h;
            pc1.src_tex_size[0] = static_cast<float>(p.src_width);
            pc1.src_tex_size[1] = static_cast<float>(p.src_height);
            pc1.src_tex_size[2] = inv_src_w;
            pc1.src_tex_size[3] = inv_src_h;
            pc1.flags[0] = static_cast<float>(r.array_idx);
            pc1.flags[1] = p.flip_y ? 1.0f : 0.0f;
            pc1.flags[2] = static_cast<float>(r.dst_rw);
            pc1.flags[3] = static_cast<float>(r.dst_rh);

            if (!r.two_pass) {
                fill_params_color(pc1, p);
                cmd_draw_fullscreen_pass(s, slot.cmd, r.dst_rp, r.dst_fb,
                                         p.dst_width, p.dst_height,
                                         r.pass1_pipe, slot.desc_sets[i * 2], pc1,
                                         r.dst_rx, r.dst_ry, r.dst_rw, r.dst_rh);
            } else {
                // Explicit WAR barrier if an earlier view in this batch read slot.intermediate
                if (inter_read_pending) {
                    cmd_transition_image(s, slot.cmd, slot.intermediate.image, 1,
                                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                         VK_ACCESS_SHADER_READ_BIT,
                                         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
                }

                // Pass 1: EASU into slot.intermediate (identity color grade; color grade runs in Pass 2)
                fill_identity_color(pc1, p.sharpness);
                cmd_draw_fullscreen_pass(s, slot.cmd, r.fmt_cache->rp_dont_care,
                                         slot.intermediate.framebuffer,
                                         slot.intermediate.width, slot.intermediate.height,
                                         r.pass1_pipe, slot.desc_sets[i * 2], pc1,
                                         0, 0, r.dst_rw, r.dst_rh);

                // Transition slot.intermediate: COLOR_ATTACHMENT_OPTIMAL -> SHADER_READ_ONLY_OPTIMAL
                cmd_transition_image(s, slot.cmd, slot.intermediate.image, 1,
                                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                     VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                     VK_ACCESS_SHADER_READ_BIT,
                                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

                // Pass 2: RCAS + color grading into dst_image
                const float inv_inter_w = 1.0f / static_cast<float>(slot.intermediate.width);
                const float inv_inter_h = 1.0f / static_cast<float>(slot.intermediate.height);

                UpscalerPushConstants pc2{};
                pc2.src_uv_rect[0] = 0.0f;
                pc2.src_uv_rect[1] = 0.0f;
                pc2.src_uv_rect[2] = static_cast<float>(r.dst_rw) * inv_inter_w;
                pc2.src_uv_rect[3] = static_cast<float>(r.dst_rh) * inv_inter_h;
                pc2.src_tex_size[0] = static_cast<float>(slot.intermediate.width);
                pc2.src_tex_size[1] = static_cast<float>(slot.intermediate.height);
                pc2.src_tex_size[2] = inv_inter_w;
                pc2.src_tex_size[3] = inv_inter_h;
                fill_params_color(pc2, p);
                pc2.flags[0] = 0.0f;
                pc2.flags[1] = 0.0f; // flip_y already applied in Pass 1
                pc2.flags[2] = static_cast<float>(r.dst_rw);
                pc2.flags[3] = static_cast<float>(r.dst_rh);

                cmd_draw_fullscreen_pass(s, slot.cmd, r.dst_rp, r.dst_fb,
                                         p.dst_width, p.dst_height,
                                         r.pass2_pipe, slot.desc_sets[i * 2 + 1], pc2,
                                         r.dst_rx, r.dst_ry, r.dst_rw, r.dst_rh);
                inter_read_pending = true;
            }
        }

        // Restore each unique src_image layout once: SHADER_READ_ONLY_OPTIMAL -> COLOR_ATTACHMENT_OPTIMAL
        for (uint32_t u = 0; u < unique_src_count; ++u) {
            cmd_transition_image(s, slot.cmd, unique_srcs[u].image, unique_srcs[u].layer_count,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_ACCESS_SHADER_READ_BIT,
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        }

        if (s.fn.vkEndCommandBuffer(slot.cmd) != VK_SUCCESS) {
            PQB_ERROR(TAG, "vkEndCommandBuffer failed");
            return false;
        }

        if (s.fn.vkResetFences(s.device, 1, &slot.fence) != VK_SUCCESS) {
            PQB_ERROR(TAG, "vkResetFences failed");
            return false;
        }

        VkSubmitInfo submit_ci{};
        submit_ci.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit_ci.commandBufferCount = 1;
        submit_ci.pCommandBuffers = &slot.cmd;

        VkResult sub_res = VK_ERROR_UNKNOWN;
        {
            std::lock_guard<std::mutex> qlock(vk_get_queue_mutex(vk_handle_to_u64(s.queue)));
            sub_res = s.fn.vkQueueSubmit(s.queue, 1, &submit_ci, slot.fence);
        }
        if (sub_res != VK_SUCCESS) {
            PQB_ERROR(TAG, "vkQueueSubmit failed (err=%d)", static_cast<int>(sub_res));
            s.failed = true;
            return false;
        }

        slot.fence_in_flight = true;
        s.ring_index = (s.ring_index + 1) % kRingSize;
    }

    return true;
}

bool vk_upscaler_run_pass(XrSession session, const UpscalerPassParams& params) {
    return vk_upscaler_run_passes(session, &params, 1);
}

} // namespace pqb
