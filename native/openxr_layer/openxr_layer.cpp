#include "openxr_hooks.hpp"
#include "logger.hpp"

#include <atomic>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <link.h>
#include <mutex>
#include <shadowhook.h>
#include <string>

namespace pqb {

namespace {

constexpr const char* TAG = "OpenXRHooks";

using XrResult = int32_t;
using XrInstance = uint64_t;
using XrSpace = uint64_t;
using XrPath = uint64_t;
using XrTime = int64_t;
using XrStructureType = int32_t;
using XrSpaceLocationFlags = uint64_t;

constexpr XrResult XR_SUCCESS = 0;
constexpr XrResult XR_ERROR_FUNCTION_UNSUPPORTED = -7;
constexpr XrResult XR_ERROR_VALIDATION_FAILURE = -1;

constexpr XrSpaceLocationFlags XR_SPACE_LOCATION_ORIENTATION_VALID_BIT = 0x00000001ULL;
constexpr XrSpaceLocationFlags XR_SPACE_LOCATION_POSITION_VALID_BIT = 0x00000002ULL;

struct XrVector3f { float x, y, z; };
struct XrQuaternionf { float x, y, z, w; };

struct XrPosef {
    XrQuaternionf orientation;
    XrVector3f position;
};

struct XrSpaceLocation {
    XrStructureType type;
    void* next;
    XrSpaceLocationFlags locationFlags;
    XrPosef pose;
};

struct XrActionSuggestedBinding {
    uint64_t action;
    XrPath binding;
};

struct XrInteractionProfileSuggestedBinding {
    XrStructureType type;
    const void* next;
    XrPath interactionProfile;
    uint32_t countSuggestedBindings;
    const XrActionSuggestedBinding* suggestedBindings;
};

using PFN_xrPathToString = XrResult (*)(XrInstance, XrPath, uint32_t, uint32_t*, char*);
using PFN_xrStringToPath = XrResult (*)(XrInstance, const char*, XrPath*);
using PFN_xrSuggestInteractionProfileBindings =
    XrResult (*)(XrInstance, const XrInteractionProfileSuggestedBinding*);
using PFN_xrLocateSpace = XrResult (*)(XrSpace, XrSpace, XrTime, XrSpaceLocation*);

constexpr const char* kLoaderSoname = "libopenxr_loader.so";
constexpr const char* kOculusProfilePath = "/interaction_profiles/oculus/touch_controller";
constexpr uint32_t kMaxRemappedBindings = 64;

std::atomic<int32_t> g_pitch_milli{0};
std::atomic<int32_t> g_yaw_milli{0};
std::atomic<int32_t> g_pos_y_micro{0};
std::atomic<int32_t> g_pos_z_micro{0};
std::atomic<bool> g_swap_grip_trigger{false};
std::atomic<bool> g_hooks_installed{false};

std::mutex g_hook_mutex;
PFN_xrSuggestInteractionProfileBindings g_prev_suggest = nullptr;
PFN_xrLocateSpace g_prev_locate = nullptr;
PFN_xrPathToString g_path_to_string = nullptr;
PFN_xrStringToPath g_string_to_path = nullptr;

float read_milli(const std::atomic<int32_t>& slot) {
    return static_cast<float>(slot.load(std::memory_order_relaxed)) / 1000.0f;
}

void store_milli(std::atomic<int32_t>& slot, float value) {
    slot.store(static_cast<int32_t>(std::lround(value * 1000.0f)), std::memory_order_relaxed);
}

XrQuaternionf euler_to_quat(float pitch_deg, float yaw_deg) {
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float p = pitch_deg * kDegToRad * 0.5f;
    const float y = yaw_deg * kDegToRad * 0.5f;
    const float cp = std::cos(p), sp = std::sin(p);
    const float cy = std::cos(y), sy = std::sin(y);
    return {sp * cy, cp * sy, -sp * sy, cp * cy};
}

XrQuaternionf mul_quat(const XrQuaternionf& a, const XrQuaternionf& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}

XrResult hooked_xrSuggestInteractionProfileBindings(
    XrInstance instance,
    const XrInteractionProfileSuggestedBinding* suggestedBindings) {
    if (!g_prev_suggest) return XR_ERROR_FUNCTION_UNSUPPORTED;
    if (!suggestedBindings) return XR_ERROR_VALIDATION_FAILURE;

    if (!g_swap_grip_trigger.load(std::memory_order_relaxed) ||
        !g_path_to_string || !g_string_to_path) {
        return g_prev_suggest(instance, suggestedBindings);
    }

    const uint32_t count = suggestedBindings->countSuggestedBindings;
    if (count == 0 || count > kMaxRemappedBindings || !suggestedBindings->suggestedBindings) {
        return g_prev_suggest(instance, suggestedBindings);
    }

    char profile_buf[256] = {};
    uint32_t out_len = 0;
    if (g_path_to_string(instance, suggestedBindings->interactionProfile,
                         sizeof(profile_buf), &out_len, profile_buf) != XR_SUCCESS ||
        std::strcmp(profile_buf, kOculusProfilePath) != 0) {
        return g_prev_suggest(instance, suggestedBindings);
    }

    XrActionSuggestedBinding remapped[kMaxRemappedBindings];
    std::memcpy(remapped, suggestedBindings->suggestedBindings,
                count * sizeof(XrActionSuggestedBinding));

    uint32_t swapped = 0;
    for (uint32_t i = 0; i < count; ++i) {
        char path_str[256] = {};
        uint32_t plen = 0;
        if (g_path_to_string(instance, remapped[i].binding,
                             sizeof(path_str), &plen, path_str) != XR_SUCCESS) {
            continue;
        }
        std::string s(path_str);
        bool changed = false;
        auto pos = s.find("/squeeze/");
        if (pos != std::string::npos) {
            s.replace(pos, 9, "/trigger/");
            changed = true;
        } else if ((pos = s.find("/trigger/")) != std::string::npos) {
            s.replace(pos, 9, "/squeeze/");
            changed = true;
        }
        if (changed && g_string_to_path(instance, s.c_str(), &remapped[i].binding) == XR_SUCCESS) {
            ++swapped;
        }
    }

    if (swapped == 0) {
        return g_prev_suggest(instance, suggestedBindings);
    }

    XrInteractionProfileSuggestedBinding modified = *suggestedBindings;
    modified.suggestedBindings = remapped;
    PQB_HOOK(TAG, "Swapped grip/trigger on %u bindings for %s", swapped, kOculusProfilePath);
    return g_prev_suggest(instance, &modified);
}

XrResult hooked_xrLocateSpace(XrSpace space, XrSpace baseSpace, XrTime time,
                              XrSpaceLocation* location) {
    if (!g_prev_locate) return XR_ERROR_FUNCTION_UNSUPPORTED;
    const XrResult res = g_prev_locate(space, baseSpace, time, location);
    if (res != XR_SUCCESS || !location) return res;

    const float pitch = read_milli(g_pitch_milli);
    const float yaw = read_milli(g_yaw_milli);
    const float pos_y = read_milli(g_pos_y_micro) / 1000.0f;
    const float pos_z = read_milli(g_pos_z_micro) / 1000.0f;

    if ((location->locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) &&
        (pitch != 0.0f || yaw != 0.0f)) {
        const XrQuaternionf offset = euler_to_quat(pitch, yaw);
        location->pose.orientation = mul_quat(location->pose.orientation, offset);
    }
    if (location->locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) {
        location->pose.position.y += pos_y;
        location->pose.position.z += pos_z;
    }
    return res;
}

bool base_name_equals(const char* path, const char* name) {
    if (!path || !name) return false;
    const char* slash = std::strrchr(path, '/');
    return std::strcmp(slash ? slash + 1 : path, name) == 0;
}

void try_install(const char* loaded_path) {
    if (g_hooks_installed.load(std::memory_order_acquire)) return;
    if (!base_name_equals(loaded_path, kLoaderSoname)) return;

    std::lock_guard<std::mutex> lock(g_hook_mutex);
    if (g_hooks_installed.load(std::memory_order_relaxed)) return;

    void* handle = dlopen(kLoaderSoname, RTLD_NOW | RTLD_NOLOAD);
    if (!handle) {
        PQB_INFO(TAG, "loader mapped but not locatable yet");
        return;
    }

    g_path_to_string = reinterpret_cast<PFN_xrPathToString>(dlsym(handle, "xrPathToString"));
    g_string_to_path = reinterpret_cast<PFN_xrStringToPath>(dlsym(handle, "xrStringToPath"));

    auto* suggest = reinterpret_cast<PFN_xrSuggestInteractionProfileBindings>(
        dlsym(handle, "xrSuggestInteractionProfileBindings"));
    auto* locate = reinterpret_cast<PFN_xrLocateSpace>(dlsym(handle, "xrLocateSpace"));

    if (!suggest || !locate) {
        PQB_INFO(TAG, "loader exports missing (suggest=%p locate=%p)",
                 reinterpret_cast<void*>(suggest), reinterpret_cast<void*>(locate));
        return;
    }

    g_prev_suggest = suggest;
    g_prev_locate = locate;

    void* suggest_stub = shadowhook_hook_func_addr(
        reinterpret_cast<void*>(suggest),
        reinterpret_cast<void*>(hooked_xrSuggestInteractionProfileBindings), nullptr);
    void* locate_stub = shadowhook_hook_func_addr(
        reinterpret_cast<void*>(locate),
        reinterpret_cast<void*>(hooked_xrLocateSpace), nullptr);

    if (!suggest_stub && !locate_stub) {
        PQB_ERROR(TAG, "shadowhook failed (errno=%d %s)", shadowhook_get_errno(),
                  shadowhook_to_errmsg(shadowhook_get_errno()));
        g_prev_suggest = nullptr;
        g_prev_locate = nullptr;
        return;
    }

    g_hooks_installed.store(true, std::memory_order_release);
    PQB_INFO(TAG, "OpenXR hooks installed: suggest=%d locate=%d pathToString=%d stringToPath=%d",
             suggest_stub != nullptr, locate_stub != nullptr,
             g_path_to_string != nullptr, g_string_to_path != nullptr);
}

void on_library_mapped(dl_phdr_info* info, size_t /*size*/, void* /*data*/) {
    if (!info || !info->dlpi_name) return;
    try_install(info->dlpi_name);
}

} // namespace

void openxr_apply_config(const PackageConfig& cfg) {
    store_milli(g_pitch_milli, cfg.controller_pitch_offset_deg);
    store_milli(g_yaw_milli, cfg.controller_yaw_offset_deg);
    store_milli(g_pos_y_micro, cfg.controller_pos_y_offset_m * 1000.0f);
    store_milli(g_pos_z_micro, cfg.controller_pos_z_offset_m * 1000.0f);
    g_swap_grip_trigger.store(cfg.swap_grip_trigger, std::memory_order_relaxed);
    PQB_INFO(TAG, "config: swapGrip=%d pitch=%.2f yaw=%.2f posY=%.3f posZ=%.3f",
             cfg.swap_grip_trigger ? 1 : 0, cfg.controller_pitch_offset_deg,
             cfg.controller_yaw_offset_deg, cfg.controller_pos_y_offset_m,
             cfg.controller_pos_z_offset_m);
}

void openxr_install_hooks() {
    if (g_hooks_installed.load(std::memory_order_acquire)) return;

    shadowhook_register_dl_init_callback(on_library_mapped, nullptr, nullptr);

    dl_iterate_phdr([](dl_phdr_info* info, size_t size, void* data) -> int {
        if (info && info->dlpi_name && std::strstr(info->dlpi_name, kLoaderSoname)) {
            on_library_mapped(info, size, data);
        }
        return 0;
    }, nullptr);

    if (g_hooks_installed.load(std::memory_order_acquire)) return;

    void* handle = dlopen(kLoaderSoname, RTLD_NOW | RTLD_NOLOAD);
    if (handle) {
        dlclose(handle);
        try_install(kLoaderSoname);
    }
    if (!g_hooks_installed.load(std::memory_order_acquire)) {
        PQB_INFO(TAG, "OpenXR loader not resident yet; hooks install on first load");
    }
}

} // namespace pqb
