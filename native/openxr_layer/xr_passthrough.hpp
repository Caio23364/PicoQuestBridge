#pragma once

#include "config.hpp"
#include "openxr_defs.hpp"

#include <cstdint>

namespace pqb {

using PFN_xrGetInstanceProcAddr = XrResult (*)(XrInstance, const char*, PFN_xrVoidFunction*);

// Updates passthrough configuration (AUTO / FORCE_ON / DISABLED).
void xr_passthrough_apply_config(const PackageConfig& cfg);

// Initializes passthrough state after xrCreateInstance succeeds and resolves
// native runtime function pointers for any natively supported extensions.
void xr_passthrough_on_instance_created(XrInstance instance,
                                        PFN_xrGetInstanceProcAddr gipa,
                                        bool native_passthrough_supported,
                                        bool native_keyboard_hands_supported,
                                        bool native_triangle_mesh_supported,
                                        bool native_preferences_supported);

// Resets all passthrough state and disables emulated see-through on instance destruction.
void xr_passthrough_on_instance_destroyed();

// Cleans up all synthetic passthrough objects owned by the destroyed session.
void xr_passthrough_on_session_destroyed(XrSession session);

// Populates XrSystemPassthroughPropertiesFB and XrSystemPassthroughProperties2FB
// in an xrGetSystemProperties pNext chain when not already filled by the native runtime.
void xr_passthrough_fill_system_properties(void* system_properties_next);

// Returns the hooked/emulated function pointer for supported passthrough and triangle mesh
// OpenXR entry points, or nullptr if the symbol is not handled by this module.
void* xr_passthrough_get_proc_addr(const char* name, void* orig_fn);

// Filters xrEndFrame composition layers. When passthrough is emulated, strips
// XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB layers without mutating caller pointers.
// When native passthrough is active, passes layers straight through unmodified.
// Returns true if one or more passthrough layers were stripped.
bool xr_passthrough_filter_end_frame_layers(const XrCompositionLayerBaseHeader* const* in_layers,
                                            uint32_t in_count,
                                            const XrCompositionLayerBaseHeader** out_layers,
                                            uint32_t max_out,
                                            uint32_t* out_count,
                                            bool* out_has_emulated_underlay);

}  // namespace pqb
