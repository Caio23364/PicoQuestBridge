#pragma once

#include "config.hpp"
#include "openxr_defs.hpp"

#include <cstdint>
#include <string>

namespace pqb {

// ============================================================================
// Function Pointer Typedefs
// ============================================================================

using PFN_xrGetInstanceProcAddr = XrResult (*)(XrInstance, const char*, PFN_xrVoidFunction*);
using PFN_xrLocateSpace = XrResult (*)(XrSpace, XrSpace, XrTime, XrSpaceLocation*);

// ============================================================================
// Additional Spatial Entity / Scene / Discovery / Persistence Extension Types
// (Complementing openxr_defs.hpp with exact Khronos xr.xml definitions)
// ============================================================================

// XR_FB_spatial_entity_user (ext 242)
using XrSpaceUserFB = uint64_t;
using XrSpaceUserIdFB = uint64_t;

constexpr XrStructureType XR_TYPE_SPACE_USER_CREATE_INFO_FB = 1000241001;

struct XrSpaceUserCreateInfoFB {
    XrStructureType type;
    const void* next;
    XrSpaceUserIdFB userId;
};

// XR_FB_spatial_entity_sharing (ext 170)
constexpr XrStructureType XR_TYPE_SPACE_SHARE_INFO_FB = 1000169001;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SPACE_SHARE_COMPLETE_FB = 1000169002;

struct XrSpaceShareInfoFB {
    XrStructureType type;
    const void* next;
    uint32_t spaceCount;
    XrSpace* spaces;
    uint32_t userCount;
    XrSpaceUserFB* users;
};

struct XrEventDataSpaceShareCompleteFB {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
    XrResult result;
};

// XR_FB_scene 3D bounding box structs
struct XrExtent3DfFB {
    float width;
    float height;
    float depth;
};

struct XrRect3DfFB {
    XrVector3f offset;
    XrExtent3DfFB extent;
};

// XR_META_spatial_entity_discovery (ext 248)
constexpr XrStructureType XR_TYPE_SYSTEM_SPATIAL_ENTITY_DISCOVERY_PROPERTIES_META = 1000247000;
constexpr XrStructureType XR_TYPE_SPACE_DISCOVERY_INFO_META = 1000247001;
constexpr XrStructureType XR_TYPE_SPACE_FILTER_UUID_META = 1000247003;
constexpr XrStructureType XR_TYPE_SPACE_FILTER_COMPONENT_META = 1000247004;
constexpr XrStructureType XR_TYPE_SPACE_DISCOVERY_RESULTS_META = 1000247006;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SPACE_DISCOVERY_RESULTS_AVAILABLE_META = 1000247007;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SPACE_DISCOVERY_COMPLETE_META = 1000247008;

struct XrSystemSpatialEntityDiscoveryPropertiesMETA {
    XrStructureType type;
    void* next;
    XrBool32 supportsSpatialEntityDiscovery;
};

struct XrSpaceFilterBaseHeaderMETA {
    XrStructureType type;
    const void* next;
};

struct XrSpaceFilterUuidMETA {
    XrStructureType type;
    const void* next;
    uint32_t uuidCount;
    const XrUuidEXT* uuids;
};

struct XrSpaceFilterComponentMETA {
    XrStructureType type;
    const void* next;
    XrSpaceComponentTypeFB componentType;
};

struct XrSpaceDiscoveryInfoMETA {
    XrStructureType type;
    const void* next;
    uint32_t filterCount;
    const XrSpaceFilterBaseHeaderMETA* const* filters;
};

struct XrSpaceDiscoveryResultMETA {
    XrSpace space;
    XrUuidEXT uuid;
};

struct XrSpaceDiscoveryResultsMETA {
    XrStructureType type;
    void* next;
    uint32_t resultCapacityInput;
    uint32_t resultCountOutput;
    XrSpaceDiscoveryResultMETA* results;
};

struct XrEventDataSpaceDiscoveryResultsAvailableMETA {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
};

struct XrEventDataSpaceDiscoveryCompleteMETA {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
    XrResult result;
};

// XR_META_spatial_entity_persistence (ext 260)
constexpr XrStructureType XR_TYPE_SYSTEM_SPACE_PERSISTENCE_PROPERTIES_META = 1000259000;
constexpr XrStructureType XR_TYPE_SPACES_SAVE_INFO_META = 1000259001;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SPACES_SAVE_RESULT_META = 1000259002;
constexpr XrStructureType XR_TYPE_SPACES_ERASE_INFO_META = 1000259003;
constexpr XrStructureType XR_TYPE_EVENT_DATA_SPACES_ERASE_RESULT_META = 1000259004;

struct XrSystemSpacePersistencePropertiesMETA {
    XrStructureType type;
    void* next;
    XrBool32 supportsSpacePersistence;
};

struct XrSpacesSaveInfoMETA {
    XrStructureType type;
    const void* next;
    uint32_t spaceCount;
    XrSpace* spaces;
};

struct XrEventDataSpacesSaveResultMETA {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
    XrResult result;
};

struct XrSpacesEraseInfoMETA {
    XrStructureType type;
    const void* next;
    uint32_t spaceCount;
    XrSpace* spaces;
    uint32_t uuidCount;
    XrUuidEXT* uuids;
};

struct XrEventDataSpacesEraseResultMETA {
    XrStructureType type;
    const void* next;
    XrAsyncRequestIdFB requestId;
    XrResult result;
};

// ============================================================================
// Public Spatial Scene Subsystem API
// ============================================================================

struct SpatialSceneNativeCaps {
    bool spatial_entity = false;
    bool query = false;
    bool storage = false;
    bool storage_batch = false;
    bool container = false;
    bool user = false;
    bool sharing = false;
    bool scene = false;
    bool scene_capture = false;
    bool mesh = false;
    bool discovery = false;
    bool persistence = false;
};

void xr_spatial_scene_apply_config(const PackageConfig& cfg);
void xr_spatial_scene_set_package_name(const std::string& package_name);
void xr_spatial_scene_set_storage_root(const std::string& root_dir);
void xr_spatial_scene_set_stage_space(XrSpace stage_space);

void xr_spatial_scene_on_instance_created(XrInstance instance,
                                          PFN_xrGetInstanceProcAddr gipa,
                                          const SpatialSceneNativeCaps& native_caps = {});
void xr_spatial_scene_on_session_created(XrSession session, float bounds_w, float bounds_d);
void xr_spatial_scene_on_session_destroyed(XrSession session);
void xr_spatial_scene_on_instance_destroyed();
void xr_spatial_scene_fill_system_properties(void* system_properties_next);

bool xr_spatial_scene_is_synthetic_space(XrSpace space);
bool xr_spatial_scene_locate_space(XrSpace space,
                                   XrSpace base_space,
                                   XrTime time,
                                   PFN_xrLocateSpace orig_locate,
                                   XrSpace stage_space,
                                   XrSpaceLocation* out_location);
bool xr_spatial_scene_destroy_space(XrSpace space);

void* xr_spatial_scene_get_proc_addr(const char* name, void* orig_fn);

}  // namespace pqb
