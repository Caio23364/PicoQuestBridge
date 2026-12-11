#pragma once

#include "config.hpp"
#include "openxr_defs.hpp"

#include <cstdint>
#include <string>

namespace pqb {

using PFN_xrGetInstanceProcAddr = XrResult (*)(XrInstance, const char*, PFN_xrVoidFunction*);

struct ConvertedHapticPulse {
    float amplitude = 0.0f;
    float frequency = 0.0f;
    int64_t duration_ns = 0;
    uint32_t samples_consumed = 0;
};

// Updates haptic emulation configuration from the active PackageConfig.
void xr_haptics_touch_apply_config(const PackageConfig& cfg);

// Initializes haptic and Touch Plus/Pro state after xrCreateInstance succeeds
// and resolves native runtime entry points when supported.
void xr_haptics_touch_on_instance_created(XrInstance instance,
                                          PFN_xrGetInstanceProcAddr gipa,
                                          bool native_pcm,
                                          bool native_amp_env);

// Resets instance-scoped haptic state on xrDestroyInstance.
void xr_haptics_touch_on_instance_destroyed();

// Returns true if profile_path is a Quest Touch, Touch Plus, or Touch Pro
// interaction profile path.
bool xr_haptics_is_quest_touch_profile(const std::string& profile_path);

// Translates Touch Plus/Pro/Proximity binding paths to standard Oculus Touch
// paths compatible with Pico OpenXR runtimes.
// Returns true if the binding should be kept (out_path receives the translated
// or original path), or false if it is a Touch Plus/Pro-only path that should
// be safely dropped without failing xrSuggestInteractionProfileBindings.
bool xr_haptics_translate_touch_binding(const std::string& in_path, std::string& out_path);

// Converts an XR_FB_haptic_pcm sample buffer into a core XrHapticVibration pulse.
// Pure helper suitable for direct unit testing.
ConvertedHapticPulse xr_haptics_convert_pcm(const float* samples,
                                            uint32_t count,
                                            float sample_rate_hz);

// Converts an XR_FB_haptic_amplitude_envelope buffer into a core XrHapticVibration pulse.
// Pure helper suitable for direct unit testing.
ConvertedHapticPulse xr_haptics_convert_amplitude_envelope(const float* amplitudes,
                                                           uint32_t count,
                                                           int64_t duration_ns);

// Returns the hooked/emulated function pointer for xrGetDeviceSampleRateFB and
// xrApplyHapticFeedback, or nullptr if the symbol is not handled by this module.
void* xr_haptics_touch_get_proc_addr(const char* name, void* orig_fn);

}  // namespace pqb
