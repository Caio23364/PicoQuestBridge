#include <android/log.h>
#include <GLES3/gl3.h>
#include <inttypes.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>

#include "Headers/PxrApi.h"
#include "Headers/PxrEnums.h"
#include "Headers/PxrInput.h"
#include "Headers/PxrTypes.h"
#include "Headers/VrApi_Config.h"

#if defined(ANDROID) || defined(__ANDROID__)
#include <jni.h>
#else
typedef const struct JNINativeInterface* JNIEnv;
typedef const struct JNIInvokeInterface* JavaVM;
typedef void* jobject;
#endif

#define PQB_VRAPI_TAG "PicoQuestBridge"
#define VRAPI_LOGI(...) __android_log_print(ANDROID_LOG_INFO, PQB_VRAPI_TAG, "[INFO][VrApiShim] " __VA_ARGS__)
#define VRAPI_LOGW(...) __android_log_print(ANDROID_LOG_WARN, PQB_VRAPI_TAG, "[WARN][VrApiShim] " __VA_ARGS__)
#define VRAPI_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, PQB_VRAPI_TAG, "[ERROR][VrApiShim] " __VA_ARGS__)

#define VRAPI_PI 3.14159265358979323846f
#define VRAPI_ZNEAR 0.1f

#if !defined(VK_VERSION_1_0)
#define VK_DEFINE_HANDLE(object) typedef struct object##_T* object;
#if defined(__LP64__) || defined(_WIN64) || (defined(__x86_64__) && !defined(__ILP32__)) || \
    defined(_M_X64) || defined(__ia64) || defined(_M_IA64) || defined(__aarch64__) ||       \
    defined(__powerpc64__)
#define VK_DEFINE_NON_DISPATCHABLE_HANDLE(object) typedef struct object##_T* object;
#else
#define VK_DEFINE_NON_DISPATCHABLE_HANDLE(object) typedef uint64_t object;
#endif
VK_DEFINE_HANDLE(VkInstance)
VK_DEFINE_HANDLE(VkPhysicalDevice)
VK_DEFINE_HANDLE(VkDevice)
VK_DEFINE_HANDLE(VkQueue)
VK_DEFINE_NON_DISPATCHABLE_HANDLE(VkImage)
VK_DEFINE_NON_DISPATCHABLE_HANDLE(VkDeviceMemory)
#define VK_NULL_HANDLE 0
#endif

typedef enum ovrDeviceType_ {
    VRAPI_DEVICE_TYPE_OCULUSQUEST_START = 256,
    VRAPI_DEVICE_TYPE_OCULUSQUEST = VRAPI_DEVICE_TYPE_OCULUSQUEST_START + 3,
    VRAPI_DEVICE_TYPE_OCULUSQUEST_END = 319,
    VRAPI_DEVICE_TYPE_OCULUSQUEST2_START = 320,
    VRAPI_DEVICE_TYPE_OCULUSQUEST2 = VRAPI_DEVICE_TYPE_OCULUSQUEST2_START,
    VRAPI_DEVICE_TYPE_OCULUSQUEST2_END = 383,
    VRAPI_DEVICE_TYPE_UNKNOWN = -1,
} ovrDeviceType;

typedef enum ovrInitializeStatus_ {
    VRAPI_INITIALIZE_SUCCESS = 0,
    VRAPI_INITIALIZE_UNKNOWN_ERROR = -1,
    VRAPI_INITIALIZE_PERMISSIONS_ERROR = -2,
    VRAPI_INITIALIZE_ALREADY_INITIALIZED = -3,
    VRAPI_INITIALIZE_SERVICE_CONNECTION_FAILED = -4,
    VRAPI_INITIALIZE_DEVICE_NOT_SUPPORTED = -5,
} ovrInitializeStatus;

typedef enum ovrStructureType_ {
    VRAPI_STRUCTURE_TYPE_INIT_PARMS = 1,
    VRAPI_STRUCTURE_TYPE_MODE_PARMS = 2,
    VRAPI_STRUCTURE_TYPE_FRAME_PARMS = 3,
    VRAPI_STRUCTURE_TYPE_MODE_PARMS_VULKAN = 5,
} ovrStructureType;

typedef struct ovrJava_ {
    JavaVM* Vm;
    JNIEnv* Env;
    jobject ActivityObject;
} ovrJava;

typedef enum ovrGraphicsAPI_ {
    VRAPI_GRAPHICS_API_TYPE_OPENGL_ES = 0x10000,
    VRAPI_GRAPHICS_API_OPENGL_ES_2 = (VRAPI_GRAPHICS_API_TYPE_OPENGL_ES | 0x0200),
    VRAPI_GRAPHICS_API_OPENGL_ES_3 = (VRAPI_GRAPHICS_API_TYPE_OPENGL_ES | 0x0300),
    VRAPI_GRAPHICS_API_TYPE_OPENGL = 0x20000,
    VRAPI_GRAPHICS_API_OPENGL_COMPAT = (VRAPI_GRAPHICS_API_TYPE_OPENGL | 0x0100),
    VRAPI_GRAPHICS_API_OPENGL_CORE_3 = (VRAPI_GRAPHICS_API_TYPE_OPENGL | 0x0300),
    VRAPI_GRAPHICS_API_OPENGL_CORE_4 = (VRAPI_GRAPHICS_API_TYPE_OPENGL | 0x0400),
    VRAPI_GRAPHICS_API_TYPE_VULKAN = 0x40000,
    VRAPI_GRAPHICS_API_VULKAN_1 = (VRAPI_GRAPHICS_API_TYPE_VULKAN | 0x0100),
} ovrGraphicsAPI;

typedef struct ovrInitParms_ {
    ovrStructureType Type;
    int ProductVersion;
    int MajorVersion;
    int MinorVersion;
    int PatchVersion;
    ovrGraphicsAPI GraphicsAPI;
    ovrJava Java;
} ovrInitParms;

typedef enum ovrSuccessResult_ {
    ovrSuccess = 0,
    ovrSuccess_BoundaryInvalid = 1001,
    ovrSuccess_EventUnavailable = 1002,
    ovrSuccess_Skipped = 1003,
} ovrSuccessResult;

typedef enum ovrErrorResult_ {
    ovrError_MemoryAllocationFailure = -1000,
    ovrError_NotInitialized = -1004,
    ovrError_InvalidParameter = -1005,
    ovrError_DeviceUnavailable = -1010,
    ovrError_InvalidOperation = -1015,
    ovrError_UnsupportedDeviceType = -1050,
    ovrError_NoDevice = -1051,
    ovrError_NotImplemented = -1052,
    ovrError_NotReady = -1053,
    ovrError_Unavailable = -1054,
    ovrResult_EnumSize = 0x7fffffff
} ovrErrorResult;

typedef signed int ovrResult;

struct ovrMobile {
    bool active;
    ovrJava java;
};
typedef struct ovrMobile ovrMobile;

struct ovrTextureSwapChain {
    bool inUse;
    int layerId;
    PxrEyeType eye;
    bool isStereoShared;
    bool isAndroidSurface;
    int width;
    int height;
    int64_t format;
    uint32_t length;
    jobject androidSurface;
};
typedef struct ovrTextureSwapChain ovrTextureSwapChain;

typedef struct ovrSystemCreateInfoVulkan_ {
    VkInstance Instance;
    VkPhysicalDevice PhysicalDevice;
    VkDevice Device;
} ovrSystemCreateInfoVulkan;

typedef struct ovrSwapChainCreateInfo_ {
    int64_t Format;
    int Width;
    int Height;
    int Levels;
    int FaceCount;
    int ArraySize;
    int BufferCount;
    uint64_t CreateFlags;
    uint64_t UsageFlags;
} ovrSwapChainCreateInfo;

typedef enum ovrTextureType_ {
    VRAPI_TEXTURE_TYPE_2D = 0,
    VRAPI_TEXTURE_TYPE_2D_ARRAY = 2,
    VRAPI_TEXTURE_TYPE_CUBE = 3,
    VRAPI_TEXTURE_TYPE_MAX = 4,
} ovrTextureType;

typedef enum ovrTextureFormat_ {
    VRAPI_TEXTURE_FORMAT_NONE = 0,
    VRAPI_TEXTURE_FORMAT_565 = 1,
    VRAPI_TEXTURE_FORMAT_5551 = 2,
    VRAPI_TEXTURE_FORMAT_4444 = 3,
    VRAPI_TEXTURE_FORMAT_8888 = 4,
    VRAPI_TEXTURE_FORMAT_8888_sRGB = 5,
    VRAPI_TEXTURE_FORMAT_RGBA16F = 6,
    VRAPI_TEXTURE_FORMAT_DEPTH_16 = 7,
    VRAPI_TEXTURE_FORMAT_DEPTH_24 = 8,
    VRAPI_TEXTURE_FORMAT_DEPTH_24_STENCIL_8 = 9,
    VRAPI_TEXTURE_FORMAT_RG16 = 10,
} ovrTextureFormat;

typedef enum ovrTextureFilter_ {
    VRAPI_TEXTURE_FILTER_NEAREST = 0,
    VRAPI_TEXTURE_FILTER_LINEAR = 1,
    VRAPI_TEXTURE_FILTER_NEAREST_MIPMAP_LINEAR = 2,
    VRAPI_TEXTURE_FILTER_LINEAR_MIPMAP_NEAREST = 3,
    VRAPI_TEXTURE_FILTER_LINEAR_MIPMAP_LINEAR = 4,
    VRAPI_TEXTURE_FILTER_CUBIC = 5,
    VRAPI_TEXTURE_FILTER_CUBIC_MIPMAP_NEAREST = 6,
    VRAPI_TEXTURE_FILTER_CUBIC_MIPMAP_LINEAR = 7,
} ovrTextureFilter;

typedef enum ovrTextureWrapMode_ {
    VRAPI_TEXTURE_WRAP_MODE_REPEAT = 0,
    VRAPI_TEXTURE_WRAP_MODE_CLAMP_TO_EDGE = 1,
    VRAPI_TEXTURE_WRAP_MODE_CLAMP_TO_BORDER = 2,
} ovrTextureWrapMode;

typedef struct ovrTextureSamplerState_ {
    ovrTextureFilter MinFilter;
    ovrTextureFilter MagFilter;
    ovrTextureWrapMode WrapModeS;
    ovrTextureWrapMode WrapModeT;
    float BorderColor[4];
    float MaxAnisotropy;
} ovrTextureSamplerState;

typedef struct ovrModeParms_ {
    ovrStructureType Type;
    unsigned int Flags;
    ovrJava Java;
    OVR_VRAPI_PADDING_32_BIT(4)
    unsigned long long Display;
    unsigned long long WindowSurface;
    unsigned long long ShareContext;
} ovrModeParms;

typedef struct ovrModeParmsVulkan_ {
    ovrModeParms ModeParms;
    unsigned long long SynchronizationQueue;
} ovrModeParmsVulkan;

typedef enum ovrControllerType_ {
    ovrControllerType_None = 0,
    ovrControllerType_Reserved0 = (1 << 0),
    ovrControllerType_Reserved1 = (1 << 1),
    ovrControllerType_TrackedRemote = (1 << 2),
    ovrControllerType_Gamepad = (1 << 4),
    ovrControllerType_Hand = (1 << 5),
    ovrControllerType_StandardPointer = (1 << 7),
    ovrControllerType_EnumSize = 0x7fffffff
} ovrControllerType;

typedef uint32_t ovrDeviceID;
#define OVR_DEVICE_ID_LEFT_HAND  1u
#define OVR_DEVICE_ID_RIGHT_HAND 2u

typedef struct ovrInputCapabilityHeader_ {
    ovrControllerType Type;
    ovrDeviceID DeviceID;
} ovrInputCapabilityHeader;

typedef struct ovrInputTrackedRemoteCapabilities_ {
    ovrInputCapabilityHeader Header;
    uint32_t ControllerCapabilities;
    uint32_t ButtonCapabilities;
    uint16_t TrackpadMaxX;
    uint16_t TrackpadMaxY;
    float TrackpadSizeX;
    float TrackpadSizeY;
    uint32_t HapticSamplesMax;
    uint32_t HapticSampleDurationMS;
    uint32_t TouchCapabilities;
    uint32_t Reserved4;
    uint32_t Reserved5;
} ovrInputTrackedRemoteCapabilities;

enum {
    ovrControllerCap_HasOrientationTracking = 0x00000001,
    ovrControllerCap_HasPositionTracking = 0x00000002,
    ovrControllerCap_LeftHand = 0x00000004,
    ovrControllerCap_RightHand = 0x00000008,
    ovrControllerCap_ModelOculusTouch = 0x00000800,
    ovrControllerCap_HasAnalogIndexTrigger = 0x00000040,
    ovrControllerCap_HasAnalogGripTrigger = 0x00000080,
    ovrControllerCap_HasSimpleHapticVibration = 0x00000200,
    ovrControllerCap_HasBufferedHapticVibration = 0x00000400,
    ovrControllerCap_HasJoystick = 0x00000020,
};

enum {
    ovrButton_A = 0x00000001u,
    ovrButton_B = 0x00000002u,
    ovrButton_RThumb = 0x00000004u,
    ovrButton_X = 0x00000100u,
    ovrButton_Y = 0x00000200u,
    ovrButton_LThumb = 0x00000400u,
    ovrButton_Up = 0x00010000u,
    ovrButton_Down = 0x00020000u,
    ovrButton_Left = 0x00040000u,
    ovrButton_Right = 0x00080000u,
    ovrButton_Enter = 0x00100000u,
    ovrButton_Back = 0x00200000u,
    ovrButton_GripTrigger = 0x04000000u,
    ovrButton_Trigger = 0x20000000u,
    ovrButton_Joystick = 0x80000000u,
};

enum {
    ovrTouch_A = 0x00000001u,
    ovrTouch_B = 0x00000002u,
    ovrTouch_X = 0x00000004u,
    ovrTouch_Y = 0x00000008u,
    ovrTouch_Joystick = 0x00000020u,
    ovrTouch_IndexTrigger = 0x00000040u,
    ovrTouch_ThumbUp = 0x00000100u,
    ovrTouch_IndexPointing = 0x00000200u,
    ovrTouch_ThumbRest = 0x00000800u,
    ovrTouch_LThumbRest = 0x00001000u,
};

typedef struct ovrVector2f_ {
    float x, y;
} ovrVector2f;

typedef struct ovrVector3f_ {
    float x, y, z;
} ovrVector3f;

typedef struct ovrVector4f_ {
    float x, y, z, w;
} ovrVector4f;

typedef struct ovrQuatf_ {
    float x, y, z, w;
} ovrQuatf;

typedef struct ovrPosef_ {
    ovrQuatf Orientation;
    union {
        ovrVector3f Position;
        ovrVector3f Translation;
    };
} ovrPosef;

typedef struct ovrInputStateHeader_ {
    ovrControllerType ControllerType;
    double TimeInSeconds;
} ovrInputStateHeader;

typedef struct ovrInputStateTrackedRemote_ {
    ovrInputStateHeader Header;
    uint32_t Buttons;
    uint32_t TrackpadStatus;
    ovrVector2f TrackpadPosition;
    uint8_t BatteryPercentRemaining;
    uint8_t RecenterCount;
    uint16_t Reserved;
    float IndexTrigger;
    float GripTrigger;
    uint32_t Touches;
    uint32_t Reserved5a;
    ovrVector2f Joystick;
    ovrVector2f JoystickNoDeadZone;
} ovrInputStateTrackedRemote;

typedef enum ovrTrackedDeviceTypeId_ {
    VRAPI_TRACKED_DEVICE_NONE = -1,
    VRAPI_TRACKED_DEVICE_HMD = 0,
    VRAPI_TRACKED_DEVICE_HAND_LEFT = 1,
    VRAPI_TRACKED_DEVICE_HAND_RIGHT = 2,
    VRAPI_NUM_TRACKED_DEVICES = 3,
} ovrTrackedDeviceTypeId;

typedef struct ovrBoundaryTriggerResult_ {
    ovrVector3f ClosestPoint;
    ovrVector3f ClosestPointNormal;
    float ClosestDistance;
    bool IsTriggering;
} ovrBoundaryTriggerResult;

typedef enum ovrHandedness_ {
    VRAPI_HAND_UNKNOWN = 0,
    VRAPI_HAND_LEFT = 1,
    VRAPI_HAND_RIGHT = 2
} ovrHandedness;

typedef enum ovrHandVersion_ {
    ovrHandVersion_1 = 0xdf000001,
    ovrHandVersion_EnumSize = 0x7fffffff
} ovrHandVersion;

typedef struct ovrHandMeshHeader_ {
    ovrHandVersion Version;
} ovrHandMeshHeader;

typedef struct ovrHandPoseHeader_ {
    ovrHandVersion Version;
    double Reserved;
} ovrHandPoseHeader;

typedef struct ovrHandSkeletonHeader_ {
    ovrHandVersion Version;
} ovrHandSkeletonHeader;

typedef enum ovrColorSpace_ {
    VRAPI_COLORSPACE_UNMANAGED = 0,
    VRAPI_COLORSPACE_REC_2020 = 1,
    VRAPI_COLORSPACE_REC_709 = 2,
    VRAPI_COLORSPACE_RIFT_CV1 = 3,
    VRAPI_COLORSPACE_RIFT_S = 4,
    VRAPI_COLORSPACE_QUEST = 5,
    VRAPI_COLORSPACE_P3 = 6,
    VRAPI_COLORSPACE_ADOBE_RGB = 7,
} ovrColorSpace;

typedef struct ovrHmdColorDesc_ {
    ovrColorSpace ColorSpace;
    OVR_VRAPI_PADDING(4)
} ovrHmdColorDesc;

typedef struct ovrRigidBodyPosef_ {
    ovrPosef Pose;
    ovrVector3f AngularVelocity;
    ovrVector3f LinearVelocity;
    ovrVector3f AngularAcceleration;
    ovrVector3f LinearAcceleration;
    OVR_VRAPI_PADDING(4)
    double TimeInSeconds;
    double PredictionInSeconds;
} ovrRigidBodyPosef;

typedef enum ovrTrackingStatus_ {
    VRAPI_TRACKING_STATUS_ORIENTATION_TRACKED = 1 << 0,
    VRAPI_TRACKING_STATUS_POSITION_TRACKED = 1 << 1,
    VRAPI_TRACKING_STATUS_ORIENTATION_VALID = 1 << 2,
    VRAPI_TRACKING_STATUS_POSITION_VALID = 1 << 3,
    VRAPI_TRACKING_STATUS_HMD_CONNECTED = 1 << 7
} ovrTrackingStatus;

typedef struct ovrTracking_ {
    unsigned int Status;
    OVR_VRAPI_PADDING(4)
    ovrRigidBodyPosef HeadPose;
} ovrTracking;

typedef enum ovrEye_ {
    VRAPI_EYE_LEFT = 0,
    VRAPI_EYE_RIGHT = 1,
    VRAPI_EYE_COUNT = 2
} ovrEye;

typedef struct ovrMatrix4f_ {
    float M[4][4];
} ovrMatrix4f;

typedef struct ovrTracking2_ {
    unsigned int Status;
    OVR_VRAPI_PADDING(4)
    ovrRigidBodyPosef HeadPose;
    struct {
        ovrMatrix4f ProjectionMatrix;
        ovrMatrix4f ViewMatrix;
    } Eye[VRAPI_EYE_COUNT];
} ovrTracking2;

typedef enum ovrProperty_ {
    VRAPI_FOVEATION_LEVEL = 15,
    VRAPI_EAT_NATIVE_GAMEPAD_EVENTS = 20,
    VRAPI_ACTIVE_INPUT_DEVICE_ID = 24,
    VRAPI_DEVICE_EMULATION_MODE = 29,
    VRAPI_DYNAMIC_FOVEATION_ENABLED = 30,
} ovrProperty;

typedef enum ovrSystemProperty_ {
    VRAPI_SYS_PROP_DEVICE_TYPE = 0,
    VRAPI_SYS_PROP_MAX_FULLSPEED_FRAMEBUFFER_SAMPLES = 1,
    VRAPI_SYS_PROP_DISPLAY_PIXELS_WIDE = 2,
    VRAPI_SYS_PROP_DISPLAY_PIXELS_HIGH = 3,
    VRAPI_SYS_PROP_DISPLAY_REFRESH_RATE = 4,
    VRAPI_SYS_PROP_SUGGESTED_EYE_TEXTURE_WIDTH = 5,
    VRAPI_SYS_PROP_SUGGESTED_EYE_TEXTURE_HEIGHT = 6,
    VRAPI_SYS_PROP_SUGGESTED_EYE_FOV_DEGREES_X = 7,
    VRAPI_SYS_PROP_SUGGESTED_EYE_FOV_DEGREES_Y = 8,
    VRAPI_SYS_PROP_DEVICE_REGION = 10,
    VRAPI_SYS_PROP_DOMINANT_HAND = 15,
    VRAPI_SYS_PROP_HAS_ORIENTATION_TRACKING = 16,
    VRAPI_SYS_PROP_HAS_POSITION_TRACKING = 17,
    VRAPI_SYS_PROP_NUM_SUPPORTED_DISPLAY_REFRESH_RATES = 64,
    VRAPI_SYS_PROP_SUPPORTED_DISPLAY_REFRESH_RATES = 65,
    VRAPI_SYS_PROP_NUM_SUPPORTED_SWAPCHAIN_FORMATS = 66,
    VRAPI_SYS_PROP_SUPPORTED_SWAPCHAIN_FORMATS = 67,
    VRAPI_SYS_PROP_FOVEATION_AVAILABLE = 130,
} ovrSystemProperty;

typedef enum ovrSystemStatus_ {
    VRAPI_SYS_STATUS_MOUNTED = 1,
    VRAPI_SYS_STATUS_THROTTLED = 2,
    VRAPI_SYS_STATUS_RENDER_LATENCY_MILLISECONDS = 5,
    VRAPI_SYS_STATUS_TIMEWARP_LATENCY_MILLISECONDS = 6,
    VRAPI_SYS_STATUS_SCANOUT_LATENCY_MILLISECONDS = 7,
    VRAPI_SYS_STATUS_APP_FRAMES_PER_SECOND = 8,
    VRAPI_SYS_STATUS_SCREEN_TEARS_PER_SECOND = 9,
    VRAPI_SYS_STATUS_EARLY_FRAMES_PER_SECOND = 10,
    VRAPI_SYS_STATUS_STALE_FRAMES_PER_SECOND = 11,
    VRAPI_SYS_STATUS_RECENTER_COUNT = 13,
    VRAPI_SYS_STATUS_USER_RECENTER_COUNT = 15,
    VRAPI_SYS_STATUS_FRONT_BUFFER_SRGB = 130,
    VRAPI_SYS_STATUS_SCREEN_CAPTURE_RUNNING = 131,
} ovrSystemStatus;

typedef enum ovrTrackingSpace_ {
    VRAPI_TRACKING_SPACE_LOCAL = 0,
    VRAPI_TRACKING_SPACE_LOCAL_FLOOR = 1,
    VRAPI_TRACKING_SPACE_LOCAL_TILTED = 2,
    VRAPI_TRACKING_SPACE_STAGE = 3,
    VRAPI_TRACKING_SPACE_LOCAL_FIXED_YAW = 7,
} ovrTrackingSpace;

typedef enum ovrEventType_ {
    VRAPI_EVENT_NONE = 0,
    VRAPI_EVENT_DATA_LOST = 1,
    VRAPI_EVENT_VISIBILITY_GAINED = 2,
    VRAPI_EVENT_VISIBILITY_LOST = 3,
    VRAPI_EVENT_FOCUS_GAINED = 4,
    VRAPI_EVENT_FOCUS_LOST = 5,
    VRAPI_EVENT_DISPLAY_REFRESH_RATE_CHANGE = 11,
} ovrEventType;

typedef struct ovrEventHeader_ {
    ovrEventType EventType;
} ovrEventHeader;

typedef struct ovrEventDisplayRefreshRateChange_ {
    ovrEventHeader EventHeader;
    float fromDisplayRefreshRate;
    float toDisplayRefreshRate;
} ovrEventDisplayRefreshRateChange;

typedef enum ovrExtraLatencyMode_ {
    VRAPI_EXTRA_LATENCY_MODE_OFF = 0,
    VRAPI_EXTRA_LATENCY_MODE_ON = 1,
    VRAPI_EXTRA_LATENCY_MODE_DYNAMIC = 2
} ovrExtraLatencyMode;

typedef struct ovrHapticBuffer_ {
    double BufferTime;
    uint32_t NumSamples;
    bool Terminated;
    uint8_t* HapticBuffer;
} ovrHapticBuffer;

typedef enum ovrPerfThreadType_ {
    VRAPI_PERF_THREAD_TYPE_MAIN = 0,
    VRAPI_PERF_THREAD_TYPE_RENDERER = 1,
} ovrPerfThreadType;

typedef enum ovrSystemUIType_ {
    VRAPI_SYS_UI_CONFIRM_QUIT_MENU = 1,
} ovrSystemUIType;

typedef enum ovrLayerType2_ {
    VRAPI_LAYER_TYPE_PROJECTION2 = 1,
    VRAPI_LAYER_TYPE_CYLINDER2 = 3,
    VRAPI_LAYER_TYPE_CUBE2 = 4,
    VRAPI_LAYER_TYPE_EQUIRECT2 = 5,
    VRAPI_LAYER_TYPE_LOADING_ICON2 = 6,
    VRAPI_LAYER_TYPE_FISHEYE2 = 7,
    VRAPI_LAYER_TYPE_EQUIRECT3 = 10,
} ovrLayerType2;

typedef enum ovrFrameLayerBlend_ {
    VRAPI_FRAME_LAYER_BLEND_ZERO = 0,
    VRAPI_FRAME_LAYER_BLEND_ONE = 1,
    VRAPI_FRAME_LAYER_BLEND_SRC_ALPHA = 2,
    VRAPI_FRAME_LAYER_BLEND_ONE_MINUS_SRC_ALPHA = 5
} ovrFrameLayerBlend;

typedef struct ovrLayerHeader2_ {
    ovrLayerType2 Type;
    uint32_t Flags;
    ovrVector4f ColorScale;
    ovrFrameLayerBlend SrcBlend;
    ovrFrameLayerBlend DstBlend;
    void* Reserved;
} ovrLayerHeader2;

typedef struct ovrRectf_ {
    float x;
    float y;
    float width;
    float height;
} ovrRectf;

typedef enum ovrFrameLayerEye_ {
    VRAPI_FRAME_LAYER_EYE_LEFT = 0,
    VRAPI_FRAME_LAYER_EYE_RIGHT = 1,
    VRAPI_FRAME_LAYER_EYE_MAX = 2
} ovrFrameLayerEye;

typedef struct ovrLayerProjection2_ {
    ovrLayerHeader2 Header;
    OVR_VRAPI_PADDING_32_BIT(4)
    ovrRigidBodyPosef HeadPose;
    struct {
        ovrTextureSwapChain* ColorSwapChain;
        int SwapChainIndex;
        ovrMatrix4f TexCoordsFromTanAngles;
        ovrRectf TextureRect;
    } Textures[VRAPI_FRAME_LAYER_EYE_MAX];
} ovrLayerProjection2;

typedef struct ovrSubmitFrameDescription2_ {
    uint32_t Flags;
    uint32_t SwapInterval;
    uint64_t FrameIndex;
    double DisplayTime;
    unsigned char Pad[8];
    uint32_t LayerCount;
    const ovrLayerHeader2* const* Layers;
} ovrSubmitFrameDescription2;

/* ------------------------ Internal Shim State ------------------------ */

#define MAX_SWAPCHAINS 32
#define MAX_PENDING_EVENTS 16

static pthread_mutex_t g_swapchain_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_frame_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_event_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_proj_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_poll_mutex = PTHREAD_MUTEX_INITIALIZER;

static ovrMobile g_mobile = {0};
static ovrTextureSwapChain g_swapchains[MAX_SWAPCHAINS];
static int g_layer_refcounts[MAX_SWAPCHAINS];
static int g_next_layer_id = 0;
static int g_unpaired_stereo_slot = -1;

static _Atomic bool g_initialized = false;
static _Atomic bool g_is_vulkan = false;
static _Atomic bool g_frame_begun = false;
static _Atomic int g_last_sensor_frame_index = 0;
static _Atomic double g_predicted_display_time_ms = 0.0;
static _Atomic int g_tracking_space = VRAPI_TRACKING_SPACE_LOCAL_FLOOR;
static _Atomic int g_foveation_level = 0;
static _Atomic int g_dynamic_foveation = 0;
static _Atomic int g_eat_gamepad_events = 0;
static _Atomic uint32_t g_recenter_count = 0;
static _Atomic float g_last_display_refresh_rate = 0.0f;

static _Atomic bool g_stick_mode_255[2] = {false, false};
static _Atomic bool g_trigger_mode_255[2] = {false, false};
static _Atomic bool g_grip_mode_255[2] = {false, false};

static ovrMatrix4f g_cached_proj[2];
static bool g_proj_valid[2] = {false, false};
static bool g_proj_is_vulkan[2] = {false, false};

static ovrEventType g_event_queue[MAX_PENDING_EVENTS];
static int g_event_head = 0;
static int g_event_tail = 0;
static _Atomic int g_pending_event_count = 0;

static const char* kVrApiVersionString = "1.1.40.0-0-0 Nov  4 2020 16:13:28";

static void invalidate_projection_cache(void) {
    pthread_mutex_lock(&g_proj_mutex);
    g_proj_valid[0] = false;
    g_proj_valid[1] = false;
    pthread_mutex_unlock(&g_proj_mutex);
}

static void enqueue_event(ovrEventType ev) {
    pthread_mutex_lock(&g_event_mutex);
    int next = (g_event_tail + 1) % MAX_PENDING_EVENTS;
    if (next != g_event_head) {
        g_event_queue[g_event_tail] = ev;
        g_event_tail = next;
        int count = (g_event_tail >= g_event_head)
            ? (g_event_tail - g_event_head)
            : (MAX_PENDING_EVENTS - g_event_head + g_event_tail);
        atomic_store_explicit(&g_pending_event_count, count, memory_order_release);
    }
    pthread_mutex_unlock(&g_event_mutex);
}

static bool dequeue_event(ovrEventType* out_ev) {
    if (atomic_load_explicit(&g_pending_event_count, memory_order_acquire) == 0) {
        return false;
    }
    bool got = false;
    pthread_mutex_lock(&g_event_mutex);
    if (g_event_head != g_event_tail) {
        *out_ev = g_event_queue[g_event_head];
        g_event_head = (g_event_head + 1) % MAX_PENDING_EVENTS;
        int count = (g_event_tail >= g_event_head)
            ? (g_event_tail - g_event_head)
            : (MAX_PENDING_EVENTS - g_event_head + g_event_tail);
        atomic_store_explicit(&g_pending_event_count, count, memory_order_release);
        got = true;
    } else {
        atomic_store_explicit(&g_pending_event_count, 0, memory_order_release);
    }
    pthread_mutex_unlock(&g_event_mutex);
    return got;
}

static double now_seconds(void) {
    struct timespec res;
    clock_gettime(CLOCK_MONOTONIC, &res);
    return (double)res.tv_sec + (double)res.tv_nsec * 1e-9;
}

static float clampf_range(float v, float lo, float hi) {
    if (!isfinite(v)) return 0.0f;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float normalize_trigger_axis(float raw, _Atomic bool* mode_255) {
    if (!isfinite(raw)) return 0.0f;
    if (raw > 1.5f) {
        atomic_store_explicit(mode_255, true, memory_order_relaxed);
    }
    if (atomic_load_explicit(mode_255, memory_order_relaxed)) {
        return clampf_range(raw / 255.0f, 0.0f, 1.0f);
    }
    return clampf_range(raw, 0.0f, 1.0f);
}

static float normalize_stick_axis(float raw, _Atomic bool* mode_255) {
    if (!isfinite(raw)) return 0.0f;
    if (raw > 1.5f) {
        atomic_store_explicit(mode_255, true, memory_order_relaxed);
    }
    if (atomic_load_explicit(mode_255, memory_order_relaxed)) {
        return clampf_range((raw - 127.5f) / 127.5f, -1.0f, 1.0f);
    }
    return clampf_range(raw, -1.0f, 1.0f);
}

static int64_t translate_ovr_texture_format(ovrTextureFormat fmt) {
    const bool is_vk = atomic_load_explicit(&g_is_vulkan, memory_order_acquire);
    switch (fmt) {
        case VRAPI_TEXTURE_FORMAT_565:
            return is_vk ? 4 /* VK_FORMAT_R5G6B5_UNORM_PACK16 */ : 0x8D62 /* GL_RGB565 */;
        case VRAPI_TEXTURE_FORMAT_5551:
            return is_vk ? 6 /* VK_FORMAT_R5G5B5A1_UNORM_PACK16 */ : 0x8057 /* GL_RGB5_A1 */;
        case VRAPI_TEXTURE_FORMAT_4444:
            return is_vk ? 2 /* VK_FORMAT_R4G4B4A4_UNORM_PACK16 */ : 0x8056 /* GL_RGBA4 */;
        case VRAPI_TEXTURE_FORMAT_8888:
            return is_vk ? 37 /* VK_FORMAT_R8G8B8A8_UNORM */ : 0x8058 /* GL_RGBA8 */;
        case VRAPI_TEXTURE_FORMAT_8888_sRGB:
            return is_vk ? 43 /* VK_FORMAT_R8G8B8A8_SRGB */ : 0x8C43 /* GL_SRGB8_ALPHA8 */;
        case VRAPI_TEXTURE_FORMAT_RGBA16F:
            return is_vk ? 97 /* VK_FORMAT_R16G16B16A16_SFLOAT */ : 0x881A /* GL_RGBA16F */;
        case VRAPI_TEXTURE_FORMAT_DEPTH_16:
            return is_vk ? 124 /* VK_FORMAT_D16_UNORM */ : 0x81A5 /* GL_DEPTH_COMPONENT16 */;
        case VRAPI_TEXTURE_FORMAT_DEPTH_24:
            return is_vk ? 125 /* VK_FORMAT_X8_D24_UNORM_PACK32 */ : 0x81A6 /* GL_DEPTH_COMPONENT24 */;
        case VRAPI_TEXTURE_FORMAT_DEPTH_24_STENCIL_8:
            return is_vk ? 129 /* VK_FORMAT_D24_UNORM_S8_UINT */ : 0x88F0 /* GL_DEPTH24_STENCIL8 */;
        case VRAPI_TEXTURE_FORMAT_RG16:
            return is_vk ? 77 /* VK_FORMAT_R16G16_UNORM */ : 0x822C /* GL_RG16 */;
        default:
            return is_vk ? 37 /* VK_FORMAT_R8G8B8A8_UNORM */ : 0x8058 /* GL_RGBA8 */;
    }
}

static ovrMatrix4f matrix4f_identity(void) {
    ovrMatrix4f m;
    memset(&m, 0, sizeof(m));
    m.M[0][0] = 1.0f;
    m.M[1][1] = 1.0f;
    m.M[2][2] = 1.0f;
    m.M[3][3] = 1.0f;
    return m;
}

static ovrPosef pose_identity(void) {
    ovrPosef p;
    memset(&p, 0, sizeof(p));
    p.Orientation.w = 1.0f;
    return p;
}

static ovrMatrix4f view_matrix_from_pxr_pose(const PxrPosef* pose) {
    if (!pose) return matrix4f_identity();
    float x = pose->orientation.x;
    float y = pose->orientation.y;
    float z = pose->orientation.z;
    float w = pose->orientation.w;
    float norm = x * x + y * y + z * z + w * w;
    if (norm < 1e-6f) {
        x = 0.0f; y = 0.0f; z = 0.0f; w = 1.0f;
    } else {
        float inv = 1.0f / sqrtf(norm);
        x *= inv; y *= inv; z *= inv; w *= inv;
    }

    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;

    /* Row-major rotation transposed (inverse rotation) + -R^T * position */
    float r00 = 1.0f - 2.0f * (yy + zz);
    float r01 = 2.0f * (xy + wz);
    float r02 = 2.0f * (xz - wy);

    float r10 = 2.0f * (xy - wz);
    float r11 = 1.0f - 2.0f * (xx + zz);
    float r12 = 2.0f * (yz + wx);

    float r20 = 2.0f * (xz + wy);
    float r21 = 2.0f * (yz - wx);
    float r22 = 1.0f - 2.0f * (xx + yy);

    const float px = pose->position.x;
    const float py = pose->position.y;
    const float pz = pose->position.z;

    ovrMatrix4f out;
    out.M[0][0] = r00; out.M[0][1] = r01; out.M[0][2] = r02;
    out.M[0][3] = -(r00 * px + r01 * py + r02 * pz);

    out.M[1][0] = r10; out.M[1][1] = r11; out.M[1][2] = r12;
    out.M[1][3] = -(r10 * px + r11 * py + r12 * pz);

    out.M[2][0] = r20; out.M[2][1] = r21; out.M[2][2] = r22;
    out.M[2][3] = -(r20 * px + r21 * py + r22 * pz);

    out.M[3][0] = 0.0f; out.M[3][1] = 0.0f; out.M[3][2] = 0.0f; out.M[3][3] = 1.0f;
    return out;
}

static inline ovrMatrix4f ovrMatrix4f_CreateProjection(
    const float minX,
    const float maxX,
    const float minY,
    const float maxY,
    const float nearZ,
    const float farZ) {
    const float width = (fabsf(maxX - minX) > 1e-6f) ? (maxX - minX) : 0.2f;
    const float height = (fabsf(maxY - minY) > 1e-6f) ? (maxY - minY) : 0.2f;
    const float offsetZ = atomic_load_explicit(&g_is_vulkan, memory_order_acquire) ? 0.0f : nearZ;

    ovrMatrix4f out;
    memset(&out, 0, sizeof(out));
    out.M[0][0] = 2.0f * nearZ / width;
    out.M[0][2] = (maxX + minX) / width;
    out.M[1][1] = 2.0f * nearZ / height;
    out.M[1][2] = (maxY + minY) / height;
    if (farZ <= nearZ) {
        out.M[2][2] = -1.0f;
        out.M[2][3] = -(nearZ + offsetZ);
    } else {
        out.M[2][2] = -(farZ + offsetZ) / (farZ - nearZ);
        out.M[2][3] = -(farZ * (nearZ + offsetZ)) / (farZ - nearZ);
    }
    out.M[3][2] = -1.0f;
    return out;
}

static inline ovrMatrix4f ovrMatrix4f_CreateProjectionFov(
    const float fovDegreesX,
    const float fovDegreesY,
    const float offsetX,
    const float offsetY,
    const float nearZ,
    const float farZ) {
    const float halfWidth = nearZ * tanf(fovDegreesX * (VRAPI_PI / 180.0f * 0.5f));
    const float halfHeight = nearZ * tanf(fovDegreesY * (VRAPI_PI / 180.0f * 0.5f));
    return ovrMatrix4f_CreateProjection(
        offsetX - halfWidth, offsetX + halfWidth,
        offsetY - halfHeight, offsetY + halfHeight,
        nearZ, farZ);
}

static ovrMatrix4f build_eye_projection(PxrEyeType eye) {
    const int eye_idx = (eye == PXR_EYE_RIGHT) ? 1 : 0;
    const bool is_vk = atomic_load_explicit(&g_is_vulkan, memory_order_acquire);

    pthread_mutex_lock(&g_proj_mutex);
    if (g_proj_valid[eye_idx] && g_proj_is_vulkan[eye_idx] == is_vk) {
        ovrMatrix4f cached = g_cached_proj[eye_idx];
        pthread_mutex_unlock(&g_proj_mutex);
        return cached;
    }
    pthread_mutex_unlock(&g_proj_mutex);

    ovrMatrix4f proj;
    float fovL = 0.0f, fovR = 0.0f, fovU = 0.0f, fovD = 0.0f;
    if (Pxr_GetFov(eye, &fovL, &fovR, &fovU, &fovD) == 0 &&
        fabsf(fovR - fovL) > 0.05f && fabsf(fovU - fovD) > 0.05f) {
        const float minX = VRAPI_ZNEAR * tanf(fovL);
        const float maxX = VRAPI_ZNEAR * tanf(fovR);
        const float minY = VRAPI_ZNEAR * tanf(fovD);
        const float maxY = VRAPI_ZNEAR * tanf(fovU);
        proj = ovrMatrix4f_CreateProjection(minX, maxX, minY, maxY, VRAPI_ZNEAR, 0.0f);
    } else {
        proj = ovrMatrix4f_CreateProjectionFov(95.0f, 95.0f, 0.0f, 0.0f, VRAPI_ZNEAR, 0.0f);
    }

    pthread_mutex_lock(&g_proj_mutex);
    g_cached_proj[eye_idx] = proj;
    g_proj_is_vulkan[eye_idx] = is_vk;
    g_proj_valid[eye_idx] = true;
    pthread_mutex_unlock(&g_proj_mutex);
    return proj;
}

static bool is_valid_swapchain_locked(const ovrTextureSwapChain* chain) {
    return chain >= &g_swapchains[0] &&
           chain < &g_swapchains[MAX_SWAPCHAINS] &&
           chain->inUse;
}

static int alloc_swapchain_slot_locked(void) {
    for (int i = 0; i < MAX_SWAPCHAINS; ++i) {
        if (!g_swapchains[i].inUse) {
            memset(&g_swapchains[i], 0, sizeof(g_swapchains[i]));
            g_swapchains[i].inUse = true;
            return i;
        }
    }
    return -1;
}

/* ------------------------ Exported VrApi Functions ------------------------ */

extern ovrInitializeStatus vrapi_Initialize(const ovrInitParms* initParms) {
    if (!initParms) {
        return VRAPI_INITIALIZE_UNKNOWN_ERROR;
    }

    const bool is_vk = ((initParms->GraphicsAPI & VRAPI_GRAPHICS_API_TYPE_VULKAN) != 0);
    atomic_store_explicit(&g_is_vulkan, is_vk, memory_order_release);
    invalidate_projection_cache();
    Pxr_SetGraphicOption(is_vk ? PXR_VULKAN : PXR_OPENGL_ES);

    PxrInitParamData initParamData;
    memset(&initParamData, 0, sizeof(initParamData));
    initParamData.activity = initParms->Java.ActivityObject;
    initParamData.vm = initParms->Java.Vm;
    initParamData.controllerdof = 1;
    initParamData.headdof = 1;

    Pxr_SetInitializeData(&initParamData);
    int ret = Pxr_Initialize();
    VRAPI_LOGI("vrapi_Initialize(vulkan=%d) -> %d", is_vk ? 1 : 0, ret);
    if (ret == 0 || Pxr_IsInitialized()) {
        atomic_store_explicit(&g_initialized, true, memory_order_release);
        float rr = 0.0f;
        if (Pxr_GetDisplayRefreshRate(&rr) == 0 && rr > 0.0f) {
            atomic_store_explicit(&g_last_display_refresh_rate, rr, memory_order_release);
        }
        return VRAPI_INITIALIZE_SUCCESS;
    }
    return VRAPI_INITIALIZE_UNKNOWN_ERROR;
}

extern void vrapi_Shutdown(void) {
    VRAPI_LOGI("vrapi_Shutdown");
    pthread_mutex_lock(&g_frame_mutex);
    if (g_mobile.active) {
        if (atomic_load_explicit(&g_frame_begun, memory_order_acquire)) {
            Pxr_EndFrame();
            atomic_store_explicit(&g_frame_begun, false, memory_order_release);
        }
        Pxr_EndXr();
        g_mobile.active = false;
    }
    pthread_mutex_unlock(&g_frame_mutex);

    if (atomic_exchange_explicit(&g_initialized, false, memory_order_acq_rel)) {
        Pxr_Shutdown();
    }

    pthread_mutex_lock(&g_swapchain_mutex);
    memset(g_swapchains, 0, sizeof(g_swapchains));
    memset(g_layer_refcounts, 0, sizeof(g_layer_refcounts));
    g_next_layer_id = 0;
    g_unpaired_stereo_slot = -1;
    pthread_mutex_unlock(&g_swapchain_mutex);

    pthread_mutex_lock(&g_event_mutex);
    g_event_head = 0;
    g_event_tail = 0;
    atomic_store_explicit(&g_pending_event_count, 0, memory_order_release);
    pthread_mutex_unlock(&g_event_mutex);

    invalidate_projection_cache();
}

extern ovrResult vrapi_CreateSystemVulkan(ovrSystemCreateInfoVulkan* systemInfo) {
    if (!systemInfo) {
        return ovrError_InvalidParameter;
    }
    atomic_store_explicit(&g_is_vulkan, true, memory_order_release);
    invalidate_projection_cache();
    PxrVulkanBinding binding;
    memset(&binding, 0, sizeof(binding));
    binding.instance = systemInfo->Instance;
    binding.physicalDevice = systemInfo->PhysicalDevice;
    binding.device = systemInfo->Device;
    binding.queueFamilyIndex = 0;
    binding.queueIndex = 0;
    binding.next = NULL;

    int ret = Pxr_CreateVulkanSystem(&binding);
    VRAPI_LOGI("vrapi_CreateSystemVulkan -> %d", ret);
    return (ret == 0) ? ovrSuccess : ovrError_InvalidParameter;
}

extern void vrapi_DestroySystemVulkan(void) {
    VRAPI_LOGI("vrapi_DestroySystemVulkan");
}

static ovrResult copy_extensions_out(const char** names, uint32_t count,
                                     char* extensionNames, uint32_t* extensionNamesSize) {
    if (!extensionNamesSize) {
        return ovrError_InvalidParameter;
    }
    uint32_t capacity = *extensionNamesSize;
    uint32_t written = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (!names[i] || names[i][0] == '\0') continue;
        size_t name_len = strlen(names[i]);
        /* VrApi expects space-separated extension names terminated by NUL */
        size_t needed = name_len + 1;
        if (extensionNames && written + needed <= capacity) {
            memcpy(extensionNames + written, names[i], name_len);
            extensionNames[written + name_len] = (i + 1 < count) ? ' ' : '\0';
        }
        written += (uint32_t)needed;
    }
    if (written == 0) {
        if (extensionNames && capacity >= 1) {
            extensionNames[0] = '\0';
        }
        written = 1;
    } else if (extensionNames && written <= capacity) {
        extensionNames[written - 1] = '\0';
    }
    *extensionNamesSize = written;
    if (extensionNames && written > capacity) {
        return ovrError_InvalidParameter;
    }
    return ovrSuccess;
}

extern ovrResult vrapi_GetInstanceExtensionsVulkan(char* extensionNames, uint32_t* extensionNamesSize) {
    const char* names[64];
    memset(names, 0, sizeof(names));
    uint32_t count = 64;
    int ret = Pxr_GetInstanceExtensionsVk(names, &count);
    if (ret != 0) return ovrError_Unavailable;
    if (count > 64) count = 64;
    return copy_extensions_out(names, count, extensionNames, extensionNamesSize);
}

extern ovrResult vrapi_GetDeviceExtensionsVulkan(char* extensionNames, uint32_t* extensionNamesSize) {
    const char* names[64];
    memset(names, 0, sizeof(names));
    uint32_t count = 64;
    int ret = Pxr_GetDeviceExtensionsVk(names, &count);
    if (ret != 0) return ovrError_InvalidParameter;
    if (count > 64) count = 64;
    return copy_extensions_out(names, count, extensionNames, extensionNamesSize);
}

static ovrTextureSwapChain* create_swapchain_internal(
    ovrTextureType type,
    int64_t format,
    int width,
    int height,
    int levels,
    int arraySize,
    int bufferCount,
    bool isAndroidSurface,
    uint64_t createFlags) {
    if (width <= 0 || height <= 0) {
        return NULL;
    }

    pthread_mutex_lock(&g_swapchain_mutex);
    int slot = alloc_swapchain_slot_locked();
    if (slot < 0) {
        pthread_mutex_unlock(&g_swapchain_mutex);
        return NULL;
    }

    /* Pair consecutive Left + Right 2D eye swapchains onto a single stereo PXR projection layer */
    if (!isAndroidSurface && type == VRAPI_TEXTURE_TYPE_2D && arraySize <= 1 &&
        g_unpaired_stereo_slot >= 0 && g_swapchains[g_unpaired_stereo_slot].inUse) {
        ovrTextureSwapChain* first = &g_swapchains[g_unpaired_stereo_slot];
        if (first->width == width && first->height == height && first->format == format) {
            int sharedId = first->layerId;
            uint32_t rightCount = 0;
            if (Pxr_GetLayerImageCount(sharedId, PXR_EYE_RIGHT, &rightCount) == 0 && rightCount > 0) {
                g_swapchains[slot].layerId = sharedId;
                g_swapchains[slot].eye = PXR_EYE_RIGHT;
                g_swapchains[slot].isStereoShared = true;
                g_swapchains[slot].width = width;
                g_swapchains[slot].height = height;
                g_swapchains[slot].format = format;
                g_swapchains[slot].length = rightCount;
                if (sharedId >= 0 && sharedId < MAX_SWAPCHAINS) {
                    g_layer_refcounts[sharedId]++;
                }
                g_unpaired_stereo_slot = -1;
                ovrTextureSwapChain* result = &g_swapchains[slot];
                pthread_mutex_unlock(&g_swapchain_mutex);
                VRAPI_LOGI("Paired right-eye swapchain to stereo layerId=%d (len=%u)", sharedId, rightCount);
                return result;
            }
        }
    }

    int layerId = -1;
    for (int attempt = 0; attempt < MAX_SWAPCHAINS; ++attempt) {
        int cand = (g_next_layer_id + attempt) % MAX_SWAPCHAINS;
        if (g_layer_refcounts[cand] == 0) {
            layerId = cand;
            g_next_layer_id = (cand + 1) % MAX_SWAPCHAINS;
            break;
        }
    }
    if (layerId < 0) {
        g_swapchains[slot].inUse = false;
        pthread_mutex_unlock(&g_swapchain_mutex);
        VRAPI_LOGE("No free layerId slots available (MAX_SWAPCHAINS=%d)", MAX_SWAPCHAINS);
        return NULL;
    }

    PxrLayerParam layerParam;
    memset(&layerParam, 0, sizeof(layerParam));
    layerParam.layerId = layerId;
    layerParam.layerShape = isAndroidSurface ? PXR_LAYER_QUAD : PXR_LAYER_PROJECTION;
    layerParam.layerType = PXR_OVERLAY;
    layerParam.layerLayout = (type == VRAPI_TEXTURE_TYPE_2D_ARRAY || arraySize >= 2)
        ? PXR_LAYER_LAYOUT_ARRAY
        : (isAndroidSurface ? PXR_LAYER_LAYOUT_MONO : PXR_LAYER_LAYOUT_STEREO);
    layerParam.format = (uint64_t)format;
    layerParam.width = (uint32_t)width;
    layerParam.height = (uint32_t)height;
    layerParam.sampleCount = 1;
    layerParam.faceCount = (type == VRAPI_TEXTURE_TYPE_CUBE) ? 6u : 1u;
    layerParam.arraySize = (uint32_t)((arraySize > 1) ? arraySize : 1);
    layerParam.mipmapCount = (uint32_t)((levels > 1) ? levels : 1);
    if (isAndroidSurface) {
        layerParam.layerFlags |= PXR_LAYER_FLAG_ANDROID_SURFACE;
    }
    if ((createFlags & 0x2u) != 0) {
        layerParam.layerFlags |= PXR_LAYER_FLAG_PROTECTED_CONTENT;
    }
    (void)bufferCount;

    int ret = Pxr_CreateLayer(&layerParam);
    if (ret != 0) {
        g_swapchains[slot].inUse = false;
        pthread_mutex_unlock(&g_swapchain_mutex);
        VRAPI_LOGE("Pxr_CreateLayer(id=%d, %dx%d, fmt=%" PRId64 ") failed -> %d",
                   layerId, width, height, format, ret);
        return NULL;
    }

    uint32_t imgCount = 0;
    if (!isAndroidSurface) {
        Pxr_GetLayerImageCount(layerId, PXR_EYE_LEFT, &imgCount);
    }
    if (imgCount == 0) {
        imgCount = (bufferCount > 0) ? (uint32_t)bufferCount : 3u;
    }

    g_swapchains[slot].layerId = layerId;
    g_swapchains[slot].eye = PXR_EYE_LEFT;
    g_swapchains[slot].isStereoShared = (!isAndroidSurface && layerParam.layerLayout == PXR_LAYER_LAYOUT_STEREO);
    g_swapchains[slot].isAndroidSurface = isAndroidSurface;
    g_swapchains[slot].width = width;
    g_swapchains[slot].height = height;
    g_swapchains[slot].format = format;
    g_swapchains[slot].length = imgCount;
    g_layer_refcounts[layerId] = 1;

    if (isAndroidSurface) {
        jobject surface = NULL;
        if (Pxr_GetLayerAndroidSurface(layerId, PXR_EYE_LEFT, &surface) == 0) {
            g_swapchains[slot].androidSurface = surface;
        }
    } else if (layerParam.layerLayout == PXR_LAYER_LAYOUT_STEREO) {
        g_unpaired_stereo_slot = slot;
    }

    ovrTextureSwapChain* result = &g_swapchains[slot];
    pthread_mutex_unlock(&g_swapchain_mutex);

    VRAPI_LOGI("Created swapchain slot=%d layerId=%d (%dx%d len=%u layout=%d)",
               slot, layerId, width, height, imgCount, (int)layerParam.layerLayout);
    return result;
}

extern ovrTextureSwapChain* vrapi_CreateTextureSwapChain4(const ovrSwapChainCreateInfo* createInfo) {
    if (!createInfo) return NULL;
    ovrTextureType type = (createInfo->FaceCount == 6)
        ? VRAPI_TEXTURE_TYPE_CUBE
        : ((createInfo->ArraySize >= 2) ? VRAPI_TEXTURE_TYPE_2D_ARRAY : VRAPI_TEXTURE_TYPE_2D);
    return create_swapchain_internal(
        type, createInfo->Format, createInfo->Width, createInfo->Height,
        createInfo->Levels, createInfo->ArraySize, createInfo->BufferCount,
        false, createInfo->CreateFlags);
}

extern ovrTextureSwapChain* vrapi_CreateTextureSwapChain3(
    ovrTextureType type,
    int64_t format,
    int width,
    int height,
    int levels,
    int bufferCount) {
    int arraySize = (type == VRAPI_TEXTURE_TYPE_2D_ARRAY) ? 2 : 1;
    return create_swapchain_internal(type, format, width, height, levels, arraySize, bufferCount, false, 0);
}

extern ovrTextureSwapChain* vrapi_CreateTextureSwapChain2(
    ovrTextureType type,
    ovrTextureFormat format,
    int width,
    int height,
    int levels,
    int bufferCount) {
    return vrapi_CreateTextureSwapChain3(
        type, translate_ovr_texture_format(format), width, height, levels, bufferCount);
}

extern ovrTextureSwapChain* vrapi_CreateTextureSwapChain(
    ovrTextureType type,
    ovrTextureFormat format,
    int width,
    int height,
    int levels,
    bool buffered) {
    return vrapi_CreateTextureSwapChain2(type, format, width, height, levels, buffered ? 3 : 1);
}

extern ovrTextureSwapChain* vrapi_CreateAndroidSurfaceSwapChain(int width, int height) {
    return create_swapchain_internal(VRAPI_TEXTURE_TYPE_2D, 0x8058, width, height, 1, 1, 1, true, 0);
}

extern ovrTextureSwapChain* vrapi_CreateAndroidSurfaceSwapChain2(int width, int height, bool isProtected) {
    return create_swapchain_internal(
        VRAPI_TEXTURE_TYPE_2D, 0x8058, width, height, 1, 1, 1, true, isProtected ? 0x2u : 0u);
}

extern ovrTextureSwapChain* vrapi_CreateAndroidSurfaceSwapChain3(int width, int height, uint64_t flags) {
    return create_swapchain_internal(VRAPI_TEXTURE_TYPE_2D, 0x8058, width, height, 1, 1, 1, true, flags);
}

extern void vrapi_DestroyTextureSwapChain(ovrTextureSwapChain* chain) {
    if (!chain) return;
    pthread_mutex_lock(&g_swapchain_mutex);
    if (!is_valid_swapchain_locked(chain)) {
        pthread_mutex_unlock(&g_swapchain_mutex);
        return;
    }
    int lid = chain->layerId;
    if (g_unpaired_stereo_slot >= 0 && &g_swapchains[g_unpaired_stereo_slot] == chain) {
        g_unpaired_stereo_slot = -1;
    }
    chain->inUse = false;
    if (lid >= 0 && lid < MAX_SWAPCHAINS) {
        g_layer_refcounts[lid]--;
        if (g_layer_refcounts[lid] <= 0) {
            g_layer_refcounts[lid] = 0;
            Pxr_DestroyLayer(lid);
        }
    }
    pthread_mutex_unlock(&g_swapchain_mutex);
}

extern int vrapi_GetTextureSwapChainLength(ovrTextureSwapChain* chain) {
    if (!chain) return 0;
    pthread_mutex_lock(&g_swapchain_mutex);
    int len = is_valid_swapchain_locked(chain) ? (int)chain->length : 0;
    pthread_mutex_unlock(&g_swapchain_mutex);
    return len;
}

extern unsigned int vrapi_GetTextureSwapChainHandle(ovrTextureSwapChain* chain, int index) {
    if (!chain || index < 0) return 0u;
    pthread_mutex_lock(&g_swapchain_mutex);
    if (!is_valid_swapchain_locked(chain)) {
        pthread_mutex_unlock(&g_swapchain_mutex);
        return 0u;
    }
    int lid = chain->layerId;
    PxrEyeType eye = chain->eye;
    pthread_mutex_unlock(&g_swapchain_mutex);

    uint64_t image = 0;
    if (Pxr_GetLayerImage(lid, eye, index, &image) == 0) {
        return (unsigned int)image;
    }
    return 0u;
}

extern VkImage vrapi_GetTextureSwapChainBufferVulkan(ovrTextureSwapChain* chain, int index) {
    if (!chain || index < 0) return VK_NULL_HANDLE;
    pthread_mutex_lock(&g_swapchain_mutex);
    if (!is_valid_swapchain_locked(chain)) {
        pthread_mutex_unlock(&g_swapchain_mutex);
        return VK_NULL_HANDLE;
    }
    int lid = chain->layerId;
    PxrEyeType eye = chain->eye;
    pthread_mutex_unlock(&g_swapchain_mutex);

    uint64_t image = 0;
    if (Pxr_GetLayerImage(lid, eye, index, &image) == 0) {
        return (VkImage)(uintptr_t)image;
    }
    return VK_NULL_HANDLE;
}

extern ovrResult vrapi_GetTextureSwapChainBufferFoveationVulkan(
    ovrTextureSwapChain* chain,
    int index,
    VkImage* image,
    uint32_t* imageWidth,
    uint32_t* imageHeight) {
    (void)index;
    if (image) *image = VK_NULL_HANDLE;
    if (imageWidth) *imageWidth = 0;
    if (imageHeight) *imageHeight = 0;
    if (!chain || !image || !imageWidth || !imageHeight) {
        return ovrError_InvalidParameter;
    }
    pthread_mutex_lock(&g_swapchain_mutex);
    if (!is_valid_swapchain_locked(chain)) {
        pthread_mutex_unlock(&g_swapchain_mutex);
        return ovrError_InvalidParameter;
    }
    int lid = chain->layerId;
    PxrEyeType eye = chain->eye;
    pthread_mutex_unlock(&g_swapchain_mutex);

    uint64_t fovImage = 0;
    uint32_t w = 0, h = 0;
    if (Pxr_GetLayerFoveationImage(lid, eye, &fovImage, &w, &h) == 0 && fovImage != 0) {
        *image = (VkImage)(uintptr_t)fovImage;
        *imageWidth = w;
        *imageHeight = h;
        return ovrSuccess;
    }
    return ovrError_Unavailable;
}

extern jobject vrapi_GetTextureSwapChainAndroidSurface(ovrTextureSwapChain* chain) {
    if (!chain) return NULL;
    pthread_mutex_lock(&g_swapchain_mutex);
    jobject surf = (is_valid_swapchain_locked(chain) && chain->isAndroidSurface) ? chain->androidSurface : NULL;
    pthread_mutex_unlock(&g_swapchain_mutex);
    return surf;
}

extern ovrResult vrapi_SetTextureSwapChainSamplerState(
    ovrTextureSwapChain* chain,
    const ovrTextureSamplerState* samplerState) {
    if (!chain || !samplerState) return ovrError_InvalidParameter;
    return ovrSuccess;
}

extern ovrMobile* vrapi_EnterVrMode(const ovrModeParms* parms) {
    pthread_mutex_lock(&g_frame_mutex);
    if (parms) {
        g_mobile.java = parms->Java;
    }
    int ret = Pxr_BeginXr();
    VRAPI_LOGI("vrapi_EnterVrMode -> %d", ret);
    if (ret != 0 && !Pxr_IsRunning()) {
        pthread_mutex_unlock(&g_frame_mutex);
        return NULL;
    }
    g_mobile.active = true;
    atomic_store_explicit(&g_frame_begun, false, memory_order_release);
    pthread_mutex_unlock(&g_frame_mutex);

    float rr = 0.0f;
    if (Pxr_GetDisplayRefreshRate(&rr) == 0 && rr > 0.0f) {
        atomic_store_explicit(&g_last_display_refresh_rate, rr, memory_order_release);
    }
    enqueue_event(VRAPI_EVENT_VISIBILITY_GAINED);
    enqueue_event(VRAPI_EVENT_FOCUS_GAINED);
    return &g_mobile;
}

extern void vrapi_LeaveVrMode(ovrMobile* ovr) {
    VRAPI_LOGI("vrapi_LeaveVrMode");
    pthread_mutex_lock(&g_frame_mutex);
    if (ovr && ovr->active) {
        if (atomic_load_explicit(&g_frame_begun, memory_order_acquire)) {
            Pxr_EndFrame();
            atomic_store_explicit(&g_frame_begun, false, memory_order_release);
        }
        Pxr_EndXr();
        ovr->active = false;
    }
    pthread_mutex_unlock(&g_frame_mutex);
    enqueue_event(VRAPI_EVENT_FOCUS_LOST);
    enqueue_event(VRAPI_EVENT_VISIBILITY_LOST);
}

extern ovrResult vrapi_WaitFrame(ovrMobile* ovr, uint64_t frameIndex) {
    (void)ovr;
    (void)frameIndex;
    double ms = 0.0;
    if (Pxr_GetPredictedDisplayTime(&ms) == 0 && ms > 0.0) {
        atomic_store_explicit(&g_predicted_display_time_ms, ms, memory_order_release);
    }
    return ovrSuccess;
}

extern ovrResult vrapi_BeginFrame(ovrMobile* ovr, uint64_t frameIndex) {
    (void)ovr;
    (void)frameIndex;
    pthread_mutex_lock(&g_frame_mutex);
    if (!atomic_load_explicit(&g_frame_begun, memory_order_acquire)) {
        int ret = Pxr_BeginFrame();
        if (ret == 0) {
            atomic_store_explicit(&g_frame_begun, true, memory_order_release);
        }
    }
    pthread_mutex_unlock(&g_frame_mutex);
    return ovrSuccess;
}

extern ovrResult vrapi_SubmitFrame2(ovrMobile* ovr, const ovrSubmitFrameDescription2* frameDescription) {
    (void)ovr;
    if (!frameDescription) {
        return ovrError_InvalidParameter;
    }

    pthread_mutex_lock(&g_frame_mutex);
    if (!atomic_load_explicit(&g_frame_begun, memory_order_acquire)) {
        Pxr_BeginFrame();
        atomic_store_explicit(&g_frame_begun, true, memory_order_release);
    }

    int last_ret = 0;
    static _Atomic uint32_t s_unpaired_warn_count = 0;
    static _Atomic uint32_t s_null_sc_warn_count = 0;
    for (uint32_t i = 0; i < frameDescription->LayerCount; ++i) {
        const ovrLayerHeader2* hdr = frameDescription->Layers ? frameDescription->Layers[i] : NULL;
        if (!hdr) continue;

        if (hdr->Type == VRAPI_LAYER_TYPE_PROJECTION2) {
            const ovrLayerProjection2* proj = (const ovrLayerProjection2*)hdr;
            const ovrTextureSwapChain* sc0 = proj->Textures[0].ColorSwapChain;
            const ovrTextureSwapChain* sc1 = proj->Textures[1].ColorSwapChain;

            int layerId = -1;
            int imageIndex = 0;
            bool has_valid_layer = false;
            bool warn_unpaired = false;
            int sc0_id = -1;
            int sc1_id = -1;

            pthread_mutex_lock(&g_swapchain_mutex);
            const bool sc0_valid = is_valid_swapchain_locked(sc0);
            const bool sc1_valid = is_valid_swapchain_locked(sc1);
            if (sc0_valid) {
                layerId = sc0->layerId;
                imageIndex = proj->Textures[0].SwapChainIndex;
                has_valid_layer = true;
                if (sc1_valid && sc1->layerId != sc0->layerId) {
                    warn_unpaired = true;
                    sc0_id = sc0->layerId;
                    sc1_id = sc1->layerId;
                }
            } else if (sc1_valid) {
                layerId = sc1->layerId;
                imageIndex = proj->Textures[1].SwapChainIndex;
                has_valid_layer = true;
            }
            pthread_mutex_unlock(&g_swapchain_mutex);

            if (!has_valid_layer) {
                if (atomic_fetch_add_explicit(&s_null_sc_warn_count, 1, memory_order_relaxed) < 5) {
                    VRAPI_LOGW("SubmitFrame2: skipping projection layer %u with null/invalid swapchain", i);
                }
                continue;
            }
            if (warn_unpaired && atomic_fetch_add_explicit(&s_unpaired_warn_count, 1, memory_order_relaxed) < 5) {
                VRAPI_LOGW("SubmitFrame2: right-eye swapchain layerId=%d differs from left layerId=%d",
                           sc1_id, sc0_id);
            }

            if (imageIndex < 0) {
                int nextIdx = 0;
                if (Pxr_GetLayerNextImageIndex(layerId, &nextIdx) == 0) {
                    imageIndex = nextIdx;
                }
            }

            PxrLayerProjection pxrProj;
            memset(&pxrProj, 0, sizeof(pxrProj));
            pxrProj.header.layerId = layerId;
            pxrProj.header.layerFlags = PXR_LAYER_FLAG_USE_EXTERNAL_HEAD_POSE | PXR_LAYER_FLAG_USE_EXTERNAL_IMAGE_INDEX;
            pxrProj.header.colorScale[0] = (isfinite(hdr->ColorScale.x) && hdr->ColorScale.x >= 0.0f) ? hdr->ColorScale.x : 1.0f;
            pxrProj.header.colorScale[1] = (isfinite(hdr->ColorScale.y) && hdr->ColorScale.y >= 0.0f) ? hdr->ColorScale.y : 1.0f;
            pxrProj.header.colorScale[2] = (isfinite(hdr->ColorScale.z) && hdr->ColorScale.z >= 0.0f) ? hdr->ColorScale.z : 1.0f;
            pxrProj.header.colorScale[3] = (isfinite(hdr->ColorScale.w) && hdr->ColorScale.w >= 0.0f) ? hdr->ColorScale.w : 1.0f;
            pxrProj.header.sensorFrameIndex = atomic_load_explicit(&g_last_sensor_frame_index, memory_order_relaxed);
            pxrProj.header.imageIndex = (imageIndex >= 0) ? imageIndex : 0;

            float qw = proj->HeadPose.Pose.Orientation.w;
            float qx = proj->HeadPose.Pose.Orientation.x;
            float qy = proj->HeadPose.Pose.Orientation.y;
            float qz = proj->HeadPose.Pose.Orientation.z;
            if ((qx * qx + qy * qy + qz * qz + qw * qw) < 1e-6f) {
                qw = 1.0f;
            }
            pxrProj.header.headPose.orientation.x = qx;
            pxrProj.header.headPose.orientation.y = qy;
            pxrProj.header.headPose.orientation.z = qz;
            pxrProj.header.headPose.orientation.w = qw;
            pxrProj.header.headPose.position.x = proj->HeadPose.Pose.Position.x;
            pxrProj.header.headPose.position.y = proj->HeadPose.Pose.Position.y;
            pxrProj.header.headPose.position.z = proj->HeadPose.Pose.Position.z;

            last_ret = Pxr_SubmitLayer((const PxrLayerHeader*)&pxrProj);
        }
    }

    Pxr_EndFrame();
    atomic_store_explicit(&g_frame_begun, false, memory_order_release);
    pthread_mutex_unlock(&g_frame_mutex);
    return (last_ret == 0) ? ovrSuccess : ovrError_InvalidParameter;
}

extern double vrapi_GetTimeInSeconds(void) {
    return now_seconds();
}

extern double vrapi_GetPredictedDisplayTime(ovrMobile* ovr, long long frameIndex) {
    (void)ovr;
    (void)frameIndex;
    double ms = 0.0;
    if (Pxr_GetPredictedDisplayTime(&ms) == 0 && ms > 0.0) {
        atomic_store_explicit(&g_predicted_display_time_ms, ms, memory_order_release);
    } else {
        ms = atomic_load_explicit(&g_predicted_display_time_ms, memory_order_acquire);
    }
    return now_seconds() + (ms * 1e-3);
}

static double compute_predict_ms(double absTimeInSeconds, double nowSec) {
    if (!isfinite(absTimeInSeconds) || absTimeInSeconds <= 0.0) return 0.0;
    double predictMs = (absTimeInSeconds - nowSec) * 1000.0;
    if (predictMs < 0.0) return 0.0;
    if (predictMs > 100.0) return 100.0;
    return predictMs;
}

static void fill_rigid_body_from_pxr_sensor(ovrRigidBodyPosef* dst, const PxrSensorState* s,
                                            double timeInSeconds, double predictMs) {
    dst->Pose.Orientation.x = s->pose.orientation.x;
    dst->Pose.Orientation.y = s->pose.orientation.y;
    dst->Pose.Orientation.z = s->pose.orientation.z;
    dst->Pose.Orientation.w =
        (s->pose.orientation.x == 0.0f && s->pose.orientation.y == 0.0f &&
         s->pose.orientation.z == 0.0f && s->pose.orientation.w == 0.0f)
            ? 1.0f
            : s->pose.orientation.w;
    dst->Pose.Position.x = s->pose.position.x;
    dst->Pose.Position.y = s->pose.position.y;
    dst->Pose.Position.z = s->pose.position.z;

    dst->AngularVelocity.x = s->angularVelocity.x;
    dst->AngularVelocity.y = s->angularVelocity.y;
    dst->AngularVelocity.z = s->angularVelocity.z;
    dst->LinearVelocity.x = s->linearVelocity.x;
    dst->LinearVelocity.y = s->linearVelocity.y;
    dst->LinearVelocity.z = s->linearVelocity.z;
    dst->AngularAcceleration.x = s->angularAcceleration.x;
    dst->AngularAcceleration.y = s->angularAcceleration.y;
    dst->AngularAcceleration.z = s->angularAcceleration.z;
    dst->LinearAcceleration.x = s->linearAcceleration.x;
    dst->LinearAcceleration.y = s->linearAcceleration.y;
    dst->LinearAcceleration.z = s->linearAcceleration.z;
    dst->TimeInSeconds = timeInSeconds;
    dst->PredictionInSeconds = predictMs * 1e-3;
}

extern ovrTracking2 vrapi_GetPredictedTracking2(ovrMobile* ovr, double absTimeInSeconds) {
    (void)ovr;
    double nowSec = now_seconds();
    double predictMs = compute_predict_ms(absTimeInSeconds, nowSec);

    PxrPosef eyePoses[2];
    memset(eyePoses, 0, sizeof(eyePoses));
    eyePoses[0].orientation.w = 1.0f;
    eyePoses[1].orientation.w = 1.0f;

    PxrSensorState sensorState;
    memset(&sensorState, 0, sizeof(sensorState));
    sensorState.pose.orientation.w = 1.0f;

    int sensorFrameIndex = atomic_load_explicit(&g_last_sensor_frame_index, memory_order_relaxed);
    int ret = Pxr_GetPredictedMainSensorStateWithEyePose(
        predictMs, &sensorState, &sensorFrameIndex, 2, eyePoses);
    if (ret == 0) {
        atomic_store_explicit(&g_last_sensor_frame_index, sensorFrameIndex, memory_order_relaxed);
    }

    ovrTracking2 out;
    memset(&out, 0, sizeof(out));
    out.Status = VRAPI_TRACKING_STATUS_ORIENTATION_TRACKED |
                 VRAPI_TRACKING_STATUS_POSITION_TRACKED |
                 VRAPI_TRACKING_STATUS_ORIENTATION_VALID |
                 VRAPI_TRACKING_STATUS_POSITION_VALID |
                 VRAPI_TRACKING_STATUS_HMD_CONNECTED;

    fill_rigid_body_from_pxr_sensor(
        &out.HeadPose, &sensorState,
        (absTimeInSeconds > 0.0) ? absTimeInSeconds : nowSec, predictMs);

    out.Eye[0].ProjectionMatrix = build_eye_projection(PXR_EYE_LEFT);
    out.Eye[1].ProjectionMatrix = build_eye_projection(PXR_EYE_RIGHT);
    out.Eye[0].ViewMatrix = view_matrix_from_pxr_pose(&eyePoses[0]);
    out.Eye[1].ViewMatrix = view_matrix_from_pxr_pose(&eyePoses[1]);
    return out;
}

extern ovrTracking vrapi_GetPredictedTracking(ovrMobile* ovr, double absTimeInSeconds) {
    (void)ovr;
    double nowSec = now_seconds();
    double predictMs = compute_predict_ms(absTimeInSeconds, nowSec);

    PxrSensorState sensorState;
    memset(&sensorState, 0, sizeof(sensorState));
    sensorState.pose.orientation.w = 1.0f;

    int sensorFrameIndex = atomic_load_explicit(&g_last_sensor_frame_index, memory_order_relaxed);
    int ret = Pxr_GetPredictedMainSensorState(predictMs, &sensorState, &sensorFrameIndex);
    if (ret == 0) {
        atomic_store_explicit(&g_last_sensor_frame_index, sensorFrameIndex, memory_order_relaxed);
    }

    ovrTracking t;
    memset(&t, 0, sizeof(t));
    t.Status = VRAPI_TRACKING_STATUS_ORIENTATION_TRACKED |
               VRAPI_TRACKING_STATUS_POSITION_TRACKED |
               VRAPI_TRACKING_STATUS_ORIENTATION_VALID |
               VRAPI_TRACKING_STATUS_POSITION_VALID |
               VRAPI_TRACKING_STATUS_HMD_CONNECTED;
    fill_rigid_body_from_pxr_sensor(
        &t.HeadPose, &sensorState,
        (absTimeInSeconds > 0.0) ? absTimeInSeconds : nowSec, predictMs);
    return t;
}

extern ovrResult vrapi_EnumerateInputDevices(
    ovrMobile* ovr,
    const uint32_t index,
    ovrInputCapabilityHeader* capsHeader) {
    (void)ovr;
    if (!capsHeader) return ovrError_InvalidParameter;
    if (index >= 2) return ovrError_NoDevice;

    capsHeader->Type = ovrControllerType_TrackedRemote;
    capsHeader->DeviceID = (index == 0) ? OVR_DEVICE_ID_LEFT_HAND : OVR_DEVICE_ID_RIGHT_HAND;
    return ovrSuccess;
}

extern ovrResult vrapi_GetInputDeviceCapabilities(ovrMobile* ovr, ovrInputCapabilityHeader* capsHeader) {
    (void)ovr;
    if (!capsHeader) return ovrError_InvalidParameter;
    if (capsHeader->Type != ovrControllerType_TrackedRemote) {
        return ovrError_UnsupportedDeviceType;
    }
    if (capsHeader->DeviceID != OVR_DEVICE_ID_LEFT_HAND &&
        capsHeader->DeviceID != OVR_DEVICE_ID_RIGHT_HAND) {
        return ovrError_NoDevice;
    }

    const bool isLeft = (capsHeader->DeviceID == OVR_DEVICE_ID_LEFT_HAND);
    ovrInputTrackedRemoteCapabilities* caps = (ovrInputTrackedRemoteCapabilities*)capsHeader;
    uint32_t savedId = capsHeader->DeviceID;
    memset(caps, 0, sizeof(*caps));
    caps->Header.Type = ovrControllerType_TrackedRemote;
    caps->Header.DeviceID = savedId;

    caps->ControllerCapabilities =
        ovrControllerCap_HasOrientationTracking |
        ovrControllerCap_HasPositionTracking |
        ovrControllerCap_ModelOculusTouch |
        ovrControllerCap_HasAnalogIndexTrigger |
        ovrControllerCap_HasAnalogGripTrigger |
        ovrControllerCap_HasSimpleHapticVibration |
        ovrControllerCap_HasBufferedHapticVibration |
        ovrControllerCap_HasJoystick |
        (isLeft ? ovrControllerCap_LeftHand : ovrControllerCap_RightHand);

    caps->ButtonCapabilities =
        ovrButton_Trigger |
        ovrButton_GripTrigger |
        ovrButton_Joystick |
        (isLeft ? (ovrButton_X | ovrButton_Y | ovrButton_LThumb | ovrButton_Enter)
                : (ovrButton_A | ovrButton_B | ovrButton_RThumb));

    caps->TouchCapabilities =
        ovrTouch_Joystick |
        ovrTouch_IndexTrigger |
        ovrTouch_ThumbUp |
        ovrTouch_IndexPointing |
        (isLeft ? (ovrTouch_X | ovrTouch_Y | ovrTouch_LThumbRest)
                : (ovrTouch_A | ovrTouch_B | ovrTouch_ThumbRest));

    caps->HapticSamplesMax = 256;
    caps->HapticSampleDurationMS = 2;
    return ovrSuccess;
}

extern ovrResult vrapi_GetCurrentInputState(
    ovrMobile* ovr,
    const ovrDeviceID deviceID,
    ovrInputStateHeader* inputState) {
    (void)ovr;
    if (!inputState) return ovrError_InvalidParameter;
    if (inputState->ControllerType != ovrControllerType_TrackedRemote) {
        return ovrError_UnsupportedDeviceType;
    }
    if (deviceID != OVR_DEVICE_ID_LEFT_HAND && deviceID != OVR_DEVICE_ID_RIGHT_HAND) {
        return ovrError_DeviceUnavailable;
    }

    const uint32_t pxrHand = (deviceID == OVR_DEVICE_ID_LEFT_HAND)
        ? PXR_CONTROLLER_LEFT
        : PXR_CONTROLLER_RIGHT;

    PxrControllerInputState pxrState;
    memset(&pxrState, 0, sizeof(pxrState));
    if (Pxr_GetControllerInputState(pxrHand, &pxrState) != 0) {
        return ovrError_DeviceUnavailable;
    }

    ovrInputStateTrackedRemote* out = (ovrInputStateTrackedRemote*)inputState;
    memset(out, 0, sizeof(*out));
    out->Header.ControllerType = ovrControllerType_TrackedRemote;
    out->Header.TimeInSeconds = now_seconds();

    const int handIdx = (deviceID == OVR_DEVICE_ID_LEFT_HAND) ? 0 : 1;
    if (pxrState.Joystick.x > 1.5f || pxrState.Joystick.y > 1.5f) {
        atomic_store_explicit(&g_stick_mode_255[handIdx], true, memory_order_relaxed);
    }

    out->IndexTrigger = normalize_trigger_axis(pxrState.triggerValue, &g_trigger_mode_255[handIdx]);
    out->GripTrigger = (pxrState.gripValue > 0.0f)
        ? normalize_trigger_axis(pxrState.gripValue, &g_grip_mode_255[handIdx])
        : (pxrState.sideValue != 0 ? 1.0f : 0.0f);
    out->Joystick.x = normalize_stick_axis(pxrState.Joystick.x, &g_stick_mode_255[handIdx]);
    out->Joystick.y = normalize_stick_axis(pxrState.Joystick.y, &g_stick_mode_255[handIdx]);
    out->JoystickNoDeadZone = out->Joystick;
    out->BatteryPercentRemaining = (uint8_t)clampf_range((float)(pxrState.batteryValue * 20), 20.0f, 100.0f);
    out->RecenterCount = (uint8_t)(atomic_load_explicit(&g_recenter_count, memory_order_relaxed) & 0xFFu);

    const bool isLeft = (deviceID == OVR_DEVICE_ID_LEFT_HAND);
    uint32_t buttons = 0;
    uint32_t touches = 0;

    if (out->IndexTrigger > 0.55f) buttons |= ovrButton_Trigger;
    if (out->GripTrigger > 0.55f || pxrState.sideValue != 0) buttons |= ovrButton_GripTrigger;
    if (pxrState.touchpadValue != 0) {
        buttons |= ovrButton_Joystick | (isLeft ? ovrButton_LThumb : ovrButton_RThumb);
    }
    if (pxrState.AXValue != 0) buttons |= isLeft ? ovrButton_X : ovrButton_A;
    if (pxrState.BYValue != 0) buttons |= isLeft ? ovrButton_Y : ovrButton_B;
    if (pxrState.backValue != 0 || (isLeft && pxrState.homeValue != 0)) {
        buttons |= ovrButton_Enter;
    }

    if (pxrState.AXTouchValue != 0) touches |= isLeft ? ovrTouch_X : ovrTouch_A;
    if (pxrState.BYTouchValue != 0) touches |= isLeft ? ovrTouch_Y : ovrTouch_B;
    if (pxrState.rockerTouchValue != 0) touches |= ovrTouch_Joystick;
    if (pxrState.triggerTouchValue != 0) touches |= ovrTouch_IndexTrigger;
    if (pxrState.thumbrestTouchValue != 0) touches |= isLeft ? ovrTouch_LThumbRest : ovrTouch_ThumbRest;
    if (pxrState.triggerTouchValue == 0 && out->IndexTrigger < 0.1f) {
        touches |= ovrTouch_IndexPointing;
    }
    if (pxrState.AXTouchValue == 0 && pxrState.BYTouchValue == 0 &&
        pxrState.rockerTouchValue == 0 && pxrState.thumbrestTouchValue == 0) {
        touches |= ovrTouch_ThumbUp;
    }

    out->Buttons = buttons;
    out->Touches = touches;
    return ovrSuccess;
}

extern ovrResult vrapi_GetInputTrackingState(
    ovrMobile* ovr,
    const ovrDeviceID deviceID,
    const double absTimeInSeconds,
    ovrTracking* tracking) {
    (void)ovr;
    if (!tracking) return ovrError_InvalidParameter;
    if (deviceID != OVR_DEVICE_ID_LEFT_HAND && deviceID != OVR_DEVICE_ID_RIGHT_HAND) {
        return ovrError_DeviceUnavailable;
    }

    const uint32_t pxrHand = (deviceID == OVR_DEVICE_ID_LEFT_HAND)
        ? PXR_CONTROLLER_LEFT
        : PXR_CONTROLLER_RIGHT;

    double nowSec = now_seconds();
    double predictMs = compute_predict_ms(absTimeInSeconds, nowSec);

    PxrControllerTracking ctrl;
    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.localControllerPose.pose.orientation.w = 1.0f;

    if (Pxr_GetControllerTrackingState(pxrHand, predictMs, NULL, &ctrl) != 0) {
        return ovrError_DeviceUnavailable;
    }

    const PxrSensorState* s = &ctrl.localControllerPose;
    memset(tracking, 0, sizeof(*tracking));
    tracking->Status = VRAPI_TRACKING_STATUS_ORIENTATION_TRACKED |
                       VRAPI_TRACKING_STATUS_POSITION_TRACKED |
                       VRAPI_TRACKING_STATUS_ORIENTATION_VALID |
                       VRAPI_TRACKING_STATUS_POSITION_VALID |
                       VRAPI_TRACKING_STATUS_HMD_CONNECTED;

    tracking->HeadPose.Pose.Orientation.x = s->pose.orientation.x;
    tracking->HeadPose.Pose.Orientation.y = s->pose.orientation.y;
    tracking->HeadPose.Pose.Orientation.z = s->pose.orientation.z;
    tracking->HeadPose.Pose.Orientation.w =
        (s->pose.orientation.x == 0.0f && s->pose.orientation.y == 0.0f &&
         s->pose.orientation.z == 0.0f && s->pose.orientation.w == 0.0f)
            ? 1.0f
            : s->pose.orientation.w;
    tracking->HeadPose.Pose.Position.x = s->pose.position.x;
    tracking->HeadPose.Pose.Position.y = s->pose.position.y;
    tracking->HeadPose.Pose.Position.z = s->pose.position.z;

    tracking->HeadPose.AngularVelocity.x = s->angularVelocity.x;
    tracking->HeadPose.AngularVelocity.y = s->angularVelocity.y;
    tracking->HeadPose.AngularVelocity.z = s->angularVelocity.z;
    tracking->HeadPose.LinearVelocity.x = s->linearVelocity.x;
    tracking->HeadPose.LinearVelocity.y = s->linearVelocity.y;
    tracking->HeadPose.LinearVelocity.z = s->linearVelocity.z;
    tracking->HeadPose.AngularAcceleration.x = s->angularAcceleration.x;
    tracking->HeadPose.AngularAcceleration.y = s->angularAcceleration.y;
    tracking->HeadPose.AngularAcceleration.z = s->angularAcceleration.z;
    tracking->HeadPose.LinearAcceleration.x = s->linearAcceleration.x;
    tracking->HeadPose.LinearAcceleration.y = s->linearAcceleration.y;
    tracking->HeadPose.LinearAcceleration.z = s->linearAcceleration.z;
    tracking->HeadPose.TimeInSeconds = (absTimeInSeconds > 0.0) ? absTimeInSeconds : nowSec;
    tracking->HeadPose.PredictionInSeconds = predictMs * 1e-3;
    return ovrSuccess;
}

extern ovrResult vrapi_SetHapticVibrationSimple(
    ovrMobile* ovr,
    const ovrDeviceID deviceID,
    const float intensity) {
    (void)ovr;
    if (deviceID != OVR_DEVICE_ID_LEFT_HAND && deviceID != OVR_DEVICE_ID_RIGHT_HAND) {
        return ovrError_InvalidParameter;
    }
    uint32_t hand = (deviceID == OVR_DEVICE_ID_LEFT_HAND) ? PXR_CONTROLLER_LEFT : PXR_CONTROLLER_RIGHT;
    float clamped = clampf_range(intensity, 0.0f, 1.0f);
    int durationMs = (clamped > 0.001f) ? 20 : 0;
    int ret = Pxr_SetControllerVibration(hand, clamped, durationMs);
    return (ret == 0) ? ovrSuccess : ovrError_InvalidOperation;
}

extern ovrResult vrapi_SetHapticVibrationBuffer(
    ovrMobile* ovr,
    const ovrDeviceID deviceID,
    const ovrHapticBuffer* hapticBuffer) {
    (void)ovr;
    if (!hapticBuffer || (deviceID != OVR_DEVICE_ID_LEFT_HAND && deviceID != OVR_DEVICE_ID_RIGHT_HAND)) {
        return ovrError_InvalidParameter;
    }
    uint32_t hand = (deviceID == OVR_DEVICE_ID_LEFT_HAND) ? PXR_CONTROLLER_LEFT : PXR_CONTROLLER_RIGHT;
    float avg = 0.0f;
    if (hapticBuffer->HapticBuffer && hapticBuffer->NumSamples > 0) {
        uint32_t sum = 0;
        for (uint32_t i = 0; i < hapticBuffer->NumSamples; ++i) {
            sum += hapticBuffer->HapticBuffer[i];
        }
        avg = (float)sum / ((float)hapticBuffer->NumSamples * 255.0f);
    }
    int durationMs = (int)(hapticBuffer->NumSamples * 2u);
    if (durationMs > 200) durationMs = 200;
    int ret = Pxr_SetControllerVibration(hand, clampf_range(avg, 0.0f, 1.0f), durationMs);
    return (ret == 0) ? ovrSuccess : ovrError_InvalidOperation;
}

extern ovrResult vrapi_GetHandMesh(ovrMobile* ovr, const ovrHandedness handedness, ovrHandMeshHeader* header) {
    (void)ovr; (void)handedness; (void)header;
    return ovrError_Unavailable;
}

extern ovrResult vrapi_GetHandPose(
    ovrMobile* ovr,
    const ovrDeviceID deviceID,
    const double absTimeInSeconds,
    ovrHandPoseHeader* header) {
    (void)ovr; (void)deviceID; (void)absTimeInSeconds; (void)header;
    return ovrError_Unavailable;
}

extern ovrResult vrapi_GetHandSkeleton(
    ovrMobile* ovr,
    const ovrHandedness handedness,
    ovrHandSkeletonHeader* header) {
    (void)ovr; (void)handedness; (void)header;
    return ovrError_Unavailable;
}

extern ovrResult vrapi_GetBoundaryGeometry(
    ovrMobile* ovr,
    const uint32_t pointsCountInput,
    uint32_t* pointsCountOutput,
    ovrVector3f* points) {
    (void)ovr;
    if (!pointsCountOutput) return ovrError_InvalidParameter;
    *pointsCountOutput = 0;
    int ret = Pxr_GetBoundaryGeometry(true, pointsCountInput, pointsCountOutput, (PxrVector3f*)points);
    if (ret != 0) return ovrSuccess_BoundaryInvalid;
    return ovrSuccess;
}

extern ovrResult vrapi_GetBoundaryOrientedBoundingBox(ovrMobile* ovr, ovrPosef* pose, ovrVector3f* scale) {
    (void)ovr;
    if (pose) *pose = pose_identity();
    if (scale) {
        PxrVector3f dim;
        memset(&dim, 0, sizeof(dim));
        if (Pxr_GetBoundaryDimensions(true, &dim) == 0 && (dim.x > 0.0f || dim.z > 0.0f)) {
            scale->x = dim.x * 0.5f;
            scale->y = (dim.y > 0.0f) ? (dim.y * 0.5f) : 1.5f;
            scale->z = dim.z * 0.5f;
            return ovrSuccess;
        }
        scale->x = 1.5f;
        scale->y = 1.5f;
        scale->z = 1.5f;
    }
    return Pxr_GetBoundaryConfigured() ? ovrSuccess : ovrSuccess_BoundaryInvalid;
}

extern ovrResult vrapi_GetBoundaryTriggerState(
    ovrMobile* ovr,
    const ovrTrackedDeviceTypeId deviceId,
    ovrBoundaryTriggerResult* result) {
    (void)ovr;
    if (!result) return ovrError_InvalidParameter;
    memset(result, 0, sizeof(*result));

    PxrBoundaryTestNode node = PXR_BOUNDARY_TEST_NODE_HEAD;
    if (deviceId == VRAPI_TRACKED_DEVICE_HAND_LEFT) node = PXR_BOUNDARY_TEST_NODE_LEFT_HAND;
    else if (deviceId == VRAPI_TRACKED_DEVICE_HAND_RIGHT) node = PXR_BOUNDARY_TEST_NODE_RIGHT_HAND;

    PxrBoundaryTriggerInfo info;
    memset(&info, 0, sizeof(info));
    if (Pxr_TestNodeIsInBoundary(node, true, &info) == 0 && info.valid) {
        result->ClosestPoint.x = info.closestPoint.x;
        result->ClosestPoint.y = info.closestPoint.y;
        result->ClosestPoint.z = info.closestPoint.z;
        result->ClosestPointNormal.x = info.closestPointNormal.x;
        result->ClosestPointNormal.y = info.closestPointNormal.y;
        result->ClosestPointNormal.z = info.closestPointNormal.z;
        result->ClosestDistance = info.closestDistance;
        result->IsTriggering = info.isTriggering;
        return ovrSuccess;
    }
    return ovrSuccess_BoundaryInvalid;
}

extern ovrResult vrapi_GetBoundaryVisible(ovrMobile* ovr, bool* visible) {
    (void)ovr;
    if (!visible) return ovrError_InvalidParameter;
    *visible = Pxr_GetBoundaryVisible();
    return ovrSuccess;
}

extern ovrResult vrapi_RequestBoundaryVisible(ovrMobile* ovr, const bool visible) {
    (void)ovr;
    return (Pxr_SetBoundaryVisible(visible) == 0) ? ovrSuccess : ovrSuccess_BoundaryInvalid;
}

extern ovrResult vrapi_TestPointIsInBoundary(
    ovrMobile* ovr,
    const ovrVector3f point,
    bool* pointInsideBoundary,
    ovrBoundaryTriggerResult* result) {
    (void)ovr;
    if (!pointInsideBoundary) return ovrError_InvalidParameter;
    *pointInsideBoundary = true;

    PxrVector3f p = {point.x, point.y, point.z};
    PxrBoundaryTriggerInfo info;
    memset(&info, 0, sizeof(info));
    int ret = Pxr_TestPointIsInBoundary(&p, true, &info);
    if (result) {
        memset(result, 0, sizeof(*result));
        if (ret == 0 && info.valid) {
            result->ClosestPoint.x = info.closestPoint.x;
            result->ClosestPoint.y = info.closestPoint.y;
            result->ClosestPoint.z = info.closestPoint.z;
            result->ClosestPointNormal.x = info.closestPointNormal.x;
            result->ClosestPointNormal.y = info.closestPointNormal.y;
            result->ClosestPointNormal.z = info.closestPointNormal.z;
            result->ClosestDistance = info.closestDistance;
            result->IsTriggering = info.isTriggering;
        }
    }
    if (ret == 0 && info.valid) {
        *pointInsideBoundary = (info.closestDistance >= 0.0f);
        return ovrSuccess;
    }
    return ovrSuccess_BoundaryInvalid;
}

extern ovrHmdColorDesc vrapi_GetHmdColorDesc(ovrMobile* ovr) {
    (void)ovr;
    ovrHmdColorDesc desc;
    memset(&desc, 0, sizeof(desc));
    desc.ColorSpace = VRAPI_COLORSPACE_QUEST;
    return desc;
}

extern ovrResult vrapi_SetClientColorDesc(ovrMobile* ovr, const ovrHmdColorDesc* colorDesc) {
    (void)ovr;
    if (!colorDesc) return ovrError_InvalidParameter;
    PxrColorSpace cs = (colorDesc->ColorSpace == VRAPI_COLORSPACE_REC_709)
        ? PXR_COLOR_SPACE_SRGB
        : PXR_COLOR_SPACE_LINEAR;
    Pxr_SetColorSpace(cs);
    return ovrSuccess;
}

extern bool vrapi_GetPropertyInt(const ovrJava* java, const ovrProperty propType, int* intVal) {
    (void)java;
    if (!intVal) return false;
    switch (propType) {
        case VRAPI_FOVEATION_LEVEL:
            *intVal = atomic_load_explicit(&g_foveation_level, memory_order_relaxed);
            return true;
        case VRAPI_DYNAMIC_FOVEATION_ENABLED:
            *intVal = atomic_load_explicit(&g_dynamic_foveation, memory_order_relaxed);
            return true;
        case VRAPI_EAT_NATIVE_GAMEPAD_EVENTS:
            *intVal = atomic_load_explicit(&g_eat_gamepad_events, memory_order_relaxed);
            return true;
        case VRAPI_ACTIVE_INPUT_DEVICE_ID: {
            uint32_t mainHand = PXR_CONTROLLER_RIGHT;
            if (Pxr_GetControllerMainInputHandle(&mainHand) == 0 && mainHand == PXR_CONTROLLER_LEFT) {
                *intVal = (int)OVR_DEVICE_ID_LEFT_HAND;
            } else {
                *intVal = (int)OVR_DEVICE_ID_RIGHT_HAND;
            }
            return true;
        }
        case VRAPI_DEVICE_EMULATION_MODE:
            *intVal = 0;
            return true;
        default:
            *intVal = 0;
            return false;
    }
}

extern void vrapi_SetPropertyInt(const ovrJava* java, const ovrProperty propType, const int intVal) {
    (void)java;
    switch (propType) {
        case VRAPI_FOVEATION_LEVEL: {
            atomic_store_explicit(&g_foveation_level, intVal, memory_order_relaxed);
            PxrFoveationLevel lvl = PXR_FOVEATION_LEVEL_NONE;
            if (intVal == 1) lvl = PXR_FOVEATION_LEVEL_LOW;
            else if (intVal == 2) lvl = PXR_FOVEATION_LEVEL_MID;
            else if (intVal == 3) lvl = PXR_FOVEATION_LEVEL_HIGH;
            else if (intVal >= 4) lvl = PXR_FOVEATION_LEVEL_TOP_HIGH;
            Pxr_SetFoveationLevel(lvl);
            break;
        }
        case VRAPI_DYNAMIC_FOVEATION_ENABLED:
            atomic_store_explicit(&g_dynamic_foveation, intVal, memory_order_relaxed);
            break;
        case VRAPI_EAT_NATIVE_GAMEPAD_EVENTS:
            atomic_store_explicit(&g_eat_gamepad_events, intVal, memory_order_relaxed);
            break;
        default:
            break;
    }
}

extern void vrapi_SetPropertyFloat(const ovrJava* java, const ovrProperty propType, const float floatVal) {
    (void)java; (void)propType; (void)floatVal;
}

static int query_supported_refresh_rates(float* values, int maxCount) {
    uint32_t count = 0;
    float* rates = NULL;
    if (Pxr_GetDisplayRefreshRatesAvailable(&count, &rates) == 0 && count > 0 && rates != NULL) {
        int total = (int)count;
        if (values) {
            int copy_n = (maxCount < total) ? maxCount : total;
            for (int i = 0; i < copy_n; ++i) {
                values[i] = rates[i];
            }
            return copy_n;
        }
        return total;
    }
    const float fallback[2] = {72.0f, 90.0f};
    if (values) {
        int copy_n = (maxCount < 2) ? maxCount : 2;
        for (int i = 0; i < copy_n; ++i) {
            values[i] = fallback[i];
        }
        return copy_n;
    }
    return 2;
}

extern int vrapi_GetSystemPropertyInt(const ovrJava* java, const ovrSystemProperty propType) {
    (void)java;
    switch (propType) {
        case VRAPI_SYS_PROP_DEVICE_TYPE:
            return VRAPI_DEVICE_TYPE_OCULUSQUEST2;
        case VRAPI_SYS_PROP_MAX_FULLSPEED_FRAMEBUFFER_SAMPLES:
            return 4;
        case VRAPI_SYS_PROP_DISPLAY_PIXELS_WIDE:
            return 3664;
        case VRAPI_SYS_PROP_DISPLAY_PIXELS_HIGH:
            return 1920;
        case VRAPI_SYS_PROP_DISPLAY_REFRESH_RATE: {
            float refreshRate = 72.0f;
            Pxr_GetDisplayRefreshRate(&refreshRate);
            return (refreshRate > 0.0f) ? (int)refreshRate : 72;
        }
        case VRAPI_SYS_PROP_SUGGESTED_EYE_TEXTURE_WIDTH: {
            uint32_t maxW = 0, maxH = 0, recW = 1832, recH = 1920;
            Pxr_GetConfigViewsInfos(&maxW, &maxH, &recW, &recH);
            return (recW > 0) ? (int)recW : 1832;
        }
        case VRAPI_SYS_PROP_SUGGESTED_EYE_TEXTURE_HEIGHT: {
            uint32_t maxW = 0, maxH = 0, recW = 1832, recH = 1920;
            Pxr_GetConfigViewsInfos(&maxW, &maxH, &recW, &recH);
            return (recH > 0) ? (int)recH : 1920;
        }
        case VRAPI_SYS_PROP_SUGGESTED_EYE_FOV_DEGREES_X:
        case VRAPI_SYS_PROP_SUGGESTED_EYE_FOV_DEGREES_Y:
            return 95;
        case VRAPI_SYS_PROP_DOMINANT_HAND:
            return VRAPI_HAND_RIGHT;
        case VRAPI_SYS_PROP_HAS_ORIENTATION_TRACKING:
        case VRAPI_SYS_PROP_HAS_POSITION_TRACKING:
            return 1;
        case VRAPI_SYS_PROP_NUM_SUPPORTED_DISPLAY_REFRESH_RATES:
            return query_supported_refresh_rates(NULL, 0);
        case VRAPI_SYS_PROP_NUM_SUPPORTED_SWAPCHAIN_FORMATS:
            return 4;
        case VRAPI_SYS_PROP_FOVEATION_AVAILABLE:
            return Pxr_GetFeatureSupported(PXR_FEATURE_FOVEATION) ? 1 : 0;
        default:
            return 0;
    }
}

extern float vrapi_GetSystemPropertyFloat(const ovrJava* java, const ovrSystemProperty propType) {
    switch (propType) {
        case VRAPI_SYS_PROP_DISPLAY_REFRESH_RATE: {
            float refreshRate = 72.0f;
            Pxr_GetDisplayRefreshRate(&refreshRate);
            return (refreshRate > 0.0f) ? refreshRate : 72.0f;
        }
        case VRAPI_SYS_PROP_SUGGESTED_EYE_FOV_DEGREES_X:
        case VRAPI_SYS_PROP_SUGGESTED_EYE_FOV_DEGREES_Y:
            return 95.0f;
        default:
            return (float)vrapi_GetSystemPropertyInt(java, propType);
    }
}

extern int vrapi_GetSystemPropertyFloatArray(
    const ovrJava* java,
    const ovrSystemProperty propType,
    float* values,
    int numArrayValues) {
    (void)java;
    if (numArrayValues < 0) return 0;
    if (propType == VRAPI_SYS_PROP_SUPPORTED_DISPLAY_REFRESH_RATES) {
        return query_supported_refresh_rates(values, numArrayValues);
    }
    return 0;
}

extern int vrapi_GetSystemPropertyInt64Array(
    const ovrJava* java,
    const ovrSystemProperty propType,
    int64_t* values,
    int numArrayValues) {
    (void)java;
    if (numArrayValues < 0) return 0;
    if (propType == VRAPI_SYS_PROP_SUPPORTED_SWAPCHAIN_FORMATS) {
        const int64_t glFmts[4] = {0x8058, 0x8C43, 0x881A, 0x88F0};
        const int64_t vkFmts[4] = {37, 43, 44, 50};
        const bool is_vk = atomic_load_explicit(&g_is_vulkan, memory_order_acquire);
        const int64_t* src = is_vk ? vkFmts : glFmts;
        if (!values) return 4;
        int n = (numArrayValues < 4) ? numArrayValues : 4;
        for (int i = 0; i < n; ++i) values[i] = src[i];
        return n;
    }
    return 0;
}

extern const char* vrapi_GetSystemPropertyString(const ovrJava* java, const ovrSystemProperty propType) {
    (void)java;
    (void)propType;
    return "";
}

extern int vrapi_GetSystemStatusInt(const ovrJava* java, const ovrSystemStatus statusType) {
    (void)java;
    switch (statusType) {
        case VRAPI_SYS_STATUS_MOUNTED:
            return 1;
        case VRAPI_SYS_STATUS_THROTTLED:
            return 0;
        case VRAPI_SYS_STATUS_APP_FRAMES_PER_SECOND:
            return vrapi_GetSystemPropertyInt(java, VRAPI_SYS_PROP_DISPLAY_REFRESH_RATE);
        case VRAPI_SYS_STATUS_RECENTER_COUNT:
        case VRAPI_SYS_STATUS_USER_RECENTER_COUNT:
            return (int)atomic_load_explicit(&g_recenter_count, memory_order_relaxed);
        case VRAPI_SYS_STATUS_FRONT_BUFFER_SRGB:
            return 1;
        default:
            return 0;
    }
}

extern float vrapi_GetSystemStatusFloat(const ovrJava* java, const ovrSystemStatus statusType) {
    switch (statusType) {
        case VRAPI_SYS_STATUS_RENDER_LATENCY_MILLISECONDS:
        case VRAPI_SYS_STATUS_TIMEWARP_LATENCY_MILLISECONDS:
        case VRAPI_SYS_STATUS_SCANOUT_LATENCY_MILLISECONDS:
            return 11.1f;
        case VRAPI_SYS_STATUS_APP_FRAMES_PER_SECOND:
            return vrapi_GetSystemPropertyFloat(java, VRAPI_SYS_PROP_DISPLAY_REFRESH_RATE);
        default:
            return (float)vrapi_GetSystemStatusInt(java, statusType);
    }
}

extern ovrTrackingSpace vrapi_GetTrackingSpace(ovrMobile* ovr) {
    (void)ovr;
    return (ovrTrackingSpace)atomic_load_explicit(&g_tracking_space, memory_order_relaxed);
}

extern ovrResult vrapi_SetTrackingSpace(ovrMobile* ovr, ovrTrackingSpace whichSpace) {
    (void)ovr;
    PxrTrackingOrigin pico_mode = PXR_FLOOR_LEVEL;
    switch (whichSpace) {
        case VRAPI_TRACKING_SPACE_LOCAL:
        case VRAPI_TRACKING_SPACE_LOCAL_FIXED_YAW:
            pico_mode = PXR_EYE_LEVEL;
            break;
        case VRAPI_TRACKING_SPACE_LOCAL_FLOOR:
        case VRAPI_TRACKING_SPACE_LOCAL_TILTED:
            pico_mode = PXR_FLOOR_LEVEL;
            break;
        case VRAPI_TRACKING_SPACE_STAGE:
            pico_mode = PXR_STAGE_LEVEL;
            break;
        default:
            pico_mode = PXR_FLOOR_LEVEL;
            break;
    }
    int ret = Pxr_SetTrackingOrigin(pico_mode);
    if (ret == 0) {
        atomic_store_explicit(&g_tracking_space, (int)whichSpace, memory_order_relaxed);
        return ovrSuccess;
    }
    return ovrError_InvalidParameter;
}

extern ovrPosef vrapi_LocateTrackingSpace(ovrMobile* ovr, ovrTrackingSpace target) {
    (void)ovr;
    (void)target;
    return pose_identity();
}

extern const char* vrapi_GetVersionString(void) {
    return kVrApiVersionString;
}

extern ovrResult vrapi_PollEvent(ovrEventHeader* event) {
    if (!event) return ovrError_InvalidParameter;

    ovrEventType queued = VRAPI_EVENT_NONE;
    if (dequeue_event(&queued)) {
        event->EventType = queued;
        return ovrSuccess;
    }

    pthread_mutex_lock(&g_poll_mutex);
    for (int iter = 0; iter < 8; ++iter) {
        int count = 0;
        PxrEventDataBuffer* pxrEvents = NULL;
        if (!Pxr_PollEvent(1, &count, &pxrEvents) || count <= 0 || pxrEvents == NULL) {
            break;
        }
        if (pxrEvents->type == PXR_TYPE_EVENT_FRUSTUM_STATE_CHANGED) {
            invalidate_projection_cache();
            continue;
        }
        if (pxrEvents->type == PXR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            const PxrEventDataSessionStateChanged* sc = (const PxrEventDataSessionStateChanged*)pxrEvents;
            if (sc->state == PXR_SESSION_STATE_FOCUSED) {
                pthread_mutex_unlock(&g_poll_mutex);
                event->EventType = VRAPI_EVENT_FOCUS_GAINED;
                return ovrSuccess;
            } else if (sc->state == PXR_SESSION_STATE_VISIBLE) {
                pthread_mutex_unlock(&g_poll_mutex);
                event->EventType = VRAPI_EVENT_VISIBILITY_GAINED;
                return ovrSuccess;
            } else if (sc->state == PXR_SESSION_STATE_STOPPING) {
                pthread_mutex_unlock(&g_poll_mutex);
                event->EventType = VRAPI_EVENT_FOCUS_LOST;
                return ovrSuccess;
            } else if (sc->state == PXR_SESSION_STATE_SYNCHRONIZED ||
                       sc->state == PXR_SESSION_STATE_IDLE ||
                       sc->state == PXR_SESSION_STATE_LOSS_PENDING) {
                pthread_mutex_unlock(&g_poll_mutex);
                event->EventType = VRAPI_EVENT_VISIBILITY_LOST;
                return ovrSuccess;
            }
        } else if (pxrEvents->type == PXR_TYPE_EVENT_DATA_REFRESH_RATE_CHANGED) {
            const PxrEventDataRefreshRateChanged* rc = (const PxrEventDataRefreshRateChanged*)pxrEvents;
            ovrEventDisplayRefreshRateChange* out = (ovrEventDisplayRefreshRateChange*)event;
            float prevRate = atomic_load_explicit(&g_last_display_refresh_rate, memory_order_acquire);
            if (prevRate <= 0.0f || fabsf(prevRate - rc->refrashRate) < 0.01f) {
                prevRate = (fabsf(rc->refrashRate - 72.0f) > 0.5f) ? 72.0f : 90.0f;
            }
            atomic_store_explicit(&g_last_display_refresh_rate, rc->refrashRate, memory_order_release);
            pthread_mutex_unlock(&g_poll_mutex);
            out->EventHeader.EventType = VRAPI_EVENT_DISPLAY_REFRESH_RATE_CHANGE;
            out->fromDisplayRefreshRate = prevRate;
            out->toDisplayRefreshRate = rc->refrashRate;
            return ovrSuccess;
        }
    }
    pthread_mutex_unlock(&g_poll_mutex);

    event->EventType = VRAPI_EVENT_NONE;
    return ovrSuccess_EventUnavailable;
}

static int map_vrapi_clock_level(int32_t level) {
    if (level <= 0) return PXR_PERF_SETTINGS_LEVEL_POWER_SAVINGS;
    if (level == 1) return PXR_PERF_SETTINGS_LEVEL_SUSTAINED_LOW;
    if (level == 2) return PXR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH;
    return PXR_PERF_SETTINGS_LEVEL_BOOST;
}

extern ovrResult vrapi_SetClockLevels(ovrMobile* ovr, const int32_t cpuLevel, const int32_t gpuLevel) {
    (void)ovr;
    int a = Pxr_SetPerformanceLevels(PXR_PERF_SETTINGS_CPU, map_vrapi_clock_level(cpuLevel));
    int b = Pxr_SetPerformanceLevels(PXR_PERF_SETTINGS_GPU, map_vrapi_clock_level(gpuLevel));
    return (a == 0 && b == 0) ? ovrSuccess : ovrError_InvalidParameter;
}

extern ovrResult vrapi_SetDisplayRefreshRate(ovrMobile* ovr, const float refreshRate) {
    (void)ovr;
    float current = 0.0f;
    if (Pxr_GetDisplayRefreshRate(&current) == 0 && current > 0.0f) {
        atomic_store_explicit(&g_last_display_refresh_rate, current, memory_order_release);
    }
    int ret = Pxr_SetDisplayRefreshRate(refreshRate);
    return (ret == 0) ? ovrSuccess : ovrError_InvalidParameter;
}

extern ovrResult vrapi_SetExtraLatencyMode(ovrMobile* ovr, const ovrExtraLatencyMode mode) {
    (void)ovr;
    Pxr_SetExtraLatencyMode((int)mode);
    return ovrSuccess;
}

extern ovrResult vrapi_SetPerfThread(ovrMobile* ovr, const ovrPerfThreadType type, const uint32_t threadId) {
    (void)ovr;
    (void)type;
    if (threadId > 0) {
        setpriority(PRIO_PROCESS, (id_t)threadId, -8);
    }
    return ovrSuccess;
}

extern bool vrapi_ShowSystemUI(const ovrJava* java, const ovrSystemUIType type) {
    (void)java;
    (void)type;
    return false;
}
