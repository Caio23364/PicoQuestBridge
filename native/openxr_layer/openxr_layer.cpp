#include "openxr_hooks.hpp"
#include "controller_mesh.hpp"
#include "vk_overlay.hpp"
#include "xr_composition.hpp"
#include "xr_event_queue.hpp"
#include "xr_hand_tracking.hpp"
#include "xr_haptics_touch.hpp"
#include "xr_passthrough.hpp"
#include "xr_social_tracking.hpp"
#include "xr_spatial_scene.hpp"
#include "xr_upscaler.hpp"
#include "logger.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <jni.h>
#include <mutex>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace pqb {

namespace {

constexpr const char* TAG = "OpenXRHooks";

using XrResult = int32_t;
using XrInstance = uint64_t;
using XrSession = uint64_t;
using XrSpace = uint64_t;
using XrAction = uint64_t;
using XrActionSet = uint64_t;
using XrPath = uint64_t;
using XrTime = int64_t;
using XrStructureType = int32_t;
using XrSessionState = int32_t;
using XrSpaceLocationFlags = uint64_t;
using XrBool32 = uint32_t;

constexpr XrResult XR_SUCCESS = 0;
constexpr XrResult XR_EVENT_UNAVAILABLE = 4;
constexpr XrResult XR_ERROR_VALIDATION_FAILURE = -1;
constexpr XrResult XR_ERROR_FUNCTION_UNSUPPORTED = -7;
constexpr XrResult XR_ERROR_SIZE_INSUFFICIENT = -11;
constexpr XrResult XR_ERROR_SESSION_NOT_RUNNING = -16;
constexpr XrResult XR_ERROR_CALL_ORDER_INVALID = -37;

constexpr XrStructureType XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED = 18;
constexpr XrStructureType XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED = 52;
constexpr XrSessionState XR_SESSION_STATE_FOCUSED = 5;

constexpr XrSpaceLocationFlags XR_SPACE_LOCATION_ORIENTATION_VALID_BIT = 0x00000001ULL;
constexpr XrSpaceLocationFlags XR_SPACE_LOCATION_POSITION_VALID_BIT = 0x00000002ULL;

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

struct XrInteractionProfileState {
    XrStructureType type;
    void* next;
    XrPath interactionProfile;
};

struct XrActionSpaceCreateInfo {
    XrStructureType type;
    const void* next;
    XrAction action;
    XrPath subactionPath;
    XrPosef poseInActionSpace;
};

struct XrSessionActionSetsAttachInfo {
    XrStructureType type;
    const void* next;
    uint32_t countActionSets;
    const XrActionSet* actionSets;
};

struct XrEventDataSessionStateChanged {
    XrStructureType type;
    const void* next;
    XrSession session;
    XrSessionState state;
    XrTime time;
};

struct XrEventDataInteractionProfileChanged {
    XrStructureType type;
    const void* next;
    XrSession session;
};

struct XrActionsSyncInfo {
    XrStructureType type;
    const void* next;
    uint32_t countActiveActionSets;
    const void* activeActionSets;
};

struct XrActionStateGetInfo {
    XrStructureType type;
    const void* next;
    XrAction action;
    XrPath subactionPath;
};

struct XrActionStatePose {
    XrStructureType type;
    void* next;
    XrBool32 isActive;
};

struct XrActionStateBoolean {
    XrStructureType type;
    void* next;
    XrBool32 currentState;
    XrBool32 changedSinceLastSync;
    XrTime lastChangeTime;
    XrBool32 isActive;
};

struct XrActionStateFloat {
    XrStructureType type;
    void* next;
    float currentState;
    XrBool32 changedSinceLastSync;
    XrTime lastChangeTime;
    XrBool32 isActive;
};

struct XrActionStateVector2f {
    XrStructureType type;
    void* next;
    XrVector2f currentState;
    XrBool32 changedSinceLastSync;
    XrTime lastChangeTime;
    XrBool32 isActive;
};

using PFN_xrVoidFunction = void (*)(void);
using PFN_xrGetInstanceProcAddr = XrResult (*)(XrInstance, const char*, PFN_xrVoidFunction*);
using PFN_xrCreateInstance = XrResult (*)(const void*, XrInstance*);
using PFN_xrDestroyInstance = XrResult (*)(XrInstance);
using PFN_xrGetSystem = XrResult (*)(XrInstance, const void*, XrSystemId*);
using PFN_xrGetReferenceSpaceBoundsRect = XrResult (*)(XrSession, XrReferenceSpaceType, XrExtent2Df*);
using PFN_xrGetSystemProperties = XrResult (*)(XrInstance, XrSystemId, XrSystemProperties*);
using PFN_xrCreateReferenceSpace = XrResult (*)(XrSession, const void*, XrSpace*);
using PFN_xrPathToString = XrResult (*)(XrInstance, XrPath, uint32_t, uint32_t*, char*);
using PFN_xrStringToPath = XrResult (*)(XrInstance, const char*, XrPath*);
using PFN_xrSuggestInteractionProfileBindings =
    XrResult (*)(XrInstance, const XrInteractionProfileSuggestedBinding*);
using PFN_xrGetCurrentInteractionProfile =
    XrResult (*)(XrSession, XrPath, XrInteractionProfileState*);
using PFN_xrCreateActionSpace =
    XrResult (*)(XrSession, const XrActionSpaceCreateInfo*, XrSpace*);
using PFN_xrDestroySpace = XrResult (*)(XrSpace);
using PFN_xrLocateSpace = XrResult (*)(XrSpace, XrSpace, XrTime, XrSpaceLocation*);
using PFN_xrAttachSessionActionSets =
    XrResult (*)(XrSession, const XrSessionActionSetsAttachInfo*);
using PFN_xrPollEvent = XrResult (*)(XrInstance, XrEventDataBuffer*);
using PFN_xrSyncActions = XrResult (*)(XrSession, const XrActionsSyncInfo*);
using PFN_xrGetActionStatePose =
    XrResult (*)(XrSession, const XrActionStateGetInfo*, XrActionStatePose*);
using PFN_xrGetActionStateBoolean =
    XrResult (*)(XrSession, const XrActionStateGetInfo*, XrActionStateBoolean*);
using PFN_xrGetActionStateFloat =
    XrResult (*)(XrSession, const XrActionStateGetInfo*, XrActionStateFloat*);
using PFN_xrGetActionStateVector2f =
    XrResult (*)(XrSession, const XrActionStateGetInfo*, XrActionStateVector2f*);

constexpr const char* kOculusTouchProfile = "/interaction_profiles/oculus/touch_controller";
constexpr const char* kPicoNeo3Profile = "/interaction_profiles/bytedance/pico_neo3_controller";
constexpr const char* kPico4Profile = "/interaction_profiles/bytedance/pico4_controller";
constexpr const char* kPico4sProfile = "/interaction_profiles/bytedance/pico4s_controller";
constexpr const char* kPicoLegacyNeo3Profile = "/interaction_profiles/pico/neo3_controller";

std::atomic<int32_t> g_pitch_milli{0};
std::atomic<int32_t> g_yaw_milli{0};
std::atomic<int32_t> g_roll_milli{0};
std::atomic<int32_t> g_pos_x_micro{0};
std::atomic<int32_t> g_pos_y_micro{0};
std::atomic<int32_t> g_pos_z_micro{0};

struct HotReloadFileStamp {
    dev_t dev = 0;
    ino_t ino = 0;
    off_t size = -1;
    time_t mtime_sec = 0;
    long mtime_nsec = 0;

    bool matches(const struct stat& st) const {
        return dev == st.st_dev &&
               ino == st.st_ino &&
               size == st.st_size &&
               mtime_sec == st.st_mtim.tv_sec &&
               mtime_nsec == st.st_mtim.tv_nsec;
    }

    static HotReloadFileStamp from(const struct stat& st) {
        return {st.st_dev, st.st_ino, st.st_size, st.st_mtim.tv_sec, st.st_mtim.tv_nsec};
    }
};

std::mutex g_hot_reload_mutex;
std::condition_variable g_hot_reload_cv;
std::thread g_hot_reload_thread;
bool g_hot_reload_running = false;
std::string g_package_name;
HotReloadFileStamp g_hot_reload_stamp{};
bool g_hot_reload_stamp_valid = false;
std::atomic<int32_t> g_last_upscaler_sharpness_milli{500};

struct PoseOffsetCache {
    bool has_rot = false;
    bool has_pos = false;
    XrQuaternionf rot_left{0.0f, 0.0f, 0.0f, 1.0f};
    XrQuaternionf rot_right{0.0f, 0.0f, 0.0f, 1.0f};
    float pos_x = 0.0f;
    float pos_y = 0.0f;
    float pos_z = 0.0f;
};
std::mutex g_pose_offset_mutex;
std::atomic<uint64_t> g_pose_offset_gen{1};
PoseOffsetCache g_pose_offset_data{};
std::atomic<bool> g_swap_grip_trigger{false};
std::atomic<int> g_controller_render_mode{0};
std::atomic<int> g_target_refresh_rate{0};
std::atomic<bool> g_emulate_foveation{true};
std::atomic<bool> g_ignore_unsupported_fb_ext{true};
std::atomic<bool> g_enable_spatial_scene{true};
std::atomic<bool> g_enable_composition_layers{true};
std::atomic<bool> g_enable_hand_tracking{true};
std::atomic<bool> g_controller_hand_fallback{false};
std::atomic<bool> g_enable_haptic_pcm{true};
std::atomic<bool> g_enable_social_tracking{true};
std::atomic<int> g_passthrough_mode{static_cast<int>(PassthroughMode::AUTO)};
std::atomic<int> g_color_space_mode{static_cast<int>(ColorSpaceMode::AUTO_GAME)};
std::atomic<int> g_upscaler_mode{static_cast<int>(UpscalerMode::OFF)};
std::atomic<int> g_space_warp_mode{static_cast<int>(SpaceWarpMode::DISABLED)};
std::atomic<int32_t> g_current_refresh_rate_milli{72000};
std::atomic<uint64_t> g_foveation_profile_seq{1};

std::atomic<bool> g_remap_swap_hands{false};
std::atomic<bool> g_remap_swap_sticks{false};
std::atomic<bool> g_remap_invert_y{false};
std::atomic<bool> g_remap_bridge_touch{false};
std::atomic<int> g_remap_trigger_src{0};
std::atomic<int> g_remap_grip_src{0};
std::atomic<int> g_remap_primary_ax_src{0};
std::atomic<int> g_remap_secondary_by_src{0};
std::atomic<int> g_remap_stick_click_src{0};
std::atomic<int> g_remap_menu_src{0};

std::atomic<JavaVM*> g_java_vm{nullptr};
std::mutex g_jni_bridge_mutex;
jclass g_input_bridge_cls = nullptr;
jmethodID g_input_bridge_on_trigger = nullptr;
jmethodID g_input_bridge_on_key = nullptr;
bool g_input_bridge_lookup_done = false;

std::mutex g_bridge_input_mutex;
std::unordered_map<uint64_t, bool> g_bridge_trigger_sources;
std::unordered_map<uint64_t, bool> g_bridge_secondary_sources;
std::unordered_map<uint64_t, int> g_bridge_stick_sources;
bool g_bridge_trigger_combined = false;
bool g_bridge_secondary_combined = false;
int g_bridge_stick_combined = 0; // bit0=up, bit1=down, bit2=left, bit3=right

using PFN_xrEndFrame = XrResult (*)(XrSession, const void*);
using PFN_xrCreateSession = XrResult (*)(XrInstance, const void*, XrSession*);
using PFN_xrDestroySession = XrResult (*)(XrSession);
using PFN_xrEnumerateInstanceExtensionProperties = XrResult (*)(const char*, uint32_t, uint32_t*, void*);
using PFN_xrEnumerateDisplayRefreshRatesFB = XrResult (*)(XrSession, uint32_t, uint32_t*, float*);
using PFN_xrGetDisplayRefreshRateFB = XrResult (*)(XrSession, float*);
using PFN_xrRequestDisplayRefreshRateFB = XrResult (*)(XrSession, float);
using PFN_xrCreateFoveationProfileFB = XrResult (*)(XrSession, const void*, uint64_t*);
using PFN_xrDestroyFoveationProfileFB = XrResult (*)(uint64_t);
using PFN_xrUpdateSwapchainFB = XrResult (*)(uint64_t, const void*);
using PFN_xrGetSwapchainStateFB = XrResult (*)(uint64_t, void*);

std::atomic<PFN_xrEndFrame> g_orig_end_frame{nullptr};
std::atomic<PFN_xrCreateSession> g_orig_create_session{nullptr};
std::atomic<PFN_xrDestroySession> g_orig_destroy_session{nullptr};
std::atomic<PFN_xrEnumerateInstanceExtensionProperties> g_orig_enumerate_exts{nullptr};
std::atomic<PFN_xrEnumerateDisplayRefreshRatesFB> g_orig_enum_refresh_rates{nullptr};
std::atomic<PFN_xrGetDisplayRefreshRateFB> g_orig_get_refresh_rate{nullptr};
std::atomic<PFN_xrRequestDisplayRefreshRateFB> g_orig_request_refresh_rate{nullptr};
std::atomic<PFN_xrCreateFoveationProfileFB> g_orig_create_foveation{nullptr};
std::atomic<PFN_xrDestroyFoveationProfileFB> g_orig_destroy_foveation{nullptr};
std::atomic<PFN_xrUpdateSwapchainFB> g_orig_update_swapchain_fb{nullptr};
std::atomic<PFN_xrGetSwapchainStateFB> g_orig_get_swapchain_state_fb{nullptr};
std::atomic<uint64_t> g_end_frame_count{0};

std::mutex g_overlay_pose_mutex;
OverlayPose g_left_overlay_pose{};
OverlayPose g_right_overlay_pose{};
XrSpace g_overlay_base_space = 0;
XrSpace g_left_action_space = 0;
XrSpace g_right_action_space = 0;
XrSpace g_left_aim_space = 0;
XrSpace g_right_aim_space = 0;

std::mutex g_action_meta_mutex;
std::unordered_set<uint64_t> g_aim_actions;
std::unordered_set<uint64_t> g_trigger_actions;
std::unordered_set<uint64_t> g_grip_actions;
std::unordered_set<uint64_t> g_primary_actions;
std::unordered_set<uint64_t> g_secondary_actions;
// Hand mask per action handle (bit0 = left, bit1 = right), derived from the
// suggested binding paths so emulated hand/body tracking knows which hand an
// analog action value belongs to.
std::unordered_map<uint64_t, uint32_t> g_action_hand_mask;

// Latest controller & head poses and analog trigger/grip values used to feed the
// emulated hand tracking and social (body/eye) tracking solvers.
std::mutex g_hand_state_mutex;
XrPosef g_head_pose{};
bool g_head_pose_valid = false;
XrSpace g_head_ref_space = 0;
XrPosef g_left_hand_pose{};
XrPosef g_right_hand_pose{};
bool g_left_hand_pose_valid = false;
bool g_right_hand_pose_valid = false;
float g_left_trigger_value = 0.0f;
float g_right_trigger_value = 0.0f;
float g_left_grip_value = 0.0f;
float g_right_grip_value = 0.0f;

XrPath g_fb_left_model_path = 0;
XrPath g_fb_right_model_path = 0;
std::mutex g_fb_glb_mutex;
std::vector<uint8_t> g_fb_glb_left;
std::vector<uint8_t> g_fb_glb_right;
std::atomic<bool> g_hooks_installed{false};

std::atomic<PFN_xrGetInstanceProcAddr> g_orig_get_proc_addr{nullptr};
std::atomic<PFN_xrCreateInstance> g_orig_create_instance{nullptr};
std::atomic<PFN_xrDestroyInstance> g_orig_destroy_instance{nullptr};
std::atomic<PFN_xrGetSystem> g_orig_get_system{nullptr};
std::atomic<PFN_xrGetSystemProperties> g_orig_get_system_properties{nullptr};
std::atomic<PFN_xrGetReferenceSpaceBoundsRect> g_orig_get_bounds_rect{nullptr};
std::atomic<PFN_xrCreateReferenceSpace> g_orig_create_reference_space{nullptr};
std::atomic<PFN_xrSuggestInteractionProfileBindings> g_orig_suggest{nullptr};
std::atomic<PFN_xrGetCurrentInteractionProfile> g_orig_get_current_profile{nullptr};
std::atomic<PFN_xrCreateActionSpace> g_orig_create_action_space{nullptr};
std::atomic<PFN_xrDestroySpace> g_orig_destroy_space{nullptr};
std::atomic<PFN_xrLocateSpace> g_orig_locate_space{nullptr};
std::atomic<PFN_xrAttachSessionActionSets> g_orig_attach_action_sets{nullptr};
std::atomic<PFN_xrPollEvent> g_orig_poll_event{nullptr};
std::atomic<PFN_xrSyncActions> g_orig_sync_actions{nullptr};
std::atomic<PFN_xrGetActionStatePose> g_orig_get_state_pose{nullptr};
std::atomic<PFN_xrGetActionStateBoolean> g_orig_get_state_bool{nullptr};
std::atomic<PFN_xrGetActionStateFloat> g_orig_get_state_float{nullptr};
std::atomic<PFN_xrGetActionStateVector2f> g_orig_get_state_vec2{nullptr};

std::atomic<uint32_t> g_log_sync_count{0};
std::atomic<uint32_t> g_log_pose_state_count{0};
std::atomic<uint32_t> g_log_locate_count{0};
std::atomic<uint32_t> g_log_locate_valid_count{0};
std::atomic<uint32_t> g_log_bool_count{0};
std::atomic<uint32_t> g_log_float_count{0};
std::atomic<uint32_t> g_log_vec2_count{0};
std::atomic<uint32_t> g_log_event_count{0};

std::mutex g_state_mutex;
void* g_loader_handle = nullptr;
XrInstance g_active_instance = 0;
XrInstance g_paths_instance = 0;
PFN_xrPathToString g_path_to_string = nullptr;
PFN_xrStringToPath g_string_to_path = nullptr;

XrPath g_oculus_touch_path = 0;
XrPath g_pico_neo3_path = 0;
XrPath g_pico4_path = 0;
XrPath g_pico4s_path = 0;
XrPath g_pico_legacy_neo3_path = 0;
std::atomic<XrPath> g_left_hand_path{0};
std::atomic<XrPath> g_right_hand_path{0};

XrPath g_suggested_quest_profile = 0;
std::atomic<XrSession> g_active_session{0};
std::atomic<XrSession> g_attached_session{0};
std::atomic<XrSpace> g_stage_space{0};
std::atomic<XrSpace> g_view_space{0};
std::atomic<XrSpace> g_local_space{0};
std::atomic<XrSpace> g_last_hand_base_space{0};
std::atomic<bool> g_session_focused{false};
std::atomic<bool> g_runtime_emitted_profile_event{false};
std::atomic<bool> g_synth_profile_event_pending{false};
std::atomic<bool> g_have_native_hand_tracking{false};
std::unordered_set<uint64_t> g_logged_profile_rewrites;

std::mutex g_spaces_mutex;
// value: 0 = unknown, 1 = left hand, 2 = right hand
std::unordered_map<XrSpace, int> g_action_spaces;

int32_t to_milli(float value) {
    return static_cast<int32_t>(std::lround(value * 1000.0f));
}

float read_milli(const std::atomic<int32_t>& slot) {
    return static_cast<float>(slot.load(std::memory_order_relaxed)) / 1000.0f;
}

void store_milli(std::atomic<int32_t>& slot, float value) {
    slot.store(to_milli(value), std::memory_order_relaxed);
}

XrQuaternionf mul_quat(const XrQuaternionf& a, const XrQuaternionf& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}

XrQuaternionf euler_to_quat(float pitch_deg, float yaw_deg, float roll_deg) {
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float p = pitch_deg * kDegToRad * 0.5f;
    const float y = yaw_deg * kDegToRad * 0.5f;
    const float r = roll_deg * kDegToRad * 0.5f;
    const XrQuaternionf qy{0.0f, std::sin(y), 0.0f, std::cos(y)};
    const XrQuaternionf qp{std::sin(p), 0.0f, 0.0f, std::cos(p)};
    const XrQuaternionf qr{0.0f, 0.0f, std::sin(r), std::cos(r)};
    return mul_quat(mul_quat(qy, qp), qr);
}

XrVector3f rotate_vec3_by_quat(const XrQuaternionf& q, float vx, float vy, float vz) {
    const float tx = 2.0f * (q.y * vz - q.z * vy);
    const float ty = 2.0f * (q.z * vx - q.x * vz);
    const float tz = 2.0f * (q.x * vy - q.y * vx);
    return {
        vx + q.w * tx + (q.y * tz - q.z * ty),
        vy + q.w * ty + (q.z * tx - q.x * tz),
        vz + q.w * tz + (q.x * ty - q.y * tx)
    };
}

uint64_t make_bridge_slot_key(XrAction action, XrPath subaction) {
    return action ^ (subaction * 0x9e3779b97f4a7c15ULL);
}

void reset_bridge_inputs() {
    std::lock_guard<std::mutex> lock(g_bridge_input_mutex);
    g_bridge_trigger_sources.clear();
    g_bridge_secondary_sources.clear();
    g_bridge_stick_sources.clear();
    g_bridge_trigger_combined = false;
    g_bridge_secondary_combined = false;
    g_bridge_stick_combined = 0;
}

void update_pose_offset_cache(float pitch_deg, float yaw_deg, float roll_deg,
                             float pos_x_m, float pos_y_m, float pos_z_m) {
    PoseOffsetCache next{};
    next.has_rot = (pitch_deg != 0.0f || yaw_deg != 0.0f || roll_deg != 0.0f);
    if (next.has_rot) {
        next.rot_left = euler_to_quat(pitch_deg, yaw_deg, -roll_deg);
        next.rot_right = euler_to_quat(pitch_deg, yaw_deg, roll_deg);
    }
    next.has_pos = (pos_x_m != 0.0f || pos_y_m != 0.0f || pos_z_m != 0.0f);
    next.pos_x = pos_x_m;
    next.pos_y = pos_y_m;
    next.pos_z = pos_z_m;

    std::lock_guard<std::mutex> lock(g_pose_offset_mutex);
    g_pose_offset_data = next;
    g_pose_offset_gen.fetch_add(1, std::memory_order_release);
}

void reset_instance_state_locked() {
    g_active_instance = 0;
    g_paths_instance = 0;
    g_path_to_string = nullptr;
    g_string_to_path = nullptr;
    g_oculus_touch_path = 0;
    g_pico_neo3_path = 0;
    g_pico4_path = 0;
    g_pico4s_path = 0;
    g_pico_legacy_neo3_path = 0;
    g_left_hand_path.store(0, std::memory_order_relaxed);
    g_right_hand_path.store(0, std::memory_order_relaxed);
    g_suggested_quest_profile = 0;
    g_active_session.store(0, std::memory_order_release);
    g_attached_session.store(0, std::memory_order_release);
    g_stage_space.store(0, std::memory_order_release);
    g_view_space.store(0, std::memory_order_release);
    g_local_space.store(0, std::memory_order_release);
    g_last_hand_base_space.store(0, std::memory_order_release);
    g_session_focused.store(false, std::memory_order_release);
    g_runtime_emitted_profile_event.store(false, std::memory_order_release);
    g_synth_profile_event_pending.store(false, std::memory_order_release);
    g_have_native_hand_tracking.store(false, std::memory_order_release);
    g_logged_profile_rewrites.clear();
    g_log_sync_count.store(0, std::memory_order_relaxed);
    g_log_pose_state_count.store(0, std::memory_order_relaxed);
    g_log_locate_count.store(0, std::memory_order_relaxed);
    g_log_locate_valid_count.store(0, std::memory_order_relaxed);
    g_log_bool_count.store(0, std::memory_order_relaxed);
    g_log_float_count.store(0, std::memory_order_relaxed);
    g_log_vec2_count.store(0, std::memory_order_relaxed);
    g_log_event_count.store(0, std::memory_order_relaxed);

    g_fb_left_model_path = 0;
    g_fb_right_model_path = 0;
    {
        std::lock_guard<std::mutex> flock(g_fb_glb_mutex);
        g_fb_glb_left.clear();
        g_fb_glb_left.shrink_to_fit();
        g_fb_glb_right.clear();
        g_fb_glb_right.shrink_to_fit();
    }
    {
        std::lock_guard<std::mutex> olock(g_overlay_pose_mutex);
        g_left_overlay_pose = OverlayPose{};
        g_right_overlay_pose = OverlayPose{};
        g_overlay_base_space = 0;
        g_left_action_space = 0;
        g_right_action_space = 0;
        g_left_aim_space = 0;
        g_right_aim_space = 0;
    }
    {
        std::lock_guard<std::mutex> mlock(g_action_meta_mutex);
        g_aim_actions.clear();
        g_trigger_actions.clear();
        g_grip_actions.clear();
        g_primary_actions.clear();
        g_secondary_actions.clear();
        g_action_hand_mask.clear();
    }
    {
        std::lock_guard<std::mutex> hlock(g_hand_state_mutex);
        g_head_pose = XrPosef{};
        g_head_pose_valid = false;
        g_head_ref_space = 0;
        g_left_hand_pose = XrPosef{};
        g_right_hand_pose = XrPosef{};
        g_left_hand_pose_valid = false;
        g_right_hand_pose_valid = false;
        g_left_trigger_value = 0.0f;
        g_right_trigger_value = 0.0f;
        g_left_grip_value = 0.0f;
        g_right_grip_value = 0.0f;
    }
    reset_bridge_inputs();

    std::lock_guard<std::mutex> slock(g_spaces_mutex);
    g_action_spaces.clear();
}

void resolve_path_helpers_locked(XrInstance instance) {
    if (instance == 0) return;
    if (g_paths_instance == instance && g_path_to_string && g_string_to_path) return;

    auto orig_gipa = g_orig_get_proc_addr.load(std::memory_order_acquire);
    PFN_xrVoidFunction fn_p2s = nullptr;
    PFN_xrVoidFunction fn_s2p = nullptr;
    if (orig_gipa) {
        orig_gipa(instance, "xrPathToString", &fn_p2s);
        orig_gipa(instance, "xrStringToPath", &fn_s2p);
    }
    if (!fn_p2s && g_loader_handle) {
        fn_p2s = reinterpret_cast<PFN_xrVoidFunction>(dlsym(g_loader_handle, "xrPathToString"));
    }
    if (!fn_s2p && g_loader_handle) {
        fn_s2p = reinterpret_cast<PFN_xrVoidFunction>(dlsym(g_loader_handle, "xrStringToPath"));
    }

    g_path_to_string = reinterpret_cast<PFN_xrPathToString>(fn_p2s);
    g_string_to_path = reinterpret_cast<PFN_xrStringToPath>(fn_s2p);
    if (!g_path_to_string || !g_string_to_path) return;

    g_paths_instance = instance;
    g_oculus_touch_path = 0;
    g_pico_neo3_path = 0;
    g_pico4_path = 0;
    g_pico4s_path = 0;
    g_pico_legacy_neo3_path = 0;

    g_string_to_path(instance, kOculusTouchProfile, &g_oculus_touch_path);
    g_string_to_path(instance, kPicoNeo3Profile, &g_pico_neo3_path);
    g_string_to_path(instance, kPico4Profile, &g_pico4_path);
    g_string_to_path(instance, kPico4sProfile, &g_pico4s_path);
    g_string_to_path(instance, kPicoLegacyNeo3Profile, &g_pico_legacy_neo3_path);
    g_string_to_path(instance, "/model_fb/controller/left", &g_fb_left_model_path);
    g_string_to_path(instance, "/model_fb/controller/right", &g_fb_right_model_path);
    XrPath left_p = 0;
    XrPath right_p = 0;
    if (g_string_to_path(instance, "/user/hand/left", &left_p) == XR_SUCCESS) {
        g_left_hand_path.store(left_p, std::memory_order_release);
    }
    if (g_string_to_path(instance, "/user/hand/right", &right_p) == XR_SUCCESS) {
        g_right_hand_path.store(right_p, std::memory_order_release);
    }
}

std::string path_to_string(PFN_xrPathToString p2s, XrInstance instance, XrPath path) {
    if (!p2s || instance == 0 || path == 0) return {};
    char buf[256] = {};
    uint32_t out_len = 0;
    if (p2s(instance, path, sizeof(buf), &out_len, buf) != XR_SUCCESS) {
        return {};
    }
    return std::string(buf);
}

bool is_supported_pico_neo3_binding(const std::string& path) {
    if (path.empty()) return false;
    // Pico Neo 3 libpxrruntime.so natively supports /thumbrest/touch, /grip_surface/pose,
    // /palm_ext/pose, /poke_ext/pose, /pinch_ext/pose. Only drop Meta/FB-only paths.
    if (path.find("_fb") != std::string::npos) return false;
    if (path.find("/force") != std::string::npos) return false;
    if (path.find("/thumb_resting_surfaces/") != std::string::npos) return false;
    if (path.find("/trigger_curl/") != std::string::npos) return false;
    if (path.find("/trigger_slide/") != std::string::npos) return false;
    if (path.find("/proximity") != std::string::npos) return false;
    return true;
}

bool ensure_input_bridge_jni_locked(JNIEnv* env) {
    if (g_input_bridge_cls && g_input_bridge_on_trigger && g_input_bridge_on_key) return true;
    if (g_input_bridge_lookup_done) return false;
    g_input_bridge_lookup_done = true;

    jclass cls = env->FindClass("com/picoquest/bridge/InputBridge");
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (!cls) {
        // Resolve via ActivityThread.currentApplication().getClassLoader() (where helper dex is injected)
        jclass at_cls = env->FindClass("android/app/ActivityThread");
        if (at_cls) {
            jmethodID cur_app = env->GetStaticMethodID(at_cls, "currentApplication", "()Landroid/app/Application;");
            jobject app = cur_app ? env->CallStaticObjectMethod(at_cls, cur_app) : nullptr;
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (app) {
                jclass app_cls = env->GetObjectClass(app);
                jmethodID get_cl = app_cls ? env->GetMethodID(app_cls, "getClassLoader", "()Ljava/lang/ClassLoader;") : nullptr;
                jobject cl = get_cl ? env->CallObjectMethod(app, get_cl) : nullptr;
                if (env->ExceptionCheck()) env->ExceptionClear();
                if (cl) {
                    jclass cl_cls = env->GetObjectClass(cl);
                    jmethodID load_cls = cl_cls ? env->GetMethodID(cl_cls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : nullptr;
                    if (load_cls) {
                        jstring jname = env->NewStringUTF("com.picoquest.bridge.InputBridge");
                        cls = reinterpret_cast<jclass>(env->CallObjectMethod(cl, load_cls, jname));
                        if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
                        env->DeleteLocalRef(jname);
                    }
                    if (cl_cls) env->DeleteLocalRef(cl_cls);
                    env->DeleteLocalRef(cl);
                }
                if (app_cls) env->DeleteLocalRef(app_cls);
                env->DeleteLocalRef(app);
            }
            env->DeleteLocalRef(at_cls);
        }
    }
    if (!cls) {
        PQB_INFO(TAG, "InputBridge class not yet available; will retry lazily");
        g_input_bridge_lookup_done = false;
        return false;
    }

    jmethodID m_trig = env->GetStaticMethodID(cls, "onTrigger", "(Z)V");
    jmethodID m_key = env->GetStaticMethodID(cls, "onKey", "(IZ)V");
    if (env->ExceptionCheck() || !m_trig || !m_key) {
        env->ExceptionClear();
        env->DeleteLocalRef(cls);
        return false;
    }

    g_input_bridge_cls = reinterpret_cast<jclass>(env->NewGlobalRef(cls));
    g_input_bridge_on_trigger = m_trig;
    g_input_bridge_on_key = m_key;
    env->DeleteLocalRef(cls);
    PQB_HOOK(TAG, "InputBridge JNI attached (OpenXR -> Android Touch/Gamepad bridge ready)");
    return true;
}

void call_input_bridge_trigger(bool down) {
    JavaVM* vm = g_java_vm.load(std::memory_order_acquire);
    if (!vm) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
        if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) return;
        attached = true;
    }
    {
        std::lock_guard<std::mutex> lock(g_jni_bridge_mutex);
        if (ensure_input_bridge_jni_locked(env)) {
            env->CallStaticVoidMethod(g_input_bridge_cls, g_input_bridge_on_trigger, down ? JNI_TRUE : JNI_FALSE);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
    }
    if (attached) vm->DetachCurrentThread();
}

void call_input_bridge_key(int keycode, bool down) {
    JavaVM* vm = g_java_vm.load(std::memory_order_acquire);
    if (!vm) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
        if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) return;
        attached = true;
    }
    {
        std::lock_guard<std::mutex> lock(g_jni_bridge_mutex);
        if (ensure_input_bridge_jni_locked(env)) {
            env->CallStaticVoidMethod(g_input_bridge_cls, g_input_bridge_on_key, keycode, down ? JNI_TRUE : JNI_FALSE);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
    }
    if (attached) vm->DetachCurrentThread();
}

std::string make_source_subpath(ControllerInputSource src, bool is_left) {
    switch (src) {
        case ControllerInputSource::TRIGGER:
            return "/input/trigger/value";
        case ControllerInputSource::GRIP:
            return "/input/squeeze/value";
        case ControllerInputSource::PRIMARY_AX:
            return is_left ? "/input/x/click" : "/input/a/click";
        case ControllerInputSource::SECONDARY_BY:
            return is_left ? "/input/y/click" : "/input/b/click";
        case ControllerInputSource::THUMBSTICK_CLICK:
            return "/input/thumbstick/click";
        case ControllerInputSource::MENU:
            return is_left ? "/input/menu/click" : "/input/b/click";
        case ControllerInputSource::DEFAULT:
        default:
            return {};
    }
}

std::string apply_input_remap(std::string path) {
    if (path.empty()) return path;

    const bool swap_hands = g_remap_swap_hands.load(std::memory_order_relaxed);
    const bool swap_sticks = g_remap_swap_sticks.load(std::memory_order_relaxed);
    const bool legacy_swap_grip = g_swap_grip_trigger.load(std::memory_order_relaxed);
    const auto trig_src = static_cast<ControllerInputSource>(g_remap_trigger_src.load(std::memory_order_relaxed));
    const auto grip_src = static_cast<ControllerInputSource>(g_remap_grip_src.load(std::memory_order_relaxed));
    const auto ax_src = static_cast<ControllerInputSource>(g_remap_primary_ax_src.load(std::memory_order_relaxed));
    const auto by_src = static_cast<ControllerInputSource>(g_remap_secondary_by_src.load(std::memory_order_relaxed));
    const auto sc_src = static_cast<ControllerInputSource>(g_remap_stick_click_src.load(std::memory_order_relaxed));
    const auto menu_src = static_cast<ControllerInputSource>(g_remap_menu_src.load(std::memory_order_relaxed));

    // 1. Hand swap (mirror left <-> right + face buttons x<->a, y<->b)
    if (swap_hands) {
        if (path.rfind("/user/hand/left/", 0) == 0) {
            path.replace(0, 16, "/user/hand/right/");
            auto p = path.find("/input/x/");
            if (p != std::string::npos) path.replace(p, 9, "/input/a/");
            p = path.find("/input/y/");
            if (p != std::string::npos) path.replace(p, 9, "/input/b/");
        } else if (path.rfind("/user/hand/right/", 0) == 0) {
            path.replace(0, 17, "/user/hand/left/");
            auto p = path.find("/input/a/");
            if (p != std::string::npos) path.replace(p, 9, "/input/x/");
            p = path.find("/input/b/");
            if (p != std::string::npos) path.replace(p, 9, "/input/y/");
        }
    }

    // 2. Thumbstick swap (left <-> right for thumbstick 2D axis)
    if (swap_sticks && path.find("/input/thumbstick") != std::string::npos &&
        path.find("/click") == std::string::npos) {
        if (path.rfind("/user/hand/left/", 0) == 0) {
            path.replace(0, 16, "/user/hand/right/");
        } else if (path.rfind("/user/hand/right/", 0) == 0) {
            path.replace(0, 17, "/user/hand/left/");
        }
    }

    const bool is_left = (path.rfind("/user/hand/left/", 0) == 0);
    const std::string hand_prefix = is_left ? "/user/hand/left" : "/user/hand/right";
    if (!is_left && path.rfind("/user/hand/right/", 0) != 0) {
        return path;
    }

    // 3. Per-button/trigger source remap (falls back to legacy swapGripTrigger)
    auto effective_trig = trig_src;
    auto effective_grip = grip_src;
    if (legacy_swap_grip && effective_trig == ControllerInputSource::DEFAULT &&
        effective_grip == ControllerInputSource::DEFAULT) {
        effective_trig = ControllerInputSource::GRIP;
        effective_grip = ControllerInputSource::TRIGGER;
    }

    if (path.find("/input/trigger/value") != std::string::npos && effective_trig != ControllerInputSource::DEFAULT) {
        return hand_prefix + make_source_subpath(effective_trig, is_left);
    }
    if (path.find("/input/squeeze/value") != std::string::npos && effective_grip != ControllerInputSource::DEFAULT) {
        return hand_prefix + make_source_subpath(effective_grip, is_left);
    }
    if ((path.find("/input/a/click") != std::string::npos || path.find("/input/x/click") != std::string::npos) &&
        ax_src != ControllerInputSource::DEFAULT) {
        return hand_prefix + make_source_subpath(ax_src, is_left);
    }
    if ((path.find("/input/b/click") != std::string::npos || path.find("/input/y/click") != std::string::npos) &&
        by_src != ControllerInputSource::DEFAULT) {
        return hand_prefix + make_source_subpath(by_src, is_left);
    }
    if (path.find("/input/thumbstick/click") != std::string::npos &&
        sc_src != ControllerInputSource::DEFAULT) {
        return hand_prefix + make_source_subpath(sc_src, is_left);
    }
    if (path.find("/input/menu/click") != std::string::npos &&
        menu_src != ControllerInputSource::DEFAULT) {
        return hand_prefix + make_source_subpath(menu_src, is_left);
    }
    return path;
}

bool is_pico_profile_path_locked(XrInstance instance, XrPath profile_path) {
    if (profile_path == 0) return false;
    if (profile_path == g_pico_neo3_path ||
        profile_path == g_pico4_path ||
        profile_path == g_pico4s_path ||
        profile_path == g_pico_legacy_neo3_path) {
        return true;
    }
    if (g_path_to_string && instance != 0) {
        std::string s = path_to_string(g_path_to_string, instance, profile_path);
        if (s == kPicoNeo3Profile || s == kPico4Profile ||
            s == kPico4sProfile || s == kPicoLegacyNeo3Profile) {
            return true;
        }
    }
    return false;
}

struct XrExtensionPropertiesRaw {
    XrStructureType type;
    void* next;
    char extensionName[128];
    uint32_t extensionVersion;
};

struct XrApplicationInfoRaw {
    char applicationName[128];
    uint32_t applicationVersion;
    char engineName[128];
    uint32_t engineVersion;
    uint64_t apiVersion;
};

struct XrInstanceCreateInfoRaw {
    XrStructureType type;
    const void* next;
    uint64_t createFlags;
    XrApplicationInfoRaw applicationInfo;
    uint32_t enabledApiLayerCount;
    const char* const* enabledApiLayerNames;
    uint32_t enabledExtensionCount;
    const char* const* enabledExtensionNames;
};

bool is_fb_render_model_enabled() {
    const int mode = g_controller_render_mode.load(std::memory_order_relaxed);
    return mode == static_cast<int>(ControllerRenderMode::FB_RENDER_MODEL) ||
           mode == static_cast<int>(ControllerRenderMode::BOTH);
}

bool is_emulated_extension_name(const char* ext, bool native_hand_supported) {
    if (!ext) return false;
    if (is_fb_render_model_enabled() && std::strcmp(ext, "XR_FB_render_model") == 0) return true;
    if (g_target_refresh_rate.load(std::memory_order_relaxed) > 0 &&
        std::strcmp(ext, "XR_FB_display_refresh_rate") == 0) return true;
    if (g_emulate_foveation.load(std::memory_order_relaxed) &&
        (std::strcmp(ext, "XR_FB_foveation") == 0 ||
         std::strcmp(ext, "XR_FB_foveation_configuration") == 0 ||
         std::strcmp(ext, "XR_FB_swapchain_update_state") == 0)) return true;
    if (static_cast<PassthroughMode>(g_passthrough_mode.load(std::memory_order_relaxed)) != PassthroughMode::DISABLED &&
        (std::strcmp(ext, "XR_FB_passthrough") == 0 ||
         std::strcmp(ext, "XR_FB_triangle_mesh") == 0 ||
         std::strcmp(ext, "XR_FB_passthrough_keyboard_hands") == 0 ||
         std::strcmp(ext, "XR_META_passthrough_preferences") == 0 ||
         std::strcmp(ext, "XR_META_passthrough_layer_resumed_event") == 0)) return true;
    if (g_enable_spatial_scene.load(std::memory_order_relaxed) &&
        (std::strcmp(ext, "XR_FB_spatial_entity") == 0 ||
         std::strcmp(ext, "XR_FB_spatial_entity_query") == 0 ||
         std::strcmp(ext, "XR_FB_spatial_entity_storage") == 0 ||
         std::strcmp(ext, "XR_FB_spatial_entity_storage_batch") == 0 ||
         std::strcmp(ext, "XR_FB_spatial_entity_container") == 0 ||
         std::strcmp(ext, "XR_FB_spatial_entity_user") == 0 ||
         std::strcmp(ext, "XR_FB_spatial_entity_sharing") == 0 ||
         std::strcmp(ext, "XR_FB_scene") == 0 ||
         std::strcmp(ext, "XR_FB_scene_capture") == 0 ||
         std::strcmp(ext, "XR_META_spatial_entity_mesh") == 0 ||
         std::strcmp(ext, "XR_META_spatial_entity_discovery") == 0 ||
         std::strcmp(ext, "XR_META_spatial_entity_persistence") == 0)) return true;
    if (static_cast<ColorSpaceMode>(g_color_space_mode.load(std::memory_order_relaxed)) != ColorSpaceMode::REC709 &&
        std::strcmp(ext, "XR_FB_color_space") == 0) return true;
    if (g_enable_composition_layers.load(std::memory_order_relaxed) &&
        (std::strcmp(ext, "XR_FB_composition_layer_alpha_blend") == 0 ||
         std::strcmp(ext, "XR_FB_composition_layer_depth_test") == 0 ||
         std::strcmp(ext, "XR_FB_composition_layer_image_layout") == 0 ||
         std::strcmp(ext, "XR_FB_composition_layer_settings") == 0)) return true;
    if (static_cast<SpaceWarpMode>(g_space_warp_mode.load(std::memory_order_relaxed)) == SpaceWarpMode::COMPAT_EMULATE &&
        std::strcmp(ext, "XR_FB_space_warp") == 0) return true;
    if (static_cast<UpscalerMode>(g_upscaler_mode.load(std::memory_order_relaxed)) != UpscalerMode::OFF &&
        std::strcmp(ext, "XR_META_recommended_layer_resolution") == 0) return true;
    {
        const bool hand_fb = g_controller_hand_fallback.load(std::memory_order_relaxed);
        const bool hand_em = g_enable_hand_tracking.load(std::memory_order_relaxed);
        if (hand_fb && std::strcmp(ext, "XR_EXT_hand_tracking") == 0) return true;
        if ((hand_fb || (hand_em && native_hand_supported)) &&
            (std::strcmp(ext, "XR_FB_hand_tracking_aim") == 0 ||
             std::strcmp(ext, "XR_FB_hand_tracking_capsules") == 0 ||
             std::strcmp(ext, "XR_FB_hand_tracking_mesh") == 0)) return true;
    }
    if (g_enable_haptic_pcm.load(std::memory_order_relaxed) &&
        (std::strcmp(ext, "XR_FB_haptic_pcm") == 0 ||
         std::strcmp(ext, "XR_FB_haptic_amplitude_envelope") == 0 ||
         std::strcmp(ext, "XR_META_touch_controller_plus") == 0 ||
         std::strcmp(ext, "XR_FB_touch_controller_pro") == 0 ||
         std::strcmp(ext, "XR_FB_touch_controller_proximity") == 0)) return true;
    if (g_enable_social_tracking.load(std::memory_order_relaxed) &&
        (std::strcmp(ext, "XR_FB_body_tracking") == 0 ||
         std::strcmp(ext, "XR_META_body_tracking_full_body") == 0 ||
         std::strcmp(ext, "XR_META_body_tracking_fidelity") == 0 ||
         std::strcmp(ext, "XR_META_body_tracking_calibration") == 0 ||
         std::strcmp(ext, "XR_FB_face_tracking") == 0 ||
         std::strcmp(ext, "XR_FB_face_tracking2") == 0 ||
         std::strcmp(ext, "XR_FB_eye_tracking_social") == 0)) return true;
    return false;
}

void append_emulated_ext_if_missing(std::vector<XrExtensionPropertiesRaw>& list,
                                    const char* name, uint32_t version);

uint32_t emulated_extension_version(const char* ext) {
    if (!ext) return 1;
    if (std::strcmp(ext, "XR_FB_space_warp") == 0) return 2;
    if (std::strcmp(ext, "XR_FB_swapchain_update_state") == 0) return 3;
    if (std::strcmp(ext, "XR_FB_render_model") == 0) return 2;
    if (std::strcmp(ext, "XR_FB_face_tracking2") == 0) return 1;
    return 1;
}

void append_configured_emulated_extensions(std::vector<XrExtensionPropertiesRaw>& list,
                                           bool native_hand_supported) {
    static constexpr const char* kCandidateExtensions[] = {
        "XR_FB_passthrough", "XR_FB_triangle_mesh", "XR_FB_passthrough_keyboard_hands",
        "XR_META_passthrough_preferences", "XR_META_passthrough_layer_resumed_event",
        "XR_FB_spatial_entity", "XR_FB_spatial_entity_query", "XR_FB_spatial_entity_storage",
        "XR_FB_spatial_entity_storage_batch", "XR_FB_spatial_entity_container",
        "XR_FB_spatial_entity_user", "XR_FB_spatial_entity_sharing", "XR_FB_scene",
        "XR_FB_scene_capture", "XR_META_spatial_entity_mesh", "XR_META_spatial_entity_discovery",
        "XR_META_spatial_entity_persistence", "XR_FB_color_space",
        "XR_FB_composition_layer_alpha_blend", "XR_FB_composition_layer_depth_test",
        "XR_FB_composition_layer_image_layout", "XR_FB_composition_layer_settings",
        "XR_FB_space_warp", "XR_META_recommended_layer_resolution", "XR_EXT_hand_tracking",
        "XR_FB_hand_tracking_aim", "XR_FB_hand_tracking_capsules", "XR_FB_hand_tracking_mesh",
        "XR_FB_haptic_pcm", "XR_FB_haptic_amplitude_envelope",
        "XR_META_touch_controller_plus", "XR_FB_touch_controller_pro",
        "XR_FB_touch_controller_proximity",
        "XR_FB_body_tracking", "XR_META_body_tracking_full_body",
        "XR_META_body_tracking_fidelity", "XR_META_body_tracking_calibration",
        "XR_FB_face_tracking", "XR_FB_face_tracking2", "XR_FB_eye_tracking_social"
    };
    for (const char* ext : kCandidateExtensions) {
        if (is_emulated_extension_name(ext, native_hand_supported)) {
            append_emulated_ext_if_missing(list, ext, emulated_extension_version(ext));
        }
    }
}

bool is_ignorable_vendor_extension(const char* ext) {
    if (!ext) return false;
    return std::strncmp(ext, "XR_FB_", 6) == 0 ||
           std::strncmp(ext, "XR_META_", 8) == 0 ||
           std::strncmp(ext, "XR_OCULUS_", 10) == 0;
}

void append_emulated_ext_if_missing(std::vector<XrExtensionPropertiesRaw>& list,
                                    const char* name, uint32_t version) {
    for (const auto& p : list) {
        if (std::strcmp(p.extensionName, name) == 0) return;
    }
    XrExtensionPropertiesRaw prop{};
    prop.type = 2; // XR_TYPE_EXTENSION_PROPERTIES
    prop.next = nullptr;
    std::strncpy(prop.extensionName, name, sizeof(prop.extensionName) - 1);
    prop.extensionVersion = version;
    list.push_back(prop);
}

XrResult hooked_xrEnumerateInstanceExtensionProperties(
    const char* layerName,
    uint32_t propertyCapacityInput,
    uint32_t* propertyCountOutput,
    void* properties) {
    auto orig = g_orig_enumerate_exts.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    if (layerName && layerName[0] != '\0') {
        return orig(layerName, propertyCapacityInput, propertyCountOutput, properties);
    }

    uint32_t base_count = 0;
    const XrResult count_res = orig(layerName, 0, &base_count, nullptr);
    if (count_res != XR_SUCCESS || !propertyCountOutput) {
        return orig(layerName, propertyCapacityInput, propertyCountOutput, properties);
    }

    std::vector<XrExtensionPropertiesRaw> tmp(base_count);
    for (auto& p : tmp) {
        p.type = 2; // XR_TYPE_EXTENSION_PROPERTIES
        p.next = nullptr;
    }
    uint32_t filled = base_count;
    const XrResult fill_res = orig(layerName, base_count, &filled, tmp.data());
    if (fill_res != XR_SUCCESS) {
        return fill_res;
    }
    tmp.resize(filled);

    bool native_hand_supported = false;
    for (const auto& p : tmp) {
        if (std::strcmp(p.extensionName, "XR_EXT_hand_tracking") == 0) {
            native_hand_supported = true;
            break;
        }
    }
    g_have_native_hand_tracking.store(native_hand_supported, std::memory_order_release);

    if (g_target_refresh_rate.load(std::memory_order_relaxed) > 0) {
        append_emulated_ext_if_missing(tmp, "XR_FB_display_refresh_rate", 1);
    }
    if (is_fb_render_model_enabled()) {
        append_emulated_ext_if_missing(tmp, "XR_FB_render_model", 2);
    }
    if (g_emulate_foveation.load(std::memory_order_relaxed)) {
        append_emulated_ext_if_missing(tmp, "XR_FB_foveation", 1);
        append_emulated_ext_if_missing(tmp, "XR_FB_foveation_configuration", 1);
        append_emulated_ext_if_missing(tmp, "XR_FB_swapchain_update_state", 3);
    }
    append_configured_emulated_extensions(tmp, native_hand_supported);

    *propertyCountOutput = static_cast<uint32_t>(tmp.size());
    if (propertyCapacityInput == 0 || !properties) {
        return XR_SUCCESS;
    }
    if (propertyCapacityInput < tmp.size()) {
        return XR_ERROR_SIZE_INSUFFICIENT;
    }
    auto* out = reinterpret_cast<XrExtensionPropertiesRaw*>(properties);
    for (size_t i = 0; i < tmp.size(); ++i) {
        out[i] = tmp[i];
    }
    return XR_SUCCESS;
}

void run_hot_reload_pass() {
    std::string pkg;
    {
        std::lock_guard<std::mutex> lock(g_hot_reload_mutex);
        pkg = g_package_name;
    }
    if (pkg.empty()) return;

    constexpr const char* kHotReloadConfigPath = "/data/local/tmp/pico_quest_bridge/enabled_packages.json";
    struct stat st{};
    if (stat(kHotReloadConfigPath, &st) != 0 || st.st_size <= 0) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(g_hot_reload_mutex);
        if (g_hot_reload_stamp_valid && g_hot_reload_stamp.matches(st)) {
            return;
        }
    }

    std::ifstream ifs(kHotReloadConfigPath);
    if (!ifs.is_open()) {
        return;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string json = oss.str();
    if (json.empty()) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(g_hot_reload_mutex);
        g_hot_reload_stamp = HotReloadFileStamp::from(st);
        g_hot_reload_stamp_valid = true;
    }

    PackageConfig fresh_cfg{};
    if (!parse_package_config(json, pkg, fresh_cfg)) {
        return;
    }

    const int32_t new_pitch = to_milli(fresh_cfg.controller_pitch_offset_deg);
    const int32_t new_yaw = to_milli(fresh_cfg.controller_yaw_offset_deg);
    const int32_t new_roll = to_milli(fresh_cfg.controller_roll_offset_deg);
    const int32_t new_pos_x = to_milli(fresh_cfg.controller_pos_x_offset_m * 1000.0f);
    const int32_t new_pos_y = to_milli(fresh_cfg.controller_pos_y_offset_m * 1000.0f);
    const int32_t new_pos_z = to_milli(fresh_cfg.controller_pos_z_offset_m * 1000.0f);
    const bool new_invert_y = fresh_cfg.input_remap.invert_thumbstick_y;
    const int new_render_mode = static_cast<int>(fresh_cfg.controller_render_mode);
    const int32_t new_sharpness = to_milli(fresh_cfg.upscaler_sharpness);

    const bool pose_changed =
        g_pitch_milli.load(std::memory_order_relaxed) != new_pitch ||
        g_yaw_milli.load(std::memory_order_relaxed) != new_yaw ||
        g_roll_milli.load(std::memory_order_relaxed) != new_roll ||
        g_pos_x_micro.load(std::memory_order_relaxed) != new_pos_x ||
        g_pos_y_micro.load(std::memory_order_relaxed) != new_pos_y ||
        g_pos_z_micro.load(std::memory_order_relaxed) != new_pos_z;

    const bool changed =
        pose_changed ||
        g_remap_invert_y.load(std::memory_order_relaxed) != new_invert_y ||
        g_controller_render_mode.load(std::memory_order_relaxed) != new_render_mode;

    g_pitch_milli.store(new_pitch, std::memory_order_relaxed);
    g_yaw_milli.store(new_yaw, std::memory_order_relaxed);
    g_roll_milli.store(new_roll, std::memory_order_relaxed);
    g_pos_x_micro.store(new_pos_x, std::memory_order_relaxed);
    g_pos_y_micro.store(new_pos_y, std::memory_order_relaxed);
    g_pos_z_micro.store(new_pos_z, std::memory_order_relaxed);
    g_remap_invert_y.store(new_invert_y, std::memory_order_relaxed);
    g_controller_render_mode.store(new_render_mode, std::memory_order_relaxed);

    if (pose_changed) {
        update_pose_offset_cache(
            fresh_cfg.controller_pitch_offset_deg,
            fresh_cfg.controller_yaw_offset_deg,
            fresh_cfg.controller_roll_offset_deg,
            fresh_cfg.controller_pos_x_offset_m,
            fresh_cfg.controller_pos_y_offset_m,
            fresh_cfg.controller_pos_z_offset_m);
    }

    if (g_last_upscaler_sharpness_milli.exchange(new_sharpness, std::memory_order_relaxed) != new_sharpness) {
        xr_upscaler_update_runtime_sharpness(fresh_cfg.upscaler_sharpness);
    }

    if (changed) {
        PQB_INFO(TAG,
                 "Hot-reloaded pose offsets: pitch=%.2f yaw=%.2f roll=%.2f pos=(%.4f,%.4f,%.4f) invY=%d renderMode=%d",
                 fresh_cfg.controller_pitch_offset_deg,
                 fresh_cfg.controller_yaw_offset_deg,
                 fresh_cfg.controller_roll_offset_deg,
                 fresh_cfg.controller_pos_x_offset_m,
                 fresh_cfg.controller_pos_y_offset_m,
                 fresh_cfg.controller_pos_z_offset_m,
                 new_invert_y ? 1 : 0,
                 new_render_mode);
    }
}

void start_hot_reload_thread() {
    std::lock_guard<std::mutex> lock(g_hot_reload_mutex);
    if (g_hot_reload_running) return;
    g_hot_reload_running = true;
    g_hot_reload_thread = std::thread([]() {
        while (true) {
            {
                std::unique_lock<std::mutex> lk(g_hot_reload_mutex);
                g_hot_reload_cv.wait_for(lk, std::chrono::milliseconds(1000), []() {
                    return !g_hot_reload_running;
                });
                if (!g_hot_reload_running) break;
            }
            run_hot_reload_pass();
        }
    });
}

void stop_hot_reload_thread() {
    std::thread to_join;
    {
        std::lock_guard<std::mutex> lock(g_hot_reload_mutex);
        if (!g_hot_reload_running) return;
        g_hot_reload_running = false;
        to_join = std::move(g_hot_reload_thread);
    }
    g_hot_reload_cv.notify_all();
    if (to_join.joinable()) {
        to_join.join();
    }
}

XrResult hooked_xrCreateInstance(const void* createInfo, XrInstance* instance) {
    auto orig = g_orig_create_instance.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        reset_instance_state_locked();
    }

    const void* effective_ci = createInfo;
    XrInstanceCreateInfoRaw filtered_ci{};
    std::vector<const char*> filtered_exts;
    std::unordered_set<std::string> runtime_supported;
    bool have_runtime_list = false;
    if (auto orig_enum = g_orig_enumerate_exts.load(std::memory_order_acquire)) {
        uint32_t runtime_count = 0;
        if (orig_enum(nullptr, 0, &runtime_count, nullptr) == XR_SUCCESS && runtime_count > 0) {
            std::vector<XrExtensionPropertiesRaw> runtime_properties(runtime_count);
            for (auto& property : runtime_properties) { property.type = 2; property.next = nullptr; }
            if (orig_enum(nullptr, runtime_count, &runtime_count, runtime_properties.data()) == XR_SUCCESS) {
                have_runtime_list = true;
                for (uint32_t i = 0; i < runtime_count; ++i) {
                    runtime_supported.insert(runtime_properties[i].extensionName);
                }
            }
        }
    }
    if (createInfo) {
        const auto* raw = reinterpret_cast<const XrInstanceCreateInfoRaw*>(createInfo);
        if (raw->enabledExtensionCount > 0 && raw->enabledExtensionNames) {
            const bool strip_unsupported_fb = g_ignore_unsupported_fb_ext.load(std::memory_order_relaxed);
            const bool native_hand_supported =
                have_runtime_list && runtime_supported.count("XR_EXT_hand_tracking") > 0;
            g_have_native_hand_tracking.store(native_hand_supported, std::memory_order_release);
            bool modified = false;
            filtered_exts.reserve(raw->enabledExtensionCount);
            for (uint32_t i = 0; i < raw->enabledExtensionCount; ++i) {
                const char* ext = raw->enabledExtensionNames[i];
                if (!ext) continue;
                if (have_runtime_list && runtime_supported.count(ext) > 0) {
                    filtered_exts.push_back(ext);
                    continue;
                }
                if (is_emulated_extension_name(ext, native_hand_supported)) {
                    modified = true;
                    PQB_HOOK(TAG, "Emulating extension (stripped from native runtime): %s", ext);
                    continue;
                }
                if (have_runtime_list && strip_unsupported_fb && is_ignorable_vendor_extension(ext)) {
                    modified = true;
                    PQB_HOOK(TAG, "Ignored unsupported vendor extension: %s", ext);
                    continue;
                }
                filtered_exts.push_back(ext);
            }
            if (modified) {
                filtered_ci = *raw;
                filtered_ci.enabledExtensionCount = static_cast<uint32_t>(filtered_exts.size());
                filtered_ci.enabledExtensionNames = filtered_exts.empty() ? nullptr : filtered_exts.data();
                effective_ci = &filtered_ci;
            }
        }
    }

    const XrResult res = orig(effective_ci, instance);
    if (res == XR_SUCCESS && instance && *instance != 0) {
        const auto enabled = [&](const char* name) {
            const auto* raw = reinterpret_cast<const XrInstanceCreateInfoRaw*>(effective_ci);
            if (!raw || !raw->enabledExtensionNames) return false;
            for (uint32_t i = 0; i < raw->enabledExtensionCount; ++i) {
                if (raw->enabledExtensionNames[i] && std::strcmp(raw->enabledExtensionNames[i], name) == 0) return true;
            }
            return false;
        };
        const auto native = [&](const char* name) {
            return runtime_supported.count(name) != 0 && enabled(name);
        };
        auto gipa = g_orig_get_proc_addr.load(std::memory_order_acquire);
        xr_event_queue_clear();
        {
            std::lock_guard<std::mutex> lock(g_state_mutex);
            g_active_instance = *instance;
            resolve_path_helpers_locked(*instance);
            PQB_HOOK(TAG, "xrCreateInstance ok inst=0x%llx (picoNeo3=0x%llx oculusTouch=0x%llx)",
                     static_cast<unsigned long long>(*instance),
                     static_cast<unsigned long long>(g_pico_neo3_path),
                     static_cast<unsigned long long>(g_oculus_touch_path));
        }
        xr_passthrough_on_instance_created(*instance, gipa,
            native("XR_FB_passthrough"), native("XR_FB_passthrough_keyboard_hands"),
            native("XR_FB_triangle_mesh"), native("XR_META_passthrough_preferences"));
        SpatialSceneNativeCaps scene_caps{};
        scene_caps.spatial_entity = native("XR_FB_spatial_entity");
        scene_caps.query = native("XR_FB_spatial_entity_query");
        scene_caps.storage = native("XR_FB_spatial_entity_storage");
        scene_caps.storage_batch = native("XR_FB_spatial_entity_storage_batch");
        scene_caps.container = native("XR_FB_spatial_entity_container");
        scene_caps.user = native("XR_FB_spatial_entity_user");
        scene_caps.sharing = native("XR_FB_spatial_entity_sharing");
        scene_caps.scene = native("XR_FB_scene");
        scene_caps.scene_capture = native("XR_FB_scene_capture");
        scene_caps.mesh = native("XR_META_spatial_entity_mesh");
        scene_caps.discovery = native("XR_META_spatial_entity_discovery");
        scene_caps.persistence = native("XR_META_spatial_entity_persistence");
        xr_spatial_scene_on_instance_created(*instance, gipa, scene_caps);
        xr_composition_on_instance_created(*instance, gipa,
            native("XR_FB_color_space"), native("XR_FB_composition_layer_alpha_blend"),
            native("XR_FB_composition_layer_depth_test"), native("XR_FB_composition_layer_image_layout"),
            native("XR_FB_composition_layer_settings"), native("XR_FB_space_warp"));
        xr_upscaler_on_instance_created(*instance, gipa);
        xr_hand_tracking_on_instance_created(*instance, gipa,
            native("XR_EXT_hand_tracking"), native("XR_FB_hand_tracking_aim"),
            native("XR_FB_hand_tracking_capsules"), native("XR_FB_hand_tracking_mesh"));
        xr_haptics_touch_on_instance_created(*instance, gipa,
            native("XR_FB_haptic_pcm"), native("XR_FB_haptic_amplitude_envelope"));
        xr_social_tracking_on_instance_created(*instance, gipa,
            native("XR_FB_body_tracking"), native("XR_FB_face_tracking2"),
            native("XR_FB_face_tracking"), native("XR_FB_eye_tracking_social"),
            native("XR_META_body_tracking_full_body"),
            native("XR_META_body_tracking_fidelity"),
            native("XR_META_body_tracking_calibration"));
        start_hot_reload_thread();
    }
    return res;
}

XrResult hooked_xrGetSystemProperties(XrInstance instance, XrSystemId systemId, XrSystemProperties* properties) {
    auto orig = g_orig_get_system_properties.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;
    const XrResult res = orig(instance, systemId, properties);
    if (res != XR_SUCCESS || !properties) return res;

    bool has_space_warp_props = false;
    {
        const auto* cur = reinterpret_cast<const XrBaseInStructure*>(properties->next);
        uint32_t depth = 0;
        while (cur && depth < 64) {
            if (cur->type == XR_TYPE_SYSTEM_SPACE_WARP_PROPERTIES_FB) {
                has_space_warp_props = true;
                break;
            }
            cur = cur->next;
            ++depth;
        }
    }

    uint32_t eye_width = 0;
    uint32_t eye_height = 0;
    if (has_space_warp_props) {
        auto gipa = g_orig_get_proc_addr.load(std::memory_order_acquire);
        PFN_xrVoidFunction enum_fn = nullptr;
        if (gipa && gipa(instance, "xrEnumerateViewConfigurationViews", &enum_fn) == XR_SUCCESS && enum_fn) {
            using PFN_xrEnumerateViewConfigurationViews = XrResult (*)(
                XrInstance, XrSystemId, XrViewConfigurationType, uint32_t, uint32_t*, XrViewConfigurationView*);
            auto enumerate_views = reinterpret_cast<PFN_xrEnumerateViewConfigurationViews>(enum_fn);
            uint32_t view_count = 0;
            if (enumerate_views(instance, systemId, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                0, &view_count, nullptr) == XR_SUCCESS && view_count > 0 && view_count <= 8) {
                XrViewConfigurationView views[8]{};
                for (uint32_t i = 0; i < view_count; ++i) {
                    views[i].type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
                    views[i].next = nullptr;
                }
                if (enumerate_views(instance, systemId, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                    view_count, &view_count, views) == XR_SUCCESS) {
                    for (uint32_t i = 0; i < view_count; ++i) {
                        eye_width = std::max(eye_width, views[i].recommendedImageRectWidth);
                        eye_height = std::max(eye_height, views[i].recommendedImageRectHeight);
                    }
                }
            }
        }
    }
    xr_passthrough_fill_system_properties(properties->next);
    xr_spatial_scene_fill_system_properties(properties->next);
    xr_composition_fill_system_properties(properties->next, eye_width, eye_height);
    xr_hand_tracking_fill_system_properties(properties->next);
    xr_social_tracking_fill_system_properties(properties->next);
    return res;
}

XrResult hooked_xrDestroyInstance(XrInstance instance) {
    auto orig = g_orig_destroy_instance.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    stop_hot_reload_thread();
    const XrSession dangling_session = g_active_session.exchange(0, std::memory_order_acq_rel);
    if (dangling_session != 0) {
        vk_overlay_on_session_destroyed(dangling_session);
    }

    xr_passthrough_on_instance_destroyed();
    xr_spatial_scene_on_instance_destroyed();
    xr_composition_on_instance_destroyed();
    xr_upscaler_on_instance_destroyed();
    xr_hand_tracking_on_instance_destroyed();
    xr_haptics_touch_on_instance_destroyed();
    xr_social_tracking_on_instance_destroyed();
    xr_event_queue_clear();
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        if (g_active_instance == instance || g_paths_instance == instance || instance != 0) {
            reset_instance_state_locked();
        }
    }

    const XrResult res = orig(instance);
    PQB_HOOK(TAG, "xrDestroyInstance inst=0x%llx res=%d",
             static_cast<unsigned long long>(instance), res);
    return res;
}

XrResult hooked_xrSuggestInteractionProfileBindings(
    XrInstance instance,
    const XrInteractionProfileSuggestedBinding* suggestedBindings) {
    auto orig_suggest = g_orig_suggest.load(std::memory_order_acquire);
    if (!orig_suggest) return XR_ERROR_FUNCTION_UNSUPPORTED;
    if (!suggestedBindings) return XR_ERROR_VALIDATION_FAILURE;

    PFN_xrPathToString p2s = nullptr;
    PFN_xrStringToPath s2p = nullptr;
    XrPath pico_neo3_path = 0;
    XrPath oculus_touch_path = 0;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        if (g_active_instance == 0 && instance != 0) {
            g_active_instance = instance;
        }
        resolve_path_helpers_locked(instance);
        p2s = g_path_to_string;
        s2p = g_string_to_path;
        pico_neo3_path = g_pico_neo3_path;
        oculus_touch_path = g_oculus_touch_path;
    }

    if (!p2s || !s2p) {
        return orig_suggest(instance, suggestedBindings);
    }

    const std::string profile_str = path_to_string(p2s, instance, suggestedBindings->interactionProfile);
    PQB_HOOK(TAG, "xrSuggestInteractionProfileBindings profile=%s count=%u",
             profile_str.empty() ? "<unknown>" : profile_str.c_str(),
             suggestedBindings->countSuggestedBindings);

    if (!xr_haptics_is_quest_touch_profile(profile_str) ||
        suggestedBindings->countSuggestedBindings == 0 ||
        !suggestedBindings->suggestedBindings) {
        return orig_suggest(instance, suggestedBindings);
    }

    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_suggested_quest_profile = suggestedBindings->interactionProfile;
    }

    const uint32_t count = suggestedBindings->countSuggestedBindings;

    std::vector<XrActionSuggestedBinding> pico_sanitized;
    std::vector<std::string> pico_sanitized_paths;
    pico_sanitized.reserve(count);
    pico_sanitized_paths.reserve(count);

    uint32_t dropped_count = 0;
    uint32_t swapped_count = 0;

    for (uint32_t i = 0; i < count; ++i) {
        XrActionSuggestedBinding b = suggestedBindings->suggestedBindings[i];
        std::string bpath = path_to_string(p2s, instance, b.binding);

        if (!bpath.empty()) {
            // Classify action intent before remapping so aim/bridge hooks stay accurate
            {
                std::lock_guard<std::mutex> mlock(g_action_meta_mutex);
                uint32_t hand_mask = 0;
                if (bpath.find("/user/hand/left") != std::string::npos) {
                    hand_mask = 1u;
                } else if (bpath.find("/user/hand/right") != std::string::npos) {
                    hand_mask = 2u;
                }
                if (hand_mask != 0) {
                    g_action_hand_mask[b.action] |= hand_mask;
                }
                if (bpath.find("/input/aim/pose") != std::string::npos) {
                    g_aim_actions.insert(b.action);
                } else if (bpath.find("/input/trigger/value") != std::string::npos ||
                           bpath.find("/input/trigger/click") != std::string::npos) {
                    g_trigger_actions.insert(b.action);
                } else if (bpath.find("/input/grip/value") != std::string::npos ||
                           bpath.find("/input/squeeze/value") != std::string::npos) {
                    g_grip_actions.insert(b.action);
                } else if (bpath.find("/input/a/click") != std::string::npos ||
                           bpath.find("/input/x/click") != std::string::npos) {
                    g_primary_actions.insert(b.action);
                } else if (bpath.find("/input/b/click") != std::string::npos ||
                           bpath.find("/input/y/click") != std::string::npos ||
                           bpath.find("/input/menu/click") != std::string::npos) {
                    g_secondary_actions.insert(b.action);
                }
            }

            std::string translated;
            if (!xr_haptics_translate_touch_binding(bpath, translated)) {
                bpath.clear();
            } else if (translated != bpath) {
                XrPath translated_path = 0;
                if (s2p(instance, translated.c_str(), &translated_path) == XR_SUCCESS && translated_path != 0) {
                    b.binding = translated_path;
                    bpath = std::move(translated);
                    ++swapped_count;
                }
            }
            if (!bpath.empty()) {
                std::string remapped = apply_input_remap(bpath);
                if (remapped != bpath) {
                    XrPath new_path = 0;
                    if (s2p(instance, remapped.c_str(), &new_path) == XR_SUCCESS && new_path != 0) {
                        b.binding = new_path;
                        bpath = std::move(remapped);
                        ++swapped_count;
                    }
                }
            }
        }

        if (is_supported_pico_neo3_binding(bpath)) {
            pico_sanitized.push_back(b);
            pico_sanitized_paths.push_back(std::move(bpath));
        } else {
            ++dropped_count;
            PQB_INFO(TAG, "Dropped Quest-only binding[%u]: %s", i, bpath.c_str());
        }
    }

    if (swapped_count > 0) {
        PQB_HOOK(TAG, "Swapped grip/trigger on %u bindings", swapped_count);
    }

    // Delegate primary translation to OVRPort (3.4.3 handles Oculus Touch -> Pico Neo 3/4/4S
    // and controller pose offsets natively). Only fall back to direct pico_neo3_controller
    // suggest if OVRPort did not succeed, avoiding double-suggest overwrite.
    XrInteractionProfileSuggestedBinding oculus_binding = *suggestedBindings;
    if (oculus_touch_path != 0 &&
        oculus_binding.interactionProfile != oculus_touch_path) {
        oculus_binding.interactionProfile = oculus_touch_path;
    }
    oculus_binding.countSuggestedBindings = static_cast<uint32_t>(pico_sanitized.size());
    oculus_binding.suggestedBindings = pico_sanitized.data();
    const XrResult oculus_res = !pico_sanitized.empty()
        ? orig_suggest(instance, &oculus_binding)
        : orig_suggest(instance, &oculus_binding);

    if (oculus_res == XR_SUCCESS) {
        PQB_HOOK(TAG, "OVRPort accepted %zu/%u bindings (dropped=%u, swapped=%u) for %s",
                 pico_sanitized.size(), count, dropped_count, swapped_count, profile_str.c_str());
        return XR_SUCCESS;
    }

    XrResult pico_res = XR_ERROR_VALIDATION_FAILURE;
    size_t pico_submitted = 0;

    if (pico_neo3_path != 0 && !pico_sanitized.empty()) {
        XrInteractionProfileSuggestedBinding pico_binding = *suggestedBindings;
        pico_binding.interactionProfile = pico_neo3_path;
        pico_binding.countSuggestedBindings = static_cast<uint32_t>(pico_sanitized.size());
        pico_binding.suggestedBindings = pico_sanitized.data();

        pico_res = orig_suggest(instance, &pico_binding);
        pico_submitted = pico_sanitized.size();

        if (pico_res != XR_SUCCESS) {
            PQB_INFO(TAG, "Pico Neo 3 bulk suggest failed (res=%d); probing %zu bindings individually",
                     pico_res, pico_sanitized.size());
            std::vector<XrActionSuggestedBinding> valid_bindings;
            valid_bindings.reserve(pico_sanitized.size());

            for (size_t i = 0; i < pico_sanitized.size(); ++i) {
                XrInteractionProfileSuggestedBinding probe = *suggestedBindings;
                probe.interactionProfile = pico_neo3_path;
                probe.countSuggestedBindings = 1;
                probe.suggestedBindings = &pico_sanitized[i];
                const XrResult probe_res = orig_suggest(instance, &probe);
                if (probe_res == XR_SUCCESS) {
                    valid_bindings.push_back(pico_sanitized[i]);
                } else {
                    PQB_INFO(TAG, "Dropped failing Pico Neo 3 binding[%zu]: %s (res=%d)",
                             i, pico_sanitized_paths[i].c_str(), probe_res);
                }
            }

            if (!valid_bindings.empty()) {
                XrInteractionProfileSuggestedBinding final_pico = *suggestedBindings;
                final_pico.interactionProfile = pico_neo3_path;
                final_pico.countSuggestedBindings = static_cast<uint32_t>(valid_bindings.size());
                final_pico.suggestedBindings = valid_bindings.data();
                pico_res = orig_suggest(instance, &final_pico);
                pico_submitted = valid_bindings.size();
            } else {
                pico_submitted = 0;
            }
        }
    }

    PQB_HOOK(TAG, "Mapped %zu/%u bindings (dropped=%u) %s -> pico_neo3_controller (res=%d, orig_res=%d)",
             pico_submitted, count, dropped_count, profile_str.c_str(), pico_res, oculus_res);

    if (pico_res == XR_SUCCESS) {
        return XR_SUCCESS;
    }
    return oculus_res;
}

XrResult hooked_xrGetCurrentInteractionProfile(
    XrSession session,
    XrPath topLevelUserPath,
    XrInteractionProfileState* interactionProfile) {
    auto orig = g_orig_get_current_profile.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    const XrResult res = orig(session, topLevelUserPath, interactionProfile);
    if (res != XR_SUCCESS || !interactionProfile) return res;

    std::lock_guard<std::mutex> lock(g_state_mutex);
    const XrPath orig_profile = interactionProfile->interactionProfile;

    if (orig_profile != 0 && is_pico_profile_path_locked(g_active_instance, orig_profile)) {
        const XrPath target = (g_suggested_quest_profile != 0)
            ? g_suggested_quest_profile
            : g_oculus_touch_path;
        if (target != 0) {
            interactionProfile->interactionProfile = target;

            const uint64_t log_key = topLevelUserPath ^ (target * 0x9e3779b97f4a7c15ULL);
            if (g_logged_profile_rewrites.insert(log_key).second) {
                std::string user_str = path_to_string(g_path_to_string, g_active_instance, topLevelUserPath);
                std::string from_str = path_to_string(g_path_to_string, g_active_instance, orig_profile);
                std::string to_str = path_to_string(g_path_to_string, g_active_instance, target);
                PQB_HOOK(TAG, "xrGetCurrentInteractionProfile(%s): %s -> %s",
                         user_str.empty() ? "?" : user_str.c_str(),
                         from_str.empty() ? "pico" : from_str.c_str(),
                         to_str.empty() ? "oculus" : to_str.c_str());
            }
        }
    } else {
        const uint64_t log_key = topLevelUserPath ^ ((orig_profile + 1ULL) * 0x517cc1b727220a95ULL);
        if (g_logged_profile_rewrites.insert(log_key).second) {
            std::string user_str = path_to_string(g_path_to_string, g_active_instance, topLevelUserPath);
            std::string prof_str = orig_profile == 0
                ? "XR_NULL_PATH"
                : path_to_string(g_path_to_string, g_active_instance, orig_profile);
            PQB_INFO(TAG, "xrGetCurrentInteractionProfile(%s): %s",
                     user_str.empty() ? "?" : user_str.c_str(),
                     prof_str.empty() ? "<unknown>" : prof_str.c_str());
        }
    }
    return res;
}

XrResult hooked_xrAttachSessionActionSets(
    XrSession session,
    const XrSessionActionSetsAttachInfo* attachInfo) {
    auto orig = g_orig_attach_action_sets.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    const XrResult res = orig(session, attachInfo);
    if (res == XR_SUCCESS) {
        g_attached_session.store(session, std::memory_order_release);
        g_synth_profile_event_pending.store(true, std::memory_order_release);
        PQB_HOOK(TAG, "xrAttachSessionActionSets ok session=0x%llx",
                 static_cast<unsigned long long>(session));
    }
    return res;
}

XrResult hooked_xrPollEvent(XrInstance instance, XrEventDataBuffer* eventData) {
    auto orig = g_orig_poll_event.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    const XrResult res = orig(instance, eventData);
    if (res == XR_SUCCESS && eventData) {
        if (g_log_event_count.fetch_add(1, std::memory_order_relaxed) < 20) {
            PQB_INFO(TAG, "xrPollEvent type=%d", eventData->type);
        }
        if (eventData->type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED) {
            g_runtime_emitted_profile_event.store(true, std::memory_order_release);
            g_synth_profile_event_pending.store(false, std::memory_order_release);
        } else if (eventData->type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            const auto* state_ev = reinterpret_cast<const XrEventDataSessionStateChanged*>(eventData);
            if (state_ev->state == XR_SESSION_STATE_FOCUSED) {
                g_session_focused.store(true, std::memory_order_release);
            } else if (state_ev->state == XR_SESSION_STATE_STOPPING ||
                       state_ev->state == XR_SESSION_STATE_IDLE ||
                       state_ev->state == XR_SESSION_STATE_SYNCHRONIZED) {
                g_session_focused.store(false, std::memory_order_release);
            }
        }
        return res;
    }

    if (res == XR_EVENT_UNAVAILABLE && eventData) {
        if (xr_event_queue_pop(eventData)) {
            return XR_SUCCESS;
        }
        if (g_session_focused.load(std::memory_order_acquire) &&
            g_synth_profile_event_pending.load(std::memory_order_acquire) &&
            !g_runtime_emitted_profile_event.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lock(g_state_mutex);
            const XrSession attached = g_attached_session.load(std::memory_order_acquire);
            if (attached != 0 &&
                g_synth_profile_event_pending.load(std::memory_order_relaxed) &&
                !g_runtime_emitted_profile_event.load(std::memory_order_relaxed) &&
                g_suggested_quest_profile != 0) {
                auto* out_ev = reinterpret_cast<XrEventDataInteractionProfileChanged*>(eventData);
                out_ev->type = XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED;
                out_ev->next = nullptr;
                out_ev->session = attached;
                g_synth_profile_event_pending.store(false, std::memory_order_release);
                PQB_HOOK(TAG, "Synthesized XrEventDataInteractionProfileChanged for session=0x%llx",
                         static_cast<unsigned long long>(attached));
                return XR_SUCCESS;
            }
        }
    }

    return res;
}

XrResult hooked_xrCreateActionSpace(
    XrSession session,
    const XrActionSpaceCreateInfo* createInfo,
    XrSpace* space) {
    auto orig = g_orig_create_action_space.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    const XrActionSpaceCreateInfo* effective_ci = createInfo;
    XrActionSpaceCreateInfo swapped_ci{};
    int hand_kind = 0;
    if (createInfo) {
        std::string sub_str;
        PFN_xrStringToPath s2p = nullptr;
        XrInstance inst = 0;
        {
            std::lock_guard<std::mutex> lock(g_state_mutex);
            inst = g_active_instance;
            s2p = g_string_to_path;
            sub_str = path_to_string(g_path_to_string, g_active_instance, createInfo->subactionPath);
        }
        if (g_remap_swap_hands.load(std::memory_order_relaxed) && s2p && inst != 0 && !sub_str.empty()) {
            std::string swapped_sub = sub_str;
            if (swapped_sub.rfind("/user/hand/left", 0) == 0) {
                swapped_sub.replace(0, 15, "/user/hand/right");
            } else if (swapped_sub.rfind("/user/hand/right", 0) == 0) {
                swapped_sub.replace(0, 16, "/user/hand/left");
            }
            if (swapped_sub != sub_str) {
                XrPath new_sub = 0;
                if (s2p(inst, swapped_sub.c_str(), &new_sub) == XR_SUCCESS && new_sub != 0) {
                    swapped_ci = *createInfo;
                    swapped_ci.subactionPath = new_sub;
                    effective_ci = &swapped_ci;
                    sub_str = std::move(swapped_sub);
                }
            }
        }
        if (sub_str.find("/left") != std::string::npos) {
            hand_kind = 1;
        } else if (sub_str.find("/right") != std::string::npos) {
            hand_kind = 2;
        }
        const XrResult res = orig(session, effective_ci, space);
        PQB_INFO(TAG, "xrCreateActionSpace action=0x%llx sub=%s hand=%d space=0x%llx res=%d",
                 static_cast<unsigned long long>(createInfo->action),
                 sub_str.empty() ? "null" : sub_str.c_str(),
                 hand_kind,
                 space ? static_cast<unsigned long long>(*space) : 0ULL,
                 res);
        if (res == XR_SUCCESS && space && *space != 0) {
            {
                std::lock_guard<std::mutex> lock(g_spaces_mutex);
                g_action_spaces[*space] = hand_kind;
            }
            if (hand_kind == 1 || hand_kind == 2) {
                bool is_aim = false;
                {
                    std::lock_guard<std::mutex> mlock(g_action_meta_mutex);
                    is_aim = g_aim_actions.count(createInfo->action) > 0;
                }
                std::lock_guard<std::mutex> olock(g_overlay_pose_mutex);
                if (is_aim) {
                    if (hand_kind == 1 && g_left_aim_space == 0) g_left_aim_space = *space;
                    else if (hand_kind == 2 && g_right_aim_space == 0) g_right_aim_space = *space;
                } else {
                    if (hand_kind == 1 && g_left_action_space == 0) g_left_action_space = *space;
                    else if (hand_kind == 2 && g_right_action_space == 0) g_right_action_space = *space;
                }
            }
        }
        return res;
    }
    return orig(session, createInfo, space);
}

XrResult hooked_xrSyncActions(XrSession session, const XrActionsSyncInfo* syncInfo) {
    auto orig = g_orig_sync_actions.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    const XrResult res = orig(session, syncInfo);
    const uint32_t n = g_log_sync_count.fetch_add(1, std::memory_order_relaxed);
    if (n < 3 || res != XR_SUCCESS) {
        if (n < 10) {
            PQB_INFO(TAG, "xrSyncActions[%u] count=%u res=%d",
                     n, syncInfo ? syncInfo->countActiveActionSets : 0U, res);
        }
    }
    return res;
}

XrResult hooked_xrGetActionStatePose(
    XrSession session,
    const XrActionStateGetInfo* getInfo,
    XrActionStatePose* state) {
    auto orig = g_orig_get_state_pose.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    const XrResult res = orig(session, getInfo, state);
    const uint32_t n = g_log_pose_state_count.fetch_add(1, std::memory_order_relaxed);
    if (n < 8) {
        PQB_INFO(TAG, "xrGetActionStatePose[%u] act=0x%llx sub=0x%llx active=%u res=%d",
                 n,
                 getInfo ? static_cast<unsigned long long>(getInfo->action) : 0ULL,
                 getInfo ? static_cast<unsigned long long>(getInfo->subactionPath) : 0ULL,
                 state ? state->isActive : 0U,
                 res);
    }
    return res;
}

XrResult hooked_xrGetActionStateBoolean(
    XrSession session,
    const XrActionStateGetInfo* getInfo,
    XrActionStateBoolean* state) {
    auto orig = g_orig_get_state_bool.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    const XrResult res = orig(session, getInfo, state);
    if (res == XR_SUCCESS && getInfo && state && state->isActive &&
        g_remap_bridge_touch.load(std::memory_order_relaxed)) {
        bool is_trig_or_prim = false;
        bool is_sec = false;
        {
            std::lock_guard<std::mutex> mlock(g_action_meta_mutex);
            is_trig_or_prim = (g_trigger_actions.count(getInfo->action) > 0 ||
                               g_primary_actions.count(getInfo->action) > 0);
            is_sec = g_secondary_actions.count(getInfo->action) > 0;
        }
        const bool pressed = (state->currentState != 0);
        const uint64_t slot_key = make_bridge_slot_key(getInfo->action, getInfo->subactionPath);
        if (is_trig_or_prim) {
            bool emit = false;
            bool combined = false;
            {
                std::lock_guard<std::mutex> lock(g_bridge_input_mutex);
                g_bridge_trigger_sources[slot_key] = pressed;
                for (const auto& kv : g_bridge_trigger_sources) {
                    if (kv.second) { combined = true; break; }
                }
                if (combined != g_bridge_trigger_combined) {
                    g_bridge_trigger_combined = combined;
                    emit = true;
                }
            }
            if (emit) call_input_bridge_trigger(combined);
        } else if (is_sec) {
            bool emit = false;
            bool combined = false;
            {
                std::lock_guard<std::mutex> lock(g_bridge_input_mutex);
                g_bridge_secondary_sources[slot_key] = pressed;
                for (const auto& kv : g_bridge_secondary_sources) {
                    if (kv.second) { combined = true; break; }
                }
                if (combined != g_bridge_secondary_combined) {
                    g_bridge_secondary_combined = combined;
                    emit = true;
                }
            }
            if (emit) call_input_bridge_key(97 /* KEYCODE_BUTTON_B */, combined);
        }
    }
    const uint32_t n = g_log_bool_count.fetch_add(1, std::memory_order_relaxed);
    if (n < 4) {
        PQB_INFO(TAG, "xrGetActionStateBoolean[%u] act=0x%llx active=%u val=%u res=%d",
                 n,
                 getInfo ? static_cast<unsigned long long>(getInfo->action) : 0ULL,
                 state ? state->isActive : 0U,
                 state ? state->currentState : 0U,
                 res);
    }
    return res;
}

XrResult hooked_xrGetActionStateFloat(
    XrSession session,
    const XrActionStateGetInfo* getInfo,
    XrActionStateFloat* state) {
    auto orig = g_orig_get_state_float.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    const XrResult res = orig(session, getInfo, state);
    if (res == XR_SUCCESS && getInfo && state && state->isActive) {
        const bool need_hand_float =
            xr_hand_tracking_needs_controller_state() || xr_social_tracking_needs_poses();
        const bool need_bridge = g_remap_bridge_touch.load(std::memory_order_relaxed);
        if (need_hand_float || need_bridge) {
            bool analog_trigger = false;
            bool analog_grip = false;
            uint32_t hand_mask = 0;
            {
                std::lock_guard<std::mutex> meta_lock(g_action_meta_mutex);
                analog_trigger = g_trigger_actions.count(getInfo->action) > 0;
                analog_grip = g_grip_actions.count(getInfo->action) > 0;
                if (need_hand_float && (analog_trigger || analog_grip)) {
                    const XrPath left_p = g_left_hand_path.load(std::memory_order_acquire);
                    const XrPath right_p = g_right_hand_path.load(std::memory_order_acquire);
                    if (getInfo->subactionPath != 0 && getInfo->subactionPath == left_p) {
                        hand_mask = 1u;
                    } else if (getInfo->subactionPath != 0 && getInfo->subactionPath == right_p) {
                        hand_mask = 2u;
                    } else {
                        const auto it = g_action_hand_mask.find(getInfo->action);
                        if (it != g_action_hand_mask.end()) {
                            hand_mask = it->second;
                        }
                    }
                }
            }
            if (need_hand_float && (analog_trigger || analog_grip) && hand_mask != 0) {
                const float value = state->currentState;
                std::lock_guard<std::mutex> hand_lock(g_hand_state_mutex);
                if (analog_trigger) {
                    if ((hand_mask & 1u) != 0) g_left_trigger_value = value;
                    if ((hand_mask & 2u) != 0) g_right_trigger_value = value;
                } else {
                    if ((hand_mask & 1u) != 0) g_left_grip_value = value;
                    if ((hand_mask & 2u) != 0) g_right_grip_value = value;
                }
            }
            if (need_bridge && analog_trigger) {
                const bool pressed = (state->currentState > 0.55f);
                const uint64_t slot_key = make_bridge_slot_key(getInfo->action, getInfo->subactionPath);
                bool emit = false;
                bool combined = false;
                {
                    std::lock_guard<std::mutex> lock(g_bridge_input_mutex);
                    g_bridge_trigger_sources[slot_key] = pressed;
                    for (const auto& kv : g_bridge_trigger_sources) {
                        if (kv.second) { combined = true; break; }
                    }
                    if (combined != g_bridge_trigger_combined) {
                        g_bridge_trigger_combined = combined;
                        emit = true;
                    }
                }
                if (emit) call_input_bridge_trigger(combined);
            }
        }
    }
    const uint32_t n = g_log_float_count.fetch_add(1, std::memory_order_relaxed);
    if (n < 4) {
        PQB_INFO(TAG, "xrGetActionStateFloat[%u] act=0x%llx active=%u val=%.3f res=%d",
                 n,
                 getInfo ? static_cast<unsigned long long>(getInfo->action) : 0ULL,
                 state ? state->isActive : 0U,
                 state ? state->currentState : 0.0f,
                 res);
    }
    return res;
}

XrResult hooked_xrGetActionStateVector2f(
    XrSession session,
    const XrActionStateGetInfo* getInfo,
    XrActionStateVector2f* state) {
    auto orig = g_orig_get_state_vec2.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    const XrResult res = orig(session, getInfo, state);
    if (res == XR_SUCCESS && state && state->isActive) {
        if (g_remap_invert_y.load(std::memory_order_relaxed)) {
            state->currentState.y = -state->currentState.y;
        }
        if (g_remap_bridge_touch.load(std::memory_order_relaxed) && getInfo) {
            int mask = 0;
            if (state->currentState.y > 0.45f) mask |= 1;
            if (state->currentState.y < -0.45f) mask |= 2;
            if (state->currentState.x < -0.45f) mask |= 4;
            if (state->currentState.x > 0.45f) mask |= 8;
            const uint64_t slot_key = make_bridge_slot_key(getInfo->action, getInfo->subactionPath);
            int prev_combined = 0;
            int new_combined = 0;
            bool changed = false;
            {
                std::lock_guard<std::mutex> lock(g_bridge_input_mutex);
                g_bridge_stick_sources[slot_key] = mask;
                for (const auto& kv : g_bridge_stick_sources) {
                    new_combined |= kv.second;
                }
                if (new_combined != g_bridge_stick_combined) {
                    prev_combined = g_bridge_stick_combined;
                    g_bridge_stick_combined = new_combined;
                    changed = true;
                }
            }
            if (changed) {
                constexpr int kKeyCodes[4][2] = {
                    {51 /* W */, 19 /* DPAD_UP */},
                    {47 /* S */, 20 /* DPAD_DOWN */},
                    {29 /* A */, 21 /* DPAD_LEFT */},
                    {32 /* D */, 22 /* DPAD_RIGHT */}
                };
                for (int bit = 0; bit < 4; ++bit) {
                    const bool was = (prev_combined & (1 << bit)) != 0;
                    const bool now = (new_combined & (1 << bit)) != 0;
                    if (was != now) {
                        call_input_bridge_key(kKeyCodes[bit][0], now);
                        call_input_bridge_key(kKeyCodes[bit][1], now);
                    }
                }
            }
        }
    }
    const uint32_t n = g_log_vec2_count.fetch_add(1, std::memory_order_relaxed);
    if (n < 4) {
        PQB_INFO(TAG, "xrGetActionStateVector2f[%u] act=0x%llx active=%u val=(%.3f,%.3f) res=%d",
                 n,
                 getInfo ? static_cast<unsigned long long>(getInfo->action) : 0ULL,
                 state ? state->isActive : 0U,
                 state ? state->currentState.x : 0.0f,
                 state ? state->currentState.y : 0.0f,
                 res);
    }
    return res;
}

XrResult hooked_xrDestroySpace(XrSpace space) {
    auto orig = g_orig_destroy_space.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;
    if (xr_spatial_scene_destroy_space(space)) return XR_SUCCESS;

    if (space != 0) {
        bool spaces_changed = false;
        XrSpace exp_stage = space;
        if (g_stage_space.compare_exchange_strong(exp_stage, 0, std::memory_order_acq_rel)) {
            xr_spatial_scene_set_stage_space(0);
            spaces_changed = true;
        }
        XrSpace exp_view = space;
        if (g_view_space.compare_exchange_strong(exp_view, 0, std::memory_order_acq_rel)) {
            spaces_changed = true;
        }
        XrSpace exp_local = space;
        if (g_local_space.compare_exchange_strong(exp_local, 0, std::memory_order_acq_rel)) {
            spaces_changed = true;
        }
        XrSpace exp_base = space;
        g_last_hand_base_space.compare_exchange_strong(exp_base, 0, std::memory_order_acq_rel);
        if (spaces_changed) {
            xr_social_tracking_set_spaces(
                g_view_space.load(std::memory_order_acquire),
                g_stage_space.load(std::memory_order_acquire),
                g_local_space.load(std::memory_order_acquire));
        }

        {
            std::lock_guard<std::mutex> lock(g_spaces_mutex);
            g_action_spaces.erase(space);
        }
        {
            std::lock_guard<std::mutex> olock(g_overlay_pose_mutex);
            if (g_left_action_space == space) {
                g_left_action_space = 0;
                g_left_overlay_pose.valid = false;
            }
            if (g_right_action_space == space) {
                g_right_action_space = 0;
                g_right_overlay_pose.valid = false;
            }
            if (g_left_aim_space == space) g_left_aim_space = 0;
            if (g_right_aim_space == space) g_right_aim_space = 0;
        }
    }
    return orig(space);
}

void apply_controller_pose_offset(int hand_kind, XrSpaceLocation* location) {
    if (!location) return;
    thread_local uint64_t tl_gen = 0;
    thread_local PoseOffsetCache tl_cache{};
    const uint64_t gen = g_pose_offset_gen.load(std::memory_order_acquire);
    if (tl_gen != gen) {
        std::lock_guard<std::mutex> lock(g_pose_offset_mutex);
        tl_cache = g_pose_offset_data;
        tl_gen = g_pose_offset_gen.load(std::memory_order_relaxed);
    }

    if (tl_cache.has_rot && (location->locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
        const XrQuaternionf& offset = (hand_kind == 1) ? tl_cache.rot_left : tl_cache.rot_right;
        location->pose.orientation = mul_quat(location->pose.orientation, offset);
    }
    if (tl_cache.has_pos && (location->locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)) {
        const float eff_pos_x = (hand_kind == 1) ? -tl_cache.pos_x : tl_cache.pos_x;
        if (location->locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) {
            const XrVector3f delta = rotate_vec3_by_quat(
                location->pose.orientation, eff_pos_x, tl_cache.pos_y, tl_cache.pos_z);
            location->pose.position.x += delta.x;
            location->pose.position.y += delta.y;
            location->pose.position.z += delta.z;
        } else {
            location->pose.position.x += eff_pos_x;
            location->pose.position.y += tl_cache.pos_y;
            location->pose.position.z += tl_cache.pos_z;
        }
    }
}

XrResult locate_space_with_offsets_only(
    XrSpace space,
    XrSpace baseSpace,
    XrTime time,
    XrSpaceLocation* location) {
    auto orig = g_orig_locate_space.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    const XrResult res = orig(space, baseSpace, time, location);
    if (res != XR_SUCCESS || !location) return res;

    int hand_kind = 0;
    bool is_action_space = false;
    {
        std::lock_guard<std::mutex> lock(g_spaces_mutex);
        auto it = g_action_spaces.find(space);
        if (it != g_action_spaces.end()) {
            is_action_space = true;
            hand_kind = it->second;
        }
    }
    if (is_action_space) {
        apply_controller_pose_offset(hand_kind, location);
    }
    return res;
}

XrResult hooked_xrLocateSpace(
    XrSpace space,
    XrSpace baseSpace,
    XrTime time,
    XrSpaceLocation* location) {
    auto orig = g_orig_locate_space.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;
    if (location &&
        xr_spatial_scene_locate_space(
            space, baseSpace, time, orig, g_stage_space.load(std::memory_order_acquire), location)) {
        return XR_SUCCESS;
    }

    const XrResult res = orig(space, baseSpace, time, location);
    if (res != XR_SUCCESS || !location) return res;

    constexpr XrSpaceLocationFlags kValidPoseBits =
        XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
    const bool valid_pose = (location->locationFlags & kValidPoseBits) == kValidPoseBits;

    const XrSpace view_sp = g_view_space.load(std::memory_order_relaxed);
    if (view_sp != 0 && space == view_sp && valid_pose &&
        baseSpace != view_sp && xr_social_tracking_needs_poses()) {
        XrPosef left_pose{};
        XrPosef right_pose{};
        bool left_valid = false;
        bool right_valid = false;
        {
            std::lock_guard<std::mutex> lock(g_hand_state_mutex);
            g_head_pose = location->pose;
            g_head_pose_valid = true;
            g_head_ref_space = baseSpace;
            left_pose = g_left_hand_pose;
            right_pose = g_right_hand_pose;
            left_valid = g_left_hand_pose_valid;
            right_valid = g_right_hand_pose_valid;
        }
        xr_social_tracking_update_poses(
            location->pose, true, left_pose, left_valid, right_pose, right_valid, baseSpace);
    }

    bool is_action_space = false;
    int hand_kind = 0;
    {
        std::lock_guard<std::mutex> lock(g_spaces_mutex);
        auto it = g_action_spaces.find(space);
        if (it != g_action_spaces.end()) {
            is_action_space = true;
            hand_kind = it->second;
        }
    }
    if (!is_action_space) {
        return res;
    }

    const uint32_t loc_n = g_log_locate_count.fetch_add(1, std::memory_order_relaxed);
    const bool has_valid = (location->locationFlags & kValidPoseBits) != 0;
    if (loc_n < 6 || (has_valid && g_log_locate_valid_count.fetch_add(1, std::memory_order_relaxed) < 4)) {
        PQB_INFO(TAG, "xrLocateSpace(action) space=0x%llx flags=0x%llx pos=(%.3f,%.3f,%.3f) ori=(%.3f,%.3f,%.3f,%.3f)",
                 static_cast<unsigned long long>(space),
                 static_cast<unsigned long long>(location->locationFlags),
                 location->pose.position.x, location->pose.position.y, location->pose.position.z,
                 location->pose.orientation.x, location->pose.orientation.y,
                 location->pose.orientation.z, location->pose.orientation.w);
    }

    apply_controller_pose_offset(hand_kind, location);

    if ((hand_kind == 1 || hand_kind == 2) && valid_pose) {
        g_last_hand_base_space.store(baseSpace, std::memory_order_relaxed);

        const bool need_hand = xr_hand_tracking_needs_controller_state();
        const bool need_social = xr_social_tracking_needs_poses();
        if (need_hand || need_social) {
            const int hand_index = hand_kind - 1;
            float trigger_value = 0.0f;
            float grip_value = 0.0f;
            XrPosef head_pose{};
            bool head_valid = false;
            XrSpace head_ref = 0;
            XrPosef left_pose{};
            XrPosef right_pose{};
            bool left_valid = false;
            bool right_valid = false;
            {
                std::lock_guard<std::mutex> lock(g_hand_state_mutex);
                if (hand_index == 0) {
                    g_left_hand_pose = location->pose;
                    g_left_hand_pose_valid = true;
                    trigger_value = g_left_trigger_value;
                    grip_value = g_left_grip_value;
                } else {
                    g_right_hand_pose = location->pose;
                    g_right_hand_pose_valid = true;
                    trigger_value = g_right_trigger_value;
                    grip_value = g_right_grip_value;
                }
                head_pose = g_head_pose;
                head_valid = g_head_pose_valid;
                head_ref = g_head_ref_space;
                left_pose = g_left_hand_pose;
                right_pose = g_right_hand_pose;
                left_valid = g_left_hand_pose_valid;
                right_valid = g_right_hand_pose_valid;
            }
            if (need_hand) {
                xr_hand_tracking_update_controller_state(
                    hand_index, location->pose, true, trigger_value, grip_value);
            }
            if (need_social) {
                xr_social_tracking_update_poses(
                    head_pose, head_valid, left_pose, left_valid, right_pose, right_valid, head_ref);
            }
        }

        const int rmode = g_controller_render_mode.load(std::memory_order_relaxed);
        if (rmode == static_cast<int>(ControllerRenderMode::OVERLAY_3D) ||
            rmode == static_cast<int>(ControllerRenderMode::BOTH)) {
            std::lock_guard<std::mutex> lock(g_overlay_pose_mutex);
            g_overlay_base_space = baseSpace;
            OverlayPose& dst = (hand_kind == 1) ? g_left_overlay_pose : g_right_overlay_pose;
            dst.qx = location->pose.orientation.x;
            dst.qy = location->pose.orientation.y;
            dst.qz = location->pose.orientation.z;
            dst.qw = location->pose.orientation.w;
            dst.px = location->pose.position.x;
            dst.py = location->pose.position.y;
            dst.pz = location->pose.position.z;
            dst.valid = true;
        }
    }
    return res;
}

XrResult hooked_xrEnumerateDisplayRefreshRatesFB(
    XrSession session,
    uint32_t rateCapacityInput,
    uint32_t* rateCountOutput,
    float* displayRefreshRates) {
    if (auto orig = g_orig_enum_refresh_rates.load(std::memory_order_acquire)) {
        return orig(session, rateCapacityInput, rateCountOutput, displayRefreshRates);
    }
    if (!rateCountOutput) return XR_ERROR_VALIDATION_FAILURE;
    *rateCountOutput = 2;
    if (rateCapacityInput == 0 || !displayRefreshRates) return XR_SUCCESS;
    if (rateCapacityInput < 2) return XR_ERROR_SIZE_INSUFFICIENT;
    displayRefreshRates[0] = 72.0f;
    displayRefreshRates[1] = 90.0f;
    return XR_SUCCESS;
}

XrResult hooked_xrGetDisplayRefreshRateFB(XrSession session, float* displayRefreshRate) {
    if (!displayRefreshRate) return XR_ERROR_VALIDATION_FAILURE;
    if (auto orig = g_orig_get_refresh_rate.load(std::memory_order_acquire)) {
        if (orig(session, displayRefreshRate) == XR_SUCCESS) {
            return XR_SUCCESS;
        }
    }
    const int target = g_target_refresh_rate.load(std::memory_order_relaxed);
    *displayRefreshRate = target > 0 ? static_cast<float>(target) : read_milli(g_current_refresh_rate_milli);
    return XR_SUCCESS;
}

XrResult hooked_xrRequestDisplayRefreshRateFB(XrSession session, float displayRefreshRate) {
    const int forced = g_target_refresh_rate.load(std::memory_order_relaxed);
    const float effective = forced > 0 ? static_cast<float>(forced) : displayRefreshRate;
    if (effective > 0.0f) {
        store_milli(g_current_refresh_rate_milli, effective);
    }
    if (auto orig = g_orig_request_refresh_rate.load(std::memory_order_acquire)) {
        const XrResult res = orig(session, effective);
        PQB_HOOK(TAG, "xrRequestDisplayRefreshRateFB(req=%.1f, effective=%.1f) -> %d",
                 displayRefreshRate, effective, res);
        return res;
    }
    PQB_HOOK(TAG, "Emulated xrRequestDisplayRefreshRateFB(%.1f Hz)", effective);
    return XR_SUCCESS;
}

XrResult hooked_xrCreateFoveationProfileFB(
    XrSession session,
    const void* createInfo,
    uint64_t* profile) {
    if (auto orig = g_orig_create_foveation.load(std::memory_order_acquire)) {
        return orig(session, createInfo, profile);
    }
    if (!profile) return XR_ERROR_VALIDATION_FAILURE;
    *profile = 0xF07EA000ULL + g_foveation_profile_seq.fetch_add(1, std::memory_order_relaxed);
    return XR_SUCCESS;
}

XrResult hooked_xrDestroyFoveationProfileFB(uint64_t profile) {
    if (auto orig = g_orig_destroy_foveation.load(std::memory_order_acquire)) {
        return orig(profile);
    }
    return XR_SUCCESS;
}

XrResult hooked_xrUpdateSwapchainFB(uint64_t swapchain, const void* state) {
    if (auto orig = g_orig_update_swapchain_fb.load(std::memory_order_acquire)) {
        return orig(swapchain, state);
    }
    return XR_SUCCESS;
}

XrResult hooked_xrGetSwapchainStateFB(uint64_t swapchain, void* state) {
    if (auto orig = g_orig_get_swapchain_state_fb.load(std::memory_order_acquire)) {
        return orig(swapchain, state);
    }
    return XR_SUCCESS;
}

XrResult hooked_xrGetInstanceProcAddr(
    XrInstance instance,
    const char* name,
    PFN_xrVoidFunction* function) {
    auto orig = g_orig_get_proc_addr.load(std::memory_order_acquire);
    if (!orig) {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        if (g_loader_handle) {
            orig = reinterpret_cast<PFN_xrGetInstanceProcAddr>(
                dlsym(g_loader_handle, "xrGetInstanceProcAddr"));
            if (orig && orig != hooked_xrGetInstanceProcAddr) {
                g_orig_get_proc_addr.store(orig, std::memory_order_release);
            }
        }
    }
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    if (!name || !function) return XR_ERROR_VALIDATION_FAILURE;
    const XrResult res = orig(instance, name, function);
    const void* runtime_fn = res == XR_SUCCESS ? reinterpret_cast<void*>(*function) : nullptr;
    void* wrapped = openxr_wrap_proc_addr(name, const_cast<void*>(runtime_fn));
    if (wrapped) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(wrapped);
        return XR_SUCCESS;
    }
    if (res != XR_SUCCESS) *function = nullptr;
    return res;
}

struct XrRenderModelPathInfoFB {
    XrStructureType type;
    void* next;
    XrPath path;
};

struct XrRenderModelPropertiesFB {
    XrStructureType type;
    void* next;
    uint32_t vendorId;
    char modelName[64];
    uint64_t modelKey;
    uint32_t modelVersion;
    uint64_t flags;
};

struct XrRenderModelLoadInfoFB {
    XrStructureType type;
    const void* next;
    uint64_t modelKey;
};

struct XrRenderModelBufferFB {
    XrStructureType type;
    void* next;
    uint32_t bufferCapacityInput;
    uint32_t bufferCountOutput;
    uint8_t* buffer;
};

XrResult hooked_xrEnumerateRenderModelPathsFB(
    XrSession /*session*/,
    uint32_t pathCapacityInput,
    uint32_t* pathCountOutput,
    XrRenderModelPathInfoFB* paths) {
    if (!pathCountOutput) return XR_ERROR_VALIDATION_FAILURE;
    *pathCountOutput = 2;
    if (pathCapacityInput == 0) return XR_SUCCESS;
    if (pathCapacityInput < 2) return XR_ERROR_SIZE_INSUFFICIENT;
    if (!paths) return XR_ERROR_VALIDATION_FAILURE;
    XrPath left_p = 0, right_p = 0;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        left_p = g_fb_left_model_path ? g_fb_left_model_path : 0xFB01ULL;
        right_p = g_fb_right_model_path ? g_fb_right_model_path : 0xFB02ULL;
    }
    paths[0].path = left_p;
    paths[1].path = right_p;
    PQB_INFO(TAG, "xrEnumerateRenderModelPathsFB count=2 (L=0x%llx R=0x%llx)",
             static_cast<unsigned long long>(left_p), static_cast<unsigned long long>(right_p));
    return XR_SUCCESS;
}

XrResult hooked_xrGetRenderModelPropertiesFB(
    XrSession /*session*/,
    XrPath path,
    XrRenderModelPropertiesFB* properties) {
    if (!properties) return XR_ERROR_VALIDATION_FAILURE;
    properties->vendorId = 0x2833;
    properties->modelVersion = 1;
    properties->flags = 0;

    bool is_right = false;
    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        if (path != 0 && (path == g_fb_right_model_path || path == 0xFB02ULL)) {
            is_right = true;
        } else if (g_path_to_string && g_active_instance && path != 0) {
            std::string ps = path_to_string(g_path_to_string, g_active_instance, path);
            if (ps.find("right") != std::string::npos) is_right = true;
        }
    }

    if (is_right) {
        properties->modelKey = 2;
        std::strncpy(properties->modelName, "Oculus Quest 2 (Right Controller)", sizeof(properties->modelName) - 1);
    } else {
        properties->modelKey = 1;
        std::strncpy(properties->modelName, "Oculus Quest 2 (Left Controller)", sizeof(properties->modelName) - 1);
    }
    properties->modelName[sizeof(properties->modelName) - 1] = '\0';
    PQB_INFO(TAG, "xrGetRenderModelPropertiesFB path=0x%llx -> %s",
             static_cast<unsigned long long>(path), properties->modelName);
    return XR_SUCCESS;
}

XrResult hooked_xrLoadRenderModelFB(
    XrSession /*session*/,
    const XrRenderModelLoadInfoFB* info,
    XrRenderModelBufferFB* buffer) {
    if (!info || !buffer) return XR_ERROR_VALIDATION_FAILURE;

    const bool is_right = (info->modelKey == 2);
    std::lock_guard<std::mutex> lock(g_fb_glb_mutex);
    std::vector<uint8_t>& glb = is_right ? g_fb_glb_right : g_fb_glb_left;
    if (glb.empty()) {
        build_system_controller_glb(is_right, glb);
    }
    if (glb.empty()) return -1;

    const uint32_t total = static_cast<uint32_t>(glb.size());
    buffer->bufferCountOutput = total;
    if (buffer->bufferCapacityInput == 0 || !buffer->buffer) return XR_SUCCESS;
    if (buffer->bufferCapacityInput < total) return XR_ERROR_SIZE_INSUFFICIENT;
    std::memcpy(buffer->buffer, glb.data(), total);
    PQB_INFO(TAG, "xrLoadRenderModelFB key=%llu bytes=%u (original Pico Neo 3 system mesh)",
             static_cast<unsigned long long>(info->modelKey), total);
    return XR_SUCCESS;
}

XrResult hooked_xrGetSystem(XrInstance instance, const void* getInfo, XrSystemId* systemId) {
    auto orig = g_orig_get_system.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;
    return orig(instance, getInfo, systemId);
}

XrResult hooked_xrGetReferenceSpaceBoundsRect(
    XrSession session, XrReferenceSpaceType referenceSpaceType, XrExtent2Df* bounds) {
    auto orig = g_orig_get_bounds_rect.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;
    return orig(session, referenceSpaceType, bounds);
}

XrResult hooked_xrCreateReferenceSpace(XrSession session, const void* createInfo, XrSpace* space) {
    auto orig = g_orig_create_reference_space.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;
    const XrResult res = orig(session, createInfo, space);
    if (res == XR_SUCCESS && space && *space && createInfo) {
        struct RawReferenceSpaceCreateInfo {
            XrStructureType type;
            const void* next;
            XrReferenceSpaceType referenceSpaceType;
            XrPosef poseInReferenceSpace;
        };
        const auto* info = reinterpret_cast<const RawReferenceSpaceCreateInfo*>(createInfo);
        if (info->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_STAGE) {
            g_stage_space.store(*space, std::memory_order_release);
            xr_spatial_scene_set_stage_space(*space);
            xr_social_tracking_set_spaces(
                g_view_space.load(std::memory_order_acquire),
                *space,
                g_local_space.load(std::memory_order_acquire));
        } else if (info->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_VIEW) {
            g_view_space.store(*space, std::memory_order_release);
            xr_social_tracking_set_spaces(
                *space,
                g_stage_space.load(std::memory_order_acquire),
                g_local_space.load(std::memory_order_acquire));
        } else if (info->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL) {
            g_local_space.store(*space, std::memory_order_release);
            xr_social_tracking_set_spaces(
                g_view_space.load(std::memory_order_acquire),
                g_stage_space.load(std::memory_order_acquire),
                *space);
        }
    }
    return res;
}

XrResult hooked_xrCreateSession(XrInstance instance, const void* createInfo, XrSession* session) {
    auto orig = g_orig_create_session.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;
    const XrResult res = orig(instance, createInfo, session);
    if (res == XR_SUCCESS && session && *session) {
        g_active_session.store(*session, std::memory_order_release);
        auto gipa = g_orig_get_proc_addr.load(std::memory_order_acquire);
        vk_overlay_on_session_created(instance, *session, createInfo, reinterpret_cast<void*>(gipa));
        float bounds_w = 0.0f;
        float bounds_d = 0.0f;
        PFN_xrGetReferenceSpaceBoundsRect get_bounds = nullptr;
        PFN_xrVoidFunction bounds_fn = nullptr;
        if (gipa && gipa(instance, "xrGetReferenceSpaceBoundsRect", &bounds_fn) == XR_SUCCESS && bounds_fn) {
            get_bounds = reinterpret_cast<PFN_xrGetReferenceSpaceBoundsRect>(bounds_fn);
        }
        if (get_bounds) {
            XrExtent2Df bounds{};
            const XrResult bounds_res = get_bounds(*session, XR_REFERENCE_SPACE_TYPE_STAGE, &bounds);
            if (bounds_res == XR_SUCCESS) {
                bounds_w = bounds.width;
                bounds_d = bounds.height;
            }
        }
        xr_spatial_scene_on_session_created(*session, bounds_w, bounds_d);
        xr_upscaler_on_session_created(*session, createInfo);

        const int target_hz = g_target_refresh_rate.load(std::memory_order_relaxed);
        if (target_hz > 0 && gipa) {
            PFN_xrVoidFunction req_fn = nullptr;
            if (gipa(instance, "xrRequestDisplayRefreshRateFB", &req_fn) == XR_SUCCESS && req_fn) {
                auto typed_req = reinterpret_cast<PFN_xrRequestDisplayRefreshRateFB>(req_fn);
                if (typed_req != hooked_xrRequestDisplayRefreshRateFB) {
                    g_orig_request_refresh_rate.store(typed_req, std::memory_order_release);
                }
                const XrResult rr = typed_req(*session, static_cast<float>(target_hz));
                store_milli(g_current_refresh_rate_milli, static_cast<float>(target_hz));
                PQB_HOOK(TAG, "Applied target refresh rate %d Hz on session 0x%llx (res=%d)",
                         target_hz, static_cast<unsigned long long>(*session), rr);
            }
        }
    }
    return res;
}

XrResult hooked_xrDestroySession(XrSession session) {
    xr_passthrough_on_session_destroyed(session);
    xr_spatial_scene_on_session_destroyed(session);
    xr_upscaler_on_session_destroyed(session);
    xr_hand_tracking_on_session_destroyed(session);
    xr_social_tracking_on_session_destroyed(session);
    xr_event_queue_clear();
    XrSession exp_active = session;
    g_active_session.compare_exchange_strong(exp_active, 0, std::memory_order_acq_rel);
    XrSession exp_attached = session;
    if (g_attached_session.compare_exchange_strong(exp_attached, 0, std::memory_order_acq_rel)) {
        g_synth_profile_event_pending.store(false, std::memory_order_release);
    }
    g_session_focused.store(false, std::memory_order_release);
    g_stage_space.store(0, std::memory_order_release);
    g_view_space.store(0, std::memory_order_release);
    g_local_space.store(0, std::memory_order_release);
    g_last_hand_base_space.store(0, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(g_spaces_mutex);
        g_action_spaces.clear();
    }
    vk_overlay_on_session_destroyed(session);
    {
        std::lock_guard<std::mutex> olock(g_overlay_pose_mutex);
        g_left_overlay_pose = OverlayPose{};
        g_right_overlay_pose = OverlayPose{};
        g_overlay_base_space = 0;
        g_left_action_space = 0;
        g_right_action_space = 0;
        g_left_aim_space = 0;
        g_right_aim_space = 0;
    }
    {
        std::lock_guard<std::mutex> hlock(g_hand_state_mutex);
        g_head_pose = XrPosef{};
        g_head_pose_valid = false;
        g_head_ref_space = 0;
        g_left_hand_pose = XrPosef{};
        g_right_hand_pose = XrPosef{};
        g_left_hand_pose_valid = false;
        g_right_hand_pose_valid = false;
        g_left_trigger_value = 0.0f;
        g_right_trigger_value = 0.0f;
        g_left_grip_value = 0.0f;
        g_right_grip_value = 0.0f;
    }
    reset_bridge_inputs();
    auto orig = g_orig_destroy_session.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;
    return orig(session);
}

void update_social_head_pose_end_frame(const XrFrameEndInfo* frame_info) {
    if (!frame_info || !xr_social_tracking_needs_poses()) return;

    XrPosef head_pose{};
    bool head_valid = false;
    XrSpace ref_space = g_stage_space.load(std::memory_order_acquire);
    if (ref_space == 0) ref_space = g_local_space.load(std::memory_order_acquire);
    if (ref_space == 0) ref_space = g_last_hand_base_space.load(std::memory_order_acquire);

    const XrSpace view_sp = g_view_space.load(std::memory_order_acquire);
    auto orig_locate = g_orig_locate_space.load(std::memory_order_acquire);
    if (view_sp != 0 && ref_space != 0 && orig_locate != nullptr) {
        XrSpaceLocation head_loc{};
        head_loc.type = XR_TYPE_SPACE_LOCATION;
        head_loc.next = nullptr;
        constexpr XrSpaceLocationFlags kValidBits =
            XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
        if (orig_locate(view_sp, ref_space, frame_info->displayTime, &head_loc) == XR_SUCCESS &&
            (head_loc.locationFlags & kValidBits) == kValidBits) {
            head_pose = head_loc.pose;
            head_valid = true;
        }
    }

    if (!head_valid && frame_info->layers != nullptr && frame_info->layerCount > 0) {
        for (uint32_t i = 0; i < frame_info->layerCount; ++i) {
            const XrCompositionLayerBaseHeader* hdr = frame_info->layers[i];
            if (hdr && hdr->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
                const auto* proj = reinterpret_cast<const XrCompositionLayerProjection*>(hdr);
                if (proj->viewCount >= 1 && proj->views != nullptr) {
                    if (proj->viewCount >= 2) {
                        const auto& p0 = proj->views[0].pose.position;
                        const auto& p1 = proj->views[1].pose.position;
                        head_pose.position = {
                            (p0.x + p1.x) * 0.5f,
                            (p0.y + p1.y) * 0.5f,
                            (p0.z + p1.z) * 0.5f
                        };
                    } else {
                        head_pose.position = proj->views[0].pose.position;
                    }
                    head_pose.orientation = proj->views[0].pose.orientation;
                    if (proj->space != 0) ref_space = proj->space;
                    head_valid = true;
                    break;
                }
            }
        }
    }

    if (head_valid) {
        XrPosef left_pose{};
        XrPosef right_pose{};
        bool left_valid = false;
        bool right_valid = false;
        {
            std::lock_guard<std::mutex> lock(g_hand_state_mutex);
            g_head_pose = head_pose;
            g_head_pose_valid = true;
            if (ref_space != 0) g_head_ref_space = ref_space;
            left_pose = g_left_hand_pose;
            right_pose = g_right_hand_pose;
            left_valid = g_left_hand_pose_valid;
            right_valid = g_right_hand_pose_valid;
        }
        xr_social_tracking_update_poses(
            head_pose, true, left_pose, left_valid, right_pose, right_valid, ref_space);
    }
}

XrResult hooked_xrEndFrame(XrSession session, const void* frameEndInfo) {
    auto orig = g_orig_end_frame.load(std::memory_order_acquire);
    if (!orig) return XR_ERROR_FUNCTION_UNSUPPORTED;

    if (!frameEndInfo) return orig(session, frameEndInfo);

    const auto* frame_info = reinterpret_cast<const XrFrameEndInfo*>(frameEndInfo);
    update_social_head_pose_end_frame(frame_info);

    thread_local SanitizedFrameStorage tl_composition_storage;
    const CompositionSanitizeResult composition_result = xr_composition_sanitize_end_frame_layers(
        frame_info->layers, frame_info->layerCount, tl_composition_storage);

    thread_local std::vector<const XrCompositionLayerBaseHeader*> tl_passthrough_layers;
    if (tl_passthrough_layers.size() < tl_composition_storage.layers.size()) {
        tl_passthrough_layers.resize(tl_composition_storage.layers.size());
    }
    uint32_t passthrough_count = 0;
    xr_passthrough_filter_end_frame_layers(
        tl_composition_storage.layers.data(),
        static_cast<uint32_t>(tl_composition_storage.layers.size()),
        tl_passthrough_layers.data(),
        static_cast<uint32_t>(tl_composition_storage.layers.size()),
        &passthrough_count,
        nullptr);

    const XrCompositionLayerBaseHeader* const* safe_layers =
        (passthrough_count > 0) ? tl_passthrough_layers.data() : nullptr;
    const uint32_t safe_layer_count = passthrough_count;

    XrFrameEndInfo sanitized_frame = *frame_info;
    sanitized_frame.layers = safe_layers;
    sanitized_frame.layerCount = safe_layer_count;

    thread_local UpscaledFrameStorage tl_upscaled_storage;
    const bool upscaled = xr_upscaler_process_end_frame(
        session, safe_layers, safe_layer_count,
        composition_result.flip_y, composition_result.sharpening_boost, tl_upscaled_storage);
    if (upscaled) {
        sanitized_frame.layers = tl_upscaled_storage.layers.data();
        sanitized_frame.layerCount = static_cast<uint32_t>(tl_upscaled_storage.layers.size());
    }
    const void* effective_frame_info = &sanitized_frame;

    const int mode = g_controller_render_mode.load(std::memory_order_relaxed);
    if (mode == static_cast<int>(ControllerRenderMode::OVERLAY_3D) ||
        mode == static_cast<int>(ControllerRenderMode::BOTH)) {
        const uint64_t n = g_end_frame_count.fetch_add(1, std::memory_order_relaxed);
        if (n == 0) {
            PQB_INFO(TAG, "xrEndFrame overlay_3d active (mode=%d)", mode);
        }
        OverlayPose left_p{}, right_p{};
        XrSpace base_space = 0;
        XrSpace left_sp = 0;
        XrSpace right_sp = 0;
        XrSpace left_aim = 0;
        XrSpace right_aim = 0;
        {
            std::lock_guard<std::mutex> lock(g_overlay_pose_mutex);
            left_p = g_left_overlay_pose;
            right_p = g_right_overlay_pose;
            base_space = g_overlay_base_space;
            left_sp = g_left_action_space;
            right_sp = g_right_action_space;
            left_aim = g_left_aim_space;
            right_aim = g_right_aim_space;
        }
        struct RawFrameEndInfo {
            XrStructureType type;
            const void* next;
            XrTime displayTime;
            int32_t environmentBlendMode;
            uint32_t layerCount;
            const void* const* layers;
        };
        const auto* fei = reinterpret_cast<const RawFrameEndInfo*>(frameEndInfo);
        RawFrameEndInfo modified_fei{};
        const void* layers_buf[16]{};
        auto locate_with_offsets = g_orig_locate_space.load(std::memory_order_acquire)
            ? locate_space_with_offsets_only
            : nullptr;
        if (vk_overlay_prepare_end_frame(
                session, fei->displayTime, base_space, left_sp, right_sp, left_aim, right_aim,
                reinterpret_cast<void*>(locate_with_offsets), left_p, right_p,
                effective_frame_info, &modified_fei, layers_buf, 16)) {
            const XrResult overlay_res = orig(session, &modified_fei);
            if (overlay_res == XR_SUCCESS) {
                return XR_SUCCESS;
            }
            vk_overlay_disable_for_session(session, overlay_res);
            const XrResult fallback_res = orig(session, effective_frame_info);
            if (upscaled && fallback_res < 0 &&
                fallback_res != XR_ERROR_CALL_ORDER_INVALID &&
                fallback_res != XR_ERROR_SESSION_NOT_RUNNING) {
                xr_upscaler_trip_circuit_breaker(session, fallback_res);
                sanitized_frame.layers = safe_layers;
                sanitized_frame.layerCount = safe_layer_count;
                return orig(session, effective_frame_info);
            }
            return fallback_res;
        }
    }
    const XrResult end_frame_res = orig(session, effective_frame_info);
    if (upscaled && end_frame_res < 0 &&
        end_frame_res != XR_ERROR_CALL_ORDER_INVALID &&
        end_frame_res != XR_ERROR_SESSION_NOT_RUNNING) {
        xr_upscaler_trip_circuit_breaker(session, end_frame_res);
        sanitized_frame.layers = safe_layers;
        sanitized_frame.layerCount = safe_layer_count;
        return orig(session, effective_frame_info);
    }
    return end_frame_res;
}

template <typename Fn>
void* wrap_slot(std::atomic<Fn>& slot, Fn hook_fn, void* orig_fn) {
    if (!orig_fn) return nullptr;
    Fn typed_orig = reinterpret_cast<Fn>(orig_fn);
    if (typed_orig == hook_fn) {
        return orig_fn;
    }
    slot.store(typed_orig, std::memory_order_release);
    return reinterpret_cast<void*>(hook_fn);
}

} // namespace

void openxr_set_java_vm(JavaVM* vm) {
    g_java_vm.store(vm, std::memory_order_release);
}

void openxr_set_package_name(const std::string& package_name) {
    {
        std::lock_guard<std::mutex> lock(g_hot_reload_mutex);
        g_package_name = package_name;
    }
    xr_spatial_scene_set_package_name(package_name);
}

void openxr_apply_config(const PackageConfig& cfg) {
    store_milli(g_pitch_milli, cfg.controller_pitch_offset_deg);
    store_milli(g_yaw_milli, cfg.controller_yaw_offset_deg);
    store_milli(g_roll_milli, cfg.controller_roll_offset_deg);
    store_milli(g_pos_x_micro, cfg.controller_pos_x_offset_m * 1000.0f);
    store_milli(g_pos_y_micro, cfg.controller_pos_y_offset_m * 1000.0f);
    store_milli(g_pos_z_micro, cfg.controller_pos_z_offset_m * 1000.0f);
    update_pose_offset_cache(
        cfg.controller_pitch_offset_deg,
        cfg.controller_yaw_offset_deg,
        cfg.controller_roll_offset_deg,
        cfg.controller_pos_x_offset_m,
        cfg.controller_pos_y_offset_m,
        cfg.controller_pos_z_offset_m);
    g_last_upscaler_sharpness_milli.store(to_milli(cfg.upscaler_sharpness), std::memory_order_relaxed);
    g_swap_grip_trigger.store(cfg.swap_grip_trigger, std::memory_order_relaxed);
    g_controller_render_mode.store(static_cast<int>(cfg.controller_render_mode), std::memory_order_relaxed);
    g_target_refresh_rate.store(cfg.target_refresh_rate, std::memory_order_relaxed);
    g_emulate_foveation.store(cfg.emulate_foveation, std::memory_order_relaxed);
    g_ignore_unsupported_fb_ext.store(cfg.ignore_unsupported_fb_ext, std::memory_order_relaxed);
    g_enable_spatial_scene.store(cfg.enable_spatial_scene, std::memory_order_relaxed);
    g_enable_composition_layers.store(cfg.emulate_composition_layers, std::memory_order_relaxed);
    g_enable_hand_tracking.store(cfg.emulate_hand_tracking_ext, std::memory_order_relaxed);
    g_controller_hand_fallback.store(cfg.controller_hand_fallback, std::memory_order_relaxed);
    g_enable_haptic_pcm.store(cfg.emulate_haptic_pcm, std::memory_order_relaxed);
    g_enable_social_tracking.store(cfg.emulate_social_tracking, std::memory_order_relaxed);
    g_passthrough_mode.store(static_cast<int>(cfg.passthrough_mode), std::memory_order_relaxed);
    g_color_space_mode.store(static_cast<int>(cfg.color_space_mode), std::memory_order_relaxed);
    g_upscaler_mode.store(static_cast<int>(cfg.upscaler_mode), std::memory_order_relaxed);
    g_space_warp_mode.store(static_cast<int>(cfg.space_warp_mode), std::memory_order_relaxed);
    xr_passthrough_apply_config(cfg);
    xr_spatial_scene_apply_config(cfg);
    xr_composition_apply_config(cfg);
    xr_upscaler_apply_config(cfg);
    xr_hand_tracking_apply_config(cfg);
    xr_haptics_touch_apply_config(cfg);
    xr_social_tracking_apply_config(cfg);

    g_remap_swap_hands.store(cfg.input_remap.swap_hands, std::memory_order_relaxed);
    g_remap_swap_sticks.store(cfg.input_remap.swap_thumbsticks, std::memory_order_relaxed);
    g_remap_invert_y.store(cfg.input_remap.invert_thumbstick_y, std::memory_order_relaxed);
    g_remap_bridge_touch.store(cfg.input_remap.bridge_trigger_to_touch, std::memory_order_relaxed);
    g_remap_trigger_src.store(static_cast<int>(cfg.input_remap.trigger_source), std::memory_order_relaxed);
    g_remap_grip_src.store(static_cast<int>(cfg.input_remap.grip_source), std::memory_order_relaxed);
    g_remap_primary_ax_src.store(static_cast<int>(cfg.input_remap.primary_ax_source), std::memory_order_relaxed);
    g_remap_secondary_by_src.store(static_cast<int>(cfg.input_remap.secondary_by_source), std::memory_order_relaxed);
    g_remap_stick_click_src.store(static_cast<int>(cfg.input_remap.thumbstick_click_source), std::memory_order_relaxed);
    g_remap_menu_src.store(static_cast<int>(cfg.input_remap.menu_source), std::memory_order_relaxed);

    PQB_INFO(TAG, "config: swapGrip=%d renderMode=%d remap(hands=%d sticks=%d invY=%d bridge=%d trig=%d grip=%d ax=%d by=%d sc=%d menu=%d)",
             cfg.swap_grip_trigger ? 1 : 0, static_cast<int>(cfg.controller_render_mode),
             cfg.input_remap.swap_hands ? 1 : 0, cfg.input_remap.swap_thumbsticks ? 1 : 0,
             cfg.input_remap.invert_thumbstick_y ? 1 : 0, cfg.input_remap.bridge_trigger_to_touch ? 1 : 0,
             static_cast<int>(cfg.input_remap.trigger_source), static_cast<int>(cfg.input_remap.grip_source),
             static_cast<int>(cfg.input_remap.primary_ax_source), static_cast<int>(cfg.input_remap.secondary_by_source),
             static_cast<int>(cfg.input_remap.thumbstick_click_source), static_cast<int>(cfg.input_remap.menu_source));
}

void* openxr_wrap_proc_addr(const char* symbol_name, void* orig_fn) {
    if (!symbol_name) return orig_fn;

    if (is_fb_render_model_enabled()) {
        if (std::strcmp(symbol_name, "xrEnumerateRenderModelPathsFB") == 0) {
            return reinterpret_cast<void*>(hooked_xrEnumerateRenderModelPathsFB);
        }
        if (std::strcmp(symbol_name, "xrGetRenderModelPropertiesFB") == 0) {
            return reinterpret_cast<void*>(hooked_xrGetRenderModelPropertiesFB);
        }
        if (std::strcmp(symbol_name, "xrLoadRenderModelFB") == 0) {
            return reinterpret_cast<void*>(hooked_xrLoadRenderModelFB);
        }
    }
    if (std::strcmp(symbol_name, "xrEnumerateDisplayRefreshRatesFB") == 0) {
        if (orig_fn) return wrap_slot(g_orig_enum_refresh_rates, hooked_xrEnumerateDisplayRefreshRatesFB, orig_fn);
        if (g_target_refresh_rate.load(std::memory_order_relaxed) > 0)
            return reinterpret_cast<void*>(hooked_xrEnumerateDisplayRefreshRatesFB);
        return nullptr;
    }
    if (std::strcmp(symbol_name, "xrGetDisplayRefreshRateFB") == 0) {
        if (orig_fn) return wrap_slot(g_orig_get_refresh_rate, hooked_xrGetDisplayRefreshRateFB, orig_fn);
        if (g_target_refresh_rate.load(std::memory_order_relaxed) > 0)
            return reinterpret_cast<void*>(hooked_xrGetDisplayRefreshRateFB);
        return nullptr;
    }
    if (std::strcmp(symbol_name, "xrRequestDisplayRefreshRateFB") == 0) {
        if (orig_fn) return wrap_slot(g_orig_request_refresh_rate, hooked_xrRequestDisplayRefreshRateFB, orig_fn);
        if (g_target_refresh_rate.load(std::memory_order_relaxed) > 0)
            return reinterpret_cast<void*>(hooked_xrRequestDisplayRefreshRateFB);
        return nullptr;
    }
    if (std::strcmp(symbol_name, "xrCreateFoveationProfileFB") == 0) {
        if (orig_fn) return wrap_slot(g_orig_create_foveation, hooked_xrCreateFoveationProfileFB, orig_fn);
        if (g_emulate_foveation.load(std::memory_order_relaxed))
            return reinterpret_cast<void*>(hooked_xrCreateFoveationProfileFB);
        return nullptr;
    }
    if (std::strcmp(symbol_name, "xrDestroyFoveationProfileFB") == 0) {
        if (orig_fn) return wrap_slot(g_orig_destroy_foveation, hooked_xrDestroyFoveationProfileFB, orig_fn);
        if (g_emulate_foveation.load(std::memory_order_relaxed))
            return reinterpret_cast<void*>(hooked_xrDestroyFoveationProfileFB);
        return nullptr;
    }
    if (std::strcmp(symbol_name, "xrUpdateSwapchainFB") == 0) {
        if (orig_fn) return wrap_slot(g_orig_update_swapchain_fb, hooked_xrUpdateSwapchainFB, orig_fn);
        if (g_emulate_foveation.load(std::memory_order_relaxed))
            return reinterpret_cast<void*>(hooked_xrUpdateSwapchainFB);
        return nullptr;
    }
    if (std::strcmp(symbol_name, "xrGetSwapchainStateFB") == 0) {
        if (orig_fn) return wrap_slot(g_orig_get_swapchain_state_fb, hooked_xrGetSwapchainStateFB, orig_fn);
        if (g_emulate_foveation.load(std::memory_order_relaxed))
            return reinterpret_cast<void*>(hooked_xrGetSwapchainStateFB);
        return nullptr;
    }
    void* module_fn = xr_passthrough_get_proc_addr(symbol_name, orig_fn);
    if (module_fn) return module_fn;
    module_fn = xr_spatial_scene_get_proc_addr(symbol_name, orig_fn);
    if (module_fn != orig_fn) return module_fn;
    module_fn = xr_composition_get_proc_addr(symbol_name, orig_fn);
    if (module_fn) return module_fn;
    module_fn = xr_upscaler_get_proc_addr(symbol_name, orig_fn);
    if (module_fn) return module_fn;
    module_fn = xr_hand_tracking_get_proc_addr(symbol_name, orig_fn);
    if (module_fn) return module_fn;
    module_fn = xr_haptics_touch_get_proc_addr(symbol_name, orig_fn);
    if (module_fn) return module_fn;
    module_fn = xr_social_tracking_get_proc_addr(symbol_name, orig_fn);
    if (module_fn && module_fn != orig_fn) return module_fn;

    if (!orig_fn) return nullptr;

    if (std::strcmp(symbol_name, "xrGetSystem") == 0) {
        return wrap_slot(g_orig_get_system, hooked_xrGetSystem, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrGetSystemProperties") == 0) {
        return wrap_slot(g_orig_get_system_properties, hooked_xrGetSystemProperties, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrGetReferenceSpaceBoundsRect") == 0) {
        return wrap_slot(g_orig_get_bounds_rect, hooked_xrGetReferenceSpaceBoundsRect, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrCreateReferenceSpace") == 0) {
        return wrap_slot(g_orig_create_reference_space, hooked_xrCreateReferenceSpace, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrEnumerateInstanceExtensionProperties") == 0) {
        return wrap_slot(g_orig_enumerate_exts, hooked_xrEnumerateInstanceExtensionProperties, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrCreateSession") == 0) {
        return wrap_slot(g_orig_create_session, hooked_xrCreateSession, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrDestroySession") == 0) {
        return wrap_slot(g_orig_destroy_session, hooked_xrDestroySession, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrEndFrame") == 0) {
        return wrap_slot(g_orig_end_frame, hooked_xrEndFrame, orig_fn);
    }

    if (std::strcmp(symbol_name, "xrGetInstanceProcAddr") == 0) {
        return wrap_slot(g_orig_get_proc_addr, hooked_xrGetInstanceProcAddr, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrCreateInstance") == 0) {
        return wrap_slot(g_orig_create_instance, hooked_xrCreateInstance, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrDestroyInstance") == 0) {
        return wrap_slot(g_orig_destroy_instance, hooked_xrDestroyInstance, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrSuggestInteractionProfileBindings") == 0) {
        return wrap_slot(g_orig_suggest, hooked_xrSuggestInteractionProfileBindings, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrGetCurrentInteractionProfile") == 0) {
        return wrap_slot(g_orig_get_current_profile, hooked_xrGetCurrentInteractionProfile, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrCreateActionSpace") == 0) {
        return wrap_slot(g_orig_create_action_space, hooked_xrCreateActionSpace, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrDestroySpace") == 0) {
        return wrap_slot(g_orig_destroy_space, hooked_xrDestroySpace, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrLocateSpace") == 0) {
        return wrap_slot(g_orig_locate_space, hooked_xrLocateSpace, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrAttachSessionActionSets") == 0) {
        return wrap_slot(g_orig_attach_action_sets, hooked_xrAttachSessionActionSets, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrPollEvent") == 0) {
        return wrap_slot(g_orig_poll_event, hooked_xrPollEvent, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrSyncActions") == 0) {
        return wrap_slot(g_orig_sync_actions, hooked_xrSyncActions, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrGetActionStatePose") == 0) {
        return wrap_slot(g_orig_get_state_pose, hooked_xrGetActionStatePose, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrGetActionStateBoolean") == 0) {
        return wrap_slot(g_orig_get_state_bool, hooked_xrGetActionStateBoolean, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrGetActionStateFloat") == 0) {
        return wrap_slot(g_orig_get_state_float, hooked_xrGetActionStateFloat, orig_fn);
    }
    if (std::strcmp(symbol_name, "xrGetActionStateVector2f") == 0) {
        return wrap_slot(g_orig_get_state_vec2, hooked_xrGetActionStateVector2f, orig_fn);
    }

    return orig_fn;
}

void openxr_on_loader_loaded(void* loader_handle) {
    if (!loader_handle) return;

    {
        std::lock_guard<std::mutex> lock(g_state_mutex);
        g_loader_handle = loader_handle;
    }

    void* gipa = dlsym(loader_handle, "xrGetInstanceProcAddr");
    if (gipa) {
        openxr_wrap_proc_addr("xrGetInstanceProcAddr", gipa);
    }
    if (void* ee = dlsym(loader_handle, "xrEnumerateInstanceExtensionProperties")) {
        openxr_wrap_proc_addr("xrEnumerateInstanceExtensionProperties", ee);
    }
    if (void* ci = dlsym(loader_handle, "xrCreateInstance")) {
        openxr_wrap_proc_addr("xrCreateInstance", ci);
    }
    if (void* di = dlsym(loader_handle, "xrDestroyInstance")) {
        openxr_wrap_proc_addr("xrDestroyInstance", di);
    }

    g_hooks_installed.store(true, std::memory_order_release);
    PQB_INFO(TAG, "OpenXR loader ready handle=%p gipa=%p", loader_handle, gipa);
}

void openxr_install_hooks() {
    if (g_hooks_installed.load(std::memory_order_acquire)) return;

    void* handle = dlopen("libpqb_ovrport_openxr.so", RTLD_NOW | RTLD_NOLOAD);
    if (!handle) {
        handle = dlopen("libopenxr_loader.so", RTLD_NOW | RTLD_NOLOAD);
    }
    if (handle) {
        openxr_on_loader_loaded(handle);
        dlclose(handle);
    }
}

} // namespace pqb
