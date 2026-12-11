#include "config.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace pqb {

namespace {

std::string read_file(const char* path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

// Prefer the world-traversable runtime dir; fall back to the restricted
// legacy dir only for callers (root companion) that can still reach it.
std::string read_first_available() {
    std::string p = std::string(kRuntimeDir) + "/" + kConfigName;
    std::string json = read_file(p.c_str());
    if (!json.empty()) return json;
    p = std::string(kLegacyDir) + "/" + kConfigName;
    return read_file(p.c_str());
}

// Advances past a quoted JSON string starting at open_quote_idx ('"'), returning index of closing '"'.
size_t skip_json_string(const std::string& s, size_t open_quote_idx) {
    for (size_t i = open_quote_idx + 1; i < s.size(); ++i) {
        if (s[i] == '\\') {
            ++i;
            continue;
        }
        if (s[i] == '"') return i;
    }
    return std::string::npos;
}

// Finds the matching '}' for an object starting at brace_start ('{'), ignoring braces inside strings.
size_t find_matching_brace(const std::string& s, size_t brace_start) {
    if (brace_start >= s.size() || s[brace_start] != '{') return std::string::npos;
    int depth = 0;
    for (size_t i = brace_start; i < s.size(); ++i) {
        char c = s[i];
        if (c == '"') {
            size_t end_q = skip_json_string(s, i);
            if (end_q == std::string::npos) return std::string::npos;
            i = end_q;
        } else if (c == '{') {
            ++depth;
        } else if (c == '}') {
            --depth;
            if (depth == 0) return i;
        }
    }
    return std::string::npos;
}

// Finds the value start position (first non-space after ':') for a direct depth-1 property of an object block.
size_t find_direct_field_value(const std::string& obj, const char* key) {
    if (obj.size() < 2 || obj[0] != '{' || !key) return std::string::npos;
    const size_t key_len = std::strlen(key);
    int depth = 0;
    for (size_t i = 0; i < obj.size(); ++i) {
        char c = obj[i];
        if (c == '"') {
            size_t end_q = skip_json_string(obj, i);
            if (end_q == std::string::npos) return std::string::npos;
            if (depth == 1 && (end_q - i - 1) == key_len &&
                obj.compare(i + 1, key_len, key) == 0) {
                size_t p = end_q + 1;
                while (p < obj.size() && std::isspace(static_cast<unsigned char>(obj[p]))) ++p;
                if (p < obj.size() && obj[p] == ':') {
                    ++p;
                    while (p < obj.size() && std::isspace(static_cast<unsigned char>(obj[p]))) ++p;
                    return p < obj.size() ? p : std::string::npos;
                }
            }
            i = end_q;
        } else if (c == '{' || c == '[') {
            ++depth;
        } else if (c == '}' || c == ']') {
            --depth;
            if (depth <= 0) break;
        }
    }
    return std::string::npos;
}

bool extract_bool(const std::string& block, const char* key, bool def_val) {
    size_t pos = find_direct_field_value(block, key);
    if (pos == std::string::npos) return def_val;
    if (block.compare(pos, 4, "true") == 0) return true;
    if (block.compare(pos, 5, "false") == 0) return false;
    return def_val;
}

int extract_int(const std::string& block, const char* key, int def_val) {
    size_t pos = find_direct_field_value(block, key);
    if (pos == std::string::npos) return def_val;
    char* end = nullptr;
    long val = std::strtol(block.c_str() + pos, &end, 10);
    if (end == block.c_str() + pos) return def_val;
    return static_cast<int>(val);
}

float extract_float(const std::string& block, const char* key, float def_val) {
    size_t pos = find_direct_field_value(block, key);
    if (pos == std::string::npos) return def_val;
    char* end = nullptr;
    float val = std::strtof(block.c_str() + pos, &end);
    if (end == block.c_str() + pos) return def_val;
    return val;
}

std::string extract_string(const std::string& block, const char* key, const std::string& def_val) {
    size_t pos = find_direct_field_value(block, key);
    if (pos == std::string::npos || block[pos] != '"') return def_val;
    size_t end_q = skip_json_string(block, pos);
    if (end_q == std::string::npos) return def_val;
    return block.substr(pos + 1, end_q - pos - 1);
}

std::string extract_object(const std::string& block, const char* key) {
    size_t pos = find_direct_field_value(block, key);
    if (pos == std::string::npos || block[pos] != '{') return {};
    size_t end_brace = find_matching_brace(block, pos);
    if (end_brace == std::string::npos) return {};
    return block.substr(pos, end_brace - pos + 1);
}

ControllerInputSource parse_input_source(const std::string& val) {
    if (val == "TRIGGER") return ControllerInputSource::TRIGGER;
    if (val == "GRIP") return ControllerInputSource::GRIP;
    if (val == "PRIMARY_AX") return ControllerInputSource::PRIMARY_AX;
    if (val == "SECONDARY_BY") return ControllerInputSource::SECONDARY_BY;
    if (val == "THUMBSTICK_CLICK") return ControllerInputSource::THUMBSTICK_CLICK;
    if (val == "MENU") return ControllerInputSource::MENU;
    return ControllerInputSource::DEFAULT;
}

PassthroughMode parse_passthrough_mode(const std::string& val) {
    if (val == "FORCE_ON") return PassthroughMode::FORCE_ON;
    if (val == "DISABLED") return PassthroughMode::DISABLED;
    return PassthroughMode::AUTO;
}

ColorSpaceMode parse_color_space_mode(const std::string& val) {
    if (val == "REC709") return ColorSpaceMode::REC709;
    if (val == "QUEST_2") return ColorSpaceMode::QUEST_2;
    if (val == "P3") return ColorSpaceMode::P3;
    if (val == "SRGB_LINEAR") return ColorSpaceMode::SRGB_LINEAR;
    if (val == "VIVID_BOOST") return ColorSpaceMode::VIVID_BOOST;
    return ColorSpaceMode::AUTO_GAME;
}

UpscalerMode parse_upscaler_mode(const std::string& val) {
    if (val == "SGSR_V1") return UpscalerMode::SGSR_V1;
    if (val == "FSR_1_EASU_RCAS") return UpscalerMode::FSR_1_EASU_RCAS;
    if (val == "FSR_1_EASU_ONLY") return UpscalerMode::FSR_1_EASU_ONLY;
    return UpscalerMode::OFF;
}

SpaceWarpMode parse_space_warp_mode(const std::string& val) {
    if (val == "NATIVE_PASSTHROUGH") return SpaceWarpMode::NATIVE_PASSTHROUGH;
    if (val == "COMPAT_EMULATE") return SpaceWarpMode::COMPAT_EMULATE;
    return SpaceWarpMode::DISABLED;
}

float clamp_finite(float val, float min_val, float max_val, float def_val) {
    if (!std::isfinite(val)) return def_val;
    return std::clamp(val, min_val, max_val);
}

} // namespace

bool parse_package_config(const std::string& json, const std::string& package_name,
                          PackageConfig& out_config) {
    if (json.empty() || package_name.empty()) return false;

    size_t root_start = json.find('{');
    if (root_start == std::string::npos) return false;
    size_t root_end = find_matching_brace(json, root_start);
    if (root_end == std::string::npos) return false;

    std::string root = json.substr(root_start, root_end - root_start + 1);
    std::string block = extract_object(root, package_name.c_str());
    if (block.empty()) return false;

    out_config.enabled = extract_bool(block, "enabled", false);
    if (!out_config.enabled) return false;

    std::string profile = extract_string(block, "spoofProfile", "QUEST_2");
    if (profile == "QUEST_3") {
        out_config.spoof_profile = SpoofProfile::QUEST_3;
    } else if (profile == "QUEST_1") {
        out_config.spoof_profile = SpoofProfile::QUEST_1;
    } else if (profile == "DISABLED") {
        out_config.spoof_profile = SpoofProfile::DISABLED;
    } else {
        out_config.spoof_profile = SpoofProfile::QUEST_2;
    }

    out_config.swap_grip_trigger = extract_bool(block, "swapGripTrigger", false);
    out_config.controller_pitch_offset_deg = extract_float(block, "controllerPitchOffsetDeg", 0.0f);
    out_config.controller_yaw_offset_deg = extract_float(block, "controllerYawOffsetDeg", 0.0f);
    out_config.controller_roll_offset_deg = extract_float(block, "controllerRollOffsetDeg", 0.0f);
    out_config.controller_pos_x_offset_m = extract_float(block, "controllerPosXOffsetM", 0.0f);
    out_config.controller_pos_y_offset_m = extract_float(block, "controllerPosYOffsetM", 0.0f);
    out_config.controller_pos_z_offset_m = extract_float(block, "controllerPosZOffsetM", 0.0f);
    out_config.target_refresh_rate = extract_int(block, "targetRefreshRate", 0);
    out_config.emulate_foveation = extract_bool(block, "emulateFoveation", true);
    out_config.ignore_unsupported_fb_ext = extract_bool(block, "ignoreUnsupportedFbExt", true);
    out_config.simulate_meta_services = extract_bool(block, "simulateMetaServices", true);
    out_config.spoof_oculus_audio = extract_bool(block, "spoofOculusAudio", true);
    out_config.fix_vulkan_load_op = extract_bool(block, "fixVulkanLoadOp", false);

    std::string render_mode = extract_string(block, "controllerRenderMode", "NATIVE_ONLY");
    if (render_mode == "FB_RENDER_MODEL") {
        out_config.controller_render_mode = ControllerRenderMode::FB_RENDER_MODEL;
    } else if (render_mode == "OVERLAY_3D") {
        out_config.controller_render_mode = ControllerRenderMode::OVERLAY_3D;
    } else if (render_mode == "BOTH") {
        out_config.controller_render_mode = ControllerRenderMode::BOTH;
    } else {
        out_config.controller_render_mode = ControllerRenderMode::NATIVE_ONLY;
    }

    std::string remap = extract_object(block, "inputRemap");
    if (!remap.empty()) {
        out_config.input_remap.swap_hands = extract_bool(remap, "swapHands", false);
        out_config.input_remap.swap_thumbsticks = extract_bool(remap, "swapThumbsticks", false);
        out_config.input_remap.invert_thumbstick_y = extract_bool(remap, "invertThumbstickY", false);
        out_config.input_remap.trigger_source = parse_input_source(extract_string(remap, "triggerSource", "DEFAULT"));
        out_config.input_remap.grip_source = parse_input_source(extract_string(remap, "gripSource", "DEFAULT"));
        out_config.input_remap.primary_ax_source = parse_input_source(extract_string(remap, "primaryAxSource", "DEFAULT"));
        out_config.input_remap.secondary_by_source = parse_input_source(extract_string(remap, "secondaryBySource", "DEFAULT"));
        out_config.input_remap.thumbstick_click_source = parse_input_source(extract_string(remap, "thumbstickClickSource", "DEFAULT"));
        out_config.input_remap.menu_source = parse_input_source(extract_string(remap, "menuSource", "DEFAULT"));
        out_config.input_remap.bridge_trigger_to_touch = extract_bool(remap, "bridgeTriggerToTouch", false);
    }

    out_config.passthrough_mode = parse_passthrough_mode(extract_string(block, "passthroughMode", "AUTO"));
    out_config.enable_spatial_scene = extract_bool(block, "enableSpatialScene", true);
    out_config.color_space_mode = parse_color_space_mode(extract_string(block, "colorSpaceMode", "AUTO_GAME"));
    out_config.emulate_composition_layers = extract_bool(block, "emulateCompositionLayers", true);
    out_config.upscaler_mode = parse_upscaler_mode(extract_string(block, "upscalerMode", "OFF"));
    out_config.resolution_scale = clamp_finite(extract_float(block, "resolutionScale", 1.0f), 0.50f, 1.25f, 1.0f);
    out_config.upscaler_sharpness = clamp_finite(extract_float(block, "upscalerSharpness", 0.50f), 0.0f, 1.0f, 0.50f);
    out_config.space_warp_mode = parse_space_warp_mode(extract_string(block, "spaceWarpMode", "DISABLED"));
    out_config.emulate_hand_tracking_ext = extract_bool(block, "emulateHandTrackingExt", true);
    out_config.controller_hand_fallback = extract_bool(block, "controllerHandFallback", false);
    out_config.emulate_haptic_pcm = extract_bool(block, "emulateHapticPcm", true);
    out_config.emulate_social_tracking = extract_bool(block, "emulateSocialTracking", true);
    out_config.enable_ovr_platform_shim = extract_bool(block, "enableOvrPlatformShim", true);

    return true;
}

bool load_package_config(const std::string& package_name, PackageConfig& out_config) {
    std::string json = read_first_available();
    if (json.empty()) return false;
    return parse_package_config(json, package_name, out_config);
}

} // namespace pqb
