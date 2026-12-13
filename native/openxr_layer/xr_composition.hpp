#pragma once

#include "config.hpp"
#include "openxr_defs.hpp"

#include <cstdint>
#include <vector>

namespace pqb {

using PFN_xrGetInstanceProcAddr = XrResult (*)(XrInstance, const char*, PFN_xrVoidFunction*);

struct ColorTransformParams {
    float row0[3];
    float row1[3];
    float row2[3];
    float gamma;
    float contrast;
    bool is_identity;
};

struct CompositionSanitizeResult {
    bool flip_y = false;
    float sharpening_boost = 0.0f;
    bool stripped_any = false;
};

struct SanitizedFrameStorage {
    std::vector<const XrCompositionLayerBaseHeader*> layers;
    std::vector<XrCompositionLayerProjection> proj_copies;
    std::vector<std::vector<XrCompositionLayerProjectionView>> view_copies;
    std::vector<std::vector<uint8_t>> aux_next_nodes;
    size_t view_copies_used = 0;
    size_t aux_next_used = 0;
};

// Updates composition, color space, and space warp configuration.
void xr_composition_apply_config(const PackageConfig& cfg);

// Initializes composition state after xrCreateInstance succeeds and resolves
// native runtime entry points for natively supported extensions.
void xr_composition_on_instance_created(XrInstance instance,
                                        PFN_xrGetInstanceProcAddr gipa,
                                        bool native_color_space,
                                        bool native_alpha_blend,
                                        bool native_depth_test,
                                        bool native_image_layout,
                                        bool native_settings,
                                        bool native_space_warp);

// Resets instance-scoped composition state on xrDestroyInstance.
void xr_composition_on_instance_destroyed();

// Populates XrSystemColorSpacePropertiesFB and (when SpaceWarpMode::COMPAT_EMULATE
// is active) XrSystemSpaceWarpPropertiesFB in an xrGetSystemProperties pNext chain.
void xr_composition_fill_system_properties(void* system_properties_next,
                                           uint32_t eye_w,
                                           uint32_t eye_h);

// Computes the active 3x3 row-major gamut matrix and gamma/contrast parameters
// based on ColorSpaceMode and the most recent xrSetColorSpaceFB selection.
ColorTransformParams xr_composition_get_color_transform();

// Returns the hooked/emulated entry point for XR_FB_color_space functions, or
// nullptr if the requested symbol is not handled by this module.
void* xr_composition_get_proc_addr(const char* name, void* orig_fn);

// Sanitizes xrEndFrame composition layers without mutating caller-owned structs
// or next pointers. Strips unsupported emulated extension structs into storage,
// translates XR_FB_composition_layer_alpha_blend to core layer flags, and
// extracts vertical-flip and sharpening hints for the post-process pipeline.
CompositionSanitizeResult xr_composition_sanitize_end_frame_layers(
    const XrCompositionLayerBaseHeader* const* in_layers,
    uint32_t in_count,
    SanitizedFrameStorage& storage);

}  // namespace pqb
