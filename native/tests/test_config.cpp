#include "config.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

}

int main() {
    pqb::PackageConfig config{};
    const std::string json = R"({"com.example.game":{"enabled":true,"spoofProfile":"QUEST_3","passthroughMode":"FORCE_ON","colorSpaceMode":"P3","upscalerMode":"FSR_1_EASU_RCAS","resolutionScale":1.5,"upscalerSharpness":-0.5,"spaceWarpMode":"COMPAT_EMULATE","emulateHandTrackingExt":false,"controllerHandFallback":true,"emulateHapticPcm":false,"emulateSocialTracking":false,"enableOvrPlatformShim":false}})";
    require(pqb::parse_package_config(json, "com.example.game", config), "valid config should parse");
    require(config.enabled, "enabled should parse");
    require(config.spoof_profile == pqb::SpoofProfile::QUEST_3, "Quest 3 profile should parse");
    require(config.passthrough_mode == pqb::PassthroughMode::FORCE_ON, "passthrough mode should parse");
    require(config.color_space_mode == pqb::ColorSpaceMode::P3, "color space should parse");
    require(config.upscaler_mode == pqb::UpscalerMode::FSR_1_EASU_RCAS, "upscaler should parse");
    require(std::fabs(config.resolution_scale - 1.25f) < 0.0001f, "resolution scale should clamp to 1.25");
    require(std::fabs(config.upscaler_sharpness) < 0.0001f, "sharpness should clamp to zero");
    require(config.space_warp_mode == pqb::SpaceWarpMode::COMPAT_EMULATE, "space warp should parse");
    require(!config.emulate_hand_tracking_ext && config.controller_hand_fallback, "hand flags should parse");
    require(!config.emulate_haptic_pcm && !config.emulate_social_tracking, "tracking flags should parse");
    require(!config.enable_ovr_platform_shim, "platform shim opt-out should parse");

    pqb::PackageConfig legacy{};
    require(pqb::parse_package_config(R"({"com.example.game":{"enabled":true}})", "com.example.game", legacy),
            "legacy config should parse");
    require(legacy.upscaler_mode == pqb::UpscalerMode::OFF, "upscaler must default off");
    require(legacy.space_warp_mode == pqb::SpaceWarpMode::DISABLED, "space warp must default off");
    require(!legacy.controller_hand_fallback, "controller hand fallback must default off");
    require(legacy.enable_ovr_platform_shim, "platform shim should default on");
    require(!pqb::parse_package_config(R"({"com.example.game":{"enabled":false}})", "com.example.game", legacy),
            "disabled config should be rejected");
    return 0;
}
