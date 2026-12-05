#include "config.hpp"
#include "logger.hpp"

#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr const char* TAG = "OpenXRLayer";

using XrResult = int32_t;
using XrInstance = uint64_t;
using XrSession = uint64_t;
using XrSpace = uint64_t;
using XrPath = uint64_t;
using XrTime = int64_t;
using XrFlags64 = uint64_t;
using XrStructureType = int32_t;

constexpr XrResult XR_SUCCESS = 0;
constexpr XrResult XR_ERROR_FUNCTION_UNSUPPORTED = -2;
constexpr XrResult XR_ERROR_VALIDATION_FAILURE = -1;

struct XrVector3f { float x, y, z; };
struct XrQuaternionf { float x, y, z, w; };
struct XrPosef { XrQuaternionf orientation; XrVector3f position; };

struct XrBaseInStructure {
    XrStructureType type;
    const void* next;
};

struct XrBaseOutStructure {
    XrStructureType type;
    void* next;
};

struct XrExtensionProperties {
    XrStructureType type;
    void* next;
    char extensionName[128];
    uint32_t extensionVersion;
};

struct XrInstanceCreateInfo {
    XrStructureType type;
    const void* next;
    XrFlags64 createFlags;
    char applicationInfo[128 + 4 + 128 + 4 + 4];
    uint32_t enabledApiLayerCount;
    const char* const* enabledApiLayerNames;
    uint32_t enabledExtensionCount;
    const char* const* enabledExtensionNames;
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

struct XrSpaceLocation {
    XrStructureType type;
    void* next;
    XrFlags64 locationFlags;
    XrPosef pose;
};

using PFN_xrVoidFunction = void (*)();
using PFN_xrGetInstanceProcAddr = XrResult (*)(XrInstance, const char*, PFN_xrVoidFunction*);
using PFN_xrCreateInstance = XrResult (*)(const XrInstanceCreateInfo*, XrInstance*);
using PFN_xrEnumerateInstanceExtensionProperties = XrResult (*)(const char*, uint32_t, uint32_t*, XrExtensionProperties*);
using PFN_xrStringToPath = XrResult (*)(XrInstance, const char*, XrPath*);
using PFN_xrPathToString = XrResult (*)(XrInstance, XrPath, uint32_t, uint32_t*, char*);
using PFN_xrSuggestInteractionProfileBindings = XrResult (*)(XrInstance, const XrInteractionProfileSuggestedBinding*);
using PFN_xrLocateSpace = XrResult (*)(XrSpace, XrSpace, XrTime, XrSpaceLocation*);

struct XrApiLayerCreateInfo {
    uint32_t structType;
    uint32_t structVersion;
    size_t structSize;
    void* loaderInstance;
    char settings_file_location[512];
    void* nextInfo;
};

struct XrApiLayerNextInfo {
    uint32_t structType;
    uint32_t structVersion;
    size_t structSize;
    char layerName[256];
    PFN_xrGetInstanceProcAddr nextGetInstanceProcAddr;
    void* nextCreateApiLayerInstance;
    XrApiLayerNextInfo* next;
};

struct XrNegotiateApiLayerRequest {
    uint32_t structType;
    uint32_t structVersion;
    size_t structSize;
    uint32_t layerInterfaceVersion;
    uint64_t layerApiVersion;
    PFN_xrGetInstanceProcAddr getInstanceProcAddr;
    XrResult (*createApiLayerInstance)(const XrInstanceCreateInfo*, const XrApiLayerCreateInfo*, XrInstance*);
};

std::mutex g_layer_mutex;
PFN_xrGetInstanceProcAddr g_next_get_proc_addr = nullptr;
PFN_xrStringToPath g_next_string_to_path = nullptr;
PFN_xrPathToString g_next_path_to_string = nullptr;
PFN_xrSuggestInteractionProfileBindings g_next_suggest_bindings = nullptr;
PFN_xrLocateSpace g_next_locate_space = nullptr;
pqb::PackageConfig g_pkg_config;

bool is_meta_extension(const char* name) {
    if (!name) return false;
    return std::strncmp(name, "XR_FB_", 6) == 0 ||
           std::strncmp(name, "XR_OCULUS_", 10) == 0 ||
           std::strncmp(name, "XR_META_", 8) == 0;
}

XrQuaternionf euler_to_quat(float pitch_deg, float yaw_deg) {
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    float p = pitch_deg * kDegToRad * 0.5f;
    float y = yaw_deg * kDegToRad * 0.5f;
    float cp = std::cos(p), sp = std::sin(p);
    float cy = std::cos(y), sy = std::sin(y);
    return {
        sp * cy,
        cp * sy,
        -sp * sy,
        cp * cy
    };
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
    if (!g_next_suggest_bindings) return XR_ERROR_FUNCTION_UNSUPPORTED;
    if (!suggestedBindings) return XR_ERROR_VALIDATION_FAILURE;

    char profile_buf[256] = {};
    uint32_t out_len = 0;
    if (g_next_path_to_string &&
        g_next_path_to_string(instance, suggestedBindings->interactionProfile, sizeof(profile_buf), &out_len, profile_buf) == XR_SUCCESS) {
        if (std::strcmp(profile_buf, "/interaction_profiles/oculus/touch_controller") == 0 && g_next_string_to_path) {
            XrPath pico_profile = 0;
            if (g_next_string_to_path(instance, "/interaction_profiles/bytedance/pico_neo3_controller", &pico_profile) == XR_SUCCESS) {
                PQB_HOOK(TAG, "Translated interaction profile: oculus/touch_controller -> bytedance/pico_neo3_controller");

                std::vector<XrActionSuggestedBinding> remapped(
                    suggestedBindings->suggestedBindings,
                    suggestedBindings->suggestedBindings + suggestedBindings->countSuggestedBindings);

                if (g_pkg_config.swap_grip_trigger) {
                    for (auto& b : remapped) {
                        char path_str[256] = {};
                        uint32_t plen = 0;
                        if (g_next_path_to_string(instance, b.binding, sizeof(path_str), &plen, path_str) == XR_SUCCESS) {
                            std::string s(path_str);
                            auto pos = s.find("/squeeze/");
                            if (pos != std::string::npos) {
                                s.replace(pos, 9, "/trigger/");
                                g_next_string_to_path(instance, s.c_str(), &b.binding);
                            } else if ((pos = s.find("/trigger/")) != std::string::npos) {
                                s.replace(pos, 9, "/squeeze/");
                                g_next_string_to_path(instance, s.c_str(), &b.binding);
                            }
                        }
                    }
                }

                XrInteractionProfileSuggestedBinding modified = *suggestedBindings;
                modified.interactionProfile = pico_profile;
                modified.suggestedBindings = remapped.data();
                return g_next_suggest_bindings(instance, &modified);
            }
        }
    }

    return g_next_suggest_bindings(instance, suggestedBindings);
}

XrResult hooked_xrLocateSpace(XrSpace space, XrSpace baseSpace, XrTime time, XrSpaceLocation* location) {
    if (!g_next_locate_space) return XR_ERROR_FUNCTION_UNSUPPORTED;
    XrResult res = g_next_locate_space(space, baseSpace, time, location);
    if (res == XR_SUCCESS && location) {
        if ((location->locationFlags & 0x1) &&
            (g_pkg_config.controller_pitch_offset_deg != 0.0f || g_pkg_config.controller_yaw_offset_deg != 0.0f)) {
            XrQuaternionf offset = euler_to_quat(g_pkg_config.controller_pitch_offset_deg,
                                                 g_pkg_config.controller_yaw_offset_deg);
            location->pose.orientation = mul_quat(location->pose.orientation, offset);
        }
        if ((location->locationFlags & 0x2) &&
            (g_pkg_config.controller_pos_y_offset_m != 0.0f || g_pkg_config.controller_pos_z_offset_m != 0.0f)) {
            location->pose.position.y += g_pkg_config.controller_pos_y_offset_m;
            location->pose.position.z += g_pkg_config.controller_pos_z_offset_m;
        }
    }
    return res;
}

XrResult hooked_xrGetDisplayRefreshRateFB(XrSession session, float* displayRefreshRate) {
    (void)session;
    if (displayRefreshRate) {
        *displayRefreshRate = g_pkg_config.target_refresh_rate > 0
                                  ? static_cast<float>(g_pkg_config.target_refresh_rate)
                                  : 90.0f;
    }
    return XR_SUCCESS;
}

XrResult hooked_xrRequestDisplayRefreshRateFB(XrSession session, float displayRefreshRate) {
    (void)session;
    PQB_HOOK(TAG, "xrRequestDisplayRefreshRateFB(%.1f Hz) -> emulated", displayRefreshRate);
    return XR_SUCCESS;
}

XrResult hooked_xrEnumerateDisplayRefreshRatesFB(XrSession session, uint32_t capacity, uint32_t* countOutput, float* rates) {
    (void)session;
    static const float kRates[] = {72.0f, 90.0f};
    if (countOutput) *countOutput = 2;
    if (capacity > 0 && rates) {
        uint32_t n = capacity < 2 ? capacity : 2;
        for (uint32_t i = 0; i < n; ++i) rates[i] = kRates[i];
    }
    return XR_SUCCESS;
}

XrResult hooked_xrCreateFoveationProfileFB(XrSession session, const void* createInfo, uint64_t* profile) {
    (void)session;
    (void)createInfo;
    if (profile) *profile = 0x1;
    PQB_HOOK(TAG, "xrCreateFoveationProfileFB -> emulated");
    return XR_SUCCESS;
}

XrResult hooked_xrDestroyFoveationProfileFB(uint64_t profile) {
    (void)profile;
    return XR_SUCCESS;
}

XrResult hooked_xrUpdateSwapchainFB(uint64_t swapchain, const void* state) {
    (void)swapchain;
    (void)state;
    return XR_SUCCESS;
}

XrResult hooked_xrGetInstanceProcAddr(XrInstance instance, const char* name, PFN_xrVoidFunction* function) {
    if (!name || !function) return XR_ERROR_VALIDATION_FAILURE;

    if (std::strcmp(name, "xrSuggestInteractionProfileBindings") == 0) {
        if (g_next_get_proc_addr && !g_next_suggest_bindings) {
            g_next_get_proc_addr(instance, name, reinterpret_cast<PFN_xrVoidFunction*>(&g_next_suggest_bindings));
        }
        *function = reinterpret_cast<PFN_xrVoidFunction>(hooked_xrSuggestInteractionProfileBindings);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrLocateSpace") == 0) {
        if (g_next_get_proc_addr && !g_next_locate_space) {
            g_next_get_proc_addr(instance, name, reinterpret_cast<PFN_xrVoidFunction*>(&g_next_locate_space));
        }
        *function = reinterpret_cast<PFN_xrVoidFunction>(hooked_xrLocateSpace);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrGetDisplayRefreshRateFB") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(hooked_xrGetDisplayRefreshRateFB);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrRequestDisplayRefreshRateFB") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(hooked_xrRequestDisplayRefreshRateFB);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrEnumerateDisplayRefreshRatesFB") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(hooked_xrEnumerateDisplayRefreshRatesFB);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrCreateFoveationProfileFB") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(hooked_xrCreateFoveationProfileFB);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrDestroyFoveationProfileFB") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(hooked_xrDestroyFoveationProfileFB);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrUpdateSwapchainFB") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(hooked_xrUpdateSwapchainFB);
        return XR_SUCCESS;
    }

    if (!g_next_get_proc_addr) return XR_ERROR_FUNCTION_UNSUPPORTED;
    return g_next_get_proc_addr(instance, name, function);
}

XrResult hooked_xrCreateApiLayerInstance(
    const XrInstanceCreateInfo* info,
    const XrApiLayerCreateInfo* layerInfo,
    XrInstance* instance) {
    if (!info || !layerInfo || !layerInfo->nextInfo) return XR_ERROR_VALIDATION_FAILURE;

    auto* next_info = static_cast<XrApiLayerNextInfo*>(layerInfo->nextInfo);
    g_next_get_proc_addr = next_info->nextGetInstanceProcAddr;

    std::vector<const char*> filtered_exts;
    if (info->enabledExtensionNames && info->enabledExtensionCount > 0) {
        for (uint32_t i = 0; i < info->enabledExtensionCount; ++i) {
            const char* ext = info->enabledExtensionNames[i];
            if (g_pkg_config.ignore_unsupported_fb_ext && is_meta_extension(ext)) {
                PQB_HOOK(TAG, "Filtered Meta OpenXR extension: %s", ext);
                continue;
            }
            filtered_exts.push_back(ext);
        }
    }

    XrInstanceCreateInfo modified = *info;
    modified.enabledExtensionCount = static_cast<uint32_t>(filtered_exts.size());
    modified.enabledExtensionNames = filtered_exts.empty() ? nullptr : filtered_exts.data();

    XrApiLayerCreateInfo next_layer_info = *layerInfo;
    next_layer_info.nextInfo = next_info->next;

    using PFN_xrCreateApiLayerInstance = XrResult (*)(const XrInstanceCreateInfo*, const XrApiLayerCreateInfo*, XrInstance*);
    auto next_create = reinterpret_cast<PFN_xrCreateApiLayerInstance>(next_info->nextCreateApiLayerInstance);
    XrResult res = next_create(&modified, &next_layer_info, instance);

    if (res == XR_SUCCESS && instance && *instance && g_next_get_proc_addr) {
        g_next_get_proc_addr(*instance, "xrStringToPath", reinterpret_cast<PFN_xrVoidFunction*>(&g_next_string_to_path));
        g_next_get_proc_addr(*instance, "xrPathToString", reinterpret_cast<PFN_xrVoidFunction*>(&g_next_path_to_string));
    }

    return res;
}

} // namespace

extern "C" {

__attribute__((visibility("default")))
void pqb_openxr_set_config(const pqb::PackageConfig* cfg) {
    if (cfg) {
        std::lock_guard<std::mutex> lock(g_layer_mutex);
        g_pkg_config = *cfg;
    }
}

__attribute__((visibility("default")))
XrResult xrNegotiateLoaderApiLayerInterface(
    const void* loaderInfo,
    const char* layerName,
    XrNegotiateApiLayerRequest* apiLayerRequest) {
    (void)loaderInfo;
    (void)layerName;
    if (!apiLayerRequest) return XR_ERROR_VALIDATION_FAILURE;

    apiLayerRequest->layerInterfaceVersion = 1;
    apiLayerRequest->layerApiVersion = (1ULL << 48);
    apiLayerRequest->getInstanceProcAddr = hooked_xrGetInstanceProcAddr;
    apiLayerRequest->createApiLayerInstance = hooked_xrCreateApiLayerInstance;
    PQB_INFO(TAG, "xrNegotiateLoaderApiLayerInterface succeeded");
    return XR_SUCCESS;
}

} // extern "C"
