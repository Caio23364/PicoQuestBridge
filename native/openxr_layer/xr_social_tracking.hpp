#pragma once

#include "config.hpp"
#include "openxr_defs.hpp"

#include <cstdint>

namespace pqb {

using PFN_xrGetInstanceProcAddr = XrResult (*)(XrInstance, const char*, PFN_xrVoidFunction*);

// Updates social tracking configuration (emulate_social_tracking).
void xr_social_tracking_apply_config(const PackageConfig& cfg);

// Initializes social tracking state after xrCreateInstance succeeds and resolves
// native runtime function pointers for any natively supported extensions.
void xr_social_tracking_on_instance_created(XrInstance instance,
                                            PFN_xrGetInstanceProcAddr gipa,
                                            bool native_body,
                                            bool native_face2,
                                            bool native_face1,
                                            bool native_eye,
                                            bool native_full_body = false,
                                            bool native_body_fidelity = false,
                                            bool native_body_calibration = false);

// Resets all social tracking state on instance destruction.
void xr_social_tracking_on_instance_destroyed();

// Cleans up all synthetic body, face, and eye tracker objects owned by the destroyed session.
void xr_social_tracking_on_session_destroyed(XrSession session);

// Records reference spaces used for baseSpace conversion in body and eye tracking.
void xr_social_tracking_set_spaces(XrSpace view_space,
                                   XrSpace stage_space,
                                   XrSpace local_space = XR_NULL_HANDLE);

// Returns true when social tracking emulation has active body or eye trackers needing pose updates.
bool xr_social_tracking_needs_poses();

// Feeds latest HMD and hand/controller poses into the procedural body and eye tracking solver.
void xr_social_tracking_update_poses(const XrPosef& head_pose,
                                     bool head_valid,
                                     const XrPosef& left_hand,
                                     bool left_valid,
                                     const XrPosef& right_hand,
                                     bool right_valid,
                                     XrSpace head_ref_space = XR_NULL_HANDLE);

// Populates XrSystemBodyTrackingPropertiesFB, XrSystemPropertiesBodyTrackingFullBodyMETA,
// XrSystemFaceTrackingProperties2FB, XrSystemFaceTrackingPropertiesFB, and
// XrSystemEyeTrackingPropertiesFB in an xrGetSystemProperties pNext chain when
// emulate_social_tracking is enabled and not already filled by the native runtime.
void xr_social_tracking_fill_system_properties(void* system_properties_next);

// Returns the hooked/emulated function pointer for supported body, face, and eye tracking
// OpenXR entry points, or nullptr if the symbol is not handled by this module.
void* xr_social_tracking_get_proc_addr(const char* name, void* orig_fn);

// Pure two-bone analytic IK solver using clamped law of cosines.
// Guaranteed finite and NaN-free for degenerate inputs (zero distance, over-extension,
// collinear or zero pole vector, and non-finite coordinates).
void xr_social_solve_two_bone_ik(const XrVector3f& shoulder,
                                 const XrVector3f& target_wrist,
                                 const XrVector3f& pole_dir,
                                 float upper_len,
                                 float lower_len,
                                 XrVector3f& out_elbow,
                                 XrVector3f& out_wrist);

}  // namespace pqb
