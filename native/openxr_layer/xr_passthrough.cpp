#include "xr_passthrough.hpp"

#include "logger.hpp"
#include "xr_event_queue.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace pqb {

namespace {

constexpr const char* kLogTag = "XR_PASSTHROUGH";
constexpr uint32_t kMaxStructChainDepth = 64;

constexpr uint64_t kSyntheticHandleBase = 0x5054000000000001ULL;
constexpr uint64_t kSyntheticHandlePrefixMask = 0xFFFF000000000000ULL;
constexpr uint64_t kSyntheticHandlePrefix = 0x5054000000000000ULL;

// ============================================================================
// OpenXR Function Pointer Typedefs
// ============================================================================

using PFN_xrCreatePassthroughFB = XrResult (*)(XrSession,
                                               const XrPassthroughCreateInfoFB*,
                                               XrPassthroughFB*);
using PFN_xrDestroyPassthroughFB = XrResult (*)(XrPassthroughFB);
using PFN_xrPassthroughStartFB = XrResult (*)(XrPassthroughFB);
using PFN_xrPassthroughPauseFB = XrResult (*)(XrPassthroughFB);

using PFN_xrCreatePassthroughLayerFB = XrResult (*)(XrSession,
                                                    const XrPassthroughLayerCreateInfoFB*,
                                                    XrPassthroughLayerFB*);
using PFN_xrDestroyPassthroughLayerFB = XrResult (*)(XrPassthroughLayerFB);
using PFN_xrPassthroughLayerPauseFB = XrResult (*)(XrPassthroughLayerFB);
using PFN_xrPassthroughLayerResumeFB = XrResult (*)(XrPassthroughLayerFB);
using PFN_xrPassthroughLayerSetStyleFB = XrResult (*)(XrPassthroughLayerFB,
                                                      const XrPassthroughStyleFB*);

using PFN_xrPassthroughLayerSetKeyboardHandsIntensityFB =
    XrResult (*)(XrPassthroughLayerFB, const XrPassthroughKeyboardHandsIntensityFB*);

using PFN_xrGetPassthroughPreferencesMETA = XrResult (*)(XrSession,
                                                         XrPassthroughPreferencesMETA*);

using PFN_xrCreateTriangleMeshFB = XrResult (*)(XrSession,
                                                const XrTriangleMeshCreateInfoFB*,
                                                XrTriangleMeshFB*);
using PFN_xrDestroyTriangleMeshFB = XrResult (*)(XrTriangleMeshFB);
using PFN_xrTriangleMeshGetVertexBufferFB = XrResult (*)(XrTriangleMeshFB, XrVector3f**);
using PFN_xrTriangleMeshGetIndexBufferFB = XrResult (*)(XrTriangleMeshFB, uint32_t**);
using PFN_xrTriangleMeshBeginUpdateFB = XrResult (*)(XrTriangleMeshFB);
using PFN_xrTriangleMeshEndUpdateFB = XrResult (*)(XrTriangleMeshFB, uint32_t, uint32_t);
using PFN_xrTriangleMeshBeginVertexBufferUpdateFB = XrResult (*)(XrTriangleMeshFB, uint32_t*);

using PFN_xrCreateGeometryInstanceFB = XrResult (*)(XrSession,
                                                    const XrGeometryInstanceCreateInfoFB*,
                                                    XrGeometryInstanceFB*);
using PFN_xrDestroyGeometryInstanceFB = XrResult (*)(XrGeometryInstanceFB);
using PFN_xrGeometryInstanceSetTransformFB = XrResult (*)(XrGeometryInstanceFB,
                                                          const XrGeometryInstanceTransformFB*);

// Pxr SeeThrough runtime bridge (resolved dynamically via RTLD_NOLOAD, never DT_NEEDED)
using PFN_Pxr_SetSeeThroughBackground = void (*)(bool);
using PFN_Pxr_SetSeeThroughVisible = void (*)(bool);

struct NativePassthroughProcs {
    PFN_xrCreatePassthroughFB create_passthrough = nullptr;
    PFN_xrDestroyPassthroughFB destroy_passthrough = nullptr;
    PFN_xrPassthroughStartFB passthrough_start = nullptr;
    PFN_xrPassthroughPauseFB passthrough_pause = nullptr;
    PFN_xrCreatePassthroughLayerFB create_passthrough_layer = nullptr;
    PFN_xrDestroyPassthroughLayerFB destroy_passthrough_layer = nullptr;
    PFN_xrPassthroughLayerPauseFB passthrough_layer_pause = nullptr;
    PFN_xrPassthroughLayerResumeFB passthrough_layer_resume = nullptr;
    PFN_xrPassthroughLayerSetStyleFB passthrough_layer_set_style = nullptr;
    PFN_xrPassthroughLayerSetKeyboardHandsIntensityFB set_keyboard_hands_intensity = nullptr;
    PFN_xrGetPassthroughPreferencesMETA get_passthrough_preferences = nullptr;
    PFN_xrCreateTriangleMeshFB create_triangle_mesh = nullptr;
    PFN_xrDestroyTriangleMeshFB destroy_triangle_mesh = nullptr;
    PFN_xrTriangleMeshGetVertexBufferFB triangle_mesh_get_vertex_buffer = nullptr;
    PFN_xrTriangleMeshGetIndexBufferFB triangle_mesh_get_index_buffer = nullptr;
    PFN_xrTriangleMeshBeginUpdateFB triangle_mesh_begin_update = nullptr;
    PFN_xrTriangleMeshEndUpdateFB triangle_mesh_end_update = nullptr;
    PFN_xrTriangleMeshBeginVertexBufferUpdateFB triangle_mesh_begin_vertex_update = nullptr;
    PFN_xrCreateGeometryInstanceFB create_geometry_instance = nullptr;
    PFN_xrDestroyGeometryInstanceFB destroy_geometry_instance = nullptr;
    PFN_xrGeometryInstanceSetTransformFB geometry_instance_set_transform = nullptr;
};

struct SyntheticPassthrough {
    XrSession session = XR_NULL_HANDLE;
    XrPassthroughFlagsFB flags = 0;
    bool running = false;
};

struct SyntheticPassthroughLayer {
    XrSession session = XR_NULL_HANDLE;
    XrPassthroughFB passthrough = XR_NULL_HANDLE;
    XrPassthroughFlagsFB flags = 0;
    XrPassthroughLayerPurposeFB purpose = XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB;
    bool paused = true;
    float opacity = 1.0f;
    XrColor4f edge_color{0.0f, 0.0f, 0.0f, 0.0f};
    float left_keyboard_hand_intensity = 1.0f;
    float right_keyboard_hand_intensity = 1.0f;
};

struct SyntheticTriangleMesh {
    XrSession session = XR_NULL_HANDLE;
    XrTriangleMeshFlagsFB flags = 0;
    XrWindingOrderFB winding_order = XR_WINDING_ORDER_UNKNOWN_FB;
    std::vector<XrVector3f> vertices;
    std::vector<uint32_t> indices;
    uint32_t active_vertex_count = 0;
    uint32_t active_triangle_count = 0;
    bool updating = false;
    bool vertex_only_update = false;
};

struct SyntheticGeometryInstance {
    XrSession session = XR_NULL_HANDLE;
    XrPassthroughLayerFB layer = XR_NULL_HANDLE;
    XrTriangleMeshFB mesh = XR_NULL_HANDLE;
    XrSpace base_space = XR_NULL_HANDLE;
    XrPosef pose{{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
    XrVector3f scale{1.0f, 1.0f, 1.0f};
};

// ============================================================================
// Module Global State
// ============================================================================

std::mutex g_state_mutex;
std::mutex g_pxr_mutex;

std::atomic<uint64_t> g_next_synthetic_handle{kSyntheticHandleBase};

PassthroughMode g_passthrough_mode = PassthroughMode::AUTO;

XrInstance g_instance = XR_NULL_HANDLE;
PFN_xrGetInstanceProcAddr g_gipa = nullptr;

bool g_native_passthrough_supported = false;
bool g_native_keyboard_hands_supported = false;
bool g_native_triangle_mesh_supported = false;
bool g_native_preferences_supported = false;

NativePassthroughProcs g_native_procs{};

std::unordered_map<XrPassthroughFB, SyntheticPassthrough> g_passthroughs;
std::unordered_map<XrPassthroughLayerFB, SyntheticPassthroughLayer> g_layers;
std::unordered_map<XrTriangleMeshFB, SyntheticTriangleMesh> g_meshes;
std::unordered_map<XrGeometryInstanceFB, SyntheticGeometryInstance> g_geometry_instances;

bool g_seethrough_active = false;
void* g_pxr_lib_handle = nullptr;
PFN_Pxr_SetSeeThroughBackground g_pxr_set_seethrough_bg = nullptr;
PFN_Pxr_SetSeeThroughVisible g_pxr_set_seethrough_visible = nullptr;
bool g_pxr_resolve_attempted = false;
bool g_pxr_warned_missing = false;

constexpr uint32_t kMaxTriangleMeshVertices = 1u << 20;   // 1M vertices
constexpr uint32_t kMaxTriangleMeshTriangles = 1u << 20;  // 1M triangles

// ============================================================================
// Internal Helpers
// ============================================================================

uint64_t alloc_synthetic_handle() {
    return g_next_synthetic_handle.fetch_add(1, std::memory_order_relaxed);
}

bool is_synthetic_handle(uint64_t handle) {
    return (handle & kSyntheticHandlePrefixMask) == kSyntheticHandlePrefix;
}

template <typename FnT>
void resolve_native_proc(PFN_xrGetInstanceProcAddr gipa,
                         XrInstance instance,
                         const char* name,
                         FnT& out_fn) {
    out_fn = nullptr;
    if (gipa == nullptr || instance == XR_NULL_HANDLE) {
        return;
    }
    PFN_xrVoidFunction fn = nullptr;
    if (gipa(instance, name, &fn) == XR_SUCCESS && fn != nullptr) {
        out_fn = reinterpret_cast<FnT>(fn);
    }
}

void enqueue_passthrough_state_changed(XrPassthroughStateChangedFlagsFB flags) {
    XrEventDataPassthroughStateChangedFB ev{};
    ev.type = XR_TYPE_EVENT_DATA_PASSTHROUGH_STATE_CHANGED_FB;
    ev.next = nullptr;
    ev.flags = flags;
    xr_event_queue_push(&ev, sizeof(ev));
}

void enqueue_layer_resumed_event(XrPassthroughLayerFB layer) {
    XrEventDataPassthroughLayerResumedMETA ev{};
    ev.type = XR_TYPE_EVENT_DATA_PASSTHROUGH_LAYER_RESUMED_META;
    ev.next = nullptr;
    ev.layer = layer;
    xr_event_queue_push(&ev, sizeof(ev));
}

void resolve_pxr_seethrough_locked() {
    if (g_pxr_set_seethrough_bg != nullptr || g_pxr_set_seethrough_visible != nullptr) {
        return;
    }
    if (g_pxr_resolve_attempted) {
        return;
    }
    g_pxr_resolve_attempted = true;

    if (g_pxr_lib_handle == nullptr) {
        g_pxr_lib_handle = dlopen("libpqb_pxr_api.so", RTLD_NOW | RTLD_NOLOAD);
        if (g_pxr_lib_handle == nullptr) {
            g_pxr_lib_handle = dlopen("libpxr_api.so", RTLD_NOW | RTLD_NOLOAD);
        }
    }

    if (g_pxr_lib_handle == nullptr) {
        if (!g_pxr_warned_missing) {
            g_pxr_warned_missing = true;
            PQB_INFO(kLogTag,
                     "Pxr SeeThrough library not loaded yet (libpqb_pxr_api.so / libpxr_api.so)");
        }
        return;
    }

    g_pxr_set_seethrough_bg = reinterpret_cast<PFN_Pxr_SetSeeThroughBackground>(
        dlsym(g_pxr_lib_handle, "Pxr_SetSeeThroughBackground"));
    g_pxr_set_seethrough_visible = reinterpret_cast<PFN_Pxr_SetSeeThroughVisible>(
        dlsym(g_pxr_lib_handle, "Pxr_SetSeeThroughVisible"));

    PQB_INFO(kLogTag,
             "Resolved Pxr SeeThrough bridge: SetSeeThroughBackground=%p SetSeeThroughVisible=%p",
             reinterpret_cast<void*>(g_pxr_set_seethrough_bg),
             reinterpret_cast<void*>(g_pxr_set_seethrough_visible));
}

void apply_pxr_seethrough(bool enable) {
    std::lock_guard<std::mutex> pxr_lock(g_pxr_mutex);
    resolve_pxr_seethrough_locked();

    if (g_pxr_set_seethrough_bg != nullptr) {
        g_pxr_set_seethrough_bg(enable);
    }
    if (g_pxr_set_seethrough_visible != nullptr) {
        g_pxr_set_seethrough_visible(enable);
    }

    PQB_HOOK(kLogTag, "Emulated Pxr SeeThrough -> %s", enable ? "ENABLED" : "DISABLED");
}

// Computes whether emulated Pxr SeeThrough should be active.
// Returns true if the desired state changed and outputs the new desired state.
bool compute_seethrough_transition_locked(bool* out_new_state) {
    bool desired = false;

    if (g_passthrough_mode == PassthroughMode::DISABLED) {
        desired = false;
    } else if (g_passthrough_mode == PassthroughMode::FORCE_ON && !g_passthroughs.empty()) {
        desired = true;
    } else {
        for (const auto& [pt_handle, pt] : g_passthroughs) {
            if (!pt.running) {
                continue;
            }
            bool has_layers = false;
            bool has_active_layer = false;
            for (const auto& [layer_handle, layer] : g_layers) {
                if (layer.passthrough == pt_handle) {
                    has_layers = true;
                    if (!layer.paused) {
                        has_active_layer = true;
                        break;
                    }
                }
            }
            if (!has_layers || has_active_layer) {
                desired = true;
                break;
            }
        }
    }

    if (desired == g_seethrough_active) {
        return false;
    }
    g_seethrough_active = desired;
    if (out_new_state != nullptr) {
        *out_new_state = desired;
    }
    return true;
}

bool should_use_native_passthrough_locked() {
    return g_native_passthrough_supported && g_passthrough_mode != PassthroughMode::DISABLED;
}

// ============================================================================
// OpenXR Hook Implementations: XR_FB_passthrough
// ============================================================================

XrResult hook_xrCreatePassthroughFB(XrSession session,
                                    const XrPassthroughCreateInfoFB* createInfo,
                                    XrPassthroughFB* outPassthrough) {
    if (createInfo == nullptr || outPassthrough == nullptr ||
        createInfo->type != XR_TYPE_PASSTHROUGH_CREATE_INFO_FB) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrCreatePassthroughFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        if (should_use_native_passthrough_locked()) {
            native_fn = g_native_procs.create_passthrough;
        }
    }

    if (native_fn != nullptr) {
        return native_fn(session, createInfo, outPassthrough);
    }

    const XrPassthroughFB handle = alloc_synthetic_handle();
    const bool start_running =
        (createInfo->flags & XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB) != 0;

    bool seethrough_changed = false;
    bool seethrough_target = false;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        SyntheticPassthrough state{};
        state.session = session;
        state.flags = createInfo->flags;
        state.running = start_running;
        g_passthroughs.emplace(handle, state);
        seethrough_changed = compute_seethrough_transition_locked(&seethrough_target);
    }

    *outPassthrough = handle;
    if (seethrough_changed) {
        apply_pxr_seethrough(seethrough_target);
    }
    if (start_running) {
        enqueue_passthrough_state_changed(0);
    }

    PQB_HOOK(kLogTag,
             "xrCreatePassthroughFB (emulated): handle=0x%llx flags=0x%llx running=%d",
             static_cast<unsigned long long>(handle),
             static_cast<unsigned long long>(createInfo->flags),
             start_running ? 1 : 0);
    return XR_SUCCESS;
}

XrResult hook_xrDestroyPassthroughFB(XrPassthroughFB passthrough) {
    if (passthrough == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }

    PFN_xrDestroyPassthroughFB native_fn = nullptr;
    bool found_synthetic = false;
    bool seethrough_changed = false;
    bool seethrough_target = false;

    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_passthroughs.find(passthrough);
        if (it != g_passthroughs.end()) {
            found_synthetic = true;
            g_passthroughs.erase(it);

            for (auto layer_it = g_layers.begin(); layer_it != g_layers.end();) {
                if (layer_it->second.passthrough == passthrough) {
                    const XrPassthroughLayerFB dead_layer = layer_it->first;
                    for (auto gi_it = g_geometry_instances.begin();
                         gi_it != g_geometry_instances.end();) {
                        if (gi_it->second.layer == dead_layer) {
                            gi_it = g_geometry_instances.erase(gi_it);
                        } else {
                            ++gi_it;
                        }
                    }
                    layer_it = g_layers.erase(layer_it);
                } else {
                    ++layer_it;
                }
            }

            seethrough_changed = compute_seethrough_transition_locked(&seethrough_target);
        } else {
            native_fn = g_native_procs.destroy_passthrough;
        }
    }

    if (found_synthetic) {
        if (seethrough_changed) {
            apply_pxr_seethrough(seethrough_target);
        }
        PQB_HOOK(kLogTag,
                 "xrDestroyPassthroughFB (emulated): handle=0x%llx",
                 static_cast<unsigned long long>(passthrough));
        return XR_SUCCESS;
    }

    if (native_fn != nullptr) {
        return native_fn(passthrough);
    }
    return XR_ERROR_HANDLE_INVALID;
}

XrResult hook_xrPassthroughStartFB(XrPassthroughFB passthrough) {
    if (passthrough == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }

    PFN_xrPassthroughStartFB native_fn = nullptr;
    bool found_synthetic = false;
    bool seethrough_changed = false;
    bool seethrough_target = false;
    std::vector<XrPassthroughLayerFB> resumed_layers;

    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_passthroughs.find(passthrough);
        if (it != g_passthroughs.end()) {
            found_synthetic = true;
            it->second.running = true;
            for (const auto& [layer_handle, layer] : g_layers) {
                if (layer.passthrough == passthrough && !layer.paused) {
                    resumed_layers.push_back(layer_handle);
                }
            }
            seethrough_changed = compute_seethrough_transition_locked(&seethrough_target);
        } else if (should_use_native_passthrough_locked()) {
            native_fn = g_native_procs.passthrough_start;
        } else if (g_native_passthrough_supported &&
                   g_passthrough_mode == PassthroughMode::DISABLED) {
            return XR_SUCCESS;
        }
    }

    if (found_synthetic) {
        if (seethrough_changed) {
            apply_pxr_seethrough(seethrough_target);
        }
        enqueue_passthrough_state_changed(0);
        for (XrPassthroughLayerFB layer : resumed_layers) {
            enqueue_layer_resumed_event(layer);
        }
        PQB_HOOK(kLogTag,
                 "xrPassthroughStartFB (emulated): handle=0x%llx",
                 static_cast<unsigned long long>(passthrough));
        return XR_SUCCESS;
    }

    if (native_fn != nullptr) {
        return native_fn(passthrough);
    }
    return XR_ERROR_HANDLE_INVALID;
}

XrResult hook_xrPassthroughPauseFB(XrPassthroughFB passthrough) {
    if (passthrough == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }

    PFN_xrPassthroughPauseFB native_fn = nullptr;
    bool found_synthetic = false;
    bool seethrough_changed = false;
    bool seethrough_target = false;

    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_passthroughs.find(passthrough);
        if (it != g_passthroughs.end()) {
            found_synthetic = true;
            it->second.running = false;
            seethrough_changed = compute_seethrough_transition_locked(&seethrough_target);
        } else {
            native_fn = g_native_procs.passthrough_pause;
        }
    }

    if (found_synthetic) {
        if (seethrough_changed) {
            apply_pxr_seethrough(seethrough_target);
        }
        enqueue_passthrough_state_changed(0);
        PQB_HOOK(kLogTag,
                 "xrPassthroughPauseFB (emulated): handle=0x%llx",
                 static_cast<unsigned long long>(passthrough));
        return XR_SUCCESS;
    }

    if (native_fn != nullptr) {
        return native_fn(passthrough);
    }
    return XR_ERROR_HANDLE_INVALID;
}

XrResult hook_xrCreatePassthroughLayerFB(XrSession session,
                                         const XrPassthroughLayerCreateInfoFB* createInfo,
                                         XrPassthroughLayerFB* outLayer) {
    if (createInfo == nullptr || outLayer == nullptr ||
        createInfo->type != XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if (createInfo->passthrough == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }

    PFN_xrCreatePassthroughLayerFB native_fn = nullptr;
    bool is_keyboard_hands_purpose =
        createInfo->purpose == XR_PASSTHROUGH_LAYER_PURPOSE_TRACKED_KEYBOARD_HANDS_FB ||
        createInfo->purpose == XR_PASSTHROUGH_LAYER_PURPOSE_TRACKED_KEYBOARD_MASKED_HANDS_FB;
    bool native_kb_supported = false;

    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        native_kb_supported = g_native_keyboard_hands_supported;
        if (should_use_native_passthrough_locked() &&
            !is_synthetic_handle(createInfo->passthrough)) {
            native_fn = g_native_procs.create_passthrough_layer;
        }
    }

    if (native_fn != nullptr) {
        XrResult res = native_fn(session, createInfo, outLayer);
        if (res == XR_SUCCESS || !(is_keyboard_hands_purpose && !native_kb_supported)) {
            return res;
        }
        PQB_INFO(kLogTag,
                 "Native xrCreatePassthroughLayerFB rejected keyboard hands purpose (%d), "
                 "falling back to synthetic layer",
                 res);
    }

    const XrPassthroughLayerFB handle = alloc_synthetic_handle();
    const bool start_running =
        (createInfo->flags & XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB) != 0;

    bool seethrough_changed = false;
    bool seethrough_target = false;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        if (g_passthroughs.find(createInfo->passthrough) == g_passthroughs.end()) {
            return XR_ERROR_HANDLE_INVALID;
        }
        SyntheticPassthroughLayer layer{};
        layer.session = session;
        layer.passthrough = createInfo->passthrough;
        layer.flags = createInfo->flags;
        layer.purpose = createInfo->purpose;
        layer.paused = !start_running;
        g_layers.emplace(handle, layer);
        seethrough_changed = compute_seethrough_transition_locked(&seethrough_target);
    }

    *outLayer = handle;
    if (seethrough_changed) {
        apply_pxr_seethrough(seethrough_target);
    }
    if (start_running) {
        enqueue_layer_resumed_event(handle);
    }

    PQB_HOOK(kLogTag,
             "xrCreatePassthroughLayerFB (emulated): handle=0x%llx pt=0x%llx purpose=%d running=%d",
             static_cast<unsigned long long>(handle),
             static_cast<unsigned long long>(createInfo->passthrough),
             createInfo->purpose,
             start_running ? 1 : 0);
    return XR_SUCCESS;
}

XrResult hook_xrDestroyPassthroughLayerFB(XrPassthroughLayerFB layer) {
    if (layer == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }

    PFN_xrDestroyPassthroughLayerFB native_fn = nullptr;
    bool found_synthetic = false;
    bool seethrough_changed = false;
    bool seethrough_target = false;

    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_layers.find(layer);
        if (it != g_layers.end()) {
            found_synthetic = true;
            g_layers.erase(it);
            for (auto gi_it = g_geometry_instances.begin();
                 gi_it != g_geometry_instances.end();) {
                if (gi_it->second.layer == layer) {
                    gi_it = g_geometry_instances.erase(gi_it);
                } else {
                    ++gi_it;
                }
            }
            seethrough_changed = compute_seethrough_transition_locked(&seethrough_target);
        } else {
            native_fn = g_native_procs.destroy_passthrough_layer;
        }
    }

    if (found_synthetic) {
        if (seethrough_changed) {
            apply_pxr_seethrough(seethrough_target);
        }
        PQB_HOOK(kLogTag,
                 "xrDestroyPassthroughLayerFB (emulated): handle=0x%llx",
                 static_cast<unsigned long long>(layer));
        return XR_SUCCESS;
    }

    if (native_fn != nullptr) {
        return native_fn(layer);
    }
    return XR_ERROR_HANDLE_INVALID;
}

XrResult hook_xrPassthroughLayerPauseFB(XrPassthroughLayerFB layer) {
    if (layer == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }

    PFN_xrPassthroughLayerPauseFB native_fn = nullptr;
    bool found_synthetic = false;
    bool seethrough_changed = false;
    bool seethrough_target = false;

    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_layers.find(layer);
        if (it != g_layers.end()) {
            found_synthetic = true;
            it->second.paused = true;
            seethrough_changed = compute_seethrough_transition_locked(&seethrough_target);
        } else {
            native_fn = g_native_procs.passthrough_layer_pause;
        }
    }

    if (found_synthetic) {
        if (seethrough_changed) {
            apply_pxr_seethrough(seethrough_target);
        }
        PQB_HOOK(kLogTag,
                 "xrPassthroughLayerPauseFB (emulated): handle=0x%llx",
                 static_cast<unsigned long long>(layer));
        return XR_SUCCESS;
    }

    if (native_fn != nullptr) {
        return native_fn(layer);
    }
    return XR_ERROR_HANDLE_INVALID;
}

XrResult hook_xrPassthroughLayerResumeFB(XrPassthroughLayerFB layer) {
    if (layer == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }

    PFN_xrPassthroughLayerResumeFB native_fn = nullptr;
    bool found_synthetic = false;
    bool seethrough_changed = false;
    bool seethrough_target = false;

    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_layers.find(layer);
        if (it != g_layers.end()) {
            found_synthetic = true;
            it->second.paused = false;
            seethrough_changed = compute_seethrough_transition_locked(&seethrough_target);
        } else if (should_use_native_passthrough_locked()) {
            native_fn = g_native_procs.passthrough_layer_resume;
        } else if (g_native_passthrough_supported &&
                   g_passthrough_mode == PassthroughMode::DISABLED) {
            return XR_SUCCESS;
        }
    }

    if (found_synthetic) {
        if (seethrough_changed) {
            apply_pxr_seethrough(seethrough_target);
        }
        enqueue_layer_resumed_event(layer);
        PQB_HOOK(kLogTag,
                 "xrPassthroughLayerResumeFB (emulated): handle=0x%llx",
                 static_cast<unsigned long long>(layer));
        return XR_SUCCESS;
    }

    if (native_fn != nullptr) {
        return native_fn(layer);
    }
    return XR_ERROR_HANDLE_INVALID;
}

XrResult hook_xrPassthroughLayerSetStyleFB(XrPassthroughLayerFB layer,
                                           const XrPassthroughStyleFB* style) {
    if (layer == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (style == nullptr || style->type != XR_TYPE_PASSTHROUGH_STYLE_FB) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrPassthroughLayerSetStyleFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_layers.find(layer);
        if (it != g_layers.end()) {
            it->second.opacity = style->textureOpacityFactor;
            it->second.edge_color = style->edgeColor;
            return XR_SUCCESS;
        }
        if (should_use_native_passthrough_locked()) {
            native_fn = g_native_procs.passthrough_layer_set_style;
        } else if (g_native_passthrough_supported &&
                   g_passthrough_mode == PassthroughMode::DISABLED) {
            return XR_SUCCESS;
        }
    }

    if (native_fn != nullptr) {
        return native_fn(layer, style);
    }
    return XR_ERROR_HANDLE_INVALID;
}

// ============================================================================
// OpenXR Hook Implementations: XR_FB_passthrough_keyboard_hands
// ============================================================================

XrResult hook_xrPassthroughLayerSetKeyboardHandsIntensityFB(
    XrPassthroughLayerFB layer,
    const XrPassthroughKeyboardHandsIntensityFB* intensity) {
    if (layer == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (intensity == nullptr ||
        intensity->type != XR_TYPE_PASSTHROUGH_KEYBOARD_HANDS_INTENSITY_FB) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrPassthroughLayerSetKeyboardHandsIntensityFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_layers.find(layer);
        if (it != g_layers.end()) {
            it->second.left_keyboard_hand_intensity = intensity->leftHandIntensity;
            it->second.right_keyboard_hand_intensity = intensity->rightHandIntensity;
            return XR_SUCCESS;
        }
        if (g_native_keyboard_hands_supported &&
            g_passthrough_mode != PassthroughMode::DISABLED &&
            !is_synthetic_handle(layer)) {
            native_fn = g_native_procs.set_keyboard_hands_intensity;
        }
    }

    if (native_fn != nullptr) {
        return native_fn(layer, intensity);
    }
    return XR_SUCCESS;
}

// ============================================================================
// OpenXR Hook Implementations: XR_META_passthrough_preferences
// ============================================================================

XrResult hook_xrGetPassthroughPreferencesMETA(XrSession session,
                                              XrPassthroughPreferencesMETA* preferences) {
    if (preferences == nullptr || preferences->type != XR_TYPE_PASSTHROUGH_PREFERENCES_META) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrGetPassthroughPreferencesMETA native_fn = nullptr;
    PassthroughMode mode = PassthroughMode::AUTO;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        mode = g_passthrough_mode;
        if (g_native_preferences_supported && mode != PassthroughMode::DISABLED) {
            native_fn = g_native_procs.get_passthrough_preferences;
        }
    }

    if (native_fn != nullptr) {
        XrResult res = native_fn(session, preferences);
        if (res == XR_SUCCESS && mode == PassthroughMode::FORCE_ON) {
            preferences->flags |= XR_PASSTHROUGH_PREFERENCE_DEFAULT_TO_ACTIVE_BIT_META;
        }
        return res;
    }

    preferences->flags = (mode == PassthroughMode::FORCE_ON)
                             ? XR_PASSTHROUGH_PREFERENCE_DEFAULT_TO_ACTIVE_BIT_META
                             : 0;
    return XR_SUCCESS;
}

// ============================================================================
// OpenXR Hook Implementations: XR_FB_triangle_mesh
// ============================================================================

XrResult hook_xrCreateTriangleMeshFB(XrSession session,
                                     const XrTriangleMeshCreateInfoFB* createInfo,
                                     XrTriangleMeshFB* outTriangleMesh) {
    if (createInfo == nullptr || outTriangleMesh == nullptr ||
        createInfo->type != XR_TYPE_TRIANGLE_MESH_CREATE_INFO_FB) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if (createInfo->vertexCount > kMaxTriangleMeshVertices ||
        createInfo->triangleCount > kMaxTriangleMeshTriangles) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if ((createInfo->vertexCount > 0 && createInfo->vertexBuffer == nullptr) ||
        (createInfo->triangleCount > 0 && createInfo->indexBuffer == nullptr)) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrCreateTriangleMeshFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        if (g_native_triangle_mesh_supported) {
            native_fn = g_native_procs.create_triangle_mesh;
        }
    }

    if (native_fn != nullptr) {
        return native_fn(session, createInfo, outTriangleMesh);
    }

    SyntheticTriangleMesh mesh{};
    mesh.session = session;
    mesh.flags = createInfo->flags;
    mesh.winding_order = createInfo->windingOrder;
    mesh.active_vertex_count = createInfo->vertexCount;
    mesh.active_triangle_count = createInfo->triangleCount;

    mesh.vertices.resize(createInfo->vertexCount);
    if (createInfo->vertexBuffer != nullptr && createInfo->vertexCount > 0) {
        std::memcpy(mesh.vertices.data(),
                    createInfo->vertexBuffer,
                    static_cast<size_t>(createInfo->vertexCount) * sizeof(XrVector3f));
    }

    const size_t index_count = static_cast<size_t>(createInfo->triangleCount) * 3;
    mesh.indices.resize(index_count);
    if (createInfo->indexBuffer != nullptr && index_count > 0) {
        std::memcpy(mesh.indices.data(),
                    createInfo->indexBuffer,
                    index_count * sizeof(uint32_t));
    }

    const XrTriangleMeshFB handle = alloc_synthetic_handle();
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_meshes.emplace(handle, std::move(mesh));
    }

    *outTriangleMesh = handle;
    return XR_SUCCESS;
}

XrResult hook_xrDestroyTriangleMeshFB(XrTriangleMeshFB mesh) {
    if (mesh == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }

    PFN_xrDestroyTriangleMeshFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_meshes.find(mesh);
        if (it != g_meshes.end()) {
            g_meshes.erase(it);
            return XR_SUCCESS;
        }
        native_fn = g_native_procs.destroy_triangle_mesh;
    }

    if (native_fn != nullptr) {
        return native_fn(mesh);
    }
    return XR_ERROR_HANDLE_INVALID;
}

XrResult hook_xrTriangleMeshGetVertexBufferFB(XrTriangleMeshFB mesh,
                                              XrVector3f** outVertexBuffer) {
    if (mesh == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (outVertexBuffer == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrTriangleMeshGetVertexBufferFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_meshes.find(mesh);
        if (it != g_meshes.end()) {
            *outVertexBuffer =
                it->second.vertices.empty() ? nullptr : it->second.vertices.data();
            return XR_SUCCESS;
        }
        native_fn = g_native_procs.triangle_mesh_get_vertex_buffer;
    }

    if (native_fn != nullptr) {
        return native_fn(mesh, outVertexBuffer);
    }
    return XR_ERROR_HANDLE_INVALID;
}

XrResult hook_xrTriangleMeshGetIndexBufferFB(XrTriangleMeshFB mesh,
                                             uint32_t** outIndexBuffer) {
    if (mesh == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (outIndexBuffer == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrTriangleMeshGetIndexBufferFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_meshes.find(mesh);
        if (it != g_meshes.end()) {
            *outIndexBuffer = it->second.indices.empty() ? nullptr : it->second.indices.data();
            return XR_SUCCESS;
        }
        native_fn = g_native_procs.triangle_mesh_get_index_buffer;
    }

    if (native_fn != nullptr) {
        return native_fn(mesh, outIndexBuffer);
    }
    return XR_ERROR_HANDLE_INVALID;
}

XrResult hook_xrTriangleMeshBeginUpdateFB(XrTriangleMeshFB mesh) {
    if (mesh == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }

    PFN_xrTriangleMeshBeginUpdateFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_meshes.find(mesh);
        if (it != g_meshes.end()) {
            if ((it->second.flags & XR_TRIANGLE_MESH_MUTABLE_BIT_FB) == 0) {
                return XR_ERROR_VALIDATION_FAILURE;
            }
            if (it->second.updating) {
                return XR_ERROR_CALL_ORDER_INVALID;
            }
            it->second.updating = true;
            it->second.vertex_only_update = false;
            return XR_SUCCESS;
        }
        native_fn = g_native_procs.triangle_mesh_begin_update;
    }

    if (native_fn != nullptr) {
        return native_fn(mesh);
    }
    return XR_ERROR_HANDLE_INVALID;
}

XrResult hook_xrTriangleMeshEndUpdateFB(XrTriangleMeshFB mesh,
                                        uint32_t vertexCount,
                                        uint32_t triangleCount) {
    if (mesh == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }

    PFN_xrTriangleMeshEndUpdateFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_meshes.find(mesh);
        if (it != g_meshes.end()) {
            if (!it->second.updating) {
                return XR_ERROR_CALL_ORDER_INVALID;
            }
            if (vertexCount > it->second.vertices.size() ||
                static_cast<size_t>(triangleCount) * 3 > it->second.indices.size()) {
                return XR_ERROR_VALIDATION_FAILURE;
            }
            it->second.active_vertex_count = vertexCount;
            it->second.active_triangle_count = triangleCount;
            it->second.updating = false;
            it->second.vertex_only_update = false;
            return XR_SUCCESS;
        }
        native_fn = g_native_procs.triangle_mesh_end_update;
    }

    if (native_fn != nullptr) {
        return native_fn(mesh, vertexCount, triangleCount);
    }
    return XR_ERROR_HANDLE_INVALID;
}

XrResult hook_xrTriangleMeshBeginVertexBufferUpdateFB(XrTriangleMeshFB mesh,
                                                      uint32_t* outVertexCount) {
    if (mesh == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (outVertexCount == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrTriangleMeshBeginVertexBufferUpdateFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_meshes.find(mesh);
        if (it != g_meshes.end()) {
            if ((it->second.flags & XR_TRIANGLE_MESH_MUTABLE_BIT_FB) == 0) {
                return XR_ERROR_VALIDATION_FAILURE;
            }
            if (it->second.updating) {
                return XR_ERROR_CALL_ORDER_INVALID;
            }
            it->second.updating = true;
            it->second.vertex_only_update = true;
            *outVertexCount = it->second.active_vertex_count;
            return XR_SUCCESS;
        }
        native_fn = g_native_procs.triangle_mesh_begin_vertex_update;
    }

    if (native_fn != nullptr) {
        return native_fn(mesh, outVertexCount);
    }
    return XR_ERROR_HANDLE_INVALID;
}

// ============================================================================
// OpenXR Hook Implementations: Geometry Instances (XR_FB_passthrough)
// ============================================================================

XrResult hook_xrCreateGeometryInstanceFB(XrSession session,
                                         const XrGeometryInstanceCreateInfoFB* createInfo,
                                         XrGeometryInstanceFB* outGeometryInstance) {
    if (createInfo == nullptr || outGeometryInstance == nullptr ||
        createInfo->type != XR_TYPE_GEOMETRY_INSTANCE_CREATE_INFO_FB) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrCreateGeometryInstanceFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        if (should_use_native_passthrough_locked() && g_native_triangle_mesh_supported &&
            !is_synthetic_handle(createInfo->layer) && !is_synthetic_handle(createInfo->mesh)) {
            native_fn = g_native_procs.create_geometry_instance;
        }
    }

    if (native_fn != nullptr) {
        return native_fn(session, createInfo, outGeometryInstance);
    }

    SyntheticGeometryInstance gi{};
    gi.session = session;
    gi.layer = createInfo->layer;
    gi.mesh = createInfo->mesh;
    gi.base_space = createInfo->baseSpace;
    gi.pose = createInfo->pose;
    gi.scale = createInfo->scale;

    const XrGeometryInstanceFB handle = alloc_synthetic_handle();
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_geometry_instances.emplace(handle, gi);
    }

    *outGeometryInstance = handle;
    return XR_SUCCESS;
}

XrResult hook_xrDestroyGeometryInstanceFB(XrGeometryInstanceFB instance) {
    if (instance == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }

    PFN_xrDestroyGeometryInstanceFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_geometry_instances.find(instance);
        if (it != g_geometry_instances.end()) {
            g_geometry_instances.erase(it);
            return XR_SUCCESS;
        }
        native_fn = g_native_procs.destroy_geometry_instance;
    }

    if (native_fn != nullptr) {
        return native_fn(instance);
    }
    return XR_ERROR_HANDLE_INVALID;
}

XrResult hook_xrGeometryInstanceSetTransformFB(
    XrGeometryInstanceFB instance,
    const XrGeometryInstanceTransformFB* transformation) {
    if (instance == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (transformation == nullptr ||
        transformation->type != XR_TYPE_GEOMETRY_INSTANCE_TRANSFORM_FB) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrGeometryInstanceSetTransformFB native_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        auto it = g_geometry_instances.find(instance);
        if (it != g_geometry_instances.end()) {
            it->second.base_space = transformation->baseSpace;
            it->second.pose = transformation->pose;
            it->second.scale = transformation->scale;
            return XR_SUCCESS;
        }
        native_fn = g_native_procs.geometry_instance_set_transform;
    }

    if (native_fn != nullptr) {
        return native_fn(instance, transformation);
    }
    return XR_ERROR_HANDLE_INVALID;
}

template <typename FnT>
void cache_orig_proc_locked(bool native_ext_supported, void* orig_fn, FnT& slot) {
    if (native_ext_supported && orig_fn != nullptr && slot == nullptr) {
        slot = reinterpret_cast<FnT>(orig_fn);
    }
}

}  // namespace

// ============================================================================
// Public API
// ============================================================================

void xr_passthrough_apply_config(const PackageConfig& cfg) {
    bool seethrough_changed = false;
    bool seethrough_target = false;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_passthrough_mode = cfg.passthrough_mode;
        seethrough_changed = compute_seethrough_transition_locked(&seethrough_target);
    }

    if (seethrough_changed) {
        apply_pxr_seethrough(seethrough_target);
    }

    PQB_INFO(kLogTag, "Applied passthrough config: mode=%d", static_cast<int>(cfg.passthrough_mode));
}

void xr_passthrough_on_instance_created(XrInstance instance,
                                        PFN_xrGetInstanceProcAddr gipa,
                                        bool native_passthrough_supported,
                                        bool native_keyboard_hands_supported,
                                        bool native_triangle_mesh_supported,
                                        bool native_preferences_supported) {
    NativePassthroughProcs procs{};
    if (instance != XR_NULL_HANDLE && gipa != nullptr) {
        if (native_passthrough_supported) {
            resolve_native_proc(gipa, instance, "xrCreatePassthroughFB", procs.create_passthrough);
            resolve_native_proc(gipa, instance, "xrDestroyPassthroughFB", procs.destroy_passthrough);
            resolve_native_proc(gipa, instance, "xrPassthroughStartFB", procs.passthrough_start);
            resolve_native_proc(gipa, instance, "xrPassthroughPauseFB", procs.passthrough_pause);
            resolve_native_proc(
                gipa, instance, "xrCreatePassthroughLayerFB", procs.create_passthrough_layer);
            resolve_native_proc(
                gipa, instance, "xrDestroyPassthroughLayerFB", procs.destroy_passthrough_layer);
            resolve_native_proc(
                gipa, instance, "xrPassthroughLayerPauseFB", procs.passthrough_layer_pause);
            resolve_native_proc(
                gipa, instance, "xrPassthroughLayerResumeFB", procs.passthrough_layer_resume);
            resolve_native_proc(
                gipa, instance, "xrPassthroughLayerSetStyleFB", procs.passthrough_layer_set_style);
            resolve_native_proc(
                gipa, instance, "xrCreateGeometryInstanceFB", procs.create_geometry_instance);
            resolve_native_proc(
                gipa, instance, "xrDestroyGeometryInstanceFB", procs.destroy_geometry_instance);
            resolve_native_proc(gipa,
                                instance,
                                "xrGeometryInstanceSetTransformFB",
                                procs.geometry_instance_set_transform);
        }

        if (native_keyboard_hands_supported) {
            resolve_native_proc(gipa,
                                instance,
                                "xrPassthroughLayerSetKeyboardHandsIntensityFB",
                                procs.set_keyboard_hands_intensity);
        }

        if (native_preferences_supported) {
            resolve_native_proc(gipa,
                                instance,
                                "xrGetPassthroughPreferencesMETA",
                                procs.get_passthrough_preferences);
        }

        if (native_triangle_mesh_supported) {
            resolve_native_proc(gipa, instance, "xrCreateTriangleMeshFB", procs.create_triangle_mesh);
            resolve_native_proc(
                gipa, instance, "xrDestroyTriangleMeshFB", procs.destroy_triangle_mesh);
            resolve_native_proc(gipa,
                                instance,
                                "xrTriangleMeshGetVertexBufferFB",
                                procs.triangle_mesh_get_vertex_buffer);
            resolve_native_proc(gipa,
                                instance,
                                "xrTriangleMeshGetIndexBufferFB",
                                procs.triangle_mesh_get_index_buffer);
            resolve_native_proc(
                gipa, instance, "xrTriangleMeshBeginUpdateFB", procs.triangle_mesh_begin_update);
            resolve_native_proc(
                gipa, instance, "xrTriangleMeshEndUpdateFB", procs.triangle_mesh_end_update);
            resolve_native_proc(gipa,
                                instance,
                                "xrTriangleMeshBeginVertexBufferUpdateFB",
                                procs.triangle_mesh_begin_vertex_update);
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_instance = instance;
        g_gipa = gipa;
        g_native_passthrough_supported = native_passthrough_supported;
        g_native_keyboard_hands_supported = native_keyboard_hands_supported;
        g_native_triangle_mesh_supported = native_triangle_mesh_supported;
        g_native_preferences_supported = native_preferences_supported;
        g_native_procs = procs;
    }
    {
        std::lock_guard<std::mutex> pxr_lock(g_pxr_mutex);
        g_pxr_resolve_attempted = false;
    }

    PQB_INFO(kLogTag,
             "Passthrough initialized: native[pt=%d kb_hands=%d tri_mesh=%d prefs=%d]",
             native_passthrough_supported ? 1 : 0,
             native_keyboard_hands_supported ? 1 : 0,
             native_triangle_mesh_supported ? 1 : 0,
             native_preferences_supported ? 1 : 0);
}

void xr_passthrough_on_instance_destroyed() {
    bool disable_seethrough = false;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_passthroughs.clear();
        g_layers.clear();
        g_meshes.clear();
        g_geometry_instances.clear();

        g_instance = XR_NULL_HANDLE;
        g_gipa = nullptr;
        g_native_passthrough_supported = false;
        g_native_keyboard_hands_supported = false;
        g_native_triangle_mesh_supported = false;
        g_native_preferences_supported = false;
        g_native_procs = {};

        if (g_seethrough_active) {
            g_seethrough_active = false;
            disable_seethrough = true;
        }
    }

    if (disable_seethrough) {
        apply_pxr_seethrough(false);
    }

    PQB_INFO(kLogTag, "Passthrough state reset on instance destroy");
}

void xr_passthrough_on_session_destroyed(XrSession session) {
    if (session == XR_NULL_HANDLE) {
        return;
    }

    bool seethrough_changed = false;
    bool seethrough_target = false;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);

        for (auto it = g_geometry_instances.begin(); it != g_geometry_instances.end();) {
            if (it->second.session == session) {
                it = g_geometry_instances.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = g_meshes.begin(); it != g_meshes.end();) {
            if (it->second.session == session) {
                it = g_meshes.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = g_layers.begin(); it != g_layers.end();) {
            if (it->second.session == session) {
                it = g_layers.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = g_passthroughs.begin(); it != g_passthroughs.end();) {
            if (it->second.session == session) {
                it = g_passthroughs.erase(it);
            } else {
                ++it;
            }
        }

        seethrough_changed = compute_seethrough_transition_locked(&seethrough_target);
    }

    if (seethrough_changed) {
        apply_pxr_seethrough(seethrough_target);
    }
}

void xr_passthrough_fill_system_properties(void* system_properties_next) {
    if (system_properties_next == nullptr) {
        return;
    }

    PassthroughMode mode = PassthroughMode::AUTO;
    bool native_pt = false;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        mode = g_passthrough_mode;
        native_pt = g_native_passthrough_supported;
    }

    auto* node = static_cast<XrBaseOutStructure*>(system_properties_next);
    uint32_t depth = 0;

    while (node != nullptr && depth < kMaxStructChainDepth) {
        if (node->type == XR_TYPE_SYSTEM_PASSTHROUGH_PROPERTIES_FB) {
            auto* props = reinterpret_cast<XrSystemPassthroughPropertiesFB*>(node);
            if (mode == PassthroughMode::DISABLED) {
                props->supportsPassthrough = XR_FALSE;
            } else if (!native_pt && props->supportsPassthrough == XR_FALSE) {
                props->supportsPassthrough = XR_TRUE;
            }
        } else if (node->type == XR_TYPE_SYSTEM_PASSTHROUGH_PROPERTIES2_FB) {
            auto* props2 = reinterpret_cast<XrSystemPassthroughProperties2FB*>(node);
            if (mode == PassthroughMode::DISABLED) {
                props2->capabilities = 0;
            } else if (!native_pt) {
                props2->capabilities |= XR_PASSTHROUGH_CAPABILITY_BIT_FB;
            }
        }
        node = node->next;
        ++depth;
    }
}

void* xr_passthrough_get_proc_addr(const char* name, void* orig_fn) {
    if (name == nullptr) {
        return nullptr;
    }

    std::lock_guard<std::mutex> lock(g_state_mutex);
    const bool disabled = (g_passthrough_mode == PassthroughMode::DISABLED);

    if (std::strcmp(name, "xrCreatePassthroughFB") == 0) {
        if (disabled && !g_native_passthrough_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_passthrough_supported, orig_fn, g_native_procs.create_passthrough);
        return reinterpret_cast<void*>(&hook_xrCreatePassthroughFB);
    }
    if (std::strcmp(name, "xrDestroyPassthroughFB") == 0) {
        if (disabled && !g_native_passthrough_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_passthrough_supported, orig_fn, g_native_procs.destroy_passthrough);
        return reinterpret_cast<void*>(&hook_xrDestroyPassthroughFB);
    }
    if (std::strcmp(name, "xrPassthroughStartFB") == 0) {
        if (disabled && !g_native_passthrough_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_passthrough_supported, orig_fn, g_native_procs.passthrough_start);
        return reinterpret_cast<void*>(&hook_xrPassthroughStartFB);
    }
    if (std::strcmp(name, "xrPassthroughPauseFB") == 0) {
        if (disabled && !g_native_passthrough_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_passthrough_supported, orig_fn, g_native_procs.passthrough_pause);
        return reinterpret_cast<void*>(&hook_xrPassthroughPauseFB);
    }
    if (std::strcmp(name, "xrCreatePassthroughLayerFB") == 0) {
        if (disabled && !g_native_passthrough_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_passthrough_supported, orig_fn, g_native_procs.create_passthrough_layer);
        return reinterpret_cast<void*>(&hook_xrCreatePassthroughLayerFB);
    }
    if (std::strcmp(name, "xrDestroyPassthroughLayerFB") == 0) {
        if (disabled && !g_native_passthrough_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_passthrough_supported, orig_fn, g_native_procs.destroy_passthrough_layer);
        return reinterpret_cast<void*>(&hook_xrDestroyPassthroughLayerFB);
    }
    if (std::strcmp(name, "xrPassthroughLayerPauseFB") == 0) {
        if (disabled && !g_native_passthrough_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_passthrough_supported, orig_fn, g_native_procs.passthrough_layer_pause);
        return reinterpret_cast<void*>(&hook_xrPassthroughLayerPauseFB);
    }
    if (std::strcmp(name, "xrPassthroughLayerResumeFB") == 0) {
        if (disabled && !g_native_passthrough_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_passthrough_supported, orig_fn, g_native_procs.passthrough_layer_resume);
        return reinterpret_cast<void*>(&hook_xrPassthroughLayerResumeFB);
    }
    if (std::strcmp(name, "xrPassthroughLayerSetStyleFB") == 0) {
        if (disabled && !g_native_passthrough_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_passthrough_supported, orig_fn, g_native_procs.passthrough_layer_set_style);
        return reinterpret_cast<void*>(&hook_xrPassthroughLayerSetStyleFB);
    }
    if (std::strcmp(name, "xrPassthroughLayerSetKeyboardHandsIntensityFB") == 0) {
        if (disabled && !g_native_keyboard_hands_supported) return nullptr;
        cache_orig_proc_locked(g_native_keyboard_hands_supported,
                               orig_fn,
                               g_native_procs.set_keyboard_hands_intensity);
        return reinterpret_cast<void*>(&hook_xrPassthroughLayerSetKeyboardHandsIntensityFB);
    }
    if (std::strcmp(name, "xrGetPassthroughPreferencesMETA") == 0) {
        if (disabled && !g_native_preferences_supported) return nullptr;
        cache_orig_proc_locked(g_native_preferences_supported,
                               orig_fn,
                               g_native_procs.get_passthrough_preferences);
        return reinterpret_cast<void*>(&hook_xrGetPassthroughPreferencesMETA);
    }
    if (std::strcmp(name, "xrCreateTriangleMeshFB") == 0) {
        if (disabled && !g_native_triangle_mesh_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_triangle_mesh_supported, orig_fn, g_native_procs.create_triangle_mesh);
        return reinterpret_cast<void*>(&hook_xrCreateTriangleMeshFB);
    }
    if (std::strcmp(name, "xrDestroyTriangleMeshFB") == 0) {
        if (disabled && !g_native_triangle_mesh_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_triangle_mesh_supported, orig_fn, g_native_procs.destroy_triangle_mesh);
        return reinterpret_cast<void*>(&hook_xrDestroyTriangleMeshFB);
    }
    if (std::strcmp(name, "xrTriangleMeshGetVertexBufferFB") == 0) {
        if (disabled && !g_native_triangle_mesh_supported) return nullptr;
        cache_orig_proc_locked(g_native_triangle_mesh_supported,
                               orig_fn,
                               g_native_procs.triangle_mesh_get_vertex_buffer);
        return reinterpret_cast<void*>(&hook_xrTriangleMeshGetVertexBufferFB);
    }
    if (std::strcmp(name, "xrTriangleMeshGetIndexBufferFB") == 0) {
        if (disabled && !g_native_triangle_mesh_supported) return nullptr;
        cache_orig_proc_locked(g_native_triangle_mesh_supported,
                               orig_fn,
                               g_native_procs.triangle_mesh_get_index_buffer);
        return reinterpret_cast<void*>(&hook_xrTriangleMeshGetIndexBufferFB);
    }
    if (std::strcmp(name, "xrTriangleMeshBeginUpdateFB") == 0) {
        if (disabled && !g_native_triangle_mesh_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_triangle_mesh_supported, orig_fn, g_native_procs.triangle_mesh_begin_update);
        return reinterpret_cast<void*>(&hook_xrTriangleMeshBeginUpdateFB);
    }
    if (std::strcmp(name, "xrTriangleMeshEndUpdateFB") == 0) {
        if (disabled && !g_native_triangle_mesh_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_triangle_mesh_supported, orig_fn, g_native_procs.triangle_mesh_end_update);
        return reinterpret_cast<void*>(&hook_xrTriangleMeshEndUpdateFB);
    }
    if (std::strcmp(name, "xrTriangleMeshBeginVertexBufferUpdateFB") == 0) {
        if (disabled && !g_native_triangle_mesh_supported) return nullptr;
        cache_orig_proc_locked(g_native_triangle_mesh_supported,
                               orig_fn,
                               g_native_procs.triangle_mesh_begin_vertex_update);
        return reinterpret_cast<void*>(&hook_xrTriangleMeshBeginVertexBufferUpdateFB);
    }
    if (std::strcmp(name, "xrCreateGeometryInstanceFB") == 0) {
        if (disabled && !g_native_passthrough_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_passthrough_supported, orig_fn, g_native_procs.create_geometry_instance);
        return reinterpret_cast<void*>(&hook_xrCreateGeometryInstanceFB);
    }
    if (std::strcmp(name, "xrDestroyGeometryInstanceFB") == 0) {
        if (disabled && !g_native_passthrough_supported) return nullptr;
        cache_orig_proc_locked(
            g_native_passthrough_supported, orig_fn, g_native_procs.destroy_geometry_instance);
        return reinterpret_cast<void*>(&hook_xrDestroyGeometryInstanceFB);
    }
    if (std::strcmp(name, "xrGeometryInstanceSetTransformFB") == 0) {
        if (disabled && !g_native_passthrough_supported) return nullptr;
        cache_orig_proc_locked(g_native_passthrough_supported,
                               orig_fn,
                               g_native_procs.geometry_instance_set_transform);
        return reinterpret_cast<void*>(&hook_xrGeometryInstanceSetTransformFB);
    }

    return nullptr;
}

bool xr_passthrough_filter_end_frame_layers(const XrCompositionLayerBaseHeader* const* in_layers,
                                            uint32_t in_count,
                                            const XrCompositionLayerBaseHeader** out_layers,
                                            uint32_t max_out,
                                            uint32_t* out_count,
                                            bool* out_has_emulated_underlay) {
    if (out_count != nullptr) {
        *out_count = 0;
    }
    if (out_has_emulated_underlay != nullptr) {
        *out_has_emulated_underlay = false;
    }
    if (in_layers == nullptr || in_count == 0) {
        return false;
    }

    bool native_active = false;
    PassthroughMode mode = PassthroughMode::AUTO;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        mode = g_passthrough_mode;
        native_active = should_use_native_passthrough_locked();
    }

    bool stripped_any = false;
    bool has_emulated_underlay = false;
    uint32_t written = 0;

    for (uint32_t i = 0; i < in_count; ++i) {
        const XrCompositionLayerBaseHeader* layer = in_layers[i];
        if (layer != nullptr && layer->type == XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB) {
            const auto* pt_layer =
                reinterpret_cast<const XrCompositionLayerPassthroughFB*>(layer);
            const bool is_emulated_layer =
                !native_active || is_synthetic_handle(pt_layer->layerHandle);

            if (is_emulated_layer) {
                stripped_any = true;
                if (mode != PassthroughMode::DISABLED && written == 0) {
                    has_emulated_underlay = true;
                }
                continue;
            }
        }

        if (out_layers != nullptr && written < max_out) {
            out_layers[written] = layer;
            ++written;
        } else if (out_layers == nullptr) {
            ++written;
        }
    }

    if (out_count != nullptr) {
        *out_count = written;
    }
    if (out_has_emulated_underlay != nullptr) {
        *out_has_emulated_underlay = has_emulated_underlay;
    }

    return stripped_any;
}

}  // namespace pqb
