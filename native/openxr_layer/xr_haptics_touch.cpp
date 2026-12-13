#include "xr_haptics_touch.hpp"

#include "logger.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>

namespace pqb {

namespace {

constexpr const char* kLogTag = "XR_HAPTICS_TOUCH";

constexpr float kDefaultPcmSampleRateHz = 500.0f;
constexpr float kMinHapticFrequencyHz = 40.0f;
constexpr float kMaxHapticFrequencyHz = 320.0f;
constexpr int64_t kMinHapticDurationNs = 8LL * 1000000LL;    // 8 ms
constexpr int64_t kMaxHapticDurationNs = 500LL * 1000000LL;  // 500 ms
constexpr float kZeroCrossEpsilon = 1e-4f;

using PFN_xrGetDeviceSampleRateFB = XrResult (*)(XrSession,
                                                 const XrHapticActionInfo*,
                                                 XrDevicePcmSampleRateGetInfoFB*);
using PFN_xrApplyHapticFeedback = XrResult (*)(XrSession,
                                               const XrHapticActionInfo*,
                                               const XrHapticBaseHeader*);

struct HapticsTouchState {
    bool emulate_haptic_pcm = true;

    XrInstance instance = XR_NULL_HANDLE;
    bool native_pcm = false;
    bool native_amp_env = false;

    PFN_xrGetDeviceSampleRateFB native_get_device_sample_rate = nullptr;
    PFN_xrApplyHapticFeedback orig_apply_haptic_feedback = nullptr;

    std::atomic<bool> logged_pcm_emulation{false};
    std::atomic<bool> logged_amp_env_emulation{false};
};

std::mutex g_mutex;
HapticsTouchState g_state;

constexpr std::array<std::string_view, 5> kQuestTouchProfiles = {
    "/interaction_profiles/oculus/touch_controller",
    "/interaction_profiles/meta/touch_controller_plus",
    "/interaction_profiles/meta/touch_plus_controller",
    "/interaction_profiles/facebook/touch_controller_pro",
    "/interaction_profiles/meta/touch_pro_controller",
};

struct BindingRewriteRule {
    std::string_view from_suffix;
    std::string_view to_suffix;
};

constexpr std::array<BindingRewriteRule, 4> kBindingRewriteRules = {{
    {"/input/trigger/proximity", "/input/trigger/touch"},
    {"/input/trigger/curl_fb", "/input/trigger/value"},
    {"/input/trigger/force", "/input/trigger/value"},
    {"/input/thumb_resting_surfaces/proximity", "/input/thumbrest/touch"},
}};

constexpr std::array<std::string_view, 3> kBindingDropSuffixes = {
    "/input/trigger/slide_fb",
    "/input/stylus_fb/force",
    "/input/thumbrest/force",
};

bool ends_with(std::string_view value, std::string_view suffix) {
    return value.size() >= suffix.size() &&
           value.substr(value.size() - suffix.size()) == suffix;
}

XrResult hook_xrGetDeviceSampleRateFB(XrSession session,
                                      const XrHapticActionInfo* hapticActionInfo,
                                      XrDevicePcmSampleRateGetInfoFB* deviceSampleRate) {
    if (session == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (hapticActionInfo == nullptr || deviceSampleRate == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    bool native_pcm = false;
    bool emulate = false;
    PFN_xrGetDeviceSampleRateFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        native_pcm = g_state.native_pcm;
        emulate = g_state.emulate_haptic_pcm;
        native_fn = g_state.native_get_device_sample_rate;
    }

    if (native_pcm && native_fn != nullptr) {
        XrResult res = native_fn(session, hapticActionInfo, deviceSampleRate);
        if (res == XR_SUCCESS) {
            return res;
        }
        if (!emulate) {
            return res;
        }
    }

    if (!emulate) {
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    }

    deviceSampleRate->sampleRate = kDefaultPcmSampleRateHz;
    return XR_SUCCESS;
}

XrResult hook_xrApplyHapticFeedback(XrSession session,
                                    const XrHapticActionInfo* hapticActionInfo,
                                    const XrHapticBaseHeader* hapticFeedback) {
    bool emulate = false;
    bool native_pcm = false;
    bool native_amp_env = false;
    PFN_xrApplyHapticFeedback orig_apply = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        emulate = g_state.emulate_haptic_pcm;
        native_pcm = g_state.native_pcm;
        native_amp_env = g_state.native_amp_env;
        orig_apply = g_state.orig_apply_haptic_feedback;
    }

    if (hapticFeedback == nullptr) {
        return orig_apply != nullptr ? orig_apply(session, hapticActionInfo, hapticFeedback)
                                     : XR_ERROR_VALIDATION_FAILURE;
    }

    if (hapticFeedback->type == XR_TYPE_HAPTIC_PCM_VIBRATION_FB) {
        if (native_pcm && orig_apply != nullptr) {
            return orig_apply(session, hapticActionInfo, hapticFeedback);
        }
        if (!emulate) {
            return orig_apply != nullptr ? orig_apply(session, hapticActionInfo, hapticFeedback)
                                         : XR_ERROR_FEATURE_UNSUPPORTED;
        }

        const auto* pcm = reinterpret_cast<const XrHapticPcmVibrationFB*>(hapticFeedback);
        if (pcm->bufferSize > XR_MAX_HAPTIC_PCM_BUFFER_SIZE_FB ||
            (pcm->bufferSize > 0 && pcm->buffer == nullptr)) {
            return XR_ERROR_VALIDATION_FAILURE;
        }
        const ConvertedHapticPulse pulse =
            xr_haptics_convert_pcm(pcm->buffer, pcm->bufferSize, pcm->sampleRate);

        if (pcm->samplesConsumed != nullptr) {
            *pcm->samplesConsumed = pulse.samples_consumed;
        }

        if (!g_state.logged_pcm_emulation.exchange(true, std::memory_order_relaxed)) {
            PQB_HOOK(kLogTag,
                     "Emulating XR_FB_haptic_pcm -> XrHapticVibration (samples=%u rate=%.1fHz "
                     "amp=%.3f freq=%.1fHz dur=%lldns)",
                     pulse.samples_consumed, pcm->sampleRate, pulse.amplitude,
                     pulse.frequency, static_cast<long long>(pulse.duration_ns));
        }

        if (pulse.samples_consumed == 0 || pulse.amplitude <= 0.0f) {
            return XR_SUCCESS;
        }

        XrHapticVibration vibration{};
        vibration.type = XR_TYPE_HAPTIC_VIBRATION;
        vibration.next = nullptr;
        vibration.duration = pulse.duration_ns;
        vibration.frequency = pulse.frequency;
        vibration.amplitude = pulse.amplitude;

        if (orig_apply == nullptr) {
            return XR_ERROR_FUNCTION_UNSUPPORTED;
        }
        return orig_apply(session, hapticActionInfo,
                          reinterpret_cast<const XrHapticBaseHeader*>(&vibration));
    }

    if (hapticFeedback->type == XR_TYPE_HAPTIC_AMPLITUDE_ENVELOPE_VIBRATION_FB) {
        if (native_amp_env && orig_apply != nullptr) {
            return orig_apply(session, hapticActionInfo, hapticFeedback);
        }
        if (!emulate) {
            return orig_apply != nullptr ? orig_apply(session, hapticActionInfo, hapticFeedback)
                                         : XR_ERROR_FEATURE_UNSUPPORTED;
        }

        const auto* env =
            reinterpret_cast<const XrHapticAmplitudeEnvelopeVibrationFB*>(hapticFeedback);
        if (env->amplitudeCount > XR_MAX_HAPTIC_AMPLITUDE_ENVELOPE_SAMPLES_FB ||
            (env->amplitudeCount > 0 && env->amplitudes == nullptr)) {
            return XR_ERROR_VALIDATION_FAILURE;
        }
        const ConvertedHapticPulse pulse = xr_haptics_convert_amplitude_envelope(
            env->amplitudes, env->amplitudeCount, env->duration);

        if (!g_state.logged_amp_env_emulation.exchange(true, std::memory_order_relaxed)) {
            PQB_HOOK(kLogTag,
                     "Emulating XR_FB_haptic_amplitude_envelope -> XrHapticVibration "
                     "(count=%u amp=%.3f dur=%lldns)",
                     pulse.samples_consumed, pulse.amplitude,
                     static_cast<long long>(pulse.duration_ns));
        }

        if (pulse.samples_consumed == 0 || pulse.amplitude <= 0.0f) {
            return XR_SUCCESS;
        }

        XrHapticVibration vibration{};
        vibration.type = XR_TYPE_HAPTIC_VIBRATION;
        vibration.next = nullptr;
        vibration.duration = pulse.duration_ns;
        vibration.frequency = pulse.frequency;
        vibration.amplitude = pulse.amplitude;

        if (orig_apply == nullptr) {
            return XR_ERROR_FUNCTION_UNSUPPORTED;
        }
        return orig_apply(session, hapticActionInfo,
                          reinterpret_cast<const XrHapticBaseHeader*>(&vibration));
    }

    if (orig_apply == nullptr) {
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    }
    return orig_apply(session, hapticActionInfo, hapticFeedback);
}

}  // namespace

void xr_haptics_touch_apply_config(const PackageConfig& cfg) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.emulate_haptic_pcm = cfg.emulate_haptic_pcm;
    PQB_INFO(kLogTag, "Config applied: emulate_haptic_pcm=%d",
             g_state.emulate_haptic_pcm ? 1 : 0);
}

void xr_haptics_touch_on_instance_created(XrInstance instance,
                                          PFN_xrGetInstanceProcAddr gipa,
                                          bool native_pcm,
                                          bool native_amp_env) {
    PFN_xrApplyHapticFeedback resolved_apply = nullptr;
    PFN_xrGetDeviceSampleRateFB resolved_sample_rate = nullptr;

    if (gipa != nullptr && instance != XR_NULL_HANDLE) {
        PFN_xrVoidFunction fn = nullptr;
        if (gipa(instance, "xrApplyHapticFeedback", &fn) == XR_SUCCESS && fn != nullptr &&
            reinterpret_cast<PFN_xrApplyHapticFeedback>(fn) != &hook_xrApplyHapticFeedback) {
            resolved_apply = reinterpret_cast<PFN_xrApplyHapticFeedback>(fn);
        }
        if (native_pcm) {
            fn = nullptr;
            if (gipa(instance, "xrGetDeviceSampleRateFB", &fn) == XR_SUCCESS && fn != nullptr &&
                reinterpret_cast<PFN_xrGetDeviceSampleRateFB>(fn) != &hook_xrGetDeviceSampleRateFB) {
                resolved_sample_rate = reinterpret_cast<PFN_xrGetDeviceSampleRateFB>(fn);
            }
        }
    }

    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.instance = instance;
    g_state.native_pcm = native_pcm;
    g_state.native_amp_env = native_amp_env;
    g_state.orig_apply_haptic_feedback = resolved_apply;
    g_state.native_get_device_sample_rate = resolved_sample_rate;
    g_state.logged_pcm_emulation.store(false, std::memory_order_relaxed);
    g_state.logged_amp_env_emulation.store(false, std::memory_order_relaxed);

    PQB_INFO(kLogTag,
             "Instance initialized: native_pcm=%d native_amp_env=%d emulate_haptic_pcm=%d",
             native_pcm ? 1 : 0, native_amp_env ? 1 : 0,
             g_state.emulate_haptic_pcm ? 1 : 0);
}

void xr_haptics_touch_on_instance_destroyed() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.instance = XR_NULL_HANDLE;
    g_state.native_pcm = false;
    g_state.native_amp_env = false;
    g_state.orig_apply_haptic_feedback = nullptr;
    g_state.native_get_device_sample_rate = nullptr;
    g_state.logged_pcm_emulation.store(false, std::memory_order_relaxed);
    g_state.logged_amp_env_emulation.store(false, std::memory_order_relaxed);
}

bool xr_haptics_is_quest_touch_profile(const std::string& profile_path) {
    const std::string_view view(profile_path);
    for (std::string_view candidate : kQuestTouchProfiles) {
        if (view == candidate) {
            return true;
        }
    }
    return false;
}

bool xr_haptics_translate_touch_binding(const std::string& in_path, std::string& out_path) {
    const std::string_view view(in_path);

    for (std::string_view drop_suffix : kBindingDropSuffixes) {
        if (ends_with(view, drop_suffix)) {
            out_path.clear();
            return false;
        }
    }

    for (const BindingRewriteRule& rule : kBindingRewriteRules) {
        if (ends_with(view, rule.from_suffix)) {
            const size_t prefix_len = view.size() - rule.from_suffix.size();
            out_path.assign(in_path, 0, prefix_len);
            out_path.append(rule.to_suffix.data(), rule.to_suffix.size());
            return true;
        }
    }

    out_path = in_path;
    return true;
}

ConvertedHapticPulse xr_haptics_convert_pcm(const float* samples,
                                            uint32_t count,
                                            float sample_rate_hz) {
    ConvertedHapticPulse pulse{};
    if (samples == nullptr || count == 0) {
        return pulse;
    }

    const float effective_rate =
        (std::isfinite(sample_rate_hz) && sample_rate_hz > 0.0f) ? sample_rate_hz
                                                                 : kDefaultPcmSampleRateHz;

    double sum_sq = 0.0;
    float peak = 0.0f;
    uint32_t zero_crossings = 0;
    int last_sign = 0;

    for (uint32_t i = 0; i < count; ++i) {
        const float raw = samples[i];
        const float s = std::isfinite(raw) ? raw : 0.0f;
        const float abs_s = std::fabs(s);
        sum_sq += static_cast<double>(s) * static_cast<double>(s);
        if (abs_s > peak) {
            peak = abs_s;
        }

        if (abs_s > kZeroCrossEpsilon) {
            const int sign = (s > 0.0f) ? 1 : -1;
            if (last_sign != 0 && sign != last_sign) {
                ++zero_crossings;
            }
            last_sign = sign;
        }
    }

    const float rms = static_cast<float>(std::sqrt(sum_sq / static_cast<double>(count)));
    const float blended = 0.6f * rms + 0.4f * peak;
    pulse.amplitude = std::clamp(blended, 0.0f, 1.0f);

    if (count >= 2 && peak > kZeroCrossEpsilon && zero_crossings > 0) {
        const double est_hz = (static_cast<double>(zero_crossings) *
                               static_cast<double>(effective_rate)) /
                              (2.0 * static_cast<double>(count));
        pulse.frequency = std::clamp(static_cast<float>(est_hz),
                                     kMinHapticFrequencyHz,
                                     kMaxHapticFrequencyHz);
    } else {
        pulse.frequency = XR_FREQUENCY_UNSPECIFIED;
    }

    const double raw_duration_ns =
        (static_cast<double>(count) / static_cast<double>(effective_rate)) * 1e9;
    const double clamped_duration_ns = std::clamp(raw_duration_ns,
                                                  static_cast<double>(kMinHapticDurationNs),
                                                  static_cast<double>(kMaxHapticDurationNs));
    pulse.duration_ns = static_cast<int64_t>(clamped_duration_ns);
    pulse.samples_consumed = count;
    return pulse;
}

ConvertedHapticPulse xr_haptics_convert_amplitude_envelope(const float* amplitudes,
                                                           uint32_t count,
                                                           int64_t duration_ns) {
    ConvertedHapticPulse pulse{};
    if (amplitudes == nullptr || count == 0) {
        return pulse;
    }

    double sum_sq = 0.0;
    float peak = 0.0f;

    for (uint32_t i = 0; i < count; ++i) {
        const float raw = amplitudes[i];
        const float a = std::isfinite(raw) ? std::clamp(raw, 0.0f, 1.0f) : 0.0f;
        sum_sq += static_cast<double>(a) * static_cast<double>(a);
        if (a > peak) {
            peak = a;
        }
    }

    const float rms = static_cast<float>(std::sqrt(sum_sq / static_cast<double>(count)));
    const float blended = 0.6f * rms + 0.4f * peak;
    pulse.amplitude = std::clamp(blended, 0.0f, 1.0f);
    pulse.frequency = XR_FREQUENCY_UNSPECIFIED;

    const int64_t effective_duration =
        (duration_ns == XR_MIN_HAPTIC_DURATION || duration_ns <= 0) ? kMinHapticDurationNs
                                                                    : duration_ns;
    pulse.duration_ns = std::clamp(effective_duration, kMinHapticDurationNs, kMaxHapticDurationNs);
    pulse.samples_consumed = count;
    return pulse;
}

void* xr_haptics_touch_get_proc_addr(const char* name, void* orig_fn) {
    if (name == nullptr) {
        return nullptr;
    }

    if (std::strcmp(name, "xrGetDeviceSampleRateFB") == 0) {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (orig_fn != nullptr && orig_fn != reinterpret_cast<void*>(&hook_xrGetDeviceSampleRateFB)) {
            g_state.native_get_device_sample_rate =
                reinterpret_cast<PFN_xrGetDeviceSampleRateFB>(orig_fn);
        }
        if (g_state.native_pcm || g_state.emulate_haptic_pcm) {
            return reinterpret_cast<void*>(&hook_xrGetDeviceSampleRateFB);
        }
        return orig_fn;
    }

    if (std::strcmp(name, "xrApplyHapticFeedback") == 0) {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (orig_fn != nullptr && orig_fn != reinterpret_cast<void*>(&hook_xrApplyHapticFeedback)) {
            g_state.orig_apply_haptic_feedback =
                reinterpret_cast<PFN_xrApplyHapticFeedback>(orig_fn);
        }
        if (g_state.emulate_haptic_pcm || g_state.native_pcm || g_state.native_amp_env) {
            return reinterpret_cast<void*>(&hook_xrApplyHapticFeedback);
        }
        return orig_fn;
    }

    return nullptr;
}

}  // namespace pqb
