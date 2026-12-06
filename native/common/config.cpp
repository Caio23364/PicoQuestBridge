#include "config.hpp"

#include <cctype>
#include <cstdlib>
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

bool extract_bool(const std::string& block, const char* key, bool def_val) {
    std::string pattern = std::string("\"") + key + "\"";
    auto pos = block.find(pattern);
    if (pos == std::string::npos) return def_val;
    pos = block.find(':', pos + pattern.size());
    if (pos == std::string::npos) return def_val;
    ++pos;
    while (pos < block.size() && std::isspace(static_cast<unsigned char>(block[pos]))) ++pos;
    if (block.compare(pos, 4, "true") == 0) return true;
    if (block.compare(pos, 5, "false") == 0) return false;
    return def_val;
}

int extract_int(const std::string& block, const char* key, int def_val) {
    std::string pattern = std::string("\"") + key + "\"";
    auto pos = block.find(pattern);
    if (pos == std::string::npos) return def_val;
    pos = block.find(':', pos + pattern.size());
    if (pos == std::string::npos) return def_val;
    ++pos;
    while (pos < block.size() && std::isspace(static_cast<unsigned char>(block[pos]))) ++pos;
    char* end = nullptr;
    long val = std::strtol(block.c_str() + pos, &end, 10);
    if (end == block.c_str() + pos) return def_val;
    return static_cast<int>(val);
}

float extract_float(const std::string& block, const char* key, float def_val) {
    std::string pattern = std::string("\"") + key + "\"";
    auto pos = block.find(pattern);
    if (pos == std::string::npos) return def_val;
    pos = block.find(':', pos + pattern.size());
    if (pos == std::string::npos) return def_val;
    ++pos;
    while (pos < block.size() && std::isspace(static_cast<unsigned char>(block[pos]))) ++pos;
    char* end = nullptr;
    float val = std::strtof(block.c_str() + pos, &end);
    if (end == block.c_str() + pos) return def_val;
    return val;
}

std::string extract_string(const std::string& block, const char* key, const std::string& def_val) {
    std::string pattern = std::string("\"") + key + "\"";
    auto pos = block.find(pattern);
    if (pos == std::string::npos) return def_val;
    pos = block.find(':', pos + pattern.size());
    if (pos == std::string::npos) return def_val;
    auto q1 = block.find('"', pos + 1);
    if (q1 == std::string::npos) return def_val;
    auto q2 = block.find('"', q1 + 1);
    if (q2 == std::string::npos) return def_val;
    return block.substr(q1 + 1, q2 - q1 - 1);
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

std::string extract_object(const std::string& block, const char* key) {
    std::string pattern = std::string("\"") + key + "\"";
    auto pos = block.find(pattern);
    if (pos == std::string::npos) return {};
    auto brace_start = block.find('{', pos + pattern.size());
    if (brace_start == std::string::npos) return {};
    int depth = 0;
    for (size_t i = brace_start; i < block.size(); ++i) {
        if (block[i] == '{') ++depth;
        else if (block[i] == '}') {
            --depth;
            if (depth == 0) return block.substr(brace_start, i - brace_start + 1);
        }
    }
    return {};
}

} // namespace

bool parse_package_config(const std::string& json, const std::string& package_name,
                          PackageConfig& out_config) {
    if (json.empty()) return false;

    std::string key = "\"" + package_name + "\"";
    auto pos = json.find(key);
    if (pos == std::string::npos) return false;

    auto brace_start = json.find('{', pos + key.size());
    if (brace_start == std::string::npos) return false;

    int depth = 0;
    size_t brace_end = std::string::npos;
    for (size_t i = brace_start; i < json.size(); ++i) {
        if (json[i] == '{') ++depth;
        else if (json[i] == '}') {
            --depth;
            if (depth == 0) {
                brace_end = i;
                break;
            }
        }
    }
    if (brace_end == std::string::npos) return false;

    std::string block = json.substr(brace_start, brace_end - brace_start + 1);
    out_config.enabled = extract_bool(block, "enabled", false);
    if (!out_config.enabled) return false;

    std::string profile = extract_string(block, "spoofProfile", "QUEST_2");
    if (profile == "QUEST_1") {
        out_config.spoof_profile = SpoofProfile::QUEST_1;
    } else if (profile == "DISABLED") {
        out_config.spoof_profile = SpoofProfile::DISABLED;
    } else {
        out_config.spoof_profile = SpoofProfile::QUEST_2;
    }

    out_config.swap_grip_trigger = extract_bool(block, "swapGripTrigger", false);
    out_config.controller_pitch_offset_deg = extract_float(block, "controllerPitchOffsetDeg", 0.0f);
    out_config.controller_yaw_offset_deg = extract_float(block, "controllerYawOffsetDeg", 0.0f);
    out_config.controller_pos_y_offset_m = extract_float(block, "controllerPosYOffsetM", 0.0f);
    out_config.controller_pos_z_offset_m = extract_float(block, "controllerPosZOffsetM", 0.0f);
    out_config.target_refresh_rate = extract_int(block, "targetRefreshRate", 0);
    out_config.emulate_foveation = extract_bool(block, "emulateFoveation", true);
    out_config.ignore_unsupported_fb_ext = extract_bool(block, "ignoreUnsupportedFbExt", true);
    out_config.simulate_meta_services = extract_bool(block, "simulateMetaServices", true);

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

    return true;
}

bool load_package_config(const std::string& package_name, PackageConfig& out_config) {
    std::string json = read_first_available();
    if (json.empty()) return false;
    return parse_package_config(json, package_name, out_config);
}

} // namespace pqb
