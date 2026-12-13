#pragma once

#include <cstddef>
#include <cstdint>

namespace pqb {

// ============================================================================
// OpenXR 1.0 Core Primitive Types & Handles
// ============================================================================

using XrResult = int32_t;
using XrVersion = uint64_t;
using XrFlags64 = uint64_t;
using XrBool32 = uint32_t;
using XrTime = int64_t;
using XrDuration = int64_t;
using XrPath = uint64_t;
using XrSystemId = uint64_t;

using XrInstance = uint64_t;
using XrSession = uint64_t;
using XrSpace = uint64_t;
using XrSwapchain = uint64_t;
using XrAction = uint64_t;
using XrActionSet = uint64_t;

// Extension handles
using XrHandTrackerEXT = uint64_t;
using XrPassthroughFB = uint64_t;
using XrPassthroughLayerFB = uint64_t;
using XrGeometryInstanceFB = uint64_t;
using XrTriangleMeshFB = uint64_t;
using XrBodyTrackerFB = uint64_t;
using XrFaceTrackerFB = uint64_t;
using XrFaceTracker2FB = uint64_t;
using XrEyeTrackerFB = uint64_t;
using XrAsyncRequestIdFB = uint64_t;

using XrStructureType = int32_t;
using XrSessionState = int32_t;
using XrViewConfigurationType = int32_t;
using XrEnvironmentBlendMode = int32_t;
using XrReferenceSpaceType = int32_t;

using XrSpaceLocationFlags = XrFlags64;
using XrSpaceVelocityFlags = XrFlags64;
using XrInstanceCreateFlags = XrFlags64;
using XrSessionCreateFlags = XrFlags64;
using XrSwapchainCreateFlags = XrFlags64;
using XrSwapchainUsageFlags = XrFlags64;
using XrCompositionLayerFlags = XrFlags64;
using XrViewStateFlags = XrFlags64;

using PFN_xrVoidFunction = void (*)(void);

constexpr XrBool32 XR_FALSE = 0;
constexpr XrBool32 XR_TRUE = 1;
constexpr uint64_t XR_NULL_HANDLE = 0;
constexpr XrPath XR_NULL_PATH = 0;
constexpr XrSystemId XR_NULL_SYSTEM_ID = 0;
constexpr XrDuration XR_INFINITE_DURATION = 0x7fffffffffffffffLL;
constexpr XrDuration XR_MIN_HAPTIC_DURATION = -1;
constexpr float XR_FREQUENCY_UNSPECIFIED = 0.0f;

constexpr uint32_t XR_MAX_EXTENSION_NAME_SIZE = 128;
constexpr uint32_t XR_MAX_API_LAYER_NAME_SIZE = 256;
constexpr uint32_t XR_MAX_API_LAYER_DESCRIPTION_SIZE = 256;
constexpr uint32_t XR_MAX_SYSTEM_NAME_SIZE = 256;
constexpr uint32_t XR_MAX_APPLICATION_NAME_SIZE = 128;
constexpr uint32_t XR_MAX_ENGINE_NAME_SIZE = 128;
constexpr uint32_t XR_MAX_RUNTIME_NAME_SIZE = 128;
constexpr uint32_t XR_MAX_PATH_LENGTH = 256;
constexpr uint32_t XR_MAX_STRUCTURE_NAME_SIZE = 64;
constexpr uint32_t XR_MAX_RESULT_STRING_SIZE = 64;
constexpr uint32_t XR_UUID_SIZE_EXT = 16;

// ============================================================================
// XrResult Constants
// ============================================================================

constexpr XrResult XR_SUCCESS = 0;
constexpr XrResult XR_TIMEOUT_EXPIRED = 1;
constexpr XrResult XR_SESSION_LOSS_PENDING = 3;
constexpr XrResult XR_EVENT_UNAVAILABLE = 4;
constexpr XrResult XR_SPACE_BOUNDS_UNAVAILABLE = 7;
constexpr XrResult XR_SESSION_NOT_FOCUSED = 8;
constexpr XrResult XR_FRAME_DISCARDED = 9;

constexpr XrResult XR_ERROR_VALIDATION_FAILURE = -1;
constexpr XrResult XR_ERROR_RUNTIME_FAILURE = -2;
constexpr XrResult XR_ERROR_OUT_OF_MEMORY = -3;
constexpr XrResult XR_ERROR_API_VERSION_UNSUPPORTED = -4;
constexpr XrResult XR_ERROR_INITIALIZATION_FAILED = -6;
constexpr XrResult XR_ERROR_FUNCTION_UNSUPPORTED = -7;
constexpr XrResult XR_ERROR_FEATURE_UNSUPPORTED = -8;
constexpr XrResult XR_ERROR_EXTENSION_NOT_PRESENT = -9;
constexpr XrResult XR_ERROR_LIMIT_REACHED = -10;
constexpr XrResult XR_ERROR_SIZE_INSUFFICIENT = -11;
constexpr XrResult XR_ERROR_HANDLE_INVALID = -12;
constexpr XrResult XR_ERROR_INSTANCE_LOST = -13;
constexpr XrResult XR_ERROR_SESSION_RUNNING = -14;
constexpr XrResult XR_ERROR_SESSION_NOT_RUNNING = -16;
constexpr XrResult XR_ERROR_SESSION_LOST = -17;
constexpr XrResult XR_ERROR_SYSTEM_INVALID = -18;
constexpr XrResult XR_ERROR_PATH_INVALID = -19;
constexpr XrResult XR_ERROR_PATH_COUNT_EXCEEDED = -20;
constexpr XrResult XR_ERROR_PATH_FORMAT_INVALID = -21;
constexpr XrResult XR_ERROR_PATH_UNSUPPORTED = -22;
constexpr XrResult XR_ERROR_LAYER_INVALID = -23;
constexpr XrResult XR_ERROR_LAYER_LIMIT_EXCEEDED = -24;
constexpr XrResult XR_ERROR_SWAPCHAIN_RECT_INVALID = -25;
constexpr XrResult XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED = -26;
constexpr XrResult XR_ERROR_ACTION_TYPE_MISMATCH = -27;
constexpr XrResult XR_ERROR_SESSION_NOT_READY = -28;
constexpr XrResult XR_ERROR_SESSION_NOT_STOPPING = -29;
constexpr XrResult XR_ERROR_TIME_INVALID = -30;
constexpr XrResult XR_ERROR_REFERENCE_SPACE_UNSUPPORTED = -31;
constexpr XrResult XR_ERROR_FILE_ACCESS_ERROR = -32;
constexpr XrResult XR_ERROR_FILE_CONTENTS_INVALID = -33;
constexpr XrResult XR_ERROR_FORM_FACTOR_UNSUPPORTED = -34;
constexpr XrResult XR_ERROR_FORM_FACTOR_UNAVAILABLE = -35;
constexpr XrResult XR_ERROR_API_LAYER_NOT_PRESENT = -36;
constexpr XrResult XR_ERROR_CALL_ORDER_INVALID = -37;
constexpr XrResult XR_ERROR_GRAPHICS_DEVICE_INVALID = -38;
constexpr XrResult XR_ERROR_POSE_INVALID = -39;
constexpr XrResult XR_ERROR_INDEX_OUT_OF_RANGE = -40;
constexpr XrResult XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED = -41;
constexpr XrResult XR_ERROR_ENVIRONMENT_BLEND_MODE_UNSUPPORTED = -42;
constexpr XrResult XR_ERROR_NAME_DUPLICATED = -44;
constexpr XrResult XR_ERROR_NAME_INVALID = -45;
constexpr XrResult XR_ERROR_ACTIONSET_NOT_ATTACHED = -46;
constexpr XrResult XR_ERROR_ACTIONSETS_ALREADY_ATTACHED = -47;
constexpr XrResult XR_ERROR_LOCALIZED_NAME_DUPLICATED = -48;
constexpr XrResult XR_ERROR_LOCALIZED_NAME_INVALID = -49;
constexpr XrResult XR_ERROR_GRAPHICS_REQUIREMENTS_CALL_MISSING = -50;
constexpr XrResult XR_ERROR_RUNTIME_UNAVAILABLE = -51;

// Extension XrResult values
constexpr XrResult XR_ERROR_COLOR_SPACE_UNSUPPORTED_FB = -1000108000;
constexpr XrResult XR_ERROR_SPACE_COMPONENT_NOT_SUPPORTED_FB = -1000113000;
constexpr XrResult XR_ERROR_SPACE_COMPONENT_NOT_ENABLED_FB = -1000113001;
constexpr XrResult XR_ERROR_SPACE_COMPONENT_STATUS_PENDING_FB = -1000113002;
constexpr XrResult XR_ERROR_SPACE_COMPONENT_STATUS_ALREADY_SET_FB = -1000113003;
constexpr XrResult XR_ERROR_UNEXPECTED_STATE_PASSTHROUGH_FB = -1000118000;
constexpr XrResult XR_ERROR_FEATURE_ALREADY_CREATED_PASSTHROUGH_FB = -1000118001;
constexpr XrResult XR_ERROR_FEATURE_REQUIRED_PASSTHROUGH_FB = -1000118002;
constexpr XrResult XR_ERROR_NOT_PERMITTED_PASSTHROUGH_FB = -1000118003;
constexpr XrResult XR_ERROR_INSUFFICIENT_RESOURCES_PASSTHROUGH_FB = -1000118004;
constexpr XrResult XR_ERROR_UNKNOWN_PASSTHROUGH_FB = -1000118050;
constexpr XrResult XR_ERROR_SPACE_LOCALIZATION_FAILED_META = -1000113010;
constexpr XrResult XR_ERROR_SPACE_MAPPING_INSUFFICIENT_FB = -1000169000;
constexpr XrResult XR_ERROR_SPACE_LOCALIZATION_FAILED_FB = -1000169001;
constexpr XrResult XR_ERROR_SPACE_NETWORK_TIMEOUT_FB = -1000169002;
constexpr XrResult XR_ERROR_SPACE_NETWORK_REQUEST_FAILED_FB = -1000169003;
constexpr XrResult XR_ERROR_SPACE_CLOUD_STORAGE_DISABLED_FB = -1000169004;

// ============================================================================
// Core Enum Values
// ============================================================================

constexpr XrSessionState XR_SESSION_STATE_UNKNOWN = 0;
constexpr XrSessionState XR_SESSION_STATE_IDLE = 1;
constexpr XrSessionState XR_SESSION_STATE_READY = 2;
constexpr XrSessionState XR_SESSION_STATE_SYNCHRONIZED = 3;
constexpr XrSessionState XR_SESSION_STATE_VISIBLE = 4;
constexpr XrSessionState XR_SESSION_STATE_FOCUSED = 5;
constexpr XrSessionState XR_SESSION_STATE_STOPPING = 6;
constexpr XrSessionState XR_SESSION_STATE_LOSS_PENDING = 7;
constexpr XrSessionState XR_SESSION_STATE_EXITING = 8;

constexpr XrViewConfigurationType XR_VIEW_CONFIGURATION_TYPE_PRIMARY_MONO = 1;
constexpr XrViewConfigurationType XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO = 2;

constexpr XrEnvironmentBlendMode XR_ENVIRONMENT_BLEND_MODE_OPAQUE = 1;
constexpr XrEnvironmentBlendMode XR_ENVIRONMENT_BLEND_MODE_ADDITIVE = 2;
constexpr XrEnvironmentBlendMode XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND = 3;

constexpr XrReferenceSpaceType XR_REFERENCE_SPACE_TYPE_VIEW = 1;
constexpr XrReferenceSpaceType XR_REFERENCE_SPACE_TYPE_LOCAL = 2;
constexpr XrReferenceSpaceType XR_REFERENCE_SPACE_TYPE_STAGE = 3;
constexpr XrReferenceSpaceType XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT = 1000426000;

constexpr XrSpaceLocationFlags XR_SPACE_LOCATION_ORIENTATION_VALID_BIT = 0x00000001ULL;
constexpr XrSpaceLocationFlags XR_SPACE_LOCATION_POSITION_VALID_BIT = 0x00000002ULL;
constexpr XrSpaceLocationFlags XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT = 0x00000004ULL;
constexpr XrSpaceLocationFlags XR_SPACE_LOCATION_POSITION_TRACKED_BIT = 0x00000008ULL;

constexpr XrSpaceVelocityFlags XR_SPACE_VELOCITY_LINEAR_VALID_BIT = 0x00000001ULL;
constexpr XrSpaceVelocityFlags XR_SPACE_VELOCITY_ANGULAR_VALID_BIT = 0x00000002ULL;

constexpr XrCompositionLayerFlags XR_COMPOSITION_LAYER_CORRECT_CHROMATIC_ABERRATION_BIT = 0x00000001ULL;
constexpr XrCompositionLayerFlags XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT = 0x00000002ULL;
constexpr XrCompositionLayerFlags XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT = 0x00000004ULL;

// ============================================================================
// XrStructureType Constants (Exact Khronos xr.xml Values)
// ============================================================================

// OpenXR 1.0 Core
constexpr XrStructureType XR_TYPE_UNKNOWN = 0;
constexpr XrStructureType XR_TYPE_API_LAYER_PROPERTIES = 1;
constexpr XrStructureType XR_TYPE_EXTENSION_PROPERTIES = 2;
constexpr XrStructureType XR_TYPE_INSTANCE_CREATE_INFO = 3;
constexpr XrStructureType XR_TYPE_SYSTEM_GET_INFO = 4;
constexpr XrStructureType XR_TYPE_SYSTEM_PROPERTIES = 5;
constexpr XrStructureType XR_TYPE_VIEW_LOCATE_INFO = 6;
constexpr XrStructureType XR_TYPE_VIEW = 7;
constexpr XrStructureType XR_TYPE_SESSION_CREATE_INFO = 8;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_CREATE_INFO = 9;
constexpr XrStructureType XR_TYPE_SESSION_BEGIN_INFO = 10;
constexpr XrStructureType XR_TYPE_VIEW_STATE = 11;
constexpr XrStructureType XR_TYPE_FRAME_END_INFO = 12;
constexpr XrStructureType XR_TYPE_HAPTIC_VIBRATION = 13;
constexpr XrStructureType XR_TYPE_EVENT_DATA_BUFFER = 16;
constexpr XrStructureType XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING = 17;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED = 18;
constexpr XrStructureType XR_TYPE_ACTION_STATE_BOOLEAN = 23;
constexpr XrStructureType XR_TYPE_ACTION_STATE_FLOAT = 24;
constexpr XrStructureType XR_TYPE_ACTION_STATE_VECTOR2F = 25;
constexpr XrStructureType XR_TYPE_ACTION_STATE_POSE = 27;
constexpr XrStructureType XR_TYPE_ACTION_SET_CREATE_INFO = 28;
constexpr XrStructureType XR_TYPE_ACTION_CREATE_INFO = 29;
constexpr XrStructureType XR_TYPE_INSTANCE_PROPERTIES = 32;
constexpr XrStructureType XR_TYPE_FRAME_WAIT_INFO = 33;
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_PROJECTION = 35;
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_QUAD = 36;
constexpr XrStructureType XR_TYPE_REFERENCE_SPACE_CREATE_INFO = 37;
constexpr XrStructureType XR_TYPE_ACTION_SPACE_CREATE_INFO = 38;
constexpr XrStructureType XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING = 40;
constexpr XrStructureType XR_TYPE_VIEW_CONFIGURATION_VIEW = 41;
constexpr XrStructureType XR_TYPE_SPACE_LOCATION = 42;
constexpr XrStructureType XR_TYPE_SPACE_VELOCITY = 43;
constexpr XrStructureType XR_TYPE_FRAME_STATE = 44;
constexpr XrStructureType XR_TYPE_VIEW_CONFIGURATION_PROPERTIES = 45;
constexpr XrStructureType XR_TYPE_FRAME_BEGIN_INFO = 46;
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW = 48;
constexpr XrStructureType XR_TYPE_EVENT_DATA_EVENTS_LOST = 49;
constexpr XrStructureType XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING = 51;
constexpr XrStructureType XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED = 52;
constexpr XrStructureType XR_TYPE_INTERACTION_PROFILE_STATE = 53;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO = 55;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO = 56;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO = 57;
constexpr XrStructureType XR_TYPE_ACTION_STATE_GET_INFO = 58;
constexpr XrStructureType XR_TYPE_HAPTIC_ACTION_INFO = 59;
constexpr XrStructureType XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO = 60;
constexpr XrStructureType XR_TYPE_ACTIONS_SYNC_INFO = 61;

// XR_KHR_composition_layer_cube (ext 7)
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_CUBE_KHR = 1000006000;

// XR_KHR_composition_layer_depth (ext 11)
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_DEPTH_INFO_KHR = 1000010000;

// XR_KHR_composition_layer_cylinder (ext 18) & equirect (ext 19)
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR = 1000017000;
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_EQUIRECT_KHR = 1000018000;

// XR_KHR_opengl_es_enable (ext 25) & XR_KHR_vulkan_enable (ext 26)
constexpr XrStructureType XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR = 1000024001;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR = 1000024002;
constexpr XrStructureType XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR = 1000024003;
constexpr XrStructureType XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR = 1000025000;
constexpr XrStructureType XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR = 1000025001;
constexpr XrStructureType XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR = 1000025002;

// XR_KHR_composition_layer_color_scale_bias (ext 35)
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_COLOR_SCALE_BIAS_KHR = 1000034000;

// XR_FB_composition_layer_image_layout (ext 41) & XR_FB_composition_layer_alpha_blend (ext 42)
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_IMAGE_LAYOUT_FB = 1000040000;
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_ALPHA_BLEND_FB = 1000041001;

// XR_EXT_hand_tracking (ext 52)
constexpr XrStructureType XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT = 1000051000;
constexpr XrStructureType XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT = 1000051001;
constexpr XrStructureType XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT = 1000051002;
constexpr XrStructureType XR_TYPE_HAND_JOINT_LOCATIONS_EXT = 1000051003;
constexpr XrStructureType XR_TYPE_HAND_JOINT_VELOCITIES_EXT = 1000051004;

// XR_FB_composition_layer_secure_content (ext 73)
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_SECURE_CONTENT_FB = 1000072000;

// XR_FB_body_tracking (ext 77)
constexpr XrStructureType XR_TYPE_BODY_TRACKER_CREATE_INFO_FB = 1000076001;
constexpr XrStructureType XR_TYPE_BODY_JOINTS_LOCATE_INFO_FB = 1000076002;
constexpr XrStructureType XR_TYPE_SYSTEM_BODY_TRACKING_PROPERTIES_FB = 1000076004;
constexpr XrStructureType XR_TYPE_BODY_JOINT_LOCATIONS_FB = 1000076005;
constexpr XrStructureType XR_TYPE_BODY_SKELETON_FB = 1000076006;

// XR_KHR_composition_layer_equirect2 (ext 92)
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR = 1000091000;

// XR_FB_color_space (ext 109)
constexpr XrStructureType XR_TYPE_SYSTEM_COLOR_SPACE_PROPERTIES_FB = 1000108000;

// XR_FB_hand_tracking_mesh (ext 111)
constexpr XrStructureType XR_TYPE_HAND_TRACKING_MESH_FB = 1000110001;
constexpr XrStructureType XR_TYPE_HAND_TRACKING_SCALE_FB = 1000110003;

// XR_FB_hand_tracking_aim (ext 112)
constexpr XrStructureType XR_TYPE_HAND_TRACKING_AIM_STATE_FB = 1000111001;

// XR_FB_hand_tracking_capsules (ext 113)
constexpr XrStructureType XR_TYPE_HAND_TRACKING_CAPSULES_STATE_FB = 1000112000;

// XR_FB_spatial_entity (ext 114)
constexpr XrStructureType XR_TYPE_SPACE_COMPONENT_STATUS_FB = 1000113001;
constexpr XrStructureType XR_TYPE_SPATIAL_ANCHOR_CREATE_INFO_FB = 1000113003;
constexpr XrStructureType XR_TYPE_SYSTEM_SPATIAL_ENTITY_PROPERTIES_FB = 1000113004;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SPATIAL_ANCHOR_CREATE_COMPLETE_FB = 1000113005;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SPACE_SET_STATUS_COMPLETE_FB = 1000113006;
constexpr XrStructureType XR_TYPE_SPACE_COMPONENT_STATUS_SET_INFO_FB = 1000113007;

// XR_FB_passthrough (ext 119)
constexpr XrStructureType XR_TYPE_SYSTEM_PASSTHROUGH_PROPERTIES_FB = 1000118000;
constexpr XrStructureType XR_TYPE_PASSTHROUGH_CREATE_INFO_FB = 1000118001;
constexpr XrStructureType XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB = 1000118002;
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB = 1000118003;
constexpr XrStructureType XR_TYPE_GEOMETRY_INSTANCE_CREATE_INFO_FB = 1000118004;
constexpr XrStructureType XR_TYPE_GEOMETRY_INSTANCE_TRANSFORM_FB = 1000118005;
constexpr XrStructureType XR_TYPE_SYSTEM_PASSTHROUGH_PROPERTIES2_FB = 1000118006;
constexpr XrStructureType XR_TYPE_PASSTHROUGH_STYLE_FB = 1000118020;
constexpr XrStructureType XR_TYPE_PASSTHROUGH_COLOR_MAP_MONO_TO_RGBA_FB = 1000118021;
constexpr XrStructureType XR_TYPE_PASSTHROUGH_COLOR_MAP_MONO_TO_MONO_FB = 1000118022;
constexpr XrStructureType XR_TYPE_PASSTHROUGH_BRIGHTNESS_CONTRAST_SATURATION_FB = 1000118023;
constexpr XrStructureType XR_TYPE_EVENT_DATA_PASSTHROUGH_STATE_CHANGED_FB = 1000118030;

// XR_FB_triangle_mesh (ext 120)
constexpr XrStructureType XR_TYPE_TRIANGLE_MESH_CREATE_INFO_FB = 1000119001;

// XR_FB_spatial_entity_query (ext 157)
constexpr XrStructureType XR_TYPE_SPACE_QUERY_INFO_FB = 1000156001;
constexpr XrStructureType XR_TYPE_SPACE_QUERY_RESULTS_FB = 1000156002;
constexpr XrStructureType XR_TYPE_SPACE_STORAGE_LOCATION_FILTER_INFO_FB = 1000156003;
constexpr XrStructureType XR_TYPE_SPACE_COMPONENT_FILTER_INFO_FB = 1000156052;
constexpr XrStructureType XR_TYPE_SPACE_UUID_FILTER_INFO_FB = 1000156054;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SPACE_QUERY_RESULTS_AVAILABLE_FB = 1000156103;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SPACE_QUERY_COMPLETE_FB = 1000156104;

// XR_FB_spatial_entity_storage (ext 159)
constexpr XrStructureType XR_TYPE_SPACE_SAVE_INFO_FB = 1000158000;
constexpr XrStructureType XR_TYPE_SPACE_ERASE_INFO_FB = 1000158001;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SPACE_SAVE_COMPLETE_FB = 1000158106;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SPACE_ERASE_COMPLETE_FB = 1000158107;

// XR_FB_space_warp (ext 172)
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_SPACE_WARP_INFO_FB = 1000171000;
constexpr XrStructureType XR_TYPE_SYSTEM_SPACE_WARP_PROPERTIES_FB = 1000171001;

// XR_FB_haptic_amplitude_envelope (ext 174)
constexpr XrStructureType XR_TYPE_HAPTIC_AMPLITUDE_ENVELOPE_VIBRATION_FB = 1000173001;

// XR_FB_scene (ext 176)
constexpr XrStructureType XR_TYPE_SEMANTIC_LABELS_FB = 1000175000;
constexpr XrStructureType XR_TYPE_ROOM_LAYOUT_FB = 1000175001;
constexpr XrStructureType XR_TYPE_BOUNDARY_2D_FB = 1000175002;
constexpr XrStructureType XR_TYPE_SEMANTIC_LABELS_SUPPORT_INFO_FB = 1000175010;

// XR_FB_scene_capture (ext 199)
constexpr XrStructureType XR_TYPE_EVENT_DATA_SCENE_CAPTURE_COMPLETE_FB = 1000198001;
constexpr XrStructureType XR_TYPE_SCENE_CAPTURE_REQUEST_INFO_FB = 1000198050;

// XR_FB_spatial_entity_container (ext 200)
constexpr XrStructureType XR_TYPE_SPACE_CONTAINER_FB = 1000199000;

// XR_FB_face_tracking (ext 202)
constexpr XrStructureType XR_TYPE_FACE_EXPRESSION_INFO_FB = 1000201002;
constexpr XrStructureType XR_TYPE_SYSTEM_FACE_TRACKING_PROPERTIES_FB = 1000201004;
constexpr XrStructureType XR_TYPE_FACE_TRACKER_CREATE_INFO_FB = 1000201005;
constexpr XrStructureType XR_TYPE_FACE_EXPRESSION_WEIGHTS_FB = 1000201006;

// XR_FB_eye_tracking_social (ext 203)
constexpr XrStructureType XR_TYPE_EYE_TRACKER_CREATE_INFO_FB = 1000202001;
constexpr XrStructureType XR_TYPE_EYE_GAZES_INFO_FB = 1000202002;
constexpr XrStructureType XR_TYPE_EYE_GAZES_FB = 1000202003;
constexpr XrStructureType XR_TYPE_SYSTEM_EYE_TRACKING_PROPERTIES_FB = 1000202004;

// XR_FB_passthrough_keyboard_hands (ext 204)
constexpr XrStructureType XR_TYPE_PASSTHROUGH_KEYBOARD_HANDS_INTENSITY_FB = 1000203002;

// XR_FB_haptic_pcm (ext 210)
constexpr XrStructureType XR_TYPE_HAPTIC_PCM_VIBRATION_FB = 1000209001;
constexpr XrStructureType XR_TYPE_DEVICE_PCM_SAMPLE_RATE_STATE_FB = 1000209002;
constexpr XrStructureType XR_TYPE_DEVICE_PCM_SAMPLE_RATE_GET_INFO_FB = 1000209002;

// XR_FB_composition_layer_depth_test (ext 213)
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_DEPTH_TEST_FB = 1000212000;

// XR_META_passthrough_preferences (ext 218)
constexpr XrStructureType XR_TYPE_PASSTHROUGH_PREFERENCES_META = 1000217000;

// XR_FB_spatial_entity_storage_batch (ext 239)
constexpr XrStructureType XR_TYPE_SPACE_LIST_SAVE_INFO_FB = 1000238000;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SPACE_LIST_SAVE_COMPLETE_FB = 1000238001;

// XR_META_recommended_layer_resolution (ext 255)
constexpr XrStructureType XR_TYPE_RECOMMENDED_LAYER_RESOLUTION_META = 1000254000;
constexpr XrStructureType XR_TYPE_RECOMMENDED_LAYER_RESOLUTION_GET_INFO_META = 1000254001;

// XR_META_spatial_entity_mesh (ext 270)
constexpr XrStructureType XR_TYPE_SPACE_TRIANGLE_MESH_GET_INFO_META = 1000269001;
constexpr XrStructureType XR_TYPE_SPACE_TRIANGLE_MESH_META = 1000269002;

// XR_META_body_tracking_full_body (ext 275)
constexpr XrStructureType XR_TYPE_SYSTEM_PROPERTIES_BODY_TRACKING_FULL_BODY_META = 1000274000;

// XR_META_passthrough_layer_resumed_event (ext 283)
constexpr XrStructureType XR_TYPE_EVENT_DATA_PASSTHROUGH_LAYER_RESUMED_META = 1000282000;

// XR_FB_face_tracking2 (ext 288)
constexpr XrStructureType XR_TYPE_SYSTEM_FACE_TRACKING_PROPERTIES2_FB = 1000287013;
constexpr XrStructureType XR_TYPE_FACE_TRACKER_CREATE_INFO2_FB = 1000287014;
constexpr XrStructureType XR_TYPE_FACE_EXPRESSION_INFO2_FB = 1000287015;
constexpr XrStructureType XR_TYPE_FACE_EXPRESSION_WEIGHTS2_FB = 1000287016;

// XR_FB_composition_layer_settings (ext 305)
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB = 1000304000;

// ============================================================================
// OpenXR 1.0 Math, Geometry & Base Structs
// ============================================================================

struct XrVector2f {
    float x;
    float y;
};

struct XrVector3f {
    float x;
    float y;
    float z;
};

struct XrVector4f {
    float x;
    float y;
    float z;
    float w;
};

struct XrVector4sFB {
    int16_t x;
    int16_t y;
    int16_t z;
    int16_t w;
};

struct XrQuaternionf {
    float x;
    float y;
    float z;
    float w;
};

struct XrPosef {
    XrQuaternionf orientation;
    XrVector3f position;
};

struct XrFovf {
    float angleLeft;
    float angleRight;
    float angleUp;
    float angleDown;
};

struct XrColor4f {
    float r;
    float g;
    float b;
    float a;
};

struct XrExtent2Df {
    float width;
    float height;
};

struct XrExtent2Di {
    int32_t width;
    int32_t height;
};

struct XrOffset2Di {
    int32_t x;
    int32_t y;
};

struct XrOffset2Df {
    float x;
    float y;
};

struct XrRect2Di {
    XrOffset2Di offset;
    XrExtent2Di extent;
};

struct XrRect2Df {
    XrOffset2Df offset;
    XrExtent2Df extent;
};

struct XrUuidEXT {
    uint8_t data[XR_UUID_SIZE_EXT];
};

struct XrBaseInStructure {
    XrStructureType type;
    const XrBaseInStructure* next;
};

struct XrBaseOutStructure {
    XrStructureType type;
    XrBaseOutStructure* next;
};

struct XrEventDataBuffer {
    XrStructureType type;
    const void* next;
    uint8_t varying[4000];
};

struct XrExtensionProperties {
    XrStructureType type;
    void* next;
    char extensionName[XR_MAX_EXTENSION_NAME_SIZE];
    uint32_t extensionVersion;
};

struct XrApplicationInfo {
    char applicationName[XR_MAX_APPLICATION_NAME_SIZE];
    uint32_t applicationVersion;
    char engineName[XR_MAX_ENGINE_NAME_SIZE];
    uint32_t engineVersion;
    XrVersion apiVersion;
};

struct XrInstanceCreateInfo {
    XrStructureType type;
    const void* next;
    XrInstanceCreateFlags createFlags;
    XrApplicationInfo applicationInfo;
    uint32_t enabledApiLayerCount;
    const char* const* enabledApiLayerNames;
    uint32_t enabledExtensionCount;
    const char* const* enabledExtensionNames;
};

struct XrSystemGraphicsProperties {
    uint32_t maxSwapchainImageHeight;
    uint32_t maxSwapchainImageWidth;
    uint32_t maxLayerCount;
};

struct XrSystemTrackingProperties {
    XrBool32 orientationTracking;
    XrBool32 positionTracking;
};

struct XrSystemProperties {
    XrStructureType type;
    void* next;
    XrSystemId systemId;
    uint32_t vendorId;
    char systemName[XR_MAX_SYSTEM_NAME_SIZE];
    XrSystemGraphicsProperties graphicsProperties;
    XrSystemTrackingProperties trackingProperties;
};

struct XrViewConfigurationView {
    XrStructureType type;
    void* next;
    uint32_t recommendedImageRectWidth;
    uint32_t maxImageRectWidth;
    uint32_t recommendedImageRectHeight;
    uint32_t maxImageRectHeight;
    uint32_t recommendedSwapchainSampleCount;
    uint32_t maxSwapchainSampleCount;
};

struct XrSwapchainCreateInfo {
    XrStructureType type;
    const void* next;
    XrSwapchainCreateFlags createFlags;
    XrSwapchainUsageFlags usageFlags;
    int64_t format;
    uint32_t sampleCount;
    uint32_t width;
    uint32_t height;
    uint32_t faceCount;
    uint32_t arraySize;
    uint32_t mipCount;
};

struct XrSwapchainImageBaseHeader {
    XrStructureType type;
    void* next;
};

struct XrSwapchainImageAcquireInfo {
    XrStructureType type;
    const void* next;
};

struct XrSwapchainImageWaitInfo {
    XrStructureType type;
    const void* next;
    XrDuration timeout;
};

struct XrSwapchainImageReleaseInfo {
    XrStructureType type;
    const void* next;
};

struct XrSwapchainSubImage {
    XrSwapchain swapchain;
    XrRect2Di imageRect;
    uint32_t imageArrayIndex;
};

struct XrCompositionLayerBaseHeader {
    XrStructureType type;
    const void* next;
    XrCompositionLayerFlags layerFlags;
    XrSpace space;
};

struct XrCompositionLayerProjectionView {
    XrStructureType type;
    const void* next;
    XrPosef pose;
    XrFovf fov;
    XrSwapchainSubImage subImage;
};

struct XrCompositionLayerProjection {
    XrStructureType type;
    const void* next;
    XrCompositionLayerFlags layerFlags;
    XrSpace space;
    uint32_t viewCount;
    const XrCompositionLayerProjectionView* views;
};

struct XrCompositionLayerDepthInfoKHR {
    XrStructureType type;
    const void* next;
    XrSwapchainSubImage subImage;
    float minDepth;
    float maxDepth;
    float nearZ;
    float farZ;
};

struct XrCompositionLayerColorScaleBiasKHR {
    XrStructureType type;
    const void* next;
    XrColor4f colorScale;
    XrColor4f colorBias;
};

struct XrCompositionLayerSecureContentFB {
    XrStructureType type;
    const void* next;
    XrFlags64 flags;
};

struct XrCompositionLayerCubeKHR {
    XrStructureType type;
    const void* next;
    XrCompositionLayerFlags layerFlags;
    XrSpace space;
    int32_t eyeVisibility;
    XrSwapchain swapchain;
    XrQuaternionf orientation;
};

struct XrCompositionLayerCylinderKHR {
    XrStructureType type;
    const void* next;
    XrCompositionLayerFlags layerFlags;
    XrSpace space;
    int32_t eyeVisibility;
    XrSwapchainSubImage subImage;
    XrPosef pose;
    float radius;
    float centralAngle;
    float aspectRatio;
};

struct XrCompositionLayerEquirectKHR {
    XrStructureType type;
    const void* next;
    XrCompositionLayerFlags layerFlags;
    XrSpace space;
    int32_t eyeVisibility;
    XrSwapchainSubImage subImage;
    XrPosef pose;
    float radius;
    XrVector2f scale;
    XrVector2f bias;
};

struct XrCompositionLayerEquirect2KHR {
    XrStructureType type;
    const void* next;
    XrCompositionLayerFlags layerFlags;
    XrSpace space;
    int32_t eyeVisibility;
    XrSwapchainSubImage subImage;
    XrPosef pose;
    float radius;
    float centralHorizontalAngle;
    float upperVerticalAngle;
    float lowerVerticalAngle;
};

struct XrFrameEndInfo {
    XrStructureType type;
    const void* next;
    XrTime displayTime;
    XrEnvironmentBlendMode environmentBlendMode;
    uint32_t layerCount;
    const XrCompositionLayerBaseHeader* const* layers;
};

struct XrHapticBaseHeader {
    XrStructureType type;
    const void* next;
};

struct XrHapticVibration {
    XrStructureType type;
    const void* next;
    XrDuration duration;
    float frequency;
    float amplitude;
};

struct XrHapticActionInfo {
    XrStructureType type;
    const void* next;
    XrAction action;
    XrPath subactionPath;
};

struct XrSpaceLocation {
    XrStructureType type;
    void* next;
    XrSpaceLocationFlags locationFlags;
    XrPosef pose;
};

struct XrGraphicsBindingVulkanKHR {
    XrStructureType type;
    const void* next;
    void* instance;
    void* physicalDevice;
    void* device;
    uint32_t queueFamilyIndex;
    uint32_t queueIndex;
};

struct XrGraphicsBindingOpenGLESAndroidKHR {
    XrStructureType type;
    const void* next;
    void* display;
    void* config;
    void* context;
};

// ============================================================================
// Passthrough & Triangle Mesh Extensions
// XR_FB_passthrough, XR_FB_passthrough_keyboard_hands, XR_FB_triangle_mesh,
// XR_META_passthrough_preferences, XR_META_passthrough_layer_resumed_event
// ============================================================================

using XrPassthroughCapabilityFlagsFB = XrFlags64;
using XrPassthroughFlagsFB = XrFlags64;
using XrPassthroughStateChangedFlagsFB = XrFlags64;
using XrPassthroughLayerPurposeFB = int32_t;
using XrTriangleMeshFlagsFB = XrFlags64;
using XrWindingOrderFB = int32_t;
using XrPassthroughPreferenceFlagsMETA = XrFlags64;

constexpr XrPassthroughCapabilityFlagsFB XR_PASSTHROUGH_CAPABILITY_BIT_FB = 0x00000001ULL;
constexpr XrPassthroughCapabilityFlagsFB XR_PASSTHROUGH_CAPABILITY_COLOR_BIT_FB = 0x00000002ULL;
constexpr XrPassthroughCapabilityFlagsFB XR_PASSTHROUGH_CAPABILITY_LAYER_DEPTH_BIT_FB = 0x00000004ULL;

constexpr XrPassthroughFlagsFB XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB = 0x00000001ULL;
constexpr XrPassthroughFlagsFB XR_PASSTHROUGH_LAYER_DEPTH_BIT_FB = 0x00000002ULL;

constexpr XrPassthroughLayerPurposeFB XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB = 0;
constexpr XrPassthroughLayerPurposeFB XR_PASSTHROUGH_LAYER_PURPOSE_PROJECTED_FB = 1;
constexpr XrPassthroughLayerPurposeFB XR_PASSTHROUGH_LAYER_PURPOSE_TRACKED_KEYBOARD_HANDS_FB = 1000203001;
constexpr XrPassthroughLayerPurposeFB XR_PASSTHROUGH_LAYER_PURPOSE_TRACKED_KEYBOARD_MASKED_HANDS_FB = 1000203002;

constexpr XrPassthroughStateChangedFlagsFB XR_PASSTHROUGH_STATE_CHANGED_REINIT_REQUIRED_BIT_FB = 0x00000001ULL;
constexpr XrPassthroughStateChangedFlagsFB XR_PASSTHROUGH_STATE_CHANGED_NON_RECOVERABLE_ERROR_BIT_FB = 0x00000002ULL;
constexpr XrPassthroughStateChangedFlagsFB XR_PASSTHROUGH_STATE_CHANGED_RECOVERABLE_ERROR_BIT_FB = 0x00000004ULL;
constexpr XrPassthroughStateChangedFlagsFB XR_PASSTHROUGH_STATE_CHANGED_RESTORED_ERROR_BIT_FB = 0x00000008ULL;

constexpr XrTriangleMeshFlagsFB XR_TRIANGLE_MESH_MUTABLE_BIT_FB = 0x00000001ULL;
constexpr XrWindingOrderFB XR_WINDING_ORDER_UNKNOWN_FB = 0;
constexpr XrWindingOrderFB XR_WINDING_ORDER_CW_FB = 1;
constexpr XrWindingOrderFB XR_WINDING_ORDER_CCW_FB = 2;

constexpr XrPassthroughPreferenceFlagsMETA XR_PASSTHROUGH_PREFERENCE_DEFAULT_TO_ACTIVE_BIT_META = 0x00000001ULL;

constexpr uint32_t XR_PASSTHROUGH_COLOR_MAP_MONO_SIZE_FB = 256;

struct XrSystemPassthroughPropertiesFB {
    XrStructureType type;
    const void* next;
    XrBool32 supportsPassthrough;
};

struct XrSystemPassthroughProperties2FB {
    XrStructureType type;
    const void* next;
    XrPassthroughCapabilityFlagsFB capabilities;
};

struct XrPassthroughCreateInfoFB {
    XrStructureType type;
    const void* next;
    XrPassthroughFlagsFB flags;
};

struct XrPassthroughLayerCreateInfoFB {
    XrStructureType type;
    const void* next;
    XrPassthroughFB passthrough;
    XrPassthroughFlagsFB flags;
    XrPassthroughLayerPurposeFB purpose;
};

struct XrCompositionLayerPassthroughFB {
    XrStructureType type;
    const void* next;
    XrCompositionLayerFlags flags;
    XrSpace space;
    XrPassthroughLayerFB layerHandle;
};

struct XrGeometryInstanceCreateInfoFB {
    XrStructureType type;
    const void* next;
    XrPassthroughLayerFB layer;
    XrTriangleMeshFB mesh;
    XrSpace baseSpace;
    XrPosef pose;
    XrVector3f scale;
};

struct XrGeometryInstanceTransformFB {
    XrStructureType type;
    const void* next;
    XrSpace baseSpace;
    XrTime time;
    XrPosef pose;
    XrVector3f scale;
};

struct XrPassthroughStyleFB {
    XrStructureType type;
    const void* next;
    float textureOpacityFactor;
    XrColor4f edgeColor;
};

struct XrPassthroughColorMapMonoToRgbaFB {
    XrStructureType type;
    const void* next;
    XrColor4f textureColorMap[XR_PASSTHROUGH_COLOR_MAP_MONO_SIZE_FB];
};

struct XrPassthroughColorMapMonoToMonoFB {
    XrStructureType type;
    const void* next;
    uint8_t textureColorMap[XR_PASSTHROUGH_COLOR_MAP_MONO_SIZE_FB];
};

struct XrPassthroughBrightnessContrastSaturationFB {
    XrStructureType type;
    const void* next;
    float brightness;
    float contrast;
    float saturation;
};

struct XrEventDataPassthroughStateChangedFB {
    XrStructureType type;
    const void* next;
    XrPassthroughStateChangedFlagsFB flags;
};

struct XrTriangleMeshCreateInfoFB {
    XrStructureType type;
    const void* next;
    XrTriangleMeshFlagsFB flags;
    XrWindingOrderFB windingOrder;
    uint32_t vertexCount;
    const XrVector3f* vertexBuffer;
    uint32_t triangleCount;
    const uint32_t* indexBuffer;
};

struct XrPassthroughKeyboardHandsIntensityFB {
    XrStructureType type;
    const void* next;
    float leftHandIntensity;
    float rightHandIntensity;
};

struct XrPassthroughPreferencesMETA {
    XrStructureType type;
    void* next;
    XrPassthroughPreferenceFlagsMETA flags;
};

struct XrEventDataPassthroughLayerResumedMETA {
    XrStructureType type;
    const void* next;
    XrPassthroughLayerFB layer;
};

// ============================================================================
// Spatial Entity & Scene Extensions
// XR_FB_spatial_entity*, XR_FB_scene*, XR_META_spatial_entity_*
// ============================================================================

using XrSpaceComponentTypeFB = int32_t;
using XrSpaceStorageLocationFB = int32_t;
using XrSpacePersistenceModeFB = int32_t;
using XrSpaceQueryActionFB = int32_t;
using XrSemanticLabelsSupportFlagsFB = XrFlags64;

constexpr XrSpaceComponentTypeFB XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB = 0;
constexpr XrSpaceComponentTypeFB XR_SPACE_COMPONENT_TYPE_STORABLE_FB = 1;
constexpr XrSpaceComponentTypeFB XR_SPACE_COMPONENT_TYPE_SHARABLE_FB = 2;
constexpr XrSpaceComponentTypeFB XR_SPACE_COMPONENT_TYPE_BOUNDED_2D_FB = 3;
constexpr XrSpaceComponentTypeFB XR_SPACE_COMPONENT_TYPE_BOUNDED_3D_FB = 4;
constexpr XrSpaceComponentTypeFB XR_SPACE_COMPONENT_TYPE_SEMANTIC_LABELS_FB = 5;
constexpr XrSpaceComponentTypeFB XR_SPACE_COMPONENT_TYPE_ROOM_LAYOUT_FB = 6;
constexpr XrSpaceComponentTypeFB XR_SPACE_COMPONENT_TYPE_SPACE_CONTAINER_FB = 7;
constexpr XrSpaceComponentTypeFB XR_SPACE_COMPONENT_TYPE_TRIANGLE_MESH_META = 1000269000;

constexpr XrSpaceStorageLocationFB XR_SPACE_STORAGE_LOCATION_INVALID_FB = 0;
constexpr XrSpaceStorageLocationFB XR_SPACE_STORAGE_LOCATION_LOCAL_FB = 1;
constexpr XrSpaceStorageLocationFB XR_SPACE_STORAGE_LOCATION_CLOUD_FB = 2;

constexpr XrSpacePersistenceModeFB XR_SPACE_PERSISTENCE_MODE_INVALID_FB = 0;
constexpr XrSpacePersistenceModeFB XR_SPACE_PERSISTENCE_MODE_INDEFINITE_FB = 1;

constexpr XrSpaceQueryActionFB XR_SPACE_QUERY_ACTION_LOAD_FB = 0;

constexpr XrSemanticLabelsSupportFlagsFB XR_SEMANTIC_LABELS_SUPPORT_MULTIPLE_SEMANTIC_LABELS_BIT_FB = 0x00000001ULL;
constexpr XrSemanticLabelsSupportFlagsFB XR_SEMANTIC_LABELS_SUPPORT_ACCEPT_DESK_TO_TABLE_MIGRATION_BIT_FB = 0x00000002ULL;
constexpr XrSemanticLabelsSupportFlagsFB XR_SEMANTIC_LABELS_SUPPORT_ACCEPT_INVISIBLE_WALL_FACE_BIT_FB = 0x00000004ULL;

struct XrSystemSpatialEntityPropertiesFB {
    XrStructureType type;
    const void* next;
    XrBool32 supportsSpatialEntity;
};

struct XrSpatialAnchorCreateInfoFB {
    XrStructureType type;
    const void* next;
    XrSpace space;
    XrPosef poseInSpace;
    XrTime time;
};

struct XrSpaceComponentStatusSetInfoFB {
    XrStructureType type;
    const void* next;
    XrSpaceComponentTypeFB componentType;
    XrBool32 enabled;
    XrDuration timeout;
};

struct XrSpaceComponentStatusFB {
    XrStructureType type;
    void* next;
    XrBool32 enabled;
    XrBool32 changePending;
};

struct XrEventDataSpatialAnchorCreateCompleteFB {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
    XrResult result;
    XrSpace space;
    XrUuidEXT uuid;
};

struct XrEventDataSpaceSetStatusCompleteFB {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
    XrResult result;
    XrSpace space;
    XrUuidEXT uuid;
    XrSpaceComponentTypeFB componentType;
    XrBool32 enabled;
};

struct XrSpaceQueryInfoBaseHeaderFB {
    XrStructureType type;
    const void* next;
};

struct XrSpaceFilterInfoBaseHeaderFB {
    XrStructureType type;
    const void* next;
};

struct XrSpaceQueryInfoFB {
    XrStructureType type;
    const void* next;
    XrSpaceQueryActionFB queryAction;
    uint32_t maxResultCount;
    XrDuration timeout;
    const XrSpaceFilterInfoBaseHeaderFB* filter;
    const XrSpaceFilterInfoBaseHeaderFB* excludeFilter;
};

struct XrSpaceStorageLocationFilterInfoFB {
    XrStructureType type;
    const void* next;
    XrSpaceStorageLocationFB location;
};

struct XrSpaceUuidFilterInfoFB {
    XrStructureType type;
    const void* next;
    uint32_t uuidCount;
    const XrUuidEXT* uuids;
};

struct XrSpaceComponentFilterInfoFB {
    XrStructureType type;
    const void* next;
    XrSpaceComponentTypeFB componentType;
};

struct XrSpaceQueryResultFB {
    XrSpace space;
    XrUuidEXT uuid;
};

struct XrSpaceQueryResultsFB {
    XrStructureType type;
    void* next;
    uint32_t resultCapacityInput;
    uint32_t resultCountOutput;
    XrSpaceQueryResultFB* results;
};

struct XrEventDataSpaceQueryResultsAvailableFB {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
};

struct XrEventDataSpaceQueryCompleteFB {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
    XrResult result;
};

struct XrSpaceSaveInfoFB {
    XrStructureType type;
    const void* next;
    XrSpace space;
    XrSpaceStorageLocationFB location;
    XrSpacePersistenceModeFB persistenceMode;
};

struct XrSpaceEraseInfoFB {
    XrStructureType type;
    const void* next;
    XrSpace space;
    XrSpaceStorageLocationFB location;
};

struct XrEventDataSpaceSaveCompleteFB {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
    XrResult result;
    XrSpace space;
    XrUuidEXT uuid;
    XrSpaceStorageLocationFB location;
};

struct XrEventDataSpaceEraseCompleteFB {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
    XrResult result;
    XrSpace space;
    XrUuidEXT uuid;
    XrSpaceStorageLocationFB location;
};

struct XrSpaceListSaveInfoFB {
    XrStructureType type;
    const void* next;
    uint32_t spaceCount;
    XrSpace* spaces;
    XrSpaceStorageLocationFB location;
};

struct XrEventDataSpaceListSaveCompleteFB {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
    XrResult result;
};

struct XrSpaceContainerFB {
    XrStructureType type;
    const void* next;
    uint32_t uuidCapacityInput;
    uint32_t uuidCountOutput;
    XrUuidEXT* uuids;
};

struct XrSemanticLabelsFB {
    XrStructureType type;
    const void* next;
    uint32_t bufferCapacityInput;
    uint32_t bufferCountOutput;
    char* buffer;
};

struct XrRoomLayoutFB {
    XrStructureType type;
    const void* next;
    XrUuidEXT floorUuid;
    XrUuidEXT ceilingUuid;
    uint32_t wallUuidCapacityInput;
    uint32_t wallUuidCountOutput;
    XrUuidEXT* wallUuids;
};

struct XrBoundary2DFB {
    XrStructureType type;
    const void* next;
    uint32_t vertexCapacityInput;
    uint32_t vertexCountOutput;
    XrVector2f* vertices;
};

struct XrSemanticLabelsSupportInfoFB {
    XrStructureType type;
    const void* next;
    XrSemanticLabelsSupportFlagsFB flags;
    const char* recognizedLabels;
};

struct XrSceneCaptureRequestInfoFB {
    XrStructureType type;
    const void* next;
    uint32_t requestByteCount;
    const char* request;
};

struct XrEventDataSceneCaptureCompleteFB {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
    XrResult result;
};

struct XrSpaceTriangleMeshGetInfoMETA {
    XrStructureType type;
    const void* next;
};

struct XrSpaceTriangleMeshMETA {
    XrStructureType type;
    void* next;
    uint32_t vertexCapacityInput;
    uint32_t vertexCountOutput;
    XrVector3f* vertices;
    uint32_t indexCapacityInput;
    uint32_t indexCountOutput;
    uint32_t* indices;
};

// ============================================================================
// Color Space, Composition Layer & Space Warp Extensions
// XR_FB_color_space, XR_FB_composition_layer_alpha_blend,
// XR_FB_composition_layer_depth_test, XR_FB_composition_layer_image_layout,
// XR_FB_composition_layer_settings, XR_FB_space_warp,
// XR_META_recommended_layer_resolution
// ============================================================================

using XrColorSpaceFB = int32_t;
using XrBlendFactorFB = int32_t;
using XrCompareOpFB = int32_t;
using XrCompositionLayerImageLayoutFlagsFB = XrFlags64;
using XrCompositionLayerSettingsFlagsFB = XrFlags64;
using XrCompositionLayerSpaceWarpInfoFlagsFB = XrFlags64;

constexpr XrColorSpaceFB XR_COLOR_SPACE_UNMANAGED_FB = 0;
constexpr XrColorSpaceFB XR_COLOR_SPACE_REC2020_FB = 1;
constexpr XrColorSpaceFB XR_COLOR_SPACE_REC709_FB = 2;
constexpr XrColorSpaceFB XR_COLOR_SPACE_RIFT_CV1_FB = 3;
constexpr XrColorSpaceFB XR_COLOR_SPACE_RIFT_S_FB = 4;
constexpr XrColorSpaceFB XR_COLOR_SPACE_QUEST_FB = 5;
constexpr XrColorSpaceFB XR_COLOR_SPACE_P3_FB = 6;
constexpr XrColorSpaceFB XR_COLOR_SPACE_ADOBE_RGB_FB = 7;

constexpr XrBlendFactorFB XR_BLEND_FACTOR_ZERO_FB = 0;
constexpr XrBlendFactorFB XR_BLEND_FACTOR_ONE_FB = 1;
constexpr XrBlendFactorFB XR_BLEND_FACTOR_SRC_ALPHA_FB = 2;
constexpr XrBlendFactorFB XR_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA_FB = 3;
constexpr XrBlendFactorFB XR_BLEND_FACTOR_DST_ALPHA_FB = 4;
constexpr XrBlendFactorFB XR_BLEND_FACTOR_ONE_MINUS_DST_ALPHA_FB = 5;

constexpr XrCompareOpFB XR_COMPARE_OP_NEVER_FB = 0;
constexpr XrCompareOpFB XR_COMPARE_OP_LESS_FB = 1;
constexpr XrCompareOpFB XR_COMPARE_OP_EQUAL_FB = 2;
constexpr XrCompareOpFB XR_COMPARE_OP_LESS_OR_EQUAL_FB = 3;
constexpr XrCompareOpFB XR_COMPARE_OP_GREATER_FB = 4;
constexpr XrCompareOpFB XR_COMPARE_OP_NOT_EQUAL_FB = 5;
constexpr XrCompareOpFB XR_COMPARE_OP_GREATER_OR_EQUAL_FB = 6;
constexpr XrCompareOpFB XR_COMPARE_OP_ALWAYS_FB = 7;

constexpr XrCompositionLayerImageLayoutFlagsFB XR_COMPOSITION_LAYER_IMAGE_LAYOUT_VERTICAL_FLIP_BIT_FB = 0x00000001ULL;

constexpr XrCompositionLayerSettingsFlagsFB XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SUPER_SAMPLING_BIT_FB = 0x00000001ULL;
constexpr XrCompositionLayerSettingsFlagsFB XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SUPER_SAMPLING_BIT_FB = 0x00000002ULL;
constexpr XrCompositionLayerSettingsFlagsFB XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SHARPENING_BIT_FB = 0x00000004ULL;
constexpr XrCompositionLayerSettingsFlagsFB XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SHARPENING_BIT_FB = 0x00000008ULL;
constexpr XrCompositionLayerSettingsFlagsFB XR_COMPOSITION_LAYER_SETTINGS_AUTO_LAYER_FILTER_BIT_META = 0x00000020ULL;

constexpr XrCompositionLayerSpaceWarpInfoFlagsFB XR_COMPOSITION_LAYER_SPACE_WARP_INFO_FRAME_SKIP_BIT_FB = 0x00000001ULL;

struct XrSystemColorSpacePropertiesFB {
    XrStructureType type;
    void* next;
    XrColorSpaceFB colorSpace;
};

struct XrCompositionLayerAlphaBlendFB {
    XrStructureType type;
    void* next;
    XrBlendFactorFB srcFactorColor;
    XrBlendFactorFB dstFactorColor;
    XrBlendFactorFB srcFactorAlpha;
    XrBlendFactorFB dstFactorAlpha;
};

struct XrCompositionLayerDepthTestFB {
    XrStructureType type;
    const void* next;
    XrBool32 depthMask;
    XrCompareOpFB compareOp;
};

struct XrCompositionLayerImageLayoutFB {
    XrStructureType type;
    void* next;
    XrCompositionLayerImageLayoutFlagsFB flags;
};

struct XrCompositionLayerSettingsFB {
    XrStructureType type;
    const void* next;
    XrCompositionLayerSettingsFlagsFB layerFlags;
};

struct XrSystemSpaceWarpPropertiesFB {
    XrStructureType type;
    void* next;
    uint32_t recommendedMotionVectorImageRectWidth;
    uint32_t recommendedMotionVectorImageRectHeight;
};

struct XrCompositionLayerSpaceWarpInfoFB {
    XrStructureType type;
    const void* next;
    XrCompositionLayerSpaceWarpInfoFlagsFB layerFlags;
    XrSwapchainSubImage motionVectorSubImage;
    XrPosef appSpaceDeltaPose;
    XrSwapchainSubImage depthSubImage;
    float minDepth;
    float maxDepth;
    float nearZ;
    float farZ;
};

struct XrRecommendedLayerResolutionMETA {
    XrStructureType type;
    void* next;
    XrExtent2Di recommendedImageDimensions;
    XrBool32 isValid;
};

struct XrRecommendedLayerResolutionGetInfoMETA {
    XrStructureType type;
    const void* next;
    const XrCompositionLayerBaseHeader* layer;
    XrTime predictedDisplayTime;
};

// ============================================================================
// Hand Tracking Extensions
// XR_EXT_hand_tracking, XR_FB_hand_tracking_aim,
// XR_FB_hand_tracking_capsules, XR_FB_hand_tracking_mesh
// ============================================================================

using XrHandEXT = int32_t;
using XrHandJointEXT = int32_t;
using XrHandJointSetEXT = int32_t;
using XrHandTrackingAimFlagsFB = XrFlags64;

constexpr XrHandEXT XR_HAND_LEFT_EXT = 1;
constexpr XrHandEXT XR_HAND_RIGHT_EXT = 2;

constexpr XrHandJointSetEXT XR_HAND_JOINT_SET_DEFAULT_EXT = 0;

constexpr uint32_t XR_HAND_JOINT_COUNT_EXT = 26;
constexpr uint32_t XR_HAND_TRACKING_CAPSULE_POINT_COUNT_FB = 2;
constexpr uint32_t XR_HAND_TRACKING_CAPSULE_COUNT_FB = 19;

constexpr XrHandTrackingAimFlagsFB XR_HAND_TRACKING_AIM_COMPUTED_BIT_FB = 0x00000001ULL;
constexpr XrHandTrackingAimFlagsFB XR_HAND_TRACKING_AIM_VALID_BIT_FB = 0x00000002ULL;
constexpr XrHandTrackingAimFlagsFB XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB = 0x00000004ULL;
constexpr XrHandTrackingAimFlagsFB XR_HAND_TRACKING_AIM_MIDDLE_PINCHING_BIT_FB = 0x00000008ULL;
constexpr XrHandTrackingAimFlagsFB XR_HAND_TRACKING_AIM_RING_PINCHING_BIT_FB = 0x00000010ULL;
constexpr XrHandTrackingAimFlagsFB XR_HAND_TRACKING_AIM_LITTLE_PINCHING_BIT_FB = 0x00000020ULL;
constexpr XrHandTrackingAimFlagsFB XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB = 0x00000040ULL;
constexpr XrHandTrackingAimFlagsFB XR_HAND_TRACKING_AIM_DOMINANT_HAND_BIT_FB = 0x00000080ULL;
constexpr XrHandTrackingAimFlagsFB XR_HAND_TRACKING_AIM_MENU_PRESSED_BIT_FB = 0x00000100ULL;

struct XrSystemHandTrackingPropertiesEXT {
    XrStructureType type;
    void* next;
    XrBool32 supportsHandTracking;
};

struct XrHandTrackerCreateInfoEXT {
    XrStructureType type;
    const void* next;
    XrHandEXT hand;
    XrHandJointSetEXT handJointSet;
};

struct XrHandJointsLocateInfoEXT {
    XrStructureType type;
    const void* next;
    XrSpace baseSpace;
    XrTime time;
};

struct XrHandJointLocationEXT {
    XrSpaceLocationFlags locationFlags;
    XrPosef pose;
    float radius;
};

struct XrHandJointLocationsEXT {
    XrStructureType type;
    void* next;
    XrBool32 isActive;
    uint32_t jointCount;
    XrHandJointLocationEXT* jointLocations;
};

struct XrHandJointVelocityEXT {
    XrSpaceVelocityFlags velocityFlags;
    XrVector3f linearVelocity;
    XrVector3f angularVelocity;
};

struct XrHandJointVelocitiesEXT {
    XrStructureType type;
    void* next;
    uint32_t jointCount;
    XrHandJointVelocityEXT* jointVelocities;
};

struct XrHandTrackingAimStateFB {
    XrStructureType type;
    void* next;
    XrHandTrackingAimFlagsFB status;
    XrPosef aimPose;
    float pinchStrengthIndex;
    float pinchStrengthMiddle;
    float pinchStrengthRing;
    float pinchStrengthLittle;
};

struct XrHandCapsuleFB {
    XrVector3f points[XR_HAND_TRACKING_CAPSULE_POINT_COUNT_FB];
    float radius;
    XrHandJointEXT joint;
};

struct XrHandTrackingCapsulesStateFB {
    XrStructureType type;
    void* next;
    XrHandCapsuleFB capsules[XR_HAND_TRACKING_CAPSULE_COUNT_FB];
};

struct XrHandTrackingMeshFB {
    XrStructureType type;
    void* next;
    uint32_t jointCapacityInput;
    uint32_t jointCountOutput;
    XrPosef* jointBindPoses;
    float* jointRadii;
    XrHandJointEXT* jointParents;
    uint32_t vertexCapacityInput;
    uint32_t vertexCountOutput;
    XrVector3f* vertexPositions;
    XrVector3f* vertexNormals;
    XrVector2f* vertexUVs;
    XrVector4sFB* vertexBlendIndices;
    XrVector4f* vertexBlendWeights;
    uint32_t indexCapacityInput;
    uint32_t indexCountOutput;
    int16_t* indices;
};

struct XrHandTrackingScaleFB {
    XrStructureType type;
    void* next;
    float sensorOutput;
    float currentOutput;
    XrBool32 overrideHandScale;
    float overrideValueInput;
};

// ============================================================================
// Haptic Extensions
// XR_FB_haptic_pcm, XR_FB_haptic_amplitude_envelope
// ============================================================================

constexpr uint32_t XR_MAX_HAPTIC_PCM_BUFFER_SIZE_FB = 4000;
constexpr uint32_t XR_MAX_HAPTIC_AMPLITUDE_ENVELOPE_SAMPLES_FB = 4000;

struct XrHapticAmplitudeEnvelopeVibrationFB {
    XrStructureType type;
    const void* next;
    XrDuration duration;
    uint32_t amplitudeCount;
    const float* amplitudes;
};

struct XrHapticPcmVibrationFB {
    XrStructureType type;
    const void* next;
    uint32_t bufferSize;
    const float* buffer;
    float sampleRate;
    XrBool32 append;
    uint32_t* samplesConsumed;
};

struct XrDevicePcmSampleRateStateFB {
    XrStructureType type;
    void* next;
    float sampleRate;
};

using XrDevicePcmSampleRateGetInfoFB = XrDevicePcmSampleRateStateFB;

// ============================================================================
// Body, Face & Eye Tracking Extensions
// XR_FB_body_tracking, XR_META_body_tracking_full_body,
// XR_FB_face_tracking, XR_FB_face_tracking2, XR_FB_eye_tracking_social
// ============================================================================

using XrBodyJointSetFB = int32_t;
using XrFaceExpressionSetFB = int32_t;
using XrFaceExpressionSet2FB = int32_t;
using XrFaceTrackingDataSource2FB = int32_t;

constexpr XrBodyJointSetFB XR_BODY_JOINT_SET_DEFAULT_FB = 0;
constexpr XrBodyJointSetFB XR_BODY_JOINT_SET_FULL_BODY_META = 1000274000;
constexpr uint32_t XR_BODY_JOINT_COUNT_FB = 70;
constexpr uint32_t XR_FULL_BODY_JOINT_COUNT_META = 84;

constexpr XrFaceExpressionSetFB XR_FACE_EXPRESSION_SET_DEFAULT_FB = 0;
constexpr uint32_t XR_FACE_EXPRESSION_COUNT_FB = 63;
constexpr uint32_t XR_FACE_CONFIDENCE_COUNT_FB = 2;

constexpr XrFaceExpressionSet2FB XR_FACE_EXPRESSION_SET2_DEFAULT_FB = 0;
constexpr uint32_t XR_FACE_EXPRESSION2_COUNT_FB = 70;
constexpr uint32_t XR_FACE_CONFIDENCE2_COUNT_FB = 2;

constexpr XrFaceTrackingDataSource2FB XR_FACE_TRACKING_DATA_SOURCE2_VISUAL_FB = 0;
constexpr XrFaceTrackingDataSource2FB XR_FACE_TRACKING_DATA_SOURCE2_AUDIO_FB = 1;

constexpr uint32_t XR_EYE_POSITION_COUNT_FB = 2;

struct XrSystemBodyTrackingPropertiesFB {
    XrStructureType type;
    void* next;
    XrBool32 supportsBodyTracking;
};

struct XrSystemPropertiesBodyTrackingFullBodyMETA {
    XrStructureType type;
    void* next;
    XrBool32 supportsFullBodyTracking;
};

struct XrBodyTrackerCreateInfoFB {
    XrStructureType type;
    const void* next;
    XrBodyJointSetFB bodyJointSet;
};

struct XrBodyJointsLocateInfoFB {
    XrStructureType type;
    const void* next;
    XrSpace baseSpace;
    XrTime time;
};

struct XrBodyJointLocationFB {
    XrSpaceLocationFlags locationFlags;
    XrPosef pose;
};

struct XrBodyJointLocationsFB {
    XrStructureType type;
    void* next;
    XrBool32 isActive;
    float confidence;
    uint32_t jointCount;
    XrBodyJointLocationFB* jointLocations;
    uint32_t skeletonChangedCount;
    XrTime time;
};

struct XrBodySkeletonJointFB {
    int32_t joint;
    int32_t parentJoint;
    XrPosef pose;
};

struct XrBodySkeletonFB {
    XrStructureType type;
    void* next;
    uint32_t jointCount;
    XrBodySkeletonJointFB* joints;
};

struct XrSystemFaceTrackingPropertiesFB {
    XrStructureType type;
    void* next;
    XrBool32 supportsFaceTracking;
};

struct XrFaceTrackerCreateInfoFB {
    XrStructureType type;
    const void* next;
    XrFaceExpressionSetFB faceExpressionSet;
};

struct XrFaceExpressionInfoFB {
    XrStructureType type;
    const void* next;
    XrTime time;
};

struct XrFaceExpressionStatusFB {
    XrBool32 isValid;
    XrBool32 isEyeFollowingBlendshapesValid;
};

struct XrFaceExpressionWeightsFB {
    XrStructureType type;
    void* next;
    uint32_t weightCount;
    float* weights;
    uint32_t confidenceCount;
    float* confidences;
    XrFaceExpressionStatusFB status;
    XrTime time;
};

struct XrSystemFaceTrackingProperties2FB {
    XrStructureType type;
    void* next;
    XrBool32 supportsVisualFaceTracking;
    XrBool32 supportsAudioFaceTracking;
};

struct XrFaceTrackerCreateInfo2FB {
    XrStructureType type;
    const void* next;
    XrFaceExpressionSet2FB faceExpressionSet;
    uint32_t requestedDataSourceCount;
    XrFaceTrackingDataSource2FB* requestedDataSources;
};

struct XrFaceExpressionInfo2FB {
    XrStructureType type;
    const void* next;
    XrTime time;
};

struct XrFaceExpressionWeights2FB {
    XrStructureType type;
    void* next;
    uint32_t weightCount;
    float* weights;
    uint32_t confidenceCount;
    float* confidences;
    XrBool32 isValid;
    XrBool32 isEyeFollowingBlendshapesValid;
    XrFaceTrackingDataSource2FB dataSource;
    XrTime time;
};

struct XrSystemEyeTrackingPropertiesFB {
    XrStructureType type;
    void* next;
    XrBool32 supportsEyeTracking;
};

struct XrEyeTrackerCreateInfoFB {
    XrStructureType type;
    const void* next;
};

struct XrEyeGazesInfoFB {
    XrStructureType type;
    const void* next;
    XrSpace baseSpace;
    XrTime time;
};

struct XrEyeGazeFB {
    XrBool32 isValid;
    XrPosef gazePose;
    float gazeConfidence;
};

struct XrEyeGazesFB {
    XrStructureType type;
    void* next;
    XrEyeGazeFB gaze[XR_EYE_POSITION_COUNT_FB];
    XrTime time;
};

// ============================================================================
// ARM64 / AArch64 ABI Layout Assertions
// ============================================================================

#if defined(__aarch64__) || defined(_M_ARM64)
static_assert(sizeof(XrSwapchainCreateInfo) == 64 && alignof(XrSwapchainCreateInfo) == 8,
              "XrSwapchainCreateInfo ABI mismatch on ARM64");
static_assert(sizeof(XrCompositionLayerProjection) == 48 && alignof(XrCompositionLayerProjection) == 8,
              "XrCompositionLayerProjection ABI mismatch on ARM64");
static_assert(sizeof(XrCompositionLayerProjectionView) == 96 && alignof(XrCompositionLayerProjectionView) == 8,
              "XrCompositionLayerProjectionView ABI mismatch on ARM64");
static_assert(sizeof(XrFrameEndInfo) == 40 && alignof(XrFrameEndInfo) == 8,
              "XrFrameEndInfo ABI mismatch on ARM64");
static_assert(sizeof(XrEventDataBuffer) == 4016 && alignof(XrEventDataBuffer) == 8,
              "XrEventDataBuffer ABI mismatch on ARM64");
static_assert(sizeof(XrHandJointLocationsEXT) == 32 && alignof(XrHandJointLocationsEXT) == 8,
              "XrHandJointLocationsEXT ABI mismatch on ARM64");
static_assert(sizeof(XrBodyJointLocationsFB) == 56 && alignof(XrBodyJointLocationsFB) == 8,
              "XrBodyJointLocationsFB ABI mismatch on ARM64");
static_assert(sizeof(XrHapticPcmVibrationFB) == 48 && alignof(XrHapticPcmVibrationFB) == 8,
              "XrHapticPcmVibrationFB ABI mismatch on ARM64");
static_assert(sizeof(XrEyeGazeFB) == 36 && alignof(XrEyeGazeFB) == 4,
              "XrEyeGazeFB ABI mismatch on ARM64");
static_assert(sizeof(XrEyeGazesFB) == 96 && alignof(XrEyeGazesFB) == 8,
              "XrEyeGazesFB ABI mismatch on ARM64");
#endif

}  // namespace pqb
