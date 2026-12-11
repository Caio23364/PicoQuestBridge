#pragma once

#include <cstdint>
#include <string>
#include <type_traits>

namespace pqb {

enum class SpoofProfile {
    DISABLED = 0,
    QUEST_2 = 1,
    QUEST_1 = 2,
    QUEST_3 = 3
};

enum class ControllerRenderMode {
    NATIVE_ONLY = 0,
    FB_RENDER_MODEL = 1,
    OVERLAY_3D = 2,
    BOTH = 3
};

enum class ControllerInputSource {
    DEFAULT = 0,
    TRIGGER = 1,
    GRIP = 2,
    PRIMARY_AX = 3,
    SECONDARY_BY = 4,
    THUMBSTICK_CLICK = 5,
    MENU = 6
};

enum class PassthroughMode : int32_t {
    AUTO = 0,
    FORCE_ON = 1,
    DISABLED = 2
};

enum class ColorSpaceMode : int32_t {
    AUTO_GAME = 0,
    REC709 = 1,
    QUEST_2 = 2,
    P3 = 3,
    SRGB_LINEAR = 4,
    VIVID_BOOST = 5
};

enum class UpscalerMode : int32_t {
    OFF = 0,
    SGSR_V1 = 1,
    FSR_1_EASU_RCAS = 2,
    FSR_1_EASU_ONLY = 3
};

enum class SpaceWarpMode : int32_t {
    DISABLED = 0,
    NATIVE_PASSTHROUGH = 1,
    COMPAT_EMULATE = 2
};

struct InputRemapConfig {
    bool swap_hands = false;
    bool swap_thumbsticks = false;
    bool invert_thumbstick_y = false;
    ControllerInputSource trigger_source = ControllerInputSource::DEFAULT;
    ControllerInputSource grip_source = ControllerInputSource::DEFAULT;
    ControllerInputSource primary_ax_source = ControllerInputSource::DEFAULT;
    ControllerInputSource secondary_by_source = ControllerInputSource::DEFAULT;
    ControllerInputSource thumbstick_click_source = ControllerInputSource::DEFAULT;
    ControllerInputSource menu_source = ControllerInputSource::DEFAULT;
    bool bridge_trigger_to_touch = false;
};

struct PackageConfig {
    bool enabled = false;
    SpoofProfile spoof_profile = SpoofProfile::QUEST_2;
    bool swap_grip_trigger = false;
    float controller_pitch_offset_deg = 0.0f;
    float controller_yaw_offset_deg = 0.0f;
    float controller_roll_offset_deg = 0.0f;
    float controller_pos_x_offset_m = 0.0f;
    float controller_pos_y_offset_m = 0.0f;
    float controller_pos_z_offset_m = 0.0f;
    int target_refresh_rate = 0;
    bool emulate_foveation = true;
    bool ignore_unsupported_fb_ext = true;
    bool simulate_meta_services = true;
    bool spoof_oculus_audio = true;
    bool fix_vulkan_load_op = false;
    ControllerRenderMode controller_render_mode = ControllerRenderMode::NATIVE_ONLY;
    InputRemapConfig input_remap{};
    PassthroughMode passthrough_mode = PassthroughMode::AUTO;
    bool enable_spatial_scene = true;
    ColorSpaceMode color_space_mode = ColorSpaceMode::AUTO_GAME;
    bool emulate_composition_layers = true;
    UpscalerMode upscaler_mode = UpscalerMode::OFF;
    float resolution_scale = 1.0f;
    float upscaler_sharpness = 0.50f;
    SpaceWarpMode space_warp_mode = SpaceWarpMode::DISABLED;
    bool emulate_hand_tracking_ext = true;
    bool controller_hand_fallback = false;
    bool emulate_haptic_pcm = true;
    bool emulate_social_tracking = true;
    bool enable_ovr_platform_shim = true;
};

static_assert(std::is_trivially_copyable_v<PackageConfig>,
              "PackageConfig must remain trivially copyable for CompanionReply IPC");

constexpr const char* kManagerPackage = "com.picoquest.bridge";

// Primary runtime state directory. /data/local/tmp is traversable (+x) by
// untrusted_app, unlike /data/adb (0700 adb_data_file) which blocks directory
// traversal for sandboxed processes and Xposed hooks.
constexpr const char* kRuntimeDir = "/data/local/tmp/pico_quest_bridge";

// Restricted legacy location kept only as a read fallback where a namespace
// still has access to it (e.g. the root companion daemon).
constexpr const char* kLegacyDir = "/data/adb/pico_quest_bridge";

constexpr const char* kConfigName = "enabled_packages.json";

// Public linker namespace where the native shims are installed via Magisk
// overlay (/system/lib64, u:object_r:system_lib_file:s0, 0644).
constexpr const char* kSystemLibDir = "/system/lib64";

bool load_package_config(const std::string& package_name, PackageConfig& out_config);
bool parse_package_config(const std::string& json, const std::string& package_name,
                          PackageConfig& out_config);

} // namespace pqb
