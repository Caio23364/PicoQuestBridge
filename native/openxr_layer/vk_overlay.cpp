#include "vk_overlay.hpp"
#include "controller_mesh.hpp"
#include "vk_overlay_shaders.hpp"
#include "logger.hpp"

#include <vulkan/vulkan.h>

#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <mutex>
#include <type_traits>
#include <vector>

namespace pqb {

// Defined in vk_upscaler.cpp: shared per-VkQueue mutex for external submit sync.
std::mutex& vk_get_queue_mutex(uint64_t vk_queue);

namespace {

constexpr const char* TAG = "VkOverlay";
constexpr uint32_t kOverlayRingSize = 3;

using XrResult = int32_t;
using XrInstance = uint64_t;
using XrSession = uint64_t;
using XrSpace = uint64_t;
using XrSwapchain = uint64_t;
using XrTime = int64_t;
using XrStructureType = int32_t;
using XrFlags64 = uint64_t;

constexpr XrResult XR_SUCCESS = 0;
constexpr XrStructureType XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR = 1000025000;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_CREATE_INFO = 9;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR = 1000025001;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO = 55;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO = 56;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO = 57;
constexpr XrStructureType XR_TYPE_VIEW_LOCATE_INFO = 6;
constexpr XrStructureType XR_TYPE_VIEW_STATE = 11;
constexpr XrStructureType XR_TYPE_VIEW = 7;
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_PROJECTION = 35;
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW = 48;
constexpr XrStructureType XR_TYPE_SPACE_LOCATION = 42;

constexpr uint64_t XR_SPACE_LOCATION_ORIENTATION_VALID_BIT = 0x00000001ULL;
constexpr uint64_t XR_SPACE_LOCATION_POSITION_VALID_BIT = 0x00000002ULL;
constexpr uint64_t XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT = 0x00000002ULL;
constexpr uint64_t XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT = 0x00000001ULL;
constexpr uint64_t XR_SWAPCHAIN_USAGE_SAMPLED_BIT = 0x00000020ULL;
constexpr int32_t XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO = 2;

struct XrBaseInStructure {
    XrStructureType type;
    const void* next;
};

struct XrGraphicsBindingVulkanKHR {
    XrStructureType type;
    const void* next;
    VkInstance instance;
    VkPhysicalDevice physicalDevice;
    VkDevice device;
    uint32_t queueFamilyIndex;
    uint32_t queueIndex;
};

struct XrSwapchainCreateInfo {
    XrStructureType type;
    const void* next;
    XrFlags64 createFlags;
    XrFlags64 usageFlags;
    int64_t format;
    uint32_t sampleCount;
    uint32_t width;
    uint32_t height;
    uint32_t faceCount;
    uint32_t arraySize;
    uint32_t mipCount;
};

struct XrSwapchainImageVulkanKHR {
    XrStructureType type;
    void* next;
    VkImage image;
};

struct XrSwapchainImageAcquireInfo {
    XrStructureType type;
    const void* next;
};

struct XrSwapchainImageWaitInfo {
    XrStructureType type;
    const void* next;
    int64_t timeout;
};

struct XrSwapchainImageReleaseInfo {
    XrStructureType type;
    const void* next;
};

struct XrVector3f { float x, y, z; };
struct XrQuaternionf { float x, y, z, w; };
struct XrPosef { XrQuaternionf orientation; XrVector3f position; };
struct XrFovf { float angleLeft, angleRight, angleUp, angleDown; };
struct XrOffset2Di { int32_t x, y; };
struct XrExtent2Di { int32_t width, height; };
struct XrRect2Di { XrOffset2Di offset; XrExtent2Di extent; };

struct XrSpaceLocation {
    XrStructureType type;
    void* next;
    XrFlags64 locationFlags;
    XrPosef pose;
};

struct XrSwapchainSubImage {
    XrSwapchain swapchain;
    XrRect2Di imageRect;
    uint32_t imageArrayIndex;
};

struct XrViewLocateInfo {
    XrStructureType type;
    const void* next;
    int32_t viewConfigurationType;
    XrTime displayTime;
    XrSpace space;
};

struct XrViewState {
    XrStructureType type;
    void* next;
    XrFlags64 viewStateFlags;
};

struct XrView {
    XrStructureType type;
    void* next;
    XrPosef pose;
    XrFovf fov;
};

struct XrCompositionLayerProjectionView {
    XrStructureType type;
    const void* next;
    XrPosef pose;
    XrFovf fov;
    XrSwapchainSubImage subImage;
};

struct XrCompositionLayerProjection {
    XrStructureType type;
    const void* next;
    XrFlags64 layerFlags;
    XrSpace space;
    uint32_t viewCount;
    const XrCompositionLayerProjectionView* views;
};

struct XrFrameEndInfo {
    XrStructureType type;
    const void* next;
    XrTime displayTime;
    int32_t environmentBlendMode;
    uint32_t layerCount;
    const void* const* layers;
};

using PFN_xrGetInstanceProcAddr_t = XrResult (*)(XrInstance, const char*, void**);
using PFN_xrEnumerateSwapchainFormats_t = XrResult (*)(XrSession, uint32_t, uint32_t*, int64_t*);
using PFN_xrCreateSwapchain_t = XrResult (*)(XrSession, const XrSwapchainCreateInfo*, XrSwapchain*);
using PFN_xrDestroySwapchain_t = XrResult (*)(XrSwapchain);
using PFN_xrEnumerateSwapchainImages_t = XrResult (*)(XrSwapchain, uint32_t, uint32_t*, void*);
using PFN_xrAcquireSwapchainImage_t = XrResult (*)(XrSwapchain, const XrSwapchainImageAcquireInfo*, uint32_t*);
using PFN_xrWaitSwapchainImage_t = XrResult (*)(XrSwapchain, const XrSwapchainImageWaitInfo*);
using PFN_xrReleaseSwapchainImage_t = XrResult (*)(XrSwapchain, const XrSwapchainImageReleaseInfo*);
using PFN_xrLocateViews_t = XrResult (*)(XrSession, const XrViewLocateInfo*, XrViewState*, uint32_t, uint32_t*, XrView*);
using PFN_xrLocateSpace_t = XrResult (*)(XrSpace, XrSpace, XrTime, XrSpaceLocation*);

struct PushConstants {
    float mvp[16];
    float color[4];
};

struct EyeSwapchain {
    XrSwapchain swapchain = 0;
    std::vector<VkImage> images;
    std::vector<VkImageView> views;
    std::vector<VkFramebuffer> framebuffers;
};

struct OverlayState {
    bool has_session = false;
    bool initialized = false;
    bool failed = false;

    XrInstance xr_instance = 0;
    XrSession xr_session = 0;
    void* xr_gipa = nullptr;

    VkInstance vk_instance = VK_NULL_HANDLE;
    VkPhysicalDevice vk_phys = VK_NULL_HANDLE;
    VkDevice vk_device = VK_NULL_HANDLE;
    uint32_t queue_family = 0;
    uint32_t queue_index = 0;
    VkQueue vk_queue = VK_NULL_HANDLE;

    uint32_t width = 512;
    uint32_t height = 512;
    VkFormat color_format = VK_FORMAT_R8G8B8A8_UNORM;
    VkFormat depth_format = VK_FORMAT_D16_UNORM;

    VkImage depth_image = VK_NULL_HANDLE;
    VkDeviceMemory depth_mem = VK_NULL_HANDLE;
    VkImageView depth_view = VK_NULL_HANDLE;

    VkRenderPass render_pass = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkCommandPool cmd_pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd_bufs[kOverlayRingSize]{};
    VkFence fences[kOverlayRingSize]{};
    bool fence_in_flight[kOverlayRingSize]{};
    uint32_t ring_index = 0;
    VkBuffer vbo = VK_NULL_HANDLE;
    VkDeviceMemory vbo_mem = VK_NULL_HANDLE;

    uint32_t left_start = 0;
    uint32_t left_count = 0;
    uint32_t right_start = 0;
    uint32_t right_count = 0;
    uint32_t ray_start = 0;
    uint32_t ray_count = 0;

    EyeSwapchain eyes[2];

    // OpenXR procs
    PFN_xrEnumerateSwapchainFormats_t xrEnumerateSwapchainFormats = nullptr;
    PFN_xrCreateSwapchain_t xrCreateSwapchain = nullptr;
    PFN_xrDestroySwapchain_t xrDestroySwapchain = nullptr;
    PFN_xrEnumerateSwapchainImages_t xrEnumerateSwapchainImages = nullptr;
    PFN_xrAcquireSwapchainImage_t xrAcquireSwapchainImage = nullptr;
    PFN_xrWaitSwapchainImage_t xrWaitSwapchainImage = nullptr;
    PFN_xrReleaseSwapchainImage_t xrReleaseSwapchainImage = nullptr;
    PFN_xrLocateViews_t xrLocateViews = nullptr;

    // Vulkan procs
    PFN_vkGetDeviceQueue vkGetDeviceQueue = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkCreateImage vkCreateImage = nullptr;
    PFN_vkDestroyImage vkDestroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements vkGetImageMemoryRequirements = nullptr;
    PFN_vkBindImageMemory vkBindImageMemory = nullptr;
    PFN_vkCreateRenderPass vkCreateRenderPass = nullptr;
    PFN_vkDestroyRenderPass vkDestroyRenderPass = nullptr;
    PFN_vkCreateShaderModule vkCreateShaderModule = nullptr;
    PFN_vkDestroyShaderModule vkDestroyShaderModule = nullptr;
    PFN_vkCreatePipelineLayout vkCreatePipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout vkDestroyPipelineLayout = nullptr;
    PFN_vkCreateGraphicsPipelines vkCreateGraphicsPipelines = nullptr;
    PFN_vkDestroyPipeline vkDestroyPipeline = nullptr;
    PFN_vkCreateImageView vkCreateImageView = nullptr;
    PFN_vkDestroyImageView vkDestroyImageView = nullptr;
    PFN_vkCreateFramebuffer vkCreateFramebuffer = nullptr;
    PFN_vkDestroyFramebuffer vkDestroyFramebuffer = nullptr;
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
    PFN_vkCmdBindVertexBuffers vkCmdBindVertexBuffers = nullptr;
    PFN_vkCmdPushConstants vkCmdPushConstants = nullptr;
    PFN_vkCmdDraw vkCmdDraw = nullptr;
    PFN_vkQueueSubmit vkQueueSubmit = nullptr;
    PFN_vkCreateBuffer vkCreateBuffer = nullptr;
    PFN_vkDestroyBuffer vkDestroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements vkGetBufferMemoryRequirements = nullptr;
    PFN_vkAllocateMemory vkAllocateMemory = nullptr;
    PFN_vkFreeMemory vkFreeMemory = nullptr;
    PFN_vkBindBufferMemory vkBindBufferMemory = nullptr;
    PFN_vkMapMemory vkMapMemory = nullptr;
    PFN_vkUnmapMemory vkUnmapMemory = nullptr;
    PFN_vkDeviceWaitIdle vkDeviceWaitIdle = nullptr;
};

std::mutex g_mutex;
OverlayState g_state;
XrCompositionLayerProjectionView g_proj_views[2];
XrCompositionLayerProjection g_proj_layer;

void append_ray_box(std::vector<ControllerVertex>& out, float cx, float cy, float cz,
                    float hx, float hy, float hz) {
    const float x0 = cx - hx, x1 = cx + hx;
    const float y0 = cy - hy, y1 = cy + hy;
    const float z0 = cz - hz, z1 = cz + hz;
    auto quad = [&](float ax, float ay, float az,
                    float bx, float by, float bz,
                    float dx, float dy, float dz,
                    float ex, float ey, float ez,
                    float nx, float ny, float nz) {
        out.push_back({ax, ay, az, nx, ny, nz});
        out.push_back({bx, by, bz, nx, ny, nz});
        out.push_back({dx, dy, dz, nx, ny, nz});
        out.push_back({ax, ay, az, nx, ny, nz});
        out.push_back({dx, dy, dz, nx, ny, nz});
        out.push_back({ex, ey, ez, nx, ny, nz});
    };
    quad(x0,y0,z1, x1,y0,z1, x1,y1,z1, x0,y1,z1,  0, 0, 1);
    quad(x1,y0,z0, x0,y0,z0, x0,y1,z0, x1,y1,z0,  0, 0,-1);
    quad(x0,y1,z1, x1,y1,z1, x1,y1,z0, x0,y1,z0,  0, 1, 0);
    quad(x0,y0,z0, x1,y0,z0, x1,y0,z1, x0,y0,z1,  0,-1, 0);
    quad(x1,y0,z1, x1,y0,z0, x1,y1,z0, x1,y1,z1,  1, 0, 0);
    quad(x0,y0,z0, x0,y0,z1, x0,y1,z1, x0,y1,z0, -1, 0, 0);
}

void mat4_mul(const float* a, const float* b, float* out) {
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            out[col * 4 + row] =
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
}

void mat4_from_pose(const XrPosef& p, float* m) {
    const float x = p.orientation.x, y = p.orientation.y, z = p.orientation.z, w = p.orientation.w;
    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;

    m[0] = 1.0f - 2.0f * (yy + zz); m[4] = 2.0f * (xy - wz);        m[8]  = 2.0f * (xz + wy);        m[12] = p.position.x;
    m[1] = 2.0f * (xy + wz);        m[5] = 1.0f - 2.0f * (xx + zz); m[9]  = 2.0f * (yz - wx);        m[13] = p.position.y;
    m[2] = 2.0f * (xz - wy);        m[6] = 2.0f * (yz + wx);        m[10] = 1.0f - 2.0f * (xx + yy); m[14] = p.position.z;
    m[3] = 0.0f;                    m[7] = 0.0f;                    m[11] = 0.0f;                    m[15] = 1.0f;
}

void mat4_view_from_pose(const XrPosef& p, float* v) {
    float m[16];
    mat4_from_pose(p, m);
    v[0] = m[0]; v[4] = m[1]; v[8]  = m[2];  v[12] = -(m[0]*m[12] + m[1]*m[13] + m[2]*m[14]);
    v[1] = m[4]; v[5] = m[5]; v[9]  = m[6];  v[13] = -(m[4]*m[12] + m[5]*m[13] + m[6]*m[14]);
    v[2] = m[8]; v[6] = m[9]; v[10] = m[10]; v[14] = -(m[8]*m[12] + m[9]*m[13] + m[10]*m[14]);
    v[3] = 0.0f; v[7] = 0.0f; v[11] = 0.0f;  v[15] = 1.0f;
}

void mat4_proj_vk(const XrFovf& fov, float near_z, float far_z, float* p) {
    const float l = std::tan(fov.angleLeft);
    const float r = std::tan(fov.angleRight);
    const float u = std::tan(fov.angleUp);
    const float d = std::tan(fov.angleDown);
    const float w = r - l;
    const float h = u - d;
    std::memset(p, 0, sizeof(float) * 16);
    p[0]  = 2.0f / w;
    p[5]  = -2.0f / h;
    p[8]  = (r + l) / w;
    p[9]  = -(u + d) / h;
    p[10] = -far_z / (far_z - near_z);
    p[11] = -1.0f;
    p[14] = -(far_z * near_z) / (far_z - near_z);
}

uint32_t find_memory_type(const OverlayState& s, uint32_t type_bits, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mem_props{};
    s.vkGetPhysicalDeviceMemoryProperties(s.vk_phys, &mem_props);
    for (uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
        if ((type_bits & (1u << i)) &&
            (mem_props.memoryTypes[i].propertyFlags & props) == props) {
            return i;
        }
    }
    return UINT32_MAX;
}

void destroy_vk_resources_locked(OverlayState& s) {
    if (!s.vk_device) return;
    if (s.vkDeviceWaitIdle && s.initialized) {
        s.vkDeviceWaitIdle(s.vk_device);
    }
    for (auto& eye : s.eyes) {
        for (auto fb : eye.framebuffers) {
            if (fb && s.vkDestroyFramebuffer) s.vkDestroyFramebuffer(s.vk_device, fb, nullptr);
        }
        eye.framebuffers.clear();
        for (auto iv : eye.views) {
            if (iv && s.vkDestroyImageView) s.vkDestroyImageView(s.vk_device, iv, nullptr);
        }
        eye.views.clear();
        eye.images.clear();
        if (eye.swapchain && s.xrDestroySwapchain) {
            s.xrDestroySwapchain(eye.swapchain);
            eye.swapchain = 0;
        }
    }
    if (s.depth_view && s.vkDestroyImageView) { s.vkDestroyImageView(s.vk_device, s.depth_view, nullptr); s.depth_view = VK_NULL_HANDLE; }
    if (s.depth_image && s.vkDestroyImage) { s.vkDestroyImage(s.vk_device, s.depth_image, nullptr); s.depth_image = VK_NULL_HANDLE; }
    if (s.depth_mem && s.vkFreeMemory) { s.vkFreeMemory(s.vk_device, s.depth_mem, nullptr); s.depth_mem = VK_NULL_HANDLE; }
    for (uint32_t i = 0; i < kOverlayRingSize; ++i) {
        if (s.fences[i] && s.vkDestroyFence) {
            s.vkDestroyFence(s.vk_device, s.fences[i], nullptr);
            s.fences[i] = VK_NULL_HANDLE;
        }
        s.cmd_bufs[i] = VK_NULL_HANDLE;
        s.fence_in_flight[i] = false;
    }
    s.ring_index = 0;
    if (s.cmd_pool && s.vkDestroyCommandPool) { s.vkDestroyCommandPool(s.vk_device, s.cmd_pool, nullptr); s.cmd_pool = VK_NULL_HANDLE; }
    if (s.vbo && s.vkDestroyBuffer) { s.vkDestroyBuffer(s.vk_device, s.vbo, nullptr); s.vbo = VK_NULL_HANDLE; }
    if (s.vbo_mem && s.vkFreeMemory) { s.vkFreeMemory(s.vk_device, s.vbo_mem, nullptr); s.vbo_mem = VK_NULL_HANDLE; }
    if (s.pipeline && s.vkDestroyPipeline) { s.vkDestroyPipeline(s.vk_device, s.pipeline, nullptr); s.pipeline = VK_NULL_HANDLE; }
    if (s.pipeline_layout && s.vkDestroyPipelineLayout) { s.vkDestroyPipelineLayout(s.vk_device, s.pipeline_layout, nullptr); s.pipeline_layout = VK_NULL_HANDLE; }
    if (s.render_pass && s.vkDestroyRenderPass) { s.vkDestroyRenderPass(s.vk_device, s.render_pass, nullptr); s.render_pass = VK_NULL_HANDLE; }
    s.initialized = false;
}

bool load_procs(OverlayState& s, PFN_xrGetInstanceProcAddr_t gipa) {
    auto xr = [&](const char* name, auto& fn) {
        void* p = nullptr;
        if (gipa(s.xr_instance, name, &p) == XR_SUCCESS && p) {
            fn = reinterpret_cast<std::decay_t<decltype(fn)>>(p);
            return true;
        }
        return false;
    };
    if (!xr("xrEnumerateSwapchainFormats", s.xrEnumerateSwapchainFormats) ||
        !xr("xrCreateSwapchain", s.xrCreateSwapchain) ||
        !xr("xrDestroySwapchain", s.xrDestroySwapchain) ||
        !xr("xrEnumerateSwapchainImages", s.xrEnumerateSwapchainImages) ||
        !xr("xrAcquireSwapchainImage", s.xrAcquireSwapchainImage) ||
        !xr("xrWaitSwapchainImage", s.xrWaitSwapchainImage) ||
        !xr("xrReleaseSwapchainImage", s.xrReleaseSwapchainImage) ||
        !xr("xrLocateViews", s.xrLocateViews)) {
        return false;
    }

    void* vk_lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_NOLOAD);
    if (!vk_lib) vk_lib = dlopen("libvulkan.so", RTLD_NOW);
    if (!vk_lib) return false;

    auto vk_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(vk_lib, "vkGetInstanceProcAddr"));
    auto vk_gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(dlsym(vk_lib, "vkGetDeviceProcAddr"));
    if (!vk_gipa || !vk_gdpa) return false;

    s.vkGetPhysicalDeviceMemoryProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
        vk_gipa(s.vk_instance, "vkGetPhysicalDeviceMemoryProperties"));

    auto vk = [&](const char* name, auto& fn) {
        fn = reinterpret_cast<std::decay_t<decltype(fn)>>(vk_gdpa(s.vk_device, name));
        return fn != nullptr;
    };
    return s.vkGetPhysicalDeviceMemoryProperties &&
           vk("vkGetDeviceQueue", s.vkGetDeviceQueue) &&
           vk("vkCreateImage", s.vkCreateImage) &&
           vk("vkDestroyImage", s.vkDestroyImage) &&
           vk("vkGetImageMemoryRequirements", s.vkGetImageMemoryRequirements) &&
           vk("vkBindImageMemory", s.vkBindImageMemory) &&
           vk("vkCreateRenderPass", s.vkCreateRenderPass) &&
           vk("vkDestroyRenderPass", s.vkDestroyRenderPass) &&
           vk("vkCreateShaderModule", s.vkCreateShaderModule) &&
           vk("vkDestroyShaderModule", s.vkDestroyShaderModule) &&
           vk("vkCreatePipelineLayout", s.vkCreatePipelineLayout) &&
           vk("vkDestroyPipelineLayout", s.vkDestroyPipelineLayout) &&
           vk("vkCreateGraphicsPipelines", s.vkCreateGraphicsPipelines) &&
           vk("vkDestroyPipeline", s.vkDestroyPipeline) &&
           vk("vkCreateImageView", s.vkCreateImageView) &&
           vk("vkDestroyImageView", s.vkDestroyImageView) &&
           vk("vkCreateFramebuffer", s.vkCreateFramebuffer) &&
           vk("vkDestroyFramebuffer", s.vkDestroyFramebuffer) &&
           vk("vkCreateCommandPool", s.vkCreateCommandPool) &&
           vk("vkDestroyCommandPool", s.vkDestroyCommandPool) &&
           vk("vkAllocateCommandBuffers", s.vkAllocateCommandBuffers) &&
           vk("vkCreateFence", s.vkCreateFence) &&
           vk("vkDestroyFence", s.vkDestroyFence) &&
           vk("vkWaitForFences", s.vkWaitForFences) &&
           vk("vkResetFences", s.vkResetFences) &&
           vk("vkBeginCommandBuffer", s.vkBeginCommandBuffer) &&
           vk("vkEndCommandBuffer", s.vkEndCommandBuffer) &&
           vk("vkResetCommandBuffer", s.vkResetCommandBuffer) &&
           vk("vkCmdPipelineBarrier", s.vkCmdPipelineBarrier) &&
           vk("vkCmdBeginRenderPass", s.vkCmdBeginRenderPass) &&
           vk("vkCmdEndRenderPass", s.vkCmdEndRenderPass) &&
           vk("vkCmdBindPipeline", s.vkCmdBindPipeline) &&
           vk("vkCmdBindVertexBuffers", s.vkCmdBindVertexBuffers) &&
           vk("vkCmdPushConstants", s.vkCmdPushConstants) &&
           vk("vkCmdDraw", s.vkCmdDraw) &&
           vk("vkQueueSubmit", s.vkQueueSubmit) &&
           vk("vkCreateBuffer", s.vkCreateBuffer) &&
           vk("vkDestroyBuffer", s.vkDestroyBuffer) &&
           vk("vkGetBufferMemoryRequirements", s.vkGetBufferMemoryRequirements) &&
           vk("vkAllocateMemory", s.vkAllocateMemory) &&
           vk("vkFreeMemory", s.vkFreeMemory) &&
           vk("vkBindBufferMemory", s.vkBindBufferMemory) &&
           vk("vkMapMemory", s.vkMapMemory) &&
           vk("vkUnmapMemory", s.vkUnmapMemory) &&
           vk("vkDeviceWaitIdle", s.vkDeviceWaitIdle);
}

VkFormat pick_supported_color_format(OverlayState& s) {
    uint32_t fmt_count = 0;
    if (s.xrEnumerateSwapchainFormats(s.xr_session, 0, &fmt_count, nullptr) != XR_SUCCESS || fmt_count == 0) {
        return VK_FORMAT_R8G8B8A8_UNORM;
    }
    std::vector<int64_t> fmts(fmt_count);
    if (s.xrEnumerateSwapchainFormats(s.xr_session, fmt_count, &fmt_count, fmts.data()) != XR_SUCCESS) {
        return VK_FORMAT_R8G8B8A8_UNORM;
    }
    const VkFormat preferred[] = {
        VK_FORMAT_R8G8B8A8_SRGB,
        VK_FORMAT_R8G8B8A8_UNORM,
        VK_FORMAT_B8G8R8A8_SRGB,
        VK_FORMAT_B8G8R8A8_UNORM
    };
    for (VkFormat cand : preferred) {
        for (int64_t avail : fmts) {
            if (avail == static_cast<int64_t>(cand)) {
                return cand;
            }
        }
    }
    return VK_FORMAT_R8G8B8A8_UNORM;
}

bool init_vk_resources_locked(OverlayState& s) {
    s.vkGetDeviceQueue(s.vk_device, s.queue_family, s.queue_index, &s.vk_queue);
    s.color_format = pick_supported_color_format(s);

    // Shared 512x512 D16 depth attachment for crisp 3D self-occlusion
    VkImageCreateInfo di{};
    di.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    di.imageType = VK_IMAGE_TYPE_2D;
    di.format = s.depth_format;
    di.extent = {s.width, s.height, 1};
    di.mipLevels = 1;
    di.arrayLayers = 1;
    di.samples = VK_SAMPLE_COUNT_1_BIT;
    di.tiling = VK_IMAGE_TILING_OPTIMAL;
    di.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    di.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    di.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (s.vkCreateImage(s.vk_device, &di, nullptr, &s.depth_image) != VK_SUCCESS) return false;

    VkMemoryRequirements dreq{};
    s.vkGetImageMemoryRequirements(s.vk_device, s.depth_image, &dreq);
    uint32_t dmem_idx = find_memory_type(s, dreq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (dmem_idx == UINT32_MAX) dmem_idx = find_memory_type(s, dreq.memoryTypeBits, 0);
    if (dmem_idx == UINT32_MAX) return false;

    VkMemoryAllocateInfo dalloc{};
    dalloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    dalloc.allocationSize = dreq.size;
    dalloc.memoryTypeIndex = dmem_idx;
    if (s.vkAllocateMemory(s.vk_device, &dalloc, nullptr, &s.depth_mem) != VK_SUCCESS) return false;
    if (s.vkBindImageMemory(s.vk_device, s.depth_image, s.depth_mem, 0) != VK_SUCCESS) return false;

    VkImageViewCreateInfo div{};
    div.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    div.image = s.depth_image;
    div.viewType = VK_IMAGE_VIEW_TYPE_2D;
    div.format = s.depth_format;
    div.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    if (s.vkCreateImageView(s.vk_device, &div, nullptr, &s.depth_view) != VK_SUCCESS) return false;

    VkAttachmentDescription atts[2]{};
    atts[0].format = s.color_format;
    atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
    atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    atts[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    atts[1].format = s.depth_format;
    atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
    atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    atts[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    atts[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference color_ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference depth_ref{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color_ref;
    subpass.pDepthStencilAttachment = &depth_ref;

    VkRenderPassCreateInfo rp_ci{};
    rp_ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rp_ci.attachmentCount = 2;
    rp_ci.pAttachments = atts;
    rp_ci.subpassCount = 1;
    rp_ci.pSubpasses = &subpass;
    if (s.vkCreateRenderPass(s.vk_device, &rp_ci, nullptr, &s.render_pass) != VK_SUCCESS) return false;

    VkShaderModule vert_mod = VK_NULL_HANDLE, frag_mod = VK_NULL_HANDLE;
    VkShaderModuleCreateInfo sm_ci{};
    sm_ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    sm_ci.codeSize = sizeof(kOverlayVertSpv);
    sm_ci.pCode = kOverlayVertSpv;
    if (s.vkCreateShaderModule(s.vk_device, &sm_ci, nullptr, &vert_mod) != VK_SUCCESS) return false;
    sm_ci.codeSize = sizeof(kOverlayFragSpv);
    sm_ci.pCode = kOverlayFragSpv;
    if (s.vkCreateShaderModule(s.vk_device, &sm_ci, nullptr, &frag_mod) != VK_SUCCESS) {
        s.vkDestroyShaderModule(s.vk_device, vert_mod, nullptr);
        return false;
    }

    VkPushConstantRange pc_range{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(PushConstants)};
    VkPipelineLayoutCreateInfo pl_ci{};
    pl_ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl_ci.pushConstantRangeCount = 1;
    pl_ci.pPushConstantRanges = &pc_range;
    const bool pl_ok = s.vkCreatePipelineLayout(s.vk_device, &pl_ci, nullptr, &s.pipeline_layout) == VK_SUCCESS;

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert_mod;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag_mod;
    stages[1].pName = "main";

    VkVertexInputBindingDescription bind{0, sizeof(ControllerVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[2]{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12}
    };
    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &bind;
    vi.vertexAttributeDescriptionCount = 2;
    vi.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkViewport vp{0.0f, 0.0f, static_cast<float>(s.width), static_cast<float>(s.height), 0.0f, 1.0f};
    VkRect2D sc{{0, 0}, {s.width, s.height}};
    VkPipelineViewportStateCreateInfo vps{};
    vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vps.viewportCount = 1; vps.pViewports = &vp;
    vps.scissorCount = 1;  vps.pScissors = &sc;

    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;

    VkPipelineColorBlendAttachmentState cba{};
    cba.blendEnable = VK_TRUE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;
    cba.colorWriteMask = 0xF;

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
    gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb;
    gp.layout = s.pipeline_layout;
    gp.renderPass = s.render_pass;

    const bool gp_ok = pl_ok &&
        s.vkCreateGraphicsPipelines(s.vk_device, VK_NULL_HANDLE, 1, &gp, nullptr, &s.pipeline) == VK_SUCCESS;
    s.vkDestroyShaderModule(s.vk_device, vert_mod, nullptr);
    s.vkDestroyShaderModule(s.vk_device, frag_mod, nullptr);
    if (!gp_ok) return false;

    // Load original Pico Neo 3 left & right system controller 3D meshes + aim ray
    std::vector<ControllerVertex> left_verts, right_verts, all_verts;
    load_system_controller_vertices(false, left_verts);
    load_system_controller_vertices(true, right_verts);
    all_verts.reserve(left_verts.size() + right_verts.size() + 36);

    s.left_start = 0;
    s.left_count = static_cast<uint32_t>(left_verts.size());
    all_verts.insert(all_verts.end(), left_verts.begin(), left_verts.end());

    s.right_start = static_cast<uint32_t>(all_verts.size());
    s.right_count = static_cast<uint32_t>(right_verts.size());
    all_verts.insert(all_verts.end(), right_verts.begin(), right_verts.end());

    s.ray_start = static_cast<uint32_t>(all_verts.size());
    append_ray_box(all_verts, 0.0f, 0.005f, -0.30f, 0.0018f, 0.0018f, 0.28f);
    s.ray_count = static_cast<uint32_t>(all_verts.size()) - s.ray_start;

    const VkDeviceSize vb_size = all_verts.size() * sizeof(ControllerVertex);
    VkBufferCreateInfo buf_ci{};
    buf_ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buf_ci.size = vb_size;
    buf_ci.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (s.vkCreateBuffer(s.vk_device, &buf_ci, nullptr, &s.vbo) != VK_SUCCESS) return false;

    VkMemoryRequirements mem_req{};
    s.vkGetBufferMemoryRequirements(s.vk_device, s.vbo, &mem_req);
    const uint32_t mem_idx = find_memory_type(
        s, mem_req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mem_idx == UINT32_MAX) return false;

    VkMemoryAllocateInfo alloc_ci{};
    alloc_ci.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc_ci.allocationSize = mem_req.size;
    alloc_ci.memoryTypeIndex = mem_idx;
    if (s.vkAllocateMemory(s.vk_device, &alloc_ci, nullptr, &s.vbo_mem) != VK_SUCCESS) return false;
    if (s.vkBindBufferMemory(s.vk_device, s.vbo, s.vbo_mem, 0) != VK_SUCCESS) return false;

    void* mapped = nullptr;
    if (s.vkMapMemory(s.vk_device, s.vbo_mem, 0, vb_size, 0, &mapped) != VK_SUCCESS) return false;
    std::memcpy(mapped, all_verts.data(), vb_size);
    s.vkUnmapMemory(s.vk_device, s.vbo_mem);

    VkCommandPoolCreateInfo cp_ci{};
    cp_ci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cp_ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cp_ci.queueFamilyIndex = s.queue_family;
    if (s.vkCreateCommandPool(s.vk_device, &cp_ci, nullptr, &s.cmd_pool) != VK_SUCCESS) return false;

    VkCommandBufferAllocateInfo cb_ai{};
    cb_ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cb_ai.commandPool = s.cmd_pool;
    cb_ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cb_ai.commandBufferCount = kOverlayRingSize;
    if (s.vkAllocateCommandBuffers(s.vk_device, &cb_ai, s.cmd_bufs) != VK_SUCCESS) return false;

    VkFenceCreateInfo f_ci{};
    f_ci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    f_ci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for (uint32_t i = 0; i < kOverlayRingSize; ++i) {
        s.fence_in_flight[i] = false;
        if (s.vkCreateFence(s.vk_device, &f_ci, nullptr, &s.fences[i]) != VK_SUCCESS) return false;
    }
    s.ring_index = 0;

    for (int eye = 0; eye < 2; ++eye) {
        XrSwapchainCreateInfo sc_ci{};
        sc_ci.type = XR_TYPE_SWAPCHAIN_CREATE_INFO;
        sc_ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        sc_ci.format = static_cast<int64_t>(s.color_format);
        sc_ci.sampleCount = 1;
        sc_ci.width = s.width;
        sc_ci.height = s.height;
        sc_ci.faceCount = 1;
        sc_ci.arraySize = 1;
        sc_ci.mipCount = 1;
        if (s.xrCreateSwapchain(s.xr_session, &sc_ci, &s.eyes[eye].swapchain) != XR_SUCCESS) {
            return false;
        }
        uint32_t count = 0;
        if (s.xrEnumerateSwapchainImages(s.eyes[eye].swapchain, 0, &count, nullptr) != XR_SUCCESS ||
            count == 0) {
            return false;
        }
        std::vector<XrSwapchainImageVulkanKHR> imgs(count);
        for (auto& im : imgs) {
            im.type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR;
            im.next = nullptr;
        }
        if (s.xrEnumerateSwapchainImages(s.eyes[eye].swapchain, count, &count, imgs.data()) != XR_SUCCESS) {
            return false;
        }
        for (uint32_t i = 0; i < count; ++i) {
            s.eyes[eye].images.push_back(imgs[i].image);
            VkImageViewCreateInfo iv_ci{};
            iv_ci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            iv_ci.image = imgs[i].image;
            iv_ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
            iv_ci.format = s.color_format;
            iv_ci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            VkImageView iv = VK_NULL_HANDLE;
            if (s.vkCreateImageView(s.vk_device, &iv_ci, nullptr, &iv) != VK_SUCCESS) return false;
            s.eyes[eye].views.push_back(iv);

            VkImageView fb_atts[2] = {iv, s.depth_view};
            VkFramebufferCreateInfo fb_ci{};
            fb_ci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fb_ci.renderPass = s.render_pass;
            fb_ci.attachmentCount = 2;
            fb_ci.pAttachments = fb_atts;
            fb_ci.width = s.width;
            fb_ci.height = s.height;
            fb_ci.layers = 1;
            VkFramebuffer fb = VK_NULL_HANDLE;
            if (s.vkCreateFramebuffer(s.vk_device, &fb_ci, nullptr, &fb) != VK_SUCCESS) return false;
            s.eyes[eye].framebuffers.push_back(fb);
        }
    }
    return true;
}

bool ensure_initialized_locked(OverlayState& s) {
    if (s.initialized) return true;
    if (s.failed || !s.has_session || !s.xr_gipa) return false;

    auto gipa = reinterpret_cast<PFN_xrGetInstanceProcAddr_t>(s.xr_gipa);
    if (!load_procs(s, gipa) || !init_vk_resources_locked(s)) {
        destroy_vk_resources_locked(s);
        s.failed = true;
        PQB_INFO(TAG, "Vulkan overlay lazy init failed (cleaned up cleanly)");
        return false;
    }
    s.initialized = true;
    PQB_INFO(TAG, "Vulkan 3D Pico Neo 3 system controller overlay ready (%ux%u fmt=%d L=%u R=%u verts)",
             s.width, s.height, static_cast<int>(s.color_format), s.left_count, s.right_count);
    return true;
}

OverlayPose locate_in_space(PFN_xrLocateSpace_t locate_fn, XrSpace space, XrSpace base_space,
                            XrTime time, const OverlayPose& fallback) {
    if (locate_fn && space && base_space) {
        XrSpaceLocation loc{};
        loc.type = XR_TYPE_SPACE_LOCATION;
        if (locate_fn(space, base_space, time, &loc) == XR_SUCCESS &&
            (loc.locationFlags & (XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT)) ==
            (XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT)) {
            return {
                loc.pose.orientation.x, loc.pose.orientation.y,
                loc.pose.orientation.z, loc.pose.orientation.w,
                loc.pose.position.x, loc.pose.position.y, loc.pose.position.z,
                true
            };
        }
    }
    return fallback;
}

} // namespace

void vk_overlay_on_session_created(
    uint64_t xr_instance,
    uint64_t xr_session,
    const void* session_create_info,
    void* xr_get_instance_proc_addr) {
    if (!session_create_info || !xr_get_instance_proc_addr) return;

    const XrGraphicsBindingVulkanKHR* vk_bind = nullptr;
    const auto* node = reinterpret_cast<const XrBaseInStructure*>(session_create_info);
    while (node) {
        if (node->type == XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR) {
            vk_bind = reinterpret_cast<const XrGraphicsBindingVulkanKHR*>(node);
            break;
        }
        node = reinterpret_cast<const XrBaseInStructure*>(node->next);
    }
    if (!vk_bind) return;

    std::lock_guard<std::mutex> lock(g_mutex);
    destroy_vk_resources_locked(g_state);
    g_state = OverlayState{};
    g_state.has_session = true;
    g_state.xr_instance = xr_instance;
    g_state.xr_session = xr_session;
    g_state.xr_gipa = xr_get_instance_proc_addr;
    g_state.vk_instance = vk_bind->instance;
    g_state.vk_phys = vk_bind->physicalDevice;
    g_state.vk_device = vk_bind->device;
    g_state.queue_family = vk_bind->queueFamilyIndex;
    g_state.queue_index = vk_bind->queueIndex;
}

void vk_overlay_on_session_destroyed(uint64_t xr_session) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_state.has_session || g_state.xr_session != xr_session) return;
    destroy_vk_resources_locked(g_state);
    g_state = OverlayState{};
}

void vk_overlay_disable_for_session(uint64_t xr_session, int32_t xr_error) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_state.has_session || g_state.xr_session != xr_session) return;
    PQB_INFO(TAG, "Disabling Vulkan overlay for session 0x%llx after xrEndFrame err=%d (preserving VR)",
             static_cast<unsigned long long>(xr_session), xr_error);
    destroy_vk_resources_locked(g_state);
    g_state.failed = true;
}

bool vk_overlay_prepare_end_frame(
    uint64_t xr_session,
    int64_t display_time,
    uint64_t fallback_base_space,
    uint64_t left_grip_space,
    uint64_t right_grip_space,
    uint64_t left_aim_space,
    uint64_t right_aim_space,
    void* orig_xr_locate_space,
    const OverlayPose& fallback_left_pose,
    const OverlayPose& fallback_right_pose,
    const void* orig_frame_end_info,
    void* out_frame_end_info_buf,
    const void** out_layers_buf,
    uint32_t max_layers) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_state.has_session || g_state.xr_session != xr_session) return false;
    if (!ensure_initialized_locked(g_state)) return false;

    const auto* orig = reinterpret_cast<const XrFrameEndInfo*>(orig_frame_end_info);
    if (!orig || orig->layerCount == 0 || orig->layerCount + 1 > max_layers) return false;

    // Prefer the game's primary projection layer space/views for exact 1:1 6DoF stereo lock.
    XrSpace render_space = fallback_base_space;
    XrPosef eye_poses[2]{};
    XrFovf eye_fovs[2]{};
    bool have_views = false;

    for (uint32_t li = 0; li < orig->layerCount; ++li) {
        const auto* cand_layer = reinterpret_cast<const XrBaseInStructure*>(orig->layers[li]);
        if (cand_layer && cand_layer->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
            const auto* proj = reinterpret_cast<const XrCompositionLayerProjection*>(cand_layer);
            if (proj->space && proj->viewCount >= 2 && proj->views) {
                render_space = proj->space;
                eye_poses[0] = proj->views[0].pose;
                eye_fovs[0]  = proj->views[0].fov;
                eye_poses[1] = proj->views[1].pose;
                eye_fovs[1]  = proj->views[1].fov;
                have_views = true;
                break;
            }
        }
    }

    if (!have_views) {
        if (!render_space) return false;
        XrViewLocateInfo vli{XR_TYPE_VIEW_LOCATE_INFO, nullptr, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                             display_time, render_space};
        XrViewState vs{XR_TYPE_VIEW_STATE, nullptr, 0};
        XrView views[2]{{XR_TYPE_VIEW, nullptr, {}, {}}, {XR_TYPE_VIEW, nullptr, {}, {}}};
        uint32_t view_count = 0;
        if (g_state.xrLocateViews(xr_session, &vli, &vs, 2, &view_count, views) != XR_SUCCESS || view_count < 2) {
            return false;
        }
        eye_poses[0] = views[0].pose; eye_fovs[0] = views[0].fov;
        eye_poses[1] = views[1].pose; eye_fovs[1] = views[1].fov;
    }

    auto locate_fn = reinterpret_cast<PFN_xrLocateSpace_t>(orig_xr_locate_space);
    const OverlayPose left_pose = locate_in_space(locate_fn, left_grip_space, render_space,
                                                  display_time, fallback_left_pose);
    const OverlayPose right_pose = locate_in_space(locate_fn, right_grip_space, render_space,
                                                   display_time, fallback_right_pose);
    const OverlayPose left_aim = left_aim_space
        ? locate_in_space(locate_fn, left_aim_space, render_space, display_time, left_pose)
        : left_pose;
    const OverlayPose right_aim = right_aim_space
        ? locate_in_space(locate_fn, right_aim_space, render_space, display_time, right_pose)
        : right_pose;
    if (!left_pose.valid && !right_pose.valid) return false;

    const uint32_t slot_idx = g_state.ring_index;
    VkCommandBuffer cmd_buf = g_state.cmd_bufs[slot_idx];
    VkFence fence = g_state.fences[slot_idx];

    // Wait on this ring slot's previous submission ONLY if it is actually in flight
    // (never hold the queue mutex across vkWaitForFences).
    if (g_state.fence_in_flight[slot_idx]) {
        if (g_state.vkWaitForFences(g_state.vk_device, 1, &fence, VK_TRUE, 50000000ULL) != VK_SUCCESS) {
            return false;
        }
        g_state.fence_in_flight[slot_idx] = false;
    }

    uint32_t img_idx[2]{0, 0};
    for (int eye = 0; eye < 2; ++eye) {
        XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO, nullptr};
        if (g_state.xrAcquireSwapchainImage(g_state.eyes[eye].swapchain, &ai, &img_idx[eye]) != XR_SUCCESS) {
            if (eye == 1) {
                XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO, nullptr};
                g_state.xrReleaseSwapchainImage(g_state.eyes[0].swapchain, &ri);
            }
            return false;
        }
        XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO, nullptr, 16000000LL};
        if (g_state.xrWaitSwapchainImage(g_state.eyes[eye].swapchain, &wi) != XR_SUCCESS) {
            XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO, nullptr};
            for (int r = 0; r <= eye; ++r) {
                g_state.xrReleaseSwapchainImage(g_state.eyes[r].swapchain, &ri);
            }
            return false;
        }
    }

    auto release_both_eyes = [&]() {
        XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO, nullptr};
        for (int eye = 0; eye < 2; ++eye) {
            g_state.xrReleaseSwapchainImage(g_state.eyes[eye].swapchain, &ri);
        }
    };

    if (g_state.vkResetCommandBuffer(cmd_buf, 0) != VK_SUCCESS) {
        release_both_eyes();
        return false;
    }

    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (g_state.vkBeginCommandBuffer(cmd_buf, &bi) != VK_SUCCESS) {
        release_both_eyes();
        return false;
    }

    for (int eye = 0; eye < 2; ++eye) {
        if (eye == 1) {
            // Synchronize shared depth_image between Eye 0 and Eye 1 to eliminate WAW hazard.
            VkImageMemoryBarrier depth_barrier{};
            depth_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            depth_barrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            depth_barrier.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                          VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            depth_barrier.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depth_barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depth_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            depth_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            depth_barrier.image = g_state.depth_image;
            depth_barrier.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
            g_state.vkCmdPipelineBarrier(
                cmd_buf,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                0, 0, nullptr, 0, nullptr, 1, &depth_barrier);
        }

        VkClearValue clears[2]{};
        clears[0].color = {{0.0f, 0.0f, 0.0f, 0.0f}};
        clears[1].depthStencil = {1.0f, 0};

        VkRenderPassBeginInfo rp_bi{};
        rp_bi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rp_bi.renderPass = g_state.render_pass;
        rp_bi.framebuffer = g_state.eyes[eye].framebuffers[img_idx[eye]];
        rp_bi.renderArea = {{0, 0}, {g_state.width, g_state.height}};
        rp_bi.clearValueCount = 2;
        rp_bi.pClearValues = clears;
        g_state.vkCmdBeginRenderPass(cmd_buf, &rp_bi, VK_SUBPASS_CONTENTS_INLINE);
        g_state.vkCmdBindPipeline(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, g_state.pipeline);
        VkDeviceSize offset = 0;
        g_state.vkCmdBindVertexBuffers(cmd_buf, 0, 1, &g_state.vbo, &offset);

        float view_m[16], proj_m[16], vp_m[16];
        mat4_view_from_pose(eye_poses[eye], view_m);
        mat4_proj_vk(eye_fovs[eye], 0.03f, 20.0f, proj_m);
        mat4_mul(proj_m, view_m, vp_m);

        auto draw_hand = [&](const OverlayPose& body_p, const OverlayPose& aim_p,
                             uint32_t v_start, uint32_t v_count) {
            if (!body_p.valid || v_count == 0) return;
            XrPosef xp{{body_p.qx, body_p.qy, body_p.qz, body_p.qw}, {body_p.px, body_p.py, body_p.pz}};
            float model_m[16];
            mat4_from_pose(xp, model_m);
            PushConstants pc{};
            mat4_mul(vp_m, model_m, pc.mvp);
            // Authentic Pico Neo 3 light-gray/white matte controller color
            pc.color[0] = 0.88f; pc.color[1] = 0.90f; pc.color[2] = 0.93f; pc.color[3] = 0.96f;
            g_state.vkCmdPushConstants(cmd_buf, g_state.pipeline_layout,
                                       VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);
            g_state.vkCmdDraw(cmd_buf, v_count, 1, v_start, 0);

            if (g_state.ray_count > 0 && aim_p.valid) {
                XrPosef axp{{aim_p.qx, aim_p.qy, aim_p.qz, aim_p.qw}, {aim_p.px, aim_p.py, aim_p.pz}};
                float aim_m[16];
                mat4_from_pose(axp, aim_m);
                mat4_mul(vp_m, aim_m, pc.mvp);
                pc.color[0] = 0.30f; pc.color[1] = 0.80f; pc.color[2] = 1.00f; pc.color[3] = 0.65f;
                g_state.vkCmdPushConstants(cmd_buf, g_state.pipeline_layout,
                                           VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);
                g_state.vkCmdDraw(cmd_buf, g_state.ray_count, 1, g_state.ray_start, 0);
            }
        };

        draw_hand(left_pose, left_aim, g_state.left_start, g_state.left_count);
        draw_hand(right_pose, right_aim, g_state.right_start, g_state.right_count);

        g_state.vkCmdEndRenderPass(cmd_buf);

        g_proj_views[eye].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        g_proj_views[eye].next = nullptr;
        g_proj_views[eye].pose = eye_poses[eye];
        g_proj_views[eye].fov = eye_fovs[eye];
        g_proj_views[eye].subImage.swapchain = g_state.eyes[eye].swapchain;
        g_proj_views[eye].subImage.imageRect = {{0, 0}, {static_cast<int32_t>(g_state.width), static_cast<int32_t>(g_state.height)}};
        g_proj_views[eye].subImage.imageArrayIndex = 0;
    }

    if (g_state.vkEndCommandBuffer(cmd_buf) != VK_SUCCESS) {
        release_both_eyes();
        return false;
    }

    if (g_state.vkResetFences(g_state.vk_device, 1, &fence) != VK_SUCCESS) {
        release_both_eyes();
        return false;
    }

    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd_buf;

    VkResult sub_res = VK_ERROR_UNKNOWN;
    {
        const uint64_t q_u64 = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(g_state.vk_queue));
        std::lock_guard<std::mutex> qlock(vk_get_queue_mutex(q_u64));
        sub_res = g_state.vkQueueSubmit(g_state.vk_queue, 1, &si, fence);
    }

    release_both_eyes();
    if (sub_res != VK_SUCCESS) {
        // Leave fence_in_flight[slot_idx] = false so next frame never hangs on an unsignaled fence.
        return false;
    }
    g_state.fence_in_flight[slot_idx] = true;
    g_state.ring_index = (slot_idx + 1) % kOverlayRingSize;

    g_proj_layer.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    g_proj_layer.next = nullptr;
    // Clear {0,0,0,0} + blend (SRC_ALPHA, ONE_MINUS_SRC_ALPHA / ONE, ONE_MINUS_SRC_ALPHA) produces premultiplied alpha.
    g_proj_layer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    g_proj_layer.space = render_space;
    g_proj_layer.viewCount = 2;
    g_proj_layer.views = g_proj_views;

    for (uint32_t i = 0; i < orig->layerCount; ++i) {
        out_layers_buf[i] = orig->layers[i];
    }
    out_layers_buf[orig->layerCount] = &g_proj_layer;

    auto* out_fei = reinterpret_cast<XrFrameEndInfo*>(out_frame_end_info_buf);
    *out_fei = *orig;
    out_fei->layerCount = orig->layerCount + 1;
    out_fei->layers = out_layers_buf;
    return true;
}

} // namespace pqb
