#pragma once

#include <string>

namespace pqb {

enum class SpoofProfile {
    DISABLED = 0,
    QUEST_2 = 1,
    QUEST_1 = 2
};

struct PackageConfig {
    bool enabled = false;
    SpoofProfile spoof_profile = SpoofProfile::QUEST_2;
    bool swap_grip_trigger = false;
    float controller_pitch_offset_deg = 0.0f;
    float controller_yaw_offset_deg = 0.0f;
    float controller_pos_y_offset_m = 0.0f;
    float controller_pos_z_offset_m = 0.0f;
    int target_refresh_rate = 0;
    bool emulate_foveation = true;
    bool ignore_unsupported_fb_ext = true;
};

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
