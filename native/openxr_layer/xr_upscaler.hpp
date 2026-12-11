#pragma once

#include "config.hpp"
#include "openxr_defs.hpp"

#include <cstdint>
#include <vector>

namespace pqb {

using PFN_xrGetInstanceProcAddr = XrResult (*)(XrInstance, const char*, PFN_xrVoidFunction*);

struct UpscaledFrameStorage {
    std::vector<const XrCompositionLayerBaseHeader*> layers;
    std::vector<XrCompositionLayerProjection> proj_copies;
    std::vector<std::vector<XrCompositionLayerProjectionView>> view_copies;
};

// Updates upscaler configuration (upscaler_mode, resolution_scale, upscaler_sharpness).
void xr_upscaler_apply_config(const PackageConfig& cfg);

// Updates sharpness dynamically at runtime (for hot-reload without restarting session).
void xr_upscaler_update_runtime_sharpness(float sharpness);

// Stores OpenXR instance and xrGetInstanceProcAddr for resolving native runtime functions.
void xr_upscaler_on_instance_created(XrInstance instance, PFN_xrGetInstanceProcAddr gipa);

// Cleans up all upscaler state on instance destruction.
void xr_upscaler_on_instance_destroyed();

// Inspects the session_create_info next chain for Vulkan or OpenGL ES Android graphics
// bindings and initializes the matching GPU upscaler backend for the session.
void xr_upscaler_on_session_created(XrSession session, const void* session_create_info);

// Destroys paired output swapchains and GPU backend state owned by the session.
void xr_upscaler_on_session_destroyed(XrSession session);

// Returns the hooked function pointer for upscaler-managed OpenXR entry points
// (xrEnumerateViewConfigurationViews, xrGetRecommendedLayerResolutionMETA,
// xrCreateSwapchain, xrDestroySwapchain, xrEnumerateSwapchainImages,
// xrAcquireSwapchainImage, xrWaitSwapchainImage, xrReleaseSwapchainImage),
// or nullptr if the symbol is not handled by this module.
void* xr_upscaler_get_proc_addr(const char* name, void* orig_fn);

// Processes projection layers before xrEndFrame. When upscaling, color-space conversion,
// or vertical flip is active, runs GPU upscaling / color-blit passes into paired native
// output swapchains and writes rewritten layers into out_storage.
// Returns true if out_storage.layers should be submitted to orig_xrEndFrame, or false
// if the caller should pass the original layers through unmodified (zero overhead).
bool xr_upscaler_process_end_frame(XrSession session,
                                   const XrCompositionLayerBaseHeader* const* in_layers,
                                   uint32_t in_count,
                                   bool flip_y,
                                   float sharpening_boost,
                                   UpscaledFrameStorage& out_storage);

// Immediately disables the upscaler for the given session if orig_xrEndFrame fails
// after upscaling, ensuring VR rendering falls back cleanly without breaking.
void xr_upscaler_trip_circuit_breaker(XrSession session, XrResult err);

}  // namespace pqb
