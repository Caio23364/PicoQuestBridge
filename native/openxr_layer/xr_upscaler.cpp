#include "xr_upscaler.hpp"

#include "gles_upscaler.hpp"
#include "logger.hpp"
#include "vk_upscaler.hpp"
#include "xr_composition.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace pqb {

namespace {

constexpr const char* kLogTag = "XR_UPSCALER";
constexpr uint32_t kMaxStructChainDepth = 64;
constexpr XrDuration kNativeWaitTimeoutNs = 1000000000LL;  // 1 second

// OpenXR swapchain create/usage bits (exact Khronos OpenXR 1.0 spec values)
constexpr XrSwapchainCreateFlags XR_SWAPCHAIN_CREATE_PROTECTED_CONTENT_BIT = 0x00000001ULL;
constexpr XrSwapchainCreateFlags XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT = 0x00000002ULL;

constexpr XrSwapchainUsageFlags XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT = 0x00000001ULL;
constexpr XrSwapchainUsageFlags XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT = 0x00000002ULL;
constexpr XrSwapchainUsageFlags XR_SWAPCHAIN_USAGE_SAMPLED_BIT = 0x00000020ULL;

// XR_FB_foveation (ext 161) & swapchain create/state next structs
constexpr XrStructureType XR_TYPE_ANDROID_SURFACE_SWAPCHAIN_CREATE_INFO_FB = 1000070000;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_CREATE_INFO_FOVEATION_FB = 1000160001;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_STATE_FOVEATION_FB = 1000160002;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_STATE_ANDROID_SURFACE_DIMENSIONS_FB = 1000161000;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_STATE_OPENGL_ES_FB = 1000162000;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_STATE_VULKAN_FB = 1000163000;

struct XrAndroidSurfaceSwapchainCreateInfoFB {
    XrStructureType type;
    const void* next;
    uint64_t createFlags;
};
struct XrSwapchainStateFoveationFB {
    XrStructureType type;
    void* next;
    uint64_t flags;
    uint64_t profile;
};
struct XrSwapchainStateAndroidSurfaceDimensionsFB {
    XrStructureType type;
    void* next;
    uint32_t width;
    uint32_t height;
};
struct XrSwapchainStateSamplerOpenGLESFB {
    XrStructureType type;
    void* next;
    uint32_t minFilter;
    uint32_t magFilter;
    uint32_t wrapModeS;
    uint32_t wrapModeT;
    uint32_t swizzleRed;
    uint32_t swizzleGreen;
    uint32_t swizzleBlue;
    uint32_t swizzleAlpha;
};
struct XrSwapchainStateSamplerVulkanFB {
    XrStructureType type;
    void* next;
    uint32_t minFilter;
    uint32_t magFilter;
    uint32_t mipmapMode;
    uint32_t wrapModeS;
    uint32_t wrapModeT;
    uint32_t swizzleRed;
    uint32_t swizzleGreen;
    uint32_t swizzleBlue;
    uint32_t swizzleAlpha;
    float maxAnisotropy;
    uint32_t borderColor;
};

// XR_KHR_vulkan_enable2 aliases XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR (1000025000)
// and XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR (1000025001).

struct XrSwapchainImageVulkanKHR {
    XrStructureType type;
    void* next;
    uint64_t image;  // VkImage
};

struct XrSwapchainImageOpenGLESKHR {
    XrStructureType type;
    void* next;
    uint32_t image;  // GLuint
};

// ============================================================================
// OpenXR Function Pointer Typedefs
// ============================================================================

using PFN_xrEnumerateViewConfigurationViews = XrResult (*)(
    XrInstance, XrSystemId, XrViewConfigurationType, uint32_t, uint32_t*, XrViewConfigurationView*);
using PFN_xrGetRecommendedLayerResolutionMETA = XrResult (*)(
    XrSession, const XrRecommendedLayerResolutionGetInfoMETA*, XrRecommendedLayerResolutionMETA*);
using PFN_xrCreateSwapchain = XrResult (*)(XrSession, const XrSwapchainCreateInfo*, XrSwapchain*);
using PFN_xrDestroySwapchain = XrResult (*)(XrSwapchain);
using PFN_xrEnumerateSwapchainImages = XrResult (*)(
    XrSwapchain, uint32_t, uint32_t*, XrSwapchainImageBaseHeader*);
using PFN_xrAcquireSwapchainImage = XrResult (*)(
    XrSwapchain, const XrSwapchainImageAcquireInfo*, uint32_t*);
using PFN_xrWaitSwapchainImage = XrResult (*)(XrSwapchain, const XrSwapchainImageWaitInfo*);
using PFN_xrReleaseSwapchainImage = XrResult (*)(XrSwapchain, const XrSwapchainImageReleaseInfo*);

// ============================================================================
// Internal State Types
// ============================================================================

enum class GraphicsBackend {
    NONE = 0,
    VULKAN = 1,
    OPENGLES = 2
};

struct SessionState {
    XrSession session = XR_NULL_HANDLE;
    GraphicsBackend backend = GraphicsBackend::NONE;
    bool backend_ready = false;
    bool circuit_breaker_tripped = false;
};

struct SwapchainPair {
    XrSession session = XR_NULL_HANDLE;
    XrSwapchain app_swapchain = XR_NULL_HANDLE;
    XrSwapchain native_swapchain = XR_NULL_HANDLE;
    GraphicsBackend backend = GraphicsBackend::NONE;

    int64_t format = 0;
    uint32_t app_width = 0;
    uint32_t app_height = 0;
    uint32_t native_width = 0;
    uint32_t native_height = 0;
    uint32_t array_size = 1;

    std::vector<uint64_t> app_images;
    std::vector<uint64_t> native_images;

    std::deque<uint32_t> acquired_queue;
    uint32_t last_released_index = 0;
    bool has_released_image = false;
};

struct ViewDimsState {
    bool valid = false;
    uint32_t native_w = 0;
    uint32_t native_h = 0;
    uint32_t scaled_w = 0;
    uint32_t scaled_h = 0;
    uint32_t max_w = 0;
    uint32_t max_h = 0;
};

struct FrameSwapchainSnapshot {
    XrSwapchain app_swapchain = XR_NULL_HANDLE;
    XrSwapchain native_swapchain = XR_NULL_HANDLE;
    uint64_t src_image = 0;
    int64_t format = 0;
    uint32_t app_width = 0;
    uint32_t app_height = 0;
    uint32_t native_width = 0;
    uint32_t native_height = 0;
    uint32_t array_size = 1;
    std::vector<uint64_t> native_images;
};

struct AcquiredNativeSwapchain {
    XrSwapchain native_swapchain = XR_NULL_HANDLE;
    uint32_t image_index = 0;
    uint64_t dst_image = 0;
};

struct UpscalerFrameScratch {
    std::vector<FrameSwapchainSnapshot> frame_pairs;
    size_t frame_pair_count = 0;
    std::vector<AcquiredNativeSwapchain> acquired_list;
    std::vector<UpscalerPassParams> pass_params;

    const FrameSwapchainSnapshot* find_pair(XrSwapchain app_sc) const {
        for (size_t i = 0; i < frame_pair_count; ++i) {
            if (frame_pairs[i].app_swapchain == app_sc) {
                return &frame_pairs[i];
            }
        }
        return nullptr;
    }

    const AcquiredNativeSwapchain* find_acquired(XrSwapchain native_sc) const {
        for (const auto& acq : acquired_list) {
            if (acq.native_swapchain == native_sc) {
                return &acq;
            }
        }
        return nullptr;
    }
};

thread_local UpscalerFrameScratch t_frame_scratch;

// ============================================================================
// Global State
// ============================================================================

std::atomic<int32_t> g_upscaler_mode{static_cast<int32_t>(UpscalerMode::OFF)};
std::atomic<float> g_resolution_scale{1.0f};
std::atomic<float> g_sharpness{0.50f};
std::atomic<bool> g_emulate_composition_layers{true};
std::atomic<int32_t> g_color_space_mode{static_cast<int32_t>(ColorSpaceMode::AUTO_GAME)};

std::atomic<PFN_xrEnumerateViewConfigurationViews> g_orig_enum_views{nullptr};
std::atomic<PFN_xrGetRecommendedLayerResolutionMETA> g_orig_get_rec_res{nullptr};
std::atomic<PFN_xrCreateSwapchain> g_orig_create_swapchain{nullptr};
std::atomic<PFN_xrDestroySwapchain> g_orig_destroy_swapchain{nullptr};
std::atomic<PFN_xrEnumerateSwapchainImages> g_orig_enum_images{nullptr};
std::atomic<PFN_xrAcquireSwapchainImage> g_orig_acquire_image{nullptr};
std::atomic<PFN_xrWaitSwapchainImage> g_orig_wait_image{nullptr};
std::atomic<PFN_xrReleaseSwapchainImage> g_orig_release_image{nullptr};

std::mutex g_state_mutex;
XrInstance g_instance = XR_NULL_HANDLE;
PFN_xrGetInstanceProcAddr g_gipa = nullptr;
ViewDimsState g_view_dims{};
std::unordered_map<XrSession, SessionState> g_sessions;
std::unordered_map<XrSwapchain, SwapchainPair> g_swapchains;

// ============================================================================
// Helpers
// ============================================================================

template <typename Fn>
Fn resolve_proc(XrInstance instance, PFN_xrGetInstanceProcAddr gipa, const char* name) {
    if (instance == XR_NULL_HANDLE || gipa == nullptr || name == nullptr) {
        return nullptr;
    }
    PFN_xrVoidFunction fn = nullptr;
    if (gipa(instance, name, &fn) == XR_SUCCESS && fn != nullptr) {
        return reinterpret_cast<Fn>(fn);
    }
    return nullptr;
}

bool is_scale_active(float scale) {
    return std::fabs(scale - 1.0f) >= 1e-4f;
}

uint32_t compute_scaled_dim(uint32_t native_dim, uint32_t max_dim, float scale) {
    if (native_dim == 0) {
        return 0;
    }
    const uint32_t effective_max =
        (max_dim >= 256u) ? max_dim : std::max(native_dim, 256u);
    const double scaled =
        std::round(static_cast<double>(native_dim) * static_cast<double>(scale));
    const uint32_t clamped = static_cast<uint32_t>(
        std::clamp(scaled, 256.0, static_cast<double>(effective_max)));
    uint32_t aligned = (clamped + 8u) & ~15u;
    if (aligned < 256u) {
        aligned = 256u;
    }
    if (aligned > effective_max) {
        aligned = effective_max & ~15u;
    }
    if (aligned < 256u) {
        aligned = std::min(256u, effective_max);
    }
    return aligned;
}

bool dim_near(uint32_t a, uint32_t b, uint32_t tol) {
    return (a >= b) ? ((a - b) <= tol) : ((b - a) <= tol);
}

struct FoveationStripStorage {
    std::vector<uint8_t> buffer;
    std::vector<size_t> node_offsets;
};

size_t known_swapchain_next_struct_size(XrStructureType type) {
    switch (type) {
        case XR_TYPE_ANDROID_SURFACE_SWAPCHAIN_CREATE_INFO_FB:
            return sizeof(XrAndroidSurfaceSwapchainCreateInfoFB);
        case XR_TYPE_SWAPCHAIN_STATE_FOVEATION_FB:
            return sizeof(XrSwapchainStateFoveationFB);
        case XR_TYPE_SWAPCHAIN_STATE_ANDROID_SURFACE_DIMENSIONS_FB:
            return sizeof(XrSwapchainStateAndroidSurfaceDimensionsFB);
        case XR_TYPE_SWAPCHAIN_STATE_OPENGL_ES_FB:
            return sizeof(XrSwapchainStateSamplerOpenGLESFB);
        case XR_TYPE_SWAPCHAIN_STATE_VULKAN_FB:
            return sizeof(XrSwapchainStateSamplerVulkanFB);
        default:
            return 0;
    }
}

// Strips XrSwapchainCreateInfoFoveationFB from a swapchain createInfo next chain
// while preserving all other structs in the chain without mutating caller memory.
const void* strip_foveation_from_next_chain(const void* next, FoveationStripStorage& storage) {
    storage.buffer.clear();
    storage.node_offsets.clear();

    const auto* head = static_cast<const XrBaseInStructure*>(next);
    uint32_t depth = 0;

    // Skip any leading foveation nodes directly (zero copy fast path).
    while (head != nullptr && depth < kMaxStructChainDepth &&
           head->type == XR_TYPE_SWAPCHAIN_CREATE_INFO_FOVEATION_FB) {
        head = head->next;
        ++depth;
    }
    if (head == nullptr) {
        return nullptr;
    }

    const XrBaseInStructure* nodes[kMaxStructChainDepth]{};
    uint32_t count = 0;
    int32_t last_fov_idx = -1;
    const XrBaseInStructure* cursor = head;
    while (cursor != nullptr && count < kMaxStructChainDepth) {
        nodes[count] = cursor;
        if (cursor->type == XR_TYPE_SWAPCHAIN_CREATE_INFO_FOVEATION_FB) {
            last_fov_idx = static_cast<int32_t>(count);
        }
        cursor = cursor->next;
        ++count;
    }

    if (last_fov_idx < 0) {
        return head;
    }

    const void* tail_after_fov = nodes[last_fov_idx]->next;

    // Copy non-foveation nodes before last_fov_idx so we can relink next pointers safely.
    for (int32_t i = 0; i < last_fov_idx; ++i) {
        if (nodes[i]->type == XR_TYPE_SWAPCHAIN_CREATE_INFO_FOVEATION_FB) {
            continue;
        }
        const size_t sz = known_swapchain_next_struct_size(nodes[i]->type);
        if (sz == 0) {
            PQB_INFO(kLogTag,
                     "Unknown swapchain next struct type=%d before foveation; omitting from native chain",
                     nodes[i]->type);
            continue;
        }
        const size_t aligned_off = (storage.buffer.size() + 15u) & ~size_t(15u);
        storage.buffer.resize(aligned_off + sz);
        std::memcpy(storage.buffer.data() + aligned_off, nodes[i], sz);
        storage.node_offsets.push_back(aligned_off);
    }

    if (storage.node_offsets.empty()) {
        return tail_after_fov;
    }

    for (size_t i = 0; i < storage.node_offsets.size(); ++i) {
        auto* out_node = reinterpret_cast<XrBaseInStructure*>(
            storage.buffer.data() + storage.node_offsets[i]);
        if (i + 1 < storage.node_offsets.size()) {
            out_node->next = reinterpret_cast<const XrBaseInStructure*>(
                storage.buffer.data() + storage.node_offsets[i + 1]);
        } else {
            out_node->next = static_cast<const XrBaseInStructure*>(tail_after_fov);
        }
    }

    return storage.buffer.data() + storage.node_offsets[0];
}

bool enumerate_native_swapchain_images(XrSwapchain native_swapchain,
                                       GraphicsBackend backend,
                                       std::vector<uint64_t>& out_images) {
    auto fn_enum = g_orig_enum_images.load(std::memory_order_acquire);
    if (fn_enum == nullptr || native_swapchain == XR_NULL_HANDLE) {
        return false;
    }

    uint32_t count = 0;
    XrResult res = fn_enum(native_swapchain, 0, &count, nullptr);
    if (res != XR_SUCCESS || count == 0) {
        PQB_ERROR(kLogTag, "Failed to query native swapchain image count (res=%d, count=%u)",
                  res, count);
        return false;
    }

    out_images.clear();
    out_images.reserve(count);

    if (backend == GraphicsBackend::VULKAN) {
        std::vector<XrSwapchainImageVulkanKHR> vk_imgs(count);
        for (uint32_t i = 0; i < count; ++i) {
            vk_imgs[i].type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR;
            vk_imgs[i].next = nullptr;
            vk_imgs[i].image = 0;
        }
        uint32_t out_count = 0;
        res = fn_enum(native_swapchain, count, &out_count,
                      reinterpret_cast<XrSwapchainImageBaseHeader*>(vk_imgs.data()));
        if (res != XR_SUCCESS || out_count == 0) {
            PQB_ERROR(kLogTag, "Failed to enumerate native Vulkan swapchain images (res=%d)", res);
            return false;
        }
        const uint32_t n = std::min(count, out_count);
        for (uint32_t i = 0; i < n; ++i) {
            out_images.push_back(vk_imgs[i].image);
        }
        return true;
    }

    if (backend == GraphicsBackend::OPENGLES) {
        std::vector<XrSwapchainImageOpenGLESKHR> gl_imgs(count);
        for (uint32_t i = 0; i < count; ++i) {
            gl_imgs[i].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
            gl_imgs[i].next = nullptr;
            gl_imgs[i].image = 0;
        }
        uint32_t out_count = 0;
        res = fn_enum(native_swapchain, count, &out_count,
                      reinterpret_cast<XrSwapchainImageBaseHeader*>(gl_imgs.data()));
        if (res != XR_SUCCESS || out_count == 0) {
            PQB_ERROR(kLogTag, "Failed to enumerate native GLES swapchain images (res=%d)", res);
            return false;
        }
        const uint32_t n = std::min(count, out_count);
        for (uint32_t i = 0; i < n; ++i) {
            out_images.push_back(static_cast<uint64_t>(gl_imgs[i].image));
        }
        return true;
    }

    return false;
}

void release_all_acquired(const std::vector<AcquiredNativeSwapchain>& acquired,
                          PFN_xrReleaseSwapchainImage fn_release) {
    if (fn_release == nullptr) {
        return;
    }
    XrSwapchainImageReleaseInfo rel_info{};
    rel_info.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
    rel_info.next = nullptr;
    for (const auto& entry : acquired) {
        XrResult res = fn_release(entry.native_swapchain, &rel_info);
        if (res != XR_SUCCESS) {
            PQB_ERROR(kLogTag, "xrReleaseSwapchainImage failed on native swapchain 0x%llx (res=%d)",
                      static_cast<unsigned long long>(entry.native_swapchain), res);
        }
    }
}

// ============================================================================
// OpenXR Hooks
// ============================================================================

XrResult hook_xrEnumerateViewConfigurationViews(XrInstance instance,
                                                XrSystemId systemId,
                                                XrViewConfigurationType viewConfigurationType,
                                                uint32_t viewCapacityInput,
                                                uint32_t* viewCountOutput,
                                                XrViewConfigurationView* views) {
    auto orig = g_orig_enum_views.load(std::memory_order_acquire);
    if (orig == nullptr) {
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    }

    XrResult res = orig(instance, systemId, viewConfigurationType,
                        viewCapacityInput, viewCountOutput, views);
    if (res != XR_SUCCESS ||
        viewConfigurationType != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO ||
        views == nullptr || viewCapacityInput == 0) {
        return res;
    }

    const uint32_t count = (viewCountOutput != nullptr)
                               ? std::min(viewCapacityInput, *viewCountOutput)
                               : viewCapacityInput;
    if (count == 0) {
        return res;
    }

    const uint32_t native_w = views[0].recommendedImageRectWidth;
    const uint32_t native_h = views[0].recommendedImageRectHeight;
    const uint32_t max_w = views[0].maxImageRectWidth;
    const uint32_t max_h = views[0].maxImageRectHeight;

    const auto mode = static_cast<UpscalerMode>(g_upscaler_mode.load(std::memory_order_relaxed));
    const float scale = g_resolution_scale.load(std::memory_order_relaxed);
    const bool apply_scale = (mode != UpscalerMode::OFF) && is_scale_active(scale);

    if (apply_scale) {
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t sw = compute_scaled_dim(
                views[i].recommendedImageRectWidth, views[i].maxImageRectWidth, scale);
            const uint32_t sh = compute_scaled_dim(
                views[i].recommendedImageRectHeight, views[i].maxImageRectHeight, scale);
            views[i].recommendedImageRectWidth = sw;
            views[i].recommendedImageRectHeight = sh;
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_view_dims.valid = true;
        g_view_dims.native_w = native_w;
        g_view_dims.native_h = native_h;
        g_view_dims.scaled_w = views[0].recommendedImageRectWidth;
        g_view_dims.scaled_h = views[0].recommendedImageRectHeight;
        g_view_dims.max_w = max_w;
        g_view_dims.max_h = max_h;
    }

    if (apply_scale) {
        PQB_HOOK(kLogTag, "Scaled PRIMARY_STEREO views: %ux%u -> %ux%u (scale=%.2f)",
                 native_w, native_h, views[0].recommendedImageRectWidth,
                 views[0].recommendedImageRectHeight, scale);
    }

    return res;
}

XrResult hook_xrGetRecommendedLayerResolutionMETA(
    XrSession session,
    const XrRecommendedLayerResolutionGetInfoMETA* info,
    XrRecommendedLayerResolutionMETA* resolution) {
    auto orig = g_orig_get_rec_res.load(std::memory_order_acquire);
    const auto mode = static_cast<UpscalerMode>(g_upscaler_mode.load(std::memory_order_relaxed));
    const float scale = g_resolution_scale.load(std::memory_order_relaxed);

    bool breaker_tripped = false;
    ViewDimsState dims{};
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_sessions.find(session);
        if (it != g_sessions.end()) {
            breaker_tripped = it->second.circuit_breaker_tripped;
        }
        dims = g_view_dims;
    }

    if (orig != nullptr) {
        XrResult res = orig(session, info, resolution);
        if (res == XR_SUCCESS && resolution != nullptr && resolution->isValid == XR_TRUE &&
            !breaker_tripped && mode != UpscalerMode::OFF && is_scale_active(scale)) {
            if (resolution->recommendedImageDimensions.width > 0 &&
                resolution->recommendedImageDimensions.height > 0) {
                resolution->recommendedImageDimensions.width = static_cast<int32_t>(
                    compute_scaled_dim(
                        static_cast<uint32_t>(resolution->recommendedImageDimensions.width),
                        dims.max_w, scale));
                resolution->recommendedImageDimensions.height = static_cast<int32_t>(
                    compute_scaled_dim(
                        static_cast<uint32_t>(resolution->recommendedImageDimensions.height),
                        dims.max_h, scale));
            }
        }
        return res;
    }

    if (resolution == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    if (dims.valid) {
        const bool use_scaled = !breaker_tripped && mode != UpscalerMode::OFF && is_scale_active(scale);
        resolution->recommendedImageDimensions.width =
            static_cast<int32_t>(use_scaled ? dims.scaled_w : dims.native_w);
        resolution->recommendedImageDimensions.height =
            static_cast<int32_t>(use_scaled ? dims.scaled_h : dims.native_h);
        resolution->isValid = XR_TRUE;
    } else {
        resolution->recommendedImageDimensions.width = 0;
        resolution->recommendedImageDimensions.height = 0;
        resolution->isValid = XR_FALSE;
    }
    return XR_SUCCESS;
}

XrResult hook_xrCreateSwapchain(XrSession session,
                                const XrSwapchainCreateInfo* createInfo,
                                XrSwapchain* swapchain) {
    auto orig_create = g_orig_create_swapchain.load(std::memory_order_acquire);
    if (orig_create == nullptr) {
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    }
    if (createInfo == nullptr || swapchain == nullptr) {
        return orig_create(session, createInfo, swapchain);
    }

    const auto mode = static_cast<UpscalerMode>(g_upscaler_mode.load(std::memory_order_relaxed));
    const ColorTransformParams color = xr_composition_get_color_transform();
    const bool emulate_comp = g_emulate_composition_layers.load(std::memory_order_relaxed);
    const auto cs_mode =
        static_cast<ColorSpaceMode>(g_color_space_mode.load(std::memory_order_relaxed));
    const bool color_ext_active = (cs_mode != ColorSpaceMode::REC709);
    const bool pipeline_active =
        (mode != UpscalerMode::OFF) || !color.is_identity || emulate_comp || color_ext_active;

    SessionState session_state{};
    ViewDimsState dims{};
    bool has_session = false;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_sessions.find(session);
        if (it != g_sessions.end()) {
            session_state = it->second;
            has_session = true;
        }
        dims = g_view_dims;
    }

    const bool backend_usable = has_session &&
                                session_state.backend != GraphicsBackend::NONE &&
                                session_state.backend_ready &&
                                !session_state.circuit_breaker_tripped;

    bool eligible = false;
    uint32_t native_w = createInfo->width;
    uint32_t native_h = createInfo->height;

    if (pipeline_active && backend_usable) {
        const bool is_color =
            (createInfo->usageFlags & XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT) != 0;
        const bool is_depth =
            (createInfo->usageFlags & XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0;
        const bool is_static =
            (createInfo->createFlags & XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT) != 0;
        const bool is_protected =
            (createInfo->createFlags & XR_SWAPCHAIN_CREATE_PROTECTED_CONTENT_BIT) != 0;
        const bool valid_shape =
            (createInfo->sampleCount <= 1) &&
            (createInfo->faceCount == 1) &&
            (createInfo->arraySize == 1 || createInfo->arraySize == 2) &&
            (createInfo->width >= 256 && createInfo->height >= 256);

        if (is_color && !is_depth && !is_static && !is_protected && valid_shape) {
            if (dims.valid) {
                const bool matches_single_eye =
                    dim_near(createInfo->width, dims.scaled_w, 32u) &&
                    dim_near(createInfo->height, dims.scaled_h, 32u);
                const bool matches_side_by_side =
                    (createInfo->arraySize == 1) &&
                    dim_near(createInfo->width, dims.scaled_w * 2u, 64u) &&
                    dim_near(createInfo->height, dims.scaled_h, 32u);

                if (matches_single_eye) {
                    eligible = true;
                    native_w = dims.native_w;
                    native_h = dims.native_h;
                } else if (matches_side_by_side) {
                    eligible = true;
                    native_w = dims.native_w * 2u;
                    native_h = dims.native_h;
                }
            } else if (!color.is_identity || emulate_comp || color_ext_active) {
                // View dimensions not queried yet; allow 1:1 pairing for color/flip_y.
                eligible = true;
                native_w = createInfo->width;
                native_h = createInfo->height;
            }
        }
    }

    if (!eligible) {
        return orig_create(session, createInfo, swapchain);
    }

    // Add SAMPLED_BIT to the app swapchain so our upscaler/color-blit shader can sample it.
    XrSwapchainCreateInfo app_ci = *createInfo;
    app_ci.usageFlags |= XR_SWAPCHAIN_USAGE_SAMPLED_BIT;

    XrResult res = orig_create(session, &app_ci, swapchain);
    if (res != XR_SUCCESS) {
        PQB_INFO(kLogTag,
                 "App swapchain creation with SAMPLED_BIT failed (res=%d); falling back unmodified",
                 res);
        return orig_create(session, createInfo, swapchain);
    }

    // Create paired native-resolution output swapchain with foveation stripped.
    FoveationStripStorage fov_strip_storage;
    XrSwapchainCreateInfo native_ci = *createInfo;
    native_ci.next = strip_foveation_from_next_chain(createInfo->next, fov_strip_storage);
    native_ci.width = native_w;
    native_ci.height = native_h;
    native_ci.sampleCount = 1;
    native_ci.mipCount = 1;
    native_ci.usageFlags |= XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;

    XrSwapchain native_sc = XR_NULL_HANDLE;
    XrResult native_res = orig_create(session, &native_ci, &native_sc);
    if (native_res != XR_SUCCESS || native_sc == XR_NULL_HANDLE) {
        PQB_ERROR(kLogTag, "Failed to create paired native swapchain %ux%u (res=%d); leaving unpaired",
                  native_w, native_h, native_res);
        return XR_SUCCESS;
    }

    std::vector<uint64_t> native_images;
    if (!enumerate_native_swapchain_images(native_sc, session_state.backend, native_images)) {
        auto orig_destroy = g_orig_destroy_swapchain.load(std::memory_order_acquire);
        if (orig_destroy != nullptr) {
            orig_destroy(native_sc);
        }
        return XR_SUCCESS;
    }

    SwapchainPair pair{};
    pair.session = session;
    pair.app_swapchain = *swapchain;
    pair.native_swapchain = native_sc;
    pair.backend = session_state.backend;
    pair.format = createInfo->format;
    pair.app_width = createInfo->width;
    pair.app_height = createInfo->height;
    pair.native_width = native_w;
    pair.native_height = native_h;
    pair.array_size = createInfo->arraySize;
    pair.native_images = std::move(native_images);

    const size_t native_image_count = pair.native_images.size();
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_swapchains[*swapchain] = std::move(pair);
    }

    PQB_HOOK(kLogTag,
             "Paired eye swapchain 0x%llx (%ux%u, array=%u) -> native 0x%llx (%ux%u, images=%zu)",
             static_cast<unsigned long long>(*swapchain), createInfo->width, createInfo->height,
             createInfo->arraySize, static_cast<unsigned long long>(native_sc),
             native_w, native_h, native_image_count);

    return XR_SUCCESS;
}

XrResult hook_xrDestroySwapchain(XrSwapchain swapchain) {
    auto orig_destroy = g_orig_destroy_swapchain.load(std::memory_order_acquire);
    if (orig_destroy == nullptr) {
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    }

    XrSession session = XR_NULL_HANDLE;
    GraphicsBackend backend = GraphicsBackend::NONE;
    XrSwapchain native_sc = XR_NULL_HANDLE;
    std::vector<uint64_t> images_to_evict;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_swapchains.find(swapchain);
        if (it != g_swapchains.end()) {
            session = it->second.session;
            backend = it->second.backend;
            native_sc = it->second.native_swapchain;
            images_to_evict.reserve(it->second.app_images.size() + it->second.native_images.size());
            images_to_evict.insert(images_to_evict.end(),
                                   it->second.app_images.begin(), it->second.app_images.end());
            images_to_evict.insert(images_to_evict.end(),
                                   it->second.native_images.begin(), it->second.native_images.end());
            g_swapchains.erase(it);
        }
    }

    if (!images_to_evict.empty() && session != XR_NULL_HANDLE) {
        const uint32_t evict_count = static_cast<uint32_t>(images_to_evict.size());
        if (backend == GraphicsBackend::VULKAN) {
            vk_upscaler_evict_images(session, images_to_evict.data(), evict_count);
        } else if (backend == GraphicsBackend::OPENGLES) {
            gles_upscaler_evict_images(session, images_to_evict.data(), evict_count);
        }
    }

    if (native_sc != XR_NULL_HANDLE) {
        orig_destroy(native_sc);
    }

    return orig_destroy(swapchain);
}

XrResult hook_xrEnumerateSwapchainImages(XrSwapchain swapchain,
                                         uint32_t imageCapacityInput,
                                         uint32_t* imageCountOutput,
                                         XrSwapchainImageBaseHeader* images) {
    auto orig_enum = g_orig_enum_images.load(std::memory_order_acquire);
    if (orig_enum == nullptr) {
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    }

    XrResult res = orig_enum(swapchain, imageCapacityInput, imageCountOutput, images);
    if (res != XR_SUCCESS || images == nullptr || imageCapacityInput == 0) {
        return res;
    }

    const uint32_t count = (imageCountOutput != nullptr)
                               ? std::min(imageCapacityInput, *imageCountOutput)
                               : imageCapacityInput;
    if (count == 0) {
        return res;
    }

    std::lock_guard<std::mutex> lock(g_state_mutex);
    auto it = g_swapchains.find(swapchain);
    if (it == g_swapchains.end()) {
        return res;
    }

    SwapchainPair& pair = it->second;
    pair.app_images.clear();
    pair.app_images.reserve(count);

    if (images->type == XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR) {
        const auto* vk_imgs = reinterpret_cast<const XrSwapchainImageVulkanKHR*>(images);
        for (uint32_t i = 0; i < count; ++i) {
            pair.app_images.push_back(vk_imgs[i].image);
        }
    } else if (images->type == XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR) {
        const auto* gl_imgs = reinterpret_cast<const XrSwapchainImageOpenGLESKHR*>(images);
        for (uint32_t i = 0; i < count; ++i) {
            pair.app_images.push_back(static_cast<uint64_t>(gl_imgs[i].image));
        }
    }

    return res;
}

XrResult hook_xrAcquireSwapchainImage(XrSwapchain swapchain,
                                      const XrSwapchainImageAcquireInfo* acquireInfo,
                                      uint32_t* index) {
    auto orig_acquire = g_orig_acquire_image.load(std::memory_order_acquire);
    if (orig_acquire == nullptr) {
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    }

    XrResult res = orig_acquire(swapchain, acquireInfo, index);
    if (res == XR_SUCCESS && index != nullptr) {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_swapchains.find(swapchain);
        if (it != g_swapchains.end()) {
            it->second.acquired_queue.push_back(*index);
        }
    }
    return res;
}

XrResult hook_xrWaitSwapchainImage(XrSwapchain swapchain,
                                   const XrSwapchainImageWaitInfo* waitInfo) {
    auto orig_wait = g_orig_wait_image.load(std::memory_order_acquire);
    if (orig_wait == nullptr) {
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    }
    return orig_wait(swapchain, waitInfo);
}

XrResult hook_xrReleaseSwapchainImage(XrSwapchain swapchain,
                                      const XrSwapchainImageReleaseInfo* releaseInfo) {
    auto orig_release = g_orig_release_image.load(std::memory_order_acquire);
    if (orig_release == nullptr) {
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    }

    XrResult res = orig_release(swapchain, releaseInfo);
    if (res == XR_SUCCESS) {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_swapchains.find(swapchain);
        if (it != g_swapchains.end()) {
            SwapchainPair& pair = it->second;
            if (!pair.acquired_queue.empty()) {
                pair.last_released_index = pair.acquired_queue.front();
                pair.acquired_queue.pop_front();
                pair.has_released_image = true;
            }
        }
    }
    return res;
}

}  // namespace

// ============================================================================
// Public API
// ============================================================================

void xr_upscaler_apply_config(const PackageConfig& cfg) {
    const float clamped_scale = std::clamp(cfg.resolution_scale, 0.25f, 1.50f);
    const float clamped_sharpness = std::clamp(cfg.upscaler_sharpness, 0.0f, 1.0f);

    g_upscaler_mode.store(static_cast<int32_t>(cfg.upscaler_mode), std::memory_order_relaxed);
    g_resolution_scale.store(clamped_scale, std::memory_order_relaxed);
    g_sharpness.store(clamped_sharpness, std::memory_order_relaxed);
    g_emulate_composition_layers.store(cfg.emulate_composition_layers, std::memory_order_relaxed);
    g_color_space_mode.store(static_cast<int32_t>(cfg.color_space_mode),
                             std::memory_order_relaxed);

    PQB_INFO(kLogTag, "Applied upscaler config: mode=%d scale=%.2f sharpness=%.2f",
             static_cast<int>(cfg.upscaler_mode), clamped_scale, clamped_sharpness);
}

void xr_upscaler_update_runtime_sharpness(float sharpness) {
    const float clamped = std::clamp(sharpness, 0.0f, 1.0f);
    g_sharpness.store(clamped, std::memory_order_relaxed);
}

void xr_upscaler_on_instance_created(XrInstance instance, PFN_xrGetInstanceProcAddr gipa) {
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_instance = instance;
        g_gipa = gipa;
        g_view_dims = ViewDimsState{};
    }

    if (instance != XR_NULL_HANDLE && gipa != nullptr) {
        if (auto fn = resolve_proc<PFN_xrEnumerateViewConfigurationViews>(
                instance, gipa, "xrEnumerateViewConfigurationViews")) {
            g_orig_enum_views.store(fn, std::memory_order_release);
        }
        if (auto fn = resolve_proc<PFN_xrGetRecommendedLayerResolutionMETA>(
                instance, gipa, "xrGetRecommendedLayerResolutionMETA")) {
            g_orig_get_rec_res.store(fn, std::memory_order_release);
        }
        if (auto fn = resolve_proc<PFN_xrCreateSwapchain>(
                instance, gipa, "xrCreateSwapchain")) {
            g_orig_create_swapchain.store(fn, std::memory_order_release);
        }
        if (auto fn = resolve_proc<PFN_xrDestroySwapchain>(
                instance, gipa, "xrDestroySwapchain")) {
            g_orig_destroy_swapchain.store(fn, std::memory_order_release);
        }
        if (auto fn = resolve_proc<PFN_xrEnumerateSwapchainImages>(
                instance, gipa, "xrEnumerateSwapchainImages")) {
            g_orig_enum_images.store(fn, std::memory_order_release);
        }
        if (auto fn = resolve_proc<PFN_xrAcquireSwapchainImage>(
                instance, gipa, "xrAcquireSwapchainImage")) {
            g_orig_acquire_image.store(fn, std::memory_order_release);
        }
        if (auto fn = resolve_proc<PFN_xrWaitSwapchainImage>(
                instance, gipa, "xrWaitSwapchainImage")) {
            g_orig_wait_image.store(fn, std::memory_order_release);
        }
        if (auto fn = resolve_proc<PFN_xrReleaseSwapchainImage>(
                instance, gipa, "xrReleaseSwapchainImage")) {
            g_orig_release_image.store(fn, std::memory_order_release);
        }
    }
}

void xr_upscaler_on_instance_destroyed() {
    std::vector<SessionState> sessions_to_destroy;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        sessions_to_destroy.reserve(g_sessions.size());
        for (const auto& kv : g_sessions) {
            sessions_to_destroy.push_back(kv.second);
        }
        g_sessions.clear();
        g_swapchains.clear();
        g_view_dims = ViewDimsState{};
        g_instance = XR_NULL_HANDLE;
        g_gipa = nullptr;
    }

    g_orig_enum_views.store(nullptr, std::memory_order_release);
    g_orig_get_rec_res.store(nullptr, std::memory_order_release);
    g_orig_create_swapchain.store(nullptr, std::memory_order_release);
    g_orig_destroy_swapchain.store(nullptr, std::memory_order_release);
    g_orig_enum_images.store(nullptr, std::memory_order_release);
    g_orig_acquire_image.store(nullptr, std::memory_order_release);
    g_orig_wait_image.store(nullptr, std::memory_order_release);
    g_orig_release_image.store(nullptr, std::memory_order_release);

    for (const auto& s : sessions_to_destroy) {
        if (s.backend == GraphicsBackend::VULKAN) {
            vk_upscaler_destroy(s.session);
        } else if (s.backend == GraphicsBackend::OPENGLES) {
            gles_upscaler_destroy(s.session);
        }
    }
}

void xr_upscaler_on_session_created(XrSession session, const void* session_create_info) {
    if (session == XR_NULL_HANDLE || session_create_info == nullptr) {
        return;
    }

    GraphicsBackend detected_backend = GraphicsBackend::NONE;
    const XrGraphicsBindingVulkanKHR* vk_binding = nullptr;
    const XrGraphicsBindingOpenGLESAndroidKHR* gles_binding = nullptr;

    const auto* node = static_cast<const XrBaseInStructure*>(session_create_info)->next;
    uint32_t depth = 0;
    while (node != nullptr && depth < kMaxStructChainDepth) {
        if (node->type == XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR) {
            detected_backend = GraphicsBackend::VULKAN;
            vk_binding = reinterpret_cast<const XrGraphicsBindingVulkanKHR*>(node);
            break;
        }
        if (node->type == XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR) {
            detected_backend = GraphicsBackend::OPENGLES;
            gles_binding = reinterpret_cast<const XrGraphicsBindingOpenGLESAndroidKHR*>(node);
            break;
        }
        node = node->next;
        ++depth;
    }

    bool ready = false;
    if (detected_backend == GraphicsBackend::VULKAN && vk_binding != nullptr) {
        ready = vk_upscaler_init(session, vk_binding);
        PQB_INFO(kLogTag, "Initialized Vulkan upscaler backend for session 0x%llx (ready=%d)",
                 static_cast<unsigned long long>(session), ready ? 1 : 0);
    } else if (detected_backend == GraphicsBackend::OPENGLES && gles_binding != nullptr) {
        ready = gles_upscaler_init(session, gles_binding);
        PQB_INFO(kLogTag, "Initialized OpenGL ES upscaler backend for session 0x%llx (ready=%d)",
                 static_cast<unsigned long long>(session), ready ? 1 : 0);
    } else {
        PQB_INFO(kLogTag, "No Vulkan/GLES graphics binding found for session 0x%llx",
                 static_cast<unsigned long long>(session));
    }

    SessionState state{};
    state.session = session;
    state.backend = detected_backend;
    state.backend_ready = ready;
    state.circuit_breaker_tripped = false;

    std::lock_guard<std::mutex> lock(g_state_mutex);
    g_sessions[session] = state;
}

void xr_upscaler_on_session_destroyed(XrSession session) {
    if (session == XR_NULL_HANDLE) {
        return;
    }

    GraphicsBackend backend = GraphicsBackend::NONE;
    std::vector<XrSwapchain> native_swapchains;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto sit = g_sessions.find(session);
        if (sit != g_sessions.end()) {
            backend = sit->second.backend;
            g_sessions.erase(sit);
        }
        for (auto it = g_swapchains.begin(); it != g_swapchains.end();) {
            if (it->second.session == session) {
                if (it->second.native_swapchain != XR_NULL_HANDLE) {
                    native_swapchains.push_back(it->second.native_swapchain);
                }
                it = g_swapchains.erase(it);
            } else {
                ++it;
            }
        }
    }

    auto orig_destroy = g_orig_destroy_swapchain.load(std::memory_order_acquire);
    if (orig_destroy != nullptr) {
        for (XrSwapchain sc : native_swapchains) {
            orig_destroy(sc);
        }
    }

    if (backend == GraphicsBackend::VULKAN) {
        vk_upscaler_destroy(session);
    } else if (backend == GraphicsBackend::OPENGLES) {
        gles_upscaler_destroy(session);
    }
}

void* xr_upscaler_get_proc_addr(const char* name, void* orig_fn) {
    if (name == nullptr) {
        return nullptr;
    }

    const auto mode = static_cast<UpscalerMode>(g_upscaler_mode.load(std::memory_order_relaxed));
    const bool emulate_comp = g_emulate_composition_layers.load(std::memory_order_relaxed);
    const auto cs_mode =
        static_cast<ColorSpaceMode>(g_color_space_mode.load(std::memory_order_relaxed));
    const bool any_feature_enabled =
        (mode != UpscalerMode::OFF) || emulate_comp || (cs_mode != ColorSpaceMode::REC709);

    if (std::strcmp(name, "xrEnumerateViewConfigurationViews") == 0) {
        if (orig_fn != nullptr) {
            g_orig_enum_views.store(
                reinterpret_cast<PFN_xrEnumerateViewConfigurationViews>(orig_fn),
                std::memory_order_release);
        }
        return (any_feature_enabled && g_orig_enum_views.load(std::memory_order_acquire) != nullptr)
                   ? reinterpret_cast<void*>(&hook_xrEnumerateViewConfigurationViews)
                   : nullptr;
    }

    if (std::strcmp(name, "xrGetRecommendedLayerResolutionMETA") == 0) {
        if (orig_fn != nullptr) {
            g_orig_get_rec_res.store(
                reinterpret_cast<PFN_xrGetRecommendedLayerResolutionMETA>(orig_fn),
                std::memory_order_release);
        }
        if (mode == UpscalerMode::OFF &&
            g_orig_get_rec_res.load(std::memory_order_acquire) == nullptr) {
            return nullptr;
        }
        return (mode != UpscalerMode::OFF ||
                g_orig_get_rec_res.load(std::memory_order_acquire) != nullptr)
                   ? reinterpret_cast<void*>(&hook_xrGetRecommendedLayerResolutionMETA)
                   : nullptr;
    }

    if (std::strcmp(name, "xrCreateSwapchain") == 0) {
        if (orig_fn != nullptr) {
            g_orig_create_swapchain.store(
                reinterpret_cast<PFN_xrCreateSwapchain>(orig_fn),
                std::memory_order_release);
        }
        return (any_feature_enabled &&
                g_orig_create_swapchain.load(std::memory_order_acquire) != nullptr)
                   ? reinterpret_cast<void*>(&hook_xrCreateSwapchain)
                   : nullptr;
    }

    if (std::strcmp(name, "xrDestroySwapchain") == 0) {
        if (orig_fn != nullptr) {
            g_orig_destroy_swapchain.store(
                reinterpret_cast<PFN_xrDestroySwapchain>(orig_fn),
                std::memory_order_release);
        }
        return (any_feature_enabled &&
                g_orig_destroy_swapchain.load(std::memory_order_acquire) != nullptr)
                   ? reinterpret_cast<void*>(&hook_xrDestroySwapchain)
                   : nullptr;
    }

    if (std::strcmp(name, "xrEnumerateSwapchainImages") == 0) {
        if (orig_fn != nullptr) {
            g_orig_enum_images.store(
                reinterpret_cast<PFN_xrEnumerateSwapchainImages>(orig_fn),
                std::memory_order_release);
        }
        return (any_feature_enabled &&
                g_orig_enum_images.load(std::memory_order_acquire) != nullptr)
                   ? reinterpret_cast<void*>(&hook_xrEnumerateSwapchainImages)
                   : nullptr;
    }

    if (std::strcmp(name, "xrAcquireSwapchainImage") == 0) {
        if (orig_fn != nullptr) {
            g_orig_acquire_image.store(
                reinterpret_cast<PFN_xrAcquireSwapchainImage>(orig_fn),
                std::memory_order_release);
        }
        return (any_feature_enabled &&
                g_orig_acquire_image.load(std::memory_order_acquire) != nullptr)
                   ? reinterpret_cast<void*>(&hook_xrAcquireSwapchainImage)
                   : nullptr;
    }

    if (std::strcmp(name, "xrWaitSwapchainImage") == 0) {
        if (orig_fn != nullptr) {
            g_orig_wait_image.store(
                reinterpret_cast<PFN_xrWaitSwapchainImage>(orig_fn),
                std::memory_order_release);
        }
        return (any_feature_enabled &&
                g_orig_wait_image.load(std::memory_order_acquire) != nullptr)
                   ? reinterpret_cast<void*>(&hook_xrWaitSwapchainImage)
                   : nullptr;
    }

    if (std::strcmp(name, "xrReleaseSwapchainImage") == 0) {
        if (orig_fn != nullptr) {
            g_orig_release_image.store(
                reinterpret_cast<PFN_xrReleaseSwapchainImage>(orig_fn),
                std::memory_order_release);
        }
        return (any_feature_enabled &&
                g_orig_release_image.load(std::memory_order_acquire) != nullptr)
                   ? reinterpret_cast<void*>(&hook_xrReleaseSwapchainImage)
                   : nullptr;
    }

    return nullptr;
}

bool xr_upscaler_process_end_frame(XrSession session,
                                   const XrCompositionLayerBaseHeader* const* in_layers,
                                   uint32_t in_count,
                                   bool flip_y,
                                   float sharpening_boost,
                                   UpscaledFrameStorage& out_storage) {
    if (in_layers == nullptr || in_count == 0) {
        return false;
    }

    // Zero-overhead fast path when upscaling, color conversion, and Y-flip are all inactive.
    const auto mode = static_cast<UpscalerMode>(g_upscaler_mode.load(std::memory_order_relaxed));
    const ColorTransformParams color = xr_composition_get_color_transform();
    if (mode == UpscalerMode::OFF && color.is_identity && !flip_y) {
        return false;
    }

    auto fn_acquire = g_orig_acquire_image.load(std::memory_order_acquire);
    auto fn_wait = g_orig_wait_image.load(std::memory_order_acquire);
    auto fn_release = g_orig_release_image.load(std::memory_order_acquire);
    if (fn_acquire == nullptr || fn_wait == nullptr || fn_release == nullptr) {
        return false;
    }

    UpscalerFrameScratch& scratch = t_frame_scratch;
    scratch.frame_pair_count = 0;
    scratch.acquired_list.clear();
    scratch.pass_params.clear();

    GraphicsBackend backend = GraphicsBackend::NONE;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto sit = g_sessions.find(session);
        if (sit == g_sessions.end() ||
            sit->second.circuit_breaker_tripped ||
            !sit->second.backend_ready ||
            sit->second.backend == GraphicsBackend::NONE) {
            return false;
        }
        backend = sit->second.backend;

        for (uint32_t i = 0; i < in_count; ++i) {
            const XrCompositionLayerBaseHeader* hdr = in_layers[i];
            if (hdr == nullptr || hdr->type != XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
                continue;
            }
            const auto* proj = reinterpret_cast<const XrCompositionLayerProjection*>(hdr);
            if (proj->views == nullptr || proj->viewCount == 0) {
                continue;
            }
            for (uint32_t v = 0; v < proj->viewCount; ++v) {
                const XrSwapchain app_sc = proj->views[v].subImage.swapchain;
                if (app_sc == XR_NULL_HANDLE || scratch.find_pair(app_sc) != nullptr) {
                    continue;
                }
                auto pit = g_swapchains.find(app_sc);
                if (pit == g_swapchains.end()) {
                    continue;
                }
                const SwapchainPair& pair = pit->second;
                if (pair.session != session ||
                    pair.native_swapchain == XR_NULL_HANDLE ||
                    !pair.has_released_image ||
                    pair.last_released_index >= pair.app_images.size() ||
                    pair.native_images.empty()) {
                    continue;
                }
                if (scratch.frame_pair_count >= scratch.frame_pairs.size()) {
                    scratch.frame_pairs.emplace_back();
                }
                FrameSwapchainSnapshot& snap = scratch.frame_pairs[scratch.frame_pair_count++];
                snap.app_swapchain = pair.app_swapchain;
                snap.native_swapchain = pair.native_swapchain;
                snap.src_image = pair.app_images[pair.last_released_index];
                snap.format = pair.format;
                snap.app_width = pair.app_width;
                snap.app_height = pair.app_height;
                snap.native_width = pair.native_width;
                snap.native_height = pair.native_height;
                snap.array_size = pair.array_size;
                snap.native_images.assign(pair.native_images.begin(), pair.native_images.end());
            }
        }
    }

    if (scratch.frame_pair_count == 0) {
        return false;
    }

    const bool backend_ready = (backend == GraphicsBackend::VULKAN)
                                   ? vk_upscaler_is_ready(session)
                                   : gles_upscaler_is_ready(session);
    if (!backend_ready) {
        return false;
    }

    // Acquire and wait each unique paired native output swapchain at most once per frame
    // (critical for Multiview arraySize == 2 where left and right views share one XrSwapchain).
    XrSwapchainImageAcquireInfo acq_info{};
    acq_info.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO;
    acq_info.next = nullptr;

    XrSwapchainImageWaitInfo wait_info{};
    wait_info.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
    wait_info.next = nullptr;
    wait_info.timeout = kNativeWaitTimeoutNs;

    for (size_t idx = 0; idx < scratch.frame_pair_count; ++idx) {
        const FrameSwapchainSnapshot& snap = scratch.frame_pairs[idx];
        if (scratch.find_acquired(snap.native_swapchain) != nullptr) {
            continue;
        }

        uint32_t dst_index = 0;
        XrResult acq_res = fn_acquire(snap.native_swapchain, &acq_info, &dst_index);
        if (acq_res != XR_SUCCESS || dst_index >= snap.native_images.size()) {
            PQB_ERROR(kLogTag, "Failed to acquire native swapchain 0x%llx (res=%d, idx=%u)",
                      static_cast<unsigned long long>(snap.native_swapchain), acq_res, dst_index);
            release_all_acquired(scratch.acquired_list, fn_release);
            return false;
        }

        AcquiredNativeSwapchain acq{};
        acq.native_swapchain = snap.native_swapchain;
        acq.image_index = dst_index;
        acq.dst_image = snap.native_images[dst_index];
        scratch.acquired_list.push_back(acq);

        XrResult wait_res = fn_wait(snap.native_swapchain, &wait_info);
        if (wait_res != XR_SUCCESS) {
            PQB_ERROR(kLogTag, "Failed to wait on native swapchain 0x%llx (res=%d)",
                      static_cast<unsigned long long>(snap.native_swapchain), wait_res);
            release_all_acquired(scratch.acquired_list, fn_release);
            return false;
        }
    }

    // Prepare output storage with reserved capacity so pushed element pointers never invalidate.
    out_storage.layers.clear();
    out_storage.proj_copies.clear();
    out_storage.view_copies.clear();
    out_storage.layers.reserve(in_count);
    out_storage.proj_copies.reserve(in_count);
    out_storage.view_copies.reserve(in_count);

    const float effective_sharpness =
        std::clamp(g_sharpness.load(std::memory_order_relaxed) + sharpening_boost, 0.0f, 1.0f);

    bool build_failed = false;

    for (uint32_t i = 0; i < in_count && !build_failed; ++i) {
        const XrCompositionLayerBaseHeader* hdr = in_layers[i];
        if (hdr == nullptr || hdr->type != XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
            out_storage.layers.push_back(hdr);
            continue;
        }

        const auto* proj = reinterpret_cast<const XrCompositionLayerProjection*>(hdr);
        if (proj->views == nullptr || proj->viewCount == 0) {
            out_storage.layers.push_back(hdr);
            continue;
        }

        bool layer_has_paired_view = false;
        for (uint32_t v = 0; v < proj->viewCount; ++v) {
            if (scratch.find_pair(proj->views[v].subImage.swapchain) != nullptr) {
                layer_has_paired_view = true;
                break;
            }
        }
        if (!layer_has_paired_view) {
            out_storage.layers.push_back(hdr);
            continue;
        }

        out_storage.view_copies.emplace_back(proj->views, proj->views + proj->viewCount);
        auto& views_copy = out_storage.view_copies.back();

        for (uint32_t v = 0; v < proj->viewCount; ++v) {
            XrCompositionLayerProjectionView& view = views_copy[v];
            const FrameSwapchainSnapshot* snap_ptr = scratch.find_pair(view.subImage.swapchain);
            if (snap_ptr == nullptr) {
                continue;
            }

            const FrameSwapchainSnapshot& snap = *snap_ptr;
            const XrRect2Di& src_rect = view.subImage.imageRect;
            if (src_rect.extent.width <= 0 || src_rect.extent.height <= 0 ||
                snap.app_width == 0 || snap.app_height == 0 ||
                snap.native_width == 0 || snap.native_height == 0) {
                continue;
            }

            const AcquiredNativeSwapchain* acq = scratch.find_acquired(snap.native_swapchain);
            if (acq == nullptr) {
                build_failed = true;
                break;
            }

            const double sx =
                static_cast<double>(snap.native_width) / static_cast<double>(snap.app_width);
            const double sy =
                static_cast<double>(snap.native_height) / static_cast<double>(snap.app_height);

            int32_t dst_x = static_cast<int32_t>(std::lround(src_rect.offset.x * sx));
            int32_t dst_y = static_cast<int32_t>(std::lround(src_rect.offset.y * sy));
            int32_t dst_w = static_cast<int32_t>(std::lround(src_rect.extent.width * sx));
            int32_t dst_h = static_cast<int32_t>(std::lround(src_rect.extent.height * sy));

            const int32_t max_w = static_cast<int32_t>(snap.native_width);
            const int32_t max_h = static_cast<int32_t>(snap.native_height);
            dst_x = std::clamp(dst_x, 0, std::max(0, max_w - 1));
            dst_y = std::clamp(dst_y, 0, std::max(0, max_h - 1));
            dst_w = std::clamp(dst_w, 1, max_w - dst_x);
            dst_h = std::clamp(dst_h, 1, max_h - dst_y);

            UpscalerPassParams params{};
            params.src_image = snap.src_image;
            params.dst_image = acq->dst_image;
            params.format = snap.format;
            params.src_width = snap.app_width;
            params.src_height = snap.app_height;
            params.dst_width = snap.native_width;
            params.dst_height = snap.native_height;
            params.src_rect_x = src_rect.offset.x;
            params.src_rect_y = src_rect.offset.y;
            params.src_rect_w = src_rect.extent.width;
            params.src_rect_h = src_rect.extent.height;
            params.dst_rect_x = dst_x;
            params.dst_rect_y = dst_y;
            params.dst_rect_w = dst_w;
            params.dst_rect_h = dst_h;
            params.array_size = snap.array_size;
            params.array_index = view.subImage.imageArrayIndex;
            params.mode = mode;
            params.sharpness = effective_sharpness;
            std::memcpy(params.color_row0, color.row0, sizeof(params.color_row0));
            std::memcpy(params.color_row1, color.row1, sizeof(params.color_row1));
            std::memcpy(params.color_row2, color.row2, sizeof(params.color_row2));
            params.gamma = color.gamma;
            params.contrast = color.contrast;
            params.flip_y = flip_y;
            scratch.pass_params.push_back(params);

            view.subImage.swapchain = snap.native_swapchain;
            view.subImage.imageRect.offset.x = dst_x;
            view.subImage.imageRect.offset.y = dst_y;
            view.subImage.imageRect.extent.width = dst_w;
            view.subImage.imageRect.extent.height = dst_h;
        }

        if (build_failed) {
            break;
        }

        XrCompositionLayerProjection proj_copy = *proj;
        proj_copy.views = views_copy.data();
        out_storage.proj_copies.push_back(proj_copy);
        out_storage.layers.push_back(
            reinterpret_cast<const XrCompositionLayerBaseHeader*>(&out_storage.proj_copies.back()));
    }

    bool gpu_ok = !build_failed;
    if (gpu_ok && !scratch.pass_params.empty()) {
        if (backend == GraphicsBackend::VULKAN) {
            gpu_ok = vk_upscaler_run_passes(
                session, scratch.pass_params.data(),
                static_cast<uint32_t>(scratch.pass_params.size()));
        } else {
            for (const UpscalerPassParams& p : scratch.pass_params) {
                if (!gles_upscaler_run_pass(session, p)) {
                    gpu_ok = false;
                    break;
                }
            }
        }
        if (!gpu_ok) {
            PQB_ERROR(kLogTag, "GPU upscaler pass batch failed for session 0x%llx",
                      static_cast<unsigned long long>(session));
        }
    }

    // Always release every acquired native swapchain exactly once.
    release_all_acquired(scratch.acquired_list, fn_release);

    if (!gpu_ok) {
        out_storage.layers.clear();
        out_storage.proj_copies.clear();
        out_storage.view_copies.clear();
        return false;
    }

    return true;
}

void xr_upscaler_trip_circuit_breaker(XrSession session, XrResult err) {
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_sessions.find(session);
        if (it != g_sessions.end()) {
            it->second.circuit_breaker_tripped = true;
        }
    }
    PQB_ERROR(kLogTag,
              "Circuit breaker tripped for session 0x%llx after xrEndFrame err=%d; "
              "upscaler disabled for remainder of session",
              static_cast<unsigned long long>(session), err);
}

}  // namespace pqb
