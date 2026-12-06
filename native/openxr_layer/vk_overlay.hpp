#pragma once

#include <cstdint>

namespace pqb {

struct OverlayPose {
    float qx, qy, qz, qw;
    float px, py, pz;
    bool valid = false;
};

// Records session Vulkan binding without allocating GPU resources yet (lazy init).
void vk_overlay_on_session_created(
    uint64_t xr_instance,
    uint64_t xr_session,
    const void* session_create_info,
    void* xr_get_instance_proc_addr);

void vk_overlay_on_session_destroyed(uint64_t xr_session);

// Permanently disables overlay for the current session (safety circuit breaker).
void vk_overlay_disable_for_session(uint64_t xr_session, int32_t xr_error);

// Returns true if an overlay layer was rendered and appended to out_layers_buf.
// Uses the game's primary projection layer space/views when available for 1:1 6DoF lock.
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
    uint32_t max_layers);

} // namespace pqb
