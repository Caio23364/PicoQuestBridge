#pragma once

#include "config.hpp"
#include "openxr_defs.hpp"

#include <cstdint>

namespace pqb {

// ============================================================================
// Function Pointer Typedefs
// ============================================================================

using PFN_xrGetInstanceProcAddr = XrResult (*)(XrInstance, const char*, PFN_xrVoidFunction*);

// ============================================================================
// Additional Hand Tracking Constants & Structs
// (Complementing openxr_defs.hpp with exact Khronos xr.xml definitions)
// ============================================================================

// XR_EXT_hand_tracking canonical 26-joint enum values
constexpr XrHandJointEXT XR_HAND_JOINT_PALM_EXT = 0;
constexpr XrHandJointEXT XR_HAND_JOINT_WRIST_EXT = 1;
constexpr XrHandJointEXT XR_HAND_JOINT_THUMB_METACARPAL_EXT = 2;
constexpr XrHandJointEXT XR_HAND_JOINT_THUMB_PROXIMAL_EXT = 3;
constexpr XrHandJointEXT XR_HAND_JOINT_THUMB_DISTAL_EXT = 4;
constexpr XrHandJointEXT XR_HAND_JOINT_THUMB_TIP_EXT = 5;
constexpr XrHandJointEXT XR_HAND_JOINT_INDEX_METACARPAL_EXT = 6;
constexpr XrHandJointEXT XR_HAND_JOINT_INDEX_PROXIMAL_EXT = 7;
constexpr XrHandJointEXT XR_HAND_JOINT_INDEX_INTERMEDIATE_EXT = 8;
constexpr XrHandJointEXT XR_HAND_JOINT_INDEX_DISTAL_EXT = 9;
constexpr XrHandJointEXT XR_HAND_JOINT_INDEX_TIP_EXT = 10;
constexpr XrHandJointEXT XR_HAND_JOINT_MIDDLE_METACARPAL_EXT = 11;
constexpr XrHandJointEXT XR_HAND_JOINT_MIDDLE_PROXIMAL_EXT = 12;
constexpr XrHandJointEXT XR_HAND_JOINT_MIDDLE_INTERMEDIATE_EXT = 13;
constexpr XrHandJointEXT XR_HAND_JOINT_MIDDLE_DISTAL_EXT = 14;
constexpr XrHandJointEXT XR_HAND_JOINT_MIDDLE_TIP_EXT = 15;
constexpr XrHandJointEXT XR_HAND_JOINT_RING_METACARPAL_EXT = 16;
constexpr XrHandJointEXT XR_HAND_JOINT_RING_PROXIMAL_EXT = 17;
constexpr XrHandJointEXT XR_HAND_JOINT_RING_INTERMEDIATE_EXT = 18;
constexpr XrHandJointEXT XR_HAND_JOINT_RING_DISTAL_EXT = 19;
constexpr XrHandJointEXT XR_HAND_JOINT_RING_TIP_EXT = 20;
constexpr XrHandJointEXT XR_HAND_JOINT_LITTLE_METACARPAL_EXT = 21;
constexpr XrHandJointEXT XR_HAND_JOINT_LITTLE_PROXIMAL_EXT = 22;
constexpr XrHandJointEXT XR_HAND_JOINT_LITTLE_INTERMEDIATE_EXT = 23;
constexpr XrHandJointEXT XR_HAND_JOINT_LITTLE_DISTAL_EXT = 24;
constexpr XrHandJointEXT XR_HAND_JOINT_LITTLE_TIP_EXT = 25;

// XR_FB_hand_tracking_mesh system capability properties (ext 111 offset 0)
constexpr XrStructureType XR_TYPE_SYSTEM_HAND_TRACKING_MESH_PROPERTIES_FB = 1000110000;

struct XrSystemHandTrackingMeshPropertiesFB {
    XrStructureType type;
    void* next;
    XrBool32 supportsHandTrackingMesh;
};

// ============================================================================
// Public Hand Tracking Subsystem API
// ============================================================================

// Updates hand tracking emulation and controller fallback configuration.
void xr_hand_tracking_apply_config(const PackageConfig& cfg);

// Initializes hand tracking state after xrCreateInstance succeeds and resolves
// native runtime function pointers for any natively supported extensions.
void xr_hand_tracking_on_instance_created(XrInstance instance,
                                          PFN_xrGetInstanceProcAddr gipa,
                                          bool native_ext_hand,
                                          bool native_aim,
                                          bool native_capsules,
                                          bool native_mesh);

// Resets all hand tracking state on xrDestroyInstance.
void xr_hand_tracking_on_instance_destroyed();

// Cleans up all tracked/synthetic hand trackers owned by the destroyed session.
void xr_hand_tracking_on_session_destroyed(XrSession session);

// Feeds the latest controller pose and analog trigger/grip values (0=Left, 1=Right)
// for optional controller-to-hand synthesis when native hand tracking is unavailable.
void xr_hand_tracking_update_controller_state(int hand_index /*0=L, 1=R*/,
                                              const XrPosef& pose,
                                              bool pose_valid,
                                              float trigger_val,
                                              float grip_val);

// Populates XrSystemHandTrackingPropertiesEXT and XrSystemHandTrackingMeshPropertiesFB
// in an xrGetSystemProperties pNext chain when emulated / enabled.
void xr_hand_tracking_fill_system_properties(void* system_properties_next);

// Returns the hooked/emulated entry point for xrCreateHandTrackerEXT,
// xrDestroyHandTrackerEXT, xrLocateHandJointsEXT, and xrGetHandMeshFB,
// or nullptr if the requested symbol is not handled by this module.
void* xr_hand_tracking_get_proc_addr(const char* name, void* orig_fn);

}  // namespace pqb
