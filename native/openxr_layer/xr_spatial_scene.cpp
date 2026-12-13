#include "xr_spatial_scene.hpp"

#include "logger.hpp"
#include "xr_event_queue.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace pqb {

namespace {

constexpr const char* TAG = "XrSpatialScene";

constexpr uint64_t kSyntheticSpaceBase = 0x5350410000000001ULL;
constexpr uint64_t kSyntheticSpaceLimit = 0x5350420000000000ULL;
constexpr uint64_t kSyntheticUserBase = 0x5350550000000001ULL;
constexpr uint64_t kSyntheticUserLimit = 0x5350560000000000ULL;

constexpr float kDefaultRoomWidth = 3.0f;
constexpr float kDefaultRoomDepth = 3.0f;
constexpr float kDefaultRoomHeight = 2.6f;
constexpr float kSqrtHalf = 0.7071067811865475f;

constexpr size_t kMaxCachedAsyncResults = 64;

// ============================================================================
// Internal Data Structures
// ============================================================================

struct SpatialEntity {
    XrSpace space = XR_NULL_HANDLE;
    XrSession session = XR_NULL_HANDLE;
    XrUuidEXT uuid{};
    XrPosef pose_in_stage{{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};

    bool is_scene_entity = false;
    bool saved_local = false;
    bool saved_cloud = false;

    std::vector<XrSpaceComponentTypeFB> supported_components;
    std::unordered_map<XrSpaceComponentTypeFB, bool> component_enabled;

    std::string semantic_labels;

    bool has_bounded_2d = false;
    XrRect2Df bounds_2d{};
    std::vector<XrVector2f> boundary_2d;

    bool has_bounded_3d = false;
    XrRect3DfFB bounds_3d{};

    bool has_room_layout = false;
    XrUuidEXT floor_uuid{};
    XrUuidEXT ceiling_uuid{};
    std::vector<XrUuidEXT> wall_uuids;

    bool has_container = false;
    std::vector<XrUuidEXT> container_uuids;

    bool has_triangle_mesh = false;
    std::vector<XrVector3f> mesh_vertices;
    std::vector<uint32_t> mesh_indices;
};

struct SessionBounds {
    float width = kDefaultRoomWidth;
    float depth = kDefaultRoomDepth;
};

struct SpaceUserRecord {
    XrSpaceUserFB handle = XR_NULL_HANDLE;
    XrSession session = XR_NULL_HANDLE;
    XrSpaceUserIdFB user_id = 0;
};

// ============================================================================
// Global State
// ============================================================================

std::mutex g_mutex;
std::mutex g_persist_mutex;

std::atomic<uint64_t> g_next_space_handle{kSyntheticSpaceBase};
std::atomic<uint64_t> g_next_user_handle{kSyntheticUserBase};
std::atomic<uint64_t> g_uuid_nonce{1};
std::atomic<uint64_t> g_persist_tmp_seq{1};

bool g_enabled = true;
SpatialSceneNativeCaps g_native_caps{};
std::string g_package_name;
std::string g_storage_root;

XrInstance g_instance = XR_NULL_HANDLE;
PFN_xrGetInstanceProcAddr g_gipa = nullptr;
PFN_xrLocateSpace g_orig_locate_space = nullptr;
XrSpace g_stage_space = XR_NULL_HANDLE;

struct CachedQueryEntry {
    XrSession session = XR_NULL_HANDLE;
    std::vector<XrSpaceQueryResultFB> results;
};

struct CachedDiscoveryEntry {
    XrSession session = XR_NULL_HANDLE;
    std::vector<XrSpaceDiscoveryResultMETA> results;
};

std::unordered_map<XrSpace, SpatialEntity> g_entities;
std::unordered_map<XrSession, std::unordered_map<std::string, XrSpace>> g_uuid_to_space_by_session;
std::unordered_map<XrSpaceUserFB, SpaceUserRecord> g_space_users;
std::unordered_map<XrSession, SessionBounds> g_session_bounds;

std::unordered_map<XrAsyncRequestIdFB, CachedQueryEntry> g_query_results;
std::vector<XrAsyncRequestIdFB> g_query_order;

std::unordered_map<XrAsyncRequestIdFB, CachedDiscoveryEntry> g_discovery_results;
std::vector<XrAsyncRequestIdFB> g_discovery_order;

// ============================================================================
// Math & Pose Helpers
// ============================================================================

XrQuaternionf quat_normalize(XrQuaternionf q) {
    const float len_sq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!std::isfinite(len_sq) || len_sq < 1e-12f) {
        return {0.0f, 0.0f, 0.0f, 1.0f};
    }
    const float inv_len = 1.0f / std::sqrt(len_sq);
    return {q.x * inv_len, q.y * inv_len, q.z * inv_len, q.w * inv_len};
}

XrQuaternionf quat_conjugate(XrQuaternionf q) {
    return {-q.x, -q.y, -q.z, q.w};
}

XrQuaternionf quat_mul(XrQuaternionf a, XrQuaternionf b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
}

XrVector3f quat_rotate(XrQuaternionf q, XrVector3f v) {
    const float tx = 2.0f * (q.y * v.z - q.z * v.y);
    const float ty = 2.0f * (q.z * v.x - q.x * v.z);
    const float tz = 2.0f * (q.x * v.y - q.y * v.x);
    return {
        v.x + q.w * tx + (q.y * tz - q.z * ty),
        v.y + q.w * ty + (q.z * tx - q.x * tz),
        v.z + q.w * tz + (q.x * ty - q.y * tx),
    };
}

XrPosef pose_invert(XrPosef p) {
    const XrQuaternionf q_inv = quat_conjugate(quat_normalize(p.orientation));
    const XrVector3f neg_t{-p.position.x, -p.position.y, -p.position.z};
    return {q_inv, quat_rotate(q_inv, neg_t)};
}

XrPosef pose_compose(XrPosef a, XrPosef b) {
    const XrQuaternionf qa = quat_normalize(a.orientation);
    const XrQuaternionf qb = quat_normalize(b.orientation);
    const XrVector3f rotated_b = quat_rotate(qa, b.position);
    return {
        quat_normalize(quat_mul(qa, qb)),
        {a.position.x + rotated_b.x, a.position.y + rotated_b.y, a.position.z + rotated_b.z},
    };
}

// ============================================================================
// UUID Helpers
// ============================================================================

bool uuid_equal(const XrUuidEXT& a, const XrUuidEXT& b) {
    return std::memcmp(a.data, b.data, XR_UUID_SIZE_EXT) == 0;
}

uint64_t fnv1a_64(const char* str, uint64_t seed) {
    uint64_t hash = seed;
    if (str == nullptr) {
        return hash;
    }
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(str); *p != 0; ++p) {
        hash ^= static_cast<uint64_t>(*p);
        hash *= 1099511628211ULL;
    }
    return hash;
}

XrUuidEXT make_deterministic_uuid(const char* key) {
    const uint64_t hi = fnv1a_64(key, 14695981039346656037ULL);
    const uint64_t lo = fnv1a_64(key, 0x9e3779b97f4a7c15ULL);
    XrUuidEXT u{};
    for (int i = 0; i < 8; ++i) {
        u.data[i] = static_cast<uint8_t>((hi >> (56 - i * 8)) & 0xFFU);
        u.data[8 + i] = static_cast<uint8_t>((lo >> (56 - i * 8)) & 0xFFU);
    }
    // RFC 4122 version 4 & variant 1
    u.data[6] = static_cast<uint8_t>((u.data[6] & 0x0FU) | 0x40U);
    u.data[8] = static_cast<uint8_t>((u.data[8] & 0x3FU) | 0x80U);
    return u;
}

XrUuidEXT make_random_uuid() {
    std::random_device rd;
    const uint64_t nonce = g_uuid_nonce.fetch_add(1, std::memory_order_relaxed);
    const uint64_t seed_a = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd()) ^ (nonce * 0x9e3779b97f4a7c15ULL);
    std::mt19937_64 gen(seed_a);
    const uint64_t hi = gen();
    const uint64_t lo = gen();

    XrUuidEXT u{};
    for (int i = 0; i < 8; ++i) {
        u.data[i] = static_cast<uint8_t>((hi >> (56 - i * 8)) & 0xFFU);
        u.data[8 + i] = static_cast<uint8_t>((lo >> (56 - i * 8)) & 0xFFU);
    }
    u.data[6] = static_cast<uint8_t>((u.data[6] & 0x0FU) | 0x40U);
    u.data[8] = static_cast<uint8_t>((u.data[8] & 0x3FU) | 0x80U);
    return u;
}

std::string uuid_to_string(const XrUuidEXT& u) {
    char buf[37];
    std::snprintf(
        buf, sizeof(buf),
        "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        u.data[0], u.data[1], u.data[2], u.data[3],
        u.data[4], u.data[5],
        u.data[6], u.data[7],
        u.data[8], u.data[9],
        u.data[10], u.data[11], u.data[12], u.data[13], u.data[14], u.data[15]);
    return std::string(buf);
}

int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool string_to_uuid(const std::string& s, XrUuidEXT& out) {
    uint8_t bytes[XR_UUID_SIZE_EXT]{};
    size_t byte_idx = 0;
    int high = -1;
    for (char c : s) {
        if (c == '-') {
            continue;
        }
        const int nib = hex_nibble(c);
        if (nib < 0) {
            return false;
        }
        if (high < 0) {
            high = nib;
        } else {
            if (byte_idx >= XR_UUID_SIZE_EXT) {
                return false;
            }
            bytes[byte_idx++] = static_cast<uint8_t>((high << 4) | nib);
            high = -1;
        }
    }
    if (byte_idx != XR_UUID_SIZE_EXT || high >= 0) {
        return false;
    }
    std::memcpy(out.data, bytes, XR_UUID_SIZE_EXT);
    return true;
}

// ============================================================================
// Entity Registration & Component Helpers
// ============================================================================

XrSpace alloc_space_handle() {
    return g_next_space_handle.fetch_add(1, std::memory_order_relaxed);
}

XrSpaceUserFB alloc_user_handle() {
    return g_next_user_handle.fetch_add(1, std::memory_order_relaxed);
}

void add_component(SpatialEntity& entity, XrSpaceComponentTypeFB comp, bool enabled = true) {
    if (std::find(entity.supported_components.begin(), entity.supported_components.end(), comp) ==
        entity.supported_components.end()) {
        entity.supported_components.push_back(comp);
    }
    entity.component_enabled[comp] = enabled;
}

bool entity_has_enabled_component(const SpatialEntity& entity, XrSpaceComponentTypeFB comp) {
    const auto it = entity.component_enabled.find(comp);
    return it != entity.component_enabled.end() && it->second;
}

bool entity_supports_component(const SpatialEntity& entity, XrSpaceComponentTypeFB comp) {
    return std::find(entity.supported_components.begin(), entity.supported_components.end(), comp) !=
           entity.supported_components.end();
}

XrSpace register_entity_locked(SpatialEntity entity) {
    if (entity.space == XR_NULL_HANDLE) {
        entity.space = alloc_space_handle();
    }
    const XrSpace handle = entity.space;
    const XrSession sess = entity.session;
    const std::string uuid_str = uuid_to_string(entity.uuid);
    g_uuid_to_space_by_session[sess][uuid_str] = handle;
    g_entities[handle] = std::move(entity);
    return handle;
}

// ============================================================================
// Atomic JSON Persistence (<storage_root>/spatial_anchors.json)
// ============================================================================

struct AnchorSnapshot {
    XrUuidEXT uuid{};
    XrPosef pose_in_stage{};
};

struct PersistSnapshot {
    std::string dir;
    std::vector<AnchorSnapshot> anchors;
};

std::string resolve_storage_dir_locked() {
    if (!g_storage_root.empty()) {
        return g_storage_root;
    }
    if (!g_package_name.empty()) {
        return "/data/user/0/" + g_package_name + "/files/pqb_platform";
    }
    return "";
}

PersistSnapshot capture_persist_snapshot_locked() {
    PersistSnapshot snap;
    snap.dir = resolve_storage_dir_locked();
    if (snap.dir.empty()) {
        return snap;
    }
    for (const auto& [space_handle, entity] : g_entities) {
        (void)space_handle;
        if (!entity.saved_local || entity.is_scene_entity) {
            continue;
        }
        snap.anchors.push_back({entity.uuid, entity.pose_in_stage});
    }
    return snap;
}

void write_persist_snapshot_unlocked(const PersistSnapshot& snap) {
    if (snap.dir.empty()) {
        return;
    }

    std::lock_guard<std::mutex> persist_lock(g_persist_mutex);
    std::error_code ec;
    std::filesystem::create_directories(snap.dir, ec);
    if (ec) {
        PQB_ERROR(TAG, "Failed to create storage directory %s: %s",
                  snap.dir.c_str(), ec.message().c_str());
        return;
    }

    const uint64_t seq = g_persist_tmp_seq.fetch_add(1, std::memory_order_relaxed);
    const std::filesystem::path final_path =
        std::filesystem::path(snap.dir) / "spatial_anchors.json";
    const std::filesystem::path tmp_path =
        std::filesystem::path(snap.dir) / ("spatial_anchors.json.tmp." + std::to_string(seq));

    std::ostringstream oss;
    oss << std::setprecision(9);
    oss << "{\n  \"version\": 1,\n  \"anchors\": [\n";

    bool first = true;
    for (const auto& anchor : snap.anchors) {
        if (!first) {
            oss << ",\n";
        }
        first = false;
        oss << "    {"
            << "\"uuid\":\"" << uuid_to_string(anchor.uuid) << "\","
            << "\"px\":" << anchor.pose_in_stage.position.x << ","
            << "\"py\":" << anchor.pose_in_stage.position.y << ","
            << "\"pz\":" << anchor.pose_in_stage.position.z << ","
            << "\"qx\":" << anchor.pose_in_stage.orientation.x << ","
            << "\"qy\":" << anchor.pose_in_stage.orientation.y << ","
            << "\"qz\":" << anchor.pose_in_stage.orientation.z << ","
            << "\"qw\":" << anchor.pose_in_stage.orientation.w
            << "}";
    }
    oss << "\n  ]\n}\n";

    {
        std::ofstream ofs(tmp_path, std::ios::out | std::ios::trunc | std::ios::binary);
        if (!ofs.is_open()) {
            PQB_ERROR(TAG, "Failed to open %s for writing", tmp_path.string().c_str());
            return;
        }
        const std::string payload = oss.str();
        ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        ofs.flush();
        if (!ofs.good()) {
            PQB_ERROR(TAG, "Failed to write %s", tmp_path.string().c_str());
            std::filesystem::remove(tmp_path, ec);
            return;
        }
    }

    std::filesystem::rename(tmp_path, final_path, ec);
    if (ec) {
        std::filesystem::remove(tmp_path, ec);
        PQB_ERROR(TAG, "Failed to rename %s -> %s: %s",
                  tmp_path.string().c_str(), final_path.string().c_str(), ec.message().c_str());
    }
}

bool extract_json_string_field(const std::string& obj, const char* key, std::string& out_val) {
    const std::string pattern = std::string("\"") + key + "\"";
    const size_t key_pos = obj.find(pattern);
    if (key_pos == std::string::npos) {
        return false;
    }
    const size_t colon = obj.find(':', key_pos + pattern.size());
    if (colon == std::string::npos) {
        return false;
    }
    const size_t q1 = obj.find('"', colon + 1);
    if (q1 == std::string::npos) {
        return false;
    }
    const size_t q2 = obj.find('"', q1 + 1);
    if (q2 == std::string::npos) {
        return false;
    }
    out_val = obj.substr(q1 + 1, q2 - q1 - 1);
    return true;
}

bool extract_json_float_field(const std::string& obj, const char* key, float& out_val) {
    const std::string pattern = std::string("\"") + key + "\"";
    const size_t key_pos = obj.find(pattern);
    if (key_pos == std::string::npos) {
        return false;
    }
    const size_t colon = obj.find(':', key_pos + pattern.size());
    if (colon == std::string::npos) {
        return false;
    }
    const char* start = obj.c_str() + colon + 1;
    char* end = nullptr;
    const float val = std::strtof(start, &end);
    if (end == start || !std::isfinite(val)) {
        return false;
    }
    out_val = val;
    return true;
}

void load_saved_anchors_locked(XrSession session) {
    const std::string dir = resolve_storage_dir_locked();
    if (dir.empty()) {
        return;
    }

    const std::filesystem::path file_path = std::filesystem::path(dir) / "spatial_anchors.json";
    std::ifstream ifs(file_path, std::ios::in | std::ios::binary);
    if (!ifs.is_open()) {
        return;
    }

    std::ostringstream ss;
    ss << ifs.rdbuf();
    const std::string content = ss.str();

    const size_t anchors_pos = content.find("\"anchors\"");
    if (anchors_pos == std::string::npos) {
        return;
    }
    const size_t arr_start = content.find('[', anchors_pos);
    const size_t arr_end = content.rfind(']');
    if (arr_start == std::string::npos || arr_end == std::string::npos || arr_end <= arr_start) {
        return;
    }

    size_t loaded_count = 0;
    size_t pos = arr_start + 1;
    while (pos < arr_end) {
        const size_t obj_start = content.find('{', pos);
        if (obj_start == std::string::npos || obj_start >= arr_end) {
            break;
        }
        const size_t obj_end = content.find('}', obj_start);
        if (obj_end == std::string::npos || obj_end > arr_end) {
            break;
        }
        const std::string obj = content.substr(obj_start, obj_end - obj_start + 1);
        pos = obj_end + 1;

        std::string uuid_str;
        XrUuidEXT uuid{};
        if (!extract_json_string_field(obj, "uuid", uuid_str) || !string_to_uuid(uuid_str, uuid)) {
            continue;
        }

        // Skip if already loaded for this session
        const auto sess_map_it = g_uuid_to_space_by_session.find(session);
        if (sess_map_it != g_uuid_to_space_by_session.end() &&
            sess_map_it->second.find(uuid_to_string(uuid)) != sess_map_it->second.end()) {
            continue;
        }

        float px = 0.0f, py = 0.0f, pz = 0.0f;
        float qx = 0.0f, qy = 0.0f, qz = 0.0f, qw = 1.0f;
        extract_json_float_field(obj, "px", px);
        extract_json_float_field(obj, "py", py);
        extract_json_float_field(obj, "pz", pz);
        extract_json_float_field(obj, "qx", qx);
        extract_json_float_field(obj, "qy", qy);
        extract_json_float_field(obj, "qz", qz);
        extract_json_float_field(obj, "qw", qw);

        SpatialEntity anchor{};
        anchor.session = session;
        anchor.uuid = uuid;
        anchor.pose_in_stage = {quat_normalize({qx, qy, qz, qw}), {px, py, pz}};
        anchor.is_scene_entity = false;
        anchor.saved_local = true;
        add_component(anchor, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB, true);
        add_component(anchor, XR_SPACE_COMPONENT_TYPE_STORABLE_FB, true);
        add_component(anchor, XR_SPACE_COMPONENT_TYPE_SHARABLE_FB, true);

        register_entity_locked(std::move(anchor));
        ++loaded_count;
    }

    if (loaded_count > 0) {
        PQB_INFO(TAG, "Reloaded %zu persisted spatial anchor(s) from %s",
                 loaded_count, file_path.string().c_str());
    }
}

// ============================================================================
// Guardian-Calibrated Room Graph Synthesis
// ============================================================================

std::vector<XrVector2f> make_rect_boundary(float w, float h) {
    const float hw = w * 0.5f;
    const float hh = h * 0.5f;
    return {
        {-hw, -hh},
        {hw, -hh},
        {hw, hh},
        {-hw, hh},
    };
}

void remove_session_scene_entities_locked(XrSession session) {
    std::vector<XrSpace> to_remove;
    for (const auto& [space, entity] : g_entities) {
        if (entity.session == session && entity.is_scene_entity) {
            to_remove.push_back(space);
        }
    }
    for (XrSpace space : to_remove) {
        const auto it = g_entities.find(space);
        if (it != g_entities.end()) {
            const auto sess_it = g_uuid_to_space_by_session.find(it->second.session);
            if (sess_it != g_uuid_to_space_by_session.end()) {
                sess_it->second.erase(uuid_to_string(it->second.uuid));
            }
            g_entities.erase(it);
        }
    }
}

void synthesize_room_graph_locked(XrSession session, float bounds_w, float bounds_d) {
    const float w = (std::isfinite(bounds_w) && bounds_w > 0.0f) ? bounds_w : kDefaultRoomWidth;
    const float d = (std::isfinite(bounds_d) && bounds_d > 0.0f) ? bounds_d : kDefaultRoomDepth;
    const float h = kDefaultRoomHeight;
    const float hw = w * 0.5f;
    const float hd = d * 0.5f;
    const float hh = h * 0.5f;

    g_session_bounds[session] = {w, d};
    remove_session_scene_entities_locked(session);

    // 1. Floor (y = 0, local +Z normal pointing +Y upward)
    SpatialEntity floor_ent{};
    floor_ent.session = session;
    floor_ent.uuid = make_deterministic_uuid("pqb.scene.floor");
    floor_ent.pose_in_stage = {{-kSqrtHalf, 0.0f, 0.0f, kSqrtHalf}, {0.0f, 0.0f, 0.0f}};
    floor_ent.is_scene_entity = true;
    floor_ent.semantic_labels = "FLOOR";
    floor_ent.has_bounded_2d = true;
    floor_ent.bounds_2d = {{-hw, -hd}, {w, d}};
    floor_ent.boundary_2d = make_rect_boundary(w, d);
    add_component(floor_ent, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB, true);
    add_component(floor_ent, XR_SPACE_COMPONENT_TYPE_BOUNDED_2D_FB, true);
    add_component(floor_ent, XR_SPACE_COMPONENT_TYPE_SEMANTIC_LABELS_FB, true);
    const XrUuidEXT floor_uuid = floor_ent.uuid;
    register_entity_locked(std::move(floor_ent));

    // 2. Ceiling (y = 2.6m, local +Z normal pointing -Y downward)
    SpatialEntity ceiling_ent{};
    ceiling_ent.session = session;
    ceiling_ent.uuid = make_deterministic_uuid("pqb.scene.ceiling");
    ceiling_ent.pose_in_stage = {{kSqrtHalf, 0.0f, 0.0f, kSqrtHalf}, {0.0f, h, 0.0f}};
    ceiling_ent.is_scene_entity = true;
    ceiling_ent.semantic_labels = "CEILING";
    ceiling_ent.has_bounded_2d = true;
    ceiling_ent.bounds_2d = {{-hw, -hd}, {w, d}};
    ceiling_ent.boundary_2d = make_rect_boundary(w, d);
    add_component(ceiling_ent, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB, true);
    add_component(ceiling_ent, XR_SPACE_COMPONENT_TYPE_BOUNDED_2D_FB, true);
    add_component(ceiling_ent, XR_SPACE_COMPONENT_TYPE_SEMANTIC_LABELS_FB, true);
    const XrUuidEXT ceiling_uuid = ceiling_ent.uuid;
    register_entity_locked(std::move(ceiling_ent));

    // 3. 4x Walls (North, South, West, East) with inward-facing +Z normals
    struct WallSpec {
        const char* uuid_key;
        XrPosef pose;
        float wall_w;
    };
    const std::array<WallSpec, 4> wall_specs{{
        {"pqb.scene.wall.north", {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, hh, -hd}}, w},
        {"pqb.scene.wall.south", {{0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, hh, hd}}, w},
        {"pqb.scene.wall.west", {{0.0f, kSqrtHalf, 0.0f, kSqrtHalf}, {-hw, hh, 0.0f}}, d},
        {"pqb.scene.wall.east", {{0.0f, -kSqrtHalf, 0.0f, kSqrtHalf}, {hw, hh, 0.0f}}, d},
    }};

    std::vector<XrUuidEXT> wall_uuids;
    wall_uuids.reserve(4);
    for (const auto& ws : wall_specs) {
        SpatialEntity wall{};
        wall.session = session;
        wall.uuid = make_deterministic_uuid(ws.uuid_key);
        wall.pose_in_stage = ws.pose;
        wall.is_scene_entity = true;
        wall.semantic_labels = "WALL_FACE";
        wall.has_bounded_2d = true;
        wall.bounds_2d = {{-ws.wall_w * 0.5f, -hh}, {ws.wall_w, h}};
        wall.boundary_2d = make_rect_boundary(ws.wall_w, h);
        add_component(wall, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB, true);
        add_component(wall, XR_SPACE_COMPONENT_TYPE_BOUNDED_2D_FB, true);
        add_component(wall, XR_SPACE_COMPONENT_TYPE_SEMANTIC_LABELS_FB, true);
        wall_uuids.push_back(wall.uuid);
        register_entity_locked(std::move(wall));
    }

    // 4. Table (1.2m x 0.7m at y = 0.75m, z = -0.8m)
    constexpr float kTableW = 1.2f;
    constexpr float kTableD = 0.7f;
    constexpr float kTableH = 0.75f;
    SpatialEntity table_ent{};
    table_ent.session = session;
    table_ent.uuid = make_deterministic_uuid("pqb.scene.table");
    table_ent.pose_in_stage = {{-kSqrtHalf, 0.0f, 0.0f, kSqrtHalf}, {0.0f, kTableH, -0.8f}};
    table_ent.is_scene_entity = true;
    table_ent.semantic_labels = "TABLE";
    table_ent.has_bounded_2d = true;
    table_ent.bounds_2d = {{-kTableW * 0.5f, -kTableD * 0.5f}, {kTableW, kTableD}};
    table_ent.boundary_2d = make_rect_boundary(kTableW, kTableD);
    table_ent.has_bounded_3d = true;
    table_ent.bounds_3d = {{-kTableW * 0.5f, -kTableD * 0.5f, -kTableH}, {kTableW, kTableD, kTableH}};
    add_component(table_ent, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB, true);
    add_component(table_ent, XR_SPACE_COMPONENT_TYPE_BOUNDED_2D_FB, true);
    add_component(table_ent, XR_SPACE_COMPONENT_TYPE_BOUNDED_3D_FB, true);
    add_component(table_ent, XR_SPACE_COMPONENT_TYPE_SEMANTIC_LABELS_FB, true);
    const XrUuidEXT table_uuid = table_ent.uuid;
    register_entity_locked(std::move(table_ent));

    // 5. Global Mesh (closed room box: 8 vertices, 12 triangles = 36 indices)
    SpatialEntity mesh_ent{};
    mesh_ent.session = session;
    mesh_ent.uuid = make_deterministic_uuid("pqb.scene.global_mesh");
    mesh_ent.pose_in_stage = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
    mesh_ent.is_scene_entity = true;
    mesh_ent.semantic_labels = "GLOBAL_MESH";
    mesh_ent.has_triangle_mesh = true;
    mesh_ent.mesh_vertices = {
        {-hw, 0.0f, -hd},  // 0: bottom north-west
        { hw, 0.0f, -hd},  // 1: bottom north-east
        { hw, 0.0f,  hd},  // 2: bottom south-east
        {-hw, 0.0f,  hd},  // 3: bottom south-west
        {-hw,    h, -hd},  // 4: top north-west
        { hw,    h, -hd},  // 5: top north-east
        { hw,    h,  hd},  // 6: top south-east
        {-hw,    h,  hd},  // 7: top south-west
    };
    mesh_ent.mesh_indices = {
        // Floor (normal +Y)
        0, 3, 2, 0, 2, 1,
        // Ceiling (normal -Y)
        4, 5, 6, 4, 6, 7,
        // North wall z = -hd (normal +Z)
        0, 1, 5, 0, 5, 4,
        // South wall z = +hd (normal -Z)
        2, 3, 7, 2, 7, 6,
        // West wall x = -hw (normal +X)
        3, 0, 4, 3, 4, 7,
        // East wall x = +hw (normal -X)
        1, 2, 6, 1, 6, 5,
    };
    add_component(mesh_ent, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB, true);
    add_component(mesh_ent, XR_SPACE_COMPONENT_TYPE_SEMANTIC_LABELS_FB, true);
    add_component(mesh_ent, XR_SPACE_COMPONENT_TYPE_TRIANGLE_MESH_META, true);
    const XrUuidEXT mesh_uuid = mesh_ent.uuid;
    register_entity_locked(std::move(mesh_ent));

    // 6. Room Layout & Space Container root entity
    SpatialEntity room_ent{};
    room_ent.session = session;
    room_ent.uuid = make_deterministic_uuid("pqb.scene.room");
    room_ent.pose_in_stage = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
    room_ent.is_scene_entity = true;
    room_ent.has_room_layout = true;
    room_ent.floor_uuid = floor_uuid;
    room_ent.ceiling_uuid = ceiling_uuid;
    room_ent.wall_uuids = wall_uuids;
    room_ent.has_container = true;
    room_ent.container_uuids = {floor_uuid, ceiling_uuid};
    for (const auto& wu : wall_uuids) {
        room_ent.container_uuids.push_back(wu);
    }
    room_ent.container_uuids.push_back(table_uuid);
    room_ent.container_uuids.push_back(mesh_uuid);
    add_component(room_ent, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB, true);
    add_component(room_ent, XR_SPACE_COMPONENT_TYPE_ROOM_LAYOUT_FB, true);
    add_component(room_ent, XR_SPACE_COMPONENT_TYPE_SPACE_CONTAINER_FB, true);
    register_entity_locked(std::move(room_ent));

    PQB_INFO(TAG, "Synthesized room graph for session 0x%llx (%.2fm x %.2fm x %.2fm)",
             static_cast<unsigned long long>(session), w, d, h);
}

// ============================================================================
// Query / Discovery Filter Evaluation Helpers
// ============================================================================

bool matches_fb_filter_chain(const SpatialEntity& entity, const XrSpaceFilterInfoBaseHeaderFB* filter_head) {
    if (filter_head == nullptr) {
        return true;
    }
    const auto* cur = reinterpret_cast<const XrBaseInStructure*>(filter_head);
    while (cur != nullptr) {
        if (cur->type == XR_TYPE_SPACE_UUID_FILTER_INFO_FB) {
            const auto* f = reinterpret_cast<const XrSpaceUuidFilterInfoFB*>(cur);
            bool found = false;
            if (f->uuids != nullptr) {
                for (uint32_t i = 0; i < f->uuidCount; ++i) {
                    if (uuid_equal(entity.uuid, f->uuids[i])) {
                        found = true;
                        break;
                    }
                }
            }
            if (!found) {
                return false;
            }
        } else if (cur->type == XR_TYPE_SPACE_COMPONENT_FILTER_INFO_FB) {
            const auto* f = reinterpret_cast<const XrSpaceComponentFilterInfoFB*>(cur);
            if (!entity_has_enabled_component(entity, f->componentType)) {
                return false;
            }
        } else if (cur->type == XR_TYPE_SPACE_STORAGE_LOCATION_FILTER_INFO_FB) {
            const auto* f = reinterpret_cast<const XrSpaceStorageLocationFilterInfoFB*>(cur);
            if (f->location == XR_SPACE_STORAGE_LOCATION_LOCAL_FB) {
                if (!entity.saved_local && !entity.is_scene_entity) {
                    return false;
                }
            } else if (f->location == XR_SPACE_STORAGE_LOCATION_CLOUD_FB) {
                if (!entity.saved_cloud && !entity.saved_local) {
                    return false;
                }
            }
        }
        cur = cur->next;
    }
    return true;
}

bool matches_meta_discovery_filters(const SpatialEntity& entity,
                                    uint32_t filter_count,
                                    const XrSpaceFilterBaseHeaderMETA* const* filters) {
    if (filter_count == 0 || filters == nullptr) {
        return true;
    }
    for (uint32_t i = 0; i < filter_count; ++i) {
        const auto* base = filters[i];
        if (base == nullptr) {
            continue;
        }
        if (base->type == XR_TYPE_SPACE_FILTER_UUID_META) {
            const auto* f = reinterpret_cast<const XrSpaceFilterUuidMETA*>(base);
            bool found = false;
            if (f->uuids != nullptr) {
                for (uint32_t j = 0; j < f->uuidCount; ++j) {
                    if (uuid_equal(entity.uuid, f->uuids[j])) {
                        found = true;
                        break;
                    }
                }
            }
            if (!found) {
                return false;
            }
        } else if (base->type == XR_TYPE_SPACE_FILTER_COMPONENT_META) {
            const auto* f = reinterpret_cast<const XrSpaceFilterComponentMETA*>(base);
            if (!entity_has_enabled_component(entity, f->componentType)) {
                return false;
            }
        }
    }
    return true;
}

void store_query_results_locked(XrAsyncRequestIdFB req_id, XrSession session,
                                std::vector<XrSpaceQueryResultFB> results) {
    if (g_query_order.size() >= kMaxCachedAsyncResults) {
        const XrAsyncRequestIdFB oldest = g_query_order.front();
        g_query_order.erase(g_query_order.begin());
        g_query_results.erase(oldest);
    }
    g_query_order.push_back(req_id);
    g_query_results[req_id] = CachedQueryEntry{session, std::move(results)};
}

void store_discovery_results_locked(XrAsyncRequestIdFB req_id, XrSession session,
                                    std::vector<XrSpaceDiscoveryResultMETA> results) {
    if (g_discovery_order.size() >= kMaxCachedAsyncResults) {
        const XrAsyncRequestIdFB oldest = g_discovery_order.front();
        g_discovery_order.erase(g_discovery_order.begin());
        g_discovery_results.erase(oldest);
    }
    g_discovery_order.push_back(req_id);
    g_discovery_results[req_id] = CachedDiscoveryEntry{session, std::move(results)};
}

// ============================================================================
// OpenXR Extension Function Implementations
// ============================================================================

// --- XR_FB_spatial_entity ---

XrResult hooked_xrCreateSpatialAnchorFB(XrSession session,
                                        const XrSpatialAnchorCreateInfoFB* info,
                                        XrAsyncRequestIdFB* requestId) {
    if (session == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (info == nullptr || requestId == nullptr ||
        info->type != XR_TYPE_SPATIAL_ANCHOR_CREATE_INFO_FB) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    const XrAsyncRequestIdFB req_id = xr_next_async_request_id();
    *requestId = req_id;

    XrSpace new_space = XR_NULL_HANDLE;
    XrUuidEXT new_uuid = make_random_uuid();
    XrPosef pose_in_stage = {quat_normalize(info->poseInSpace.orientation), info->poseInSpace.position};

    bool parent_is_synthetic = false;
    XrSpace stage_space = XR_NULL_HANDLE;
    PFN_xrLocateSpace orig_locate = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const auto parent_it = g_entities.find(info->space);
        if (parent_it != g_entities.end()) {
            parent_is_synthetic = true;
            pose_in_stage = pose_compose(parent_it->second.pose_in_stage, pose_in_stage);
        } else {
            stage_space = g_stage_space;
            orig_locate = g_orig_locate_space;
        }
    }

    if (!parent_is_synthetic && stage_space != XR_NULL_HANDLE &&
        info->space != XR_NULL_HANDLE && info->space != stage_space && orig_locate != nullptr) {
        XrSpaceLocation parent_loc{};
        parent_loc.type = XR_TYPE_SPACE_LOCATION;
        parent_loc.next = nullptr;
        constexpr XrSpaceLocationFlags kValidPoseBits =
            XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
        if (orig_locate(info->space, stage_space, info->time, &parent_loc) == XR_SUCCESS &&
            (parent_loc.locationFlags & kValidPoseBits) == kValidPoseBits) {
            pose_in_stage = pose_compose(parent_loc.pose, pose_in_stage);
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_mutex);
        SpatialEntity anchor{};
        anchor.session = session;
        anchor.uuid = new_uuid;
        anchor.pose_in_stage = pose_in_stage;
        anchor.is_scene_entity = false;
        anchor.saved_local = false;
        add_component(anchor, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB, true);
        add_component(anchor, XR_SPACE_COMPONENT_TYPE_STORABLE_FB, true);
        add_component(anchor, XR_SPACE_COMPONENT_TYPE_SHARABLE_FB, true);

        new_space = register_entity_locked(std::move(anchor));
    }

    XrEventDataSpatialAnchorCreateCompleteFB ev{};
    ev.type = XR_TYPE_EVENT_DATA_SPATIAL_ANCHOR_CREATE_COMPLETE_FB;
    ev.next = nullptr;
    ev.requestId = req_id;
    ev.result = XR_SUCCESS;
    ev.space = new_space;
    ev.uuid = new_uuid;
    xr_event_queue_push(&ev, sizeof(ev));

    PQB_HOOK(TAG, "xrCreateSpatialAnchorFB -> space=0x%llx req=0x%llx",
             static_cast<unsigned long long>(new_space),
             static_cast<unsigned long long>(req_id));
    return XR_SUCCESS;
}

XrResult hooked_xrGetSpaceUuidFB(XrSpace space, XrUuidEXT* uuid) {
    if (uuid == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_entities.find(space);
    if (it == g_entities.end()) {
        return XR_ERROR_HANDLE_INVALID;
    }
    *uuid = it->second.uuid;
    return XR_SUCCESS;
}

XrResult hooked_xrEnumerateSpaceSupportedComponentsFB(XrSpace space,
                                                     uint32_t componentTypeCapacityInput,
                                                     uint32_t* componentTypeCountOutput,
                                                     XrSpaceComponentTypeFB* componentTypes) {
    if (componentTypeCountOutput == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_entities.find(space);
    if (it == g_entities.end()) {
        return XR_ERROR_HANDLE_INVALID;
    }
    const auto& comps = it->second.supported_components;
    const uint32_t count = static_cast<uint32_t>(comps.size());
    *componentTypeCountOutput = count;
    if (componentTypeCapacityInput == 0) {
        return XR_SUCCESS;
    }
    if (componentTypeCapacityInput < count) {
        return XR_ERROR_SIZE_INSUFFICIENT;
    }
    if (componentTypes == nullptr && count > 0) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if (count > 0) {
        std::memcpy(componentTypes, comps.data(), count * sizeof(XrSpaceComponentTypeFB));
    }
    return XR_SUCCESS;
}

XrResult hooked_xrSetSpaceComponentStatusFB(XrSpace space,
                                            const XrSpaceComponentStatusSetInfoFB* info,
                                            XrAsyncRequestIdFB* requestId) {
    if (info == nullptr || requestId == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    XrUuidEXT uuid{};
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const auto it = g_entities.find(space);
        if (it == g_entities.end()) {
            return XR_ERROR_HANDLE_INVALID;
        }
        if (!entity_supports_component(it->second, info->componentType)) {
            return XR_ERROR_SPACE_COMPONENT_NOT_SUPPORTED_FB;
        }
        it->second.component_enabled[info->componentType] = (info->enabled != XR_FALSE);
        uuid = it->second.uuid;
    }

    const XrAsyncRequestIdFB req_id = xr_next_async_request_id();
    *requestId = req_id;

    XrEventDataSpaceSetStatusCompleteFB ev{};
    ev.type = XR_TYPE_EVENT_DATA_SPACE_SET_STATUS_COMPLETE_FB;
    ev.next = nullptr;
    ev.requestId = req_id;
    ev.result = XR_SUCCESS;
    ev.space = space;
    ev.uuid = uuid;
    ev.componentType = info->componentType;
    ev.enabled = info->enabled;
    xr_event_queue_push(&ev, sizeof(ev));
    return XR_SUCCESS;
}

XrResult hooked_xrGetSpaceComponentStatusFB(XrSpace space,
                                            XrSpaceComponentTypeFB componentType,
                                            XrSpaceComponentStatusFB* status) {
    if (status == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_entities.find(space);
    if (it == g_entities.end()) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (!entity_supports_component(it->second, componentType)) {
        return XR_ERROR_SPACE_COMPONENT_NOT_SUPPORTED_FB;
    }
    status->type = XR_TYPE_SPACE_COMPONENT_STATUS_FB;
    status->enabled = entity_has_enabled_component(it->second, componentType) ? XR_TRUE : XR_FALSE;
    status->changePending = XR_FALSE;
    return XR_SUCCESS;
}

// --- XR_FB_spatial_entity_query ---

XrResult hooked_xrQuerySpacesFB(XrSession session,
                                const XrSpaceQueryInfoBaseHeaderFB* info,
                                XrAsyncRequestIdFB* requestId) {
    if (session == XR_NULL_HANDLE || info == nullptr || requestId == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    const XrAsyncRequestIdFB req_id = xr_next_async_request_id();
    *requestId = req_id;

    std::vector<XrSpaceQueryResultFB> matched;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        uint32_t max_count = 0;
        const XrSpaceFilterInfoBaseHeaderFB* include_filter = nullptr;
        const XrSpaceFilterInfoBaseHeaderFB* exclude_filter = nullptr;

        if (info->type == XR_TYPE_SPACE_QUERY_INFO_FB) {
            const auto* qi = reinterpret_cast<const XrSpaceQueryInfoFB*>(info);
            max_count = qi->maxResultCount;
            include_filter = qi->filter;
            exclude_filter = qi->excludeFilter;
        }

        for (const auto& [space, entity] : g_entities) {
            if (entity.session != session && entity.session != XR_NULL_HANDLE) {
                continue;
            }
            if (!matches_fb_filter_chain(entity, include_filter)) {
                continue;
            }
            if (exclude_filter != nullptr && matches_fb_filter_chain(entity, exclude_filter)) {
                continue;
            }
            matched.push_back({space, entity.uuid});
            if (max_count > 0 && matched.size() >= max_count) {
                break;
            }
        }
        store_query_results_locked(req_id, session, std::move(matched));
    }

    XrEventDataSpaceQueryResultsAvailableFB avail{};
    avail.type = XR_TYPE_EVENT_DATA_SPACE_QUERY_RESULTS_AVAILABLE_FB;
    avail.next = nullptr;
    avail.requestId = req_id;
    xr_event_queue_push(&avail, sizeof(avail));

    XrEventDataSpaceQueryCompleteFB done{};
    done.type = XR_TYPE_EVENT_DATA_SPACE_QUERY_COMPLETE_FB;
    done.next = nullptr;
    done.requestId = req_id;
    done.result = XR_SUCCESS;
    xr_event_queue_push(&done, sizeof(done));

    return XR_SUCCESS;
}

XrResult hooked_xrRetrieveSpaceQueryResultsFB(XrSession session,
                                              XrAsyncRequestIdFB requestId,
                                              XrSpaceQueryResultsFB* results) {
    (void)session;
    if (results == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_query_results.find(requestId);
    if (it == g_query_results.end()) {
        results->resultCountOutput = 0;
        return XR_SUCCESS;
    }

    const auto& vec = it->second.results;
    const uint32_t count = static_cast<uint32_t>(vec.size());
    results->resultCountOutput = count;
    if (results->resultCapacityInput == 0) {
        return XR_SUCCESS;
    }
    if (results->resultCapacityInput < count) {
        return XR_ERROR_SIZE_INSUFFICIENT;
    }
    if (results->results == nullptr && count > 0) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if (count > 0) {
        std::memcpy(results->results, vec.data(), count * sizeof(XrSpaceQueryResultFB));
    }
    return XR_SUCCESS;
}

// --- XR_FB_spatial_entity_storage ---

XrResult hooked_xrSaveSpaceFB(XrSession session,
                              const XrSpaceSaveInfoFB* info,
                              XrAsyncRequestIdFB* requestId) {
    if (session == XR_NULL_HANDLE || info == nullptr || requestId == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    XrUuidEXT uuid{};
    PersistSnapshot snap;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const auto it = g_entities.find(info->space);
        if (it == g_entities.end()) {
            return XR_ERROR_HANDLE_INVALID;
        }
        if (info->location == XR_SPACE_STORAGE_LOCATION_CLOUD_FB) {
            it->second.saved_cloud = true;
            it->second.saved_local = true;
        } else {
            it->second.saved_local = true;
        }
        uuid = it->second.uuid;
        snap = capture_persist_snapshot_locked();
    }
    write_persist_snapshot_unlocked(snap);

    const XrAsyncRequestIdFB req_id = xr_next_async_request_id();
    *requestId = req_id;

    XrEventDataSpaceSaveCompleteFB ev{};
    ev.type = XR_TYPE_EVENT_DATA_SPACE_SAVE_COMPLETE_FB;
    ev.next = nullptr;
    ev.requestId = req_id;
    ev.result = XR_SUCCESS;
    ev.space = info->space;
    ev.uuid = uuid;
    ev.location = info->location;
    xr_event_queue_push(&ev, sizeof(ev));
    return XR_SUCCESS;
}

XrResult hooked_xrEraseSpaceFB(XrSession session,
                               const XrSpaceEraseInfoFB* info,
                               XrAsyncRequestIdFB* requestId) {
    if (session == XR_NULL_HANDLE || info == nullptr || requestId == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    XrUuidEXT uuid{};
    PersistSnapshot snap;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const auto it = g_entities.find(info->space);
        if (it == g_entities.end()) {
            return XR_ERROR_HANDLE_INVALID;
        }
        if (info->location == XR_SPACE_STORAGE_LOCATION_CLOUD_FB) {
            it->second.saved_cloud = false;
        } else {
            it->second.saved_local = false;
        }
        uuid = it->second.uuid;
        snap = capture_persist_snapshot_locked();
    }
    write_persist_snapshot_unlocked(snap);

    const XrAsyncRequestIdFB req_id = xr_next_async_request_id();
    *requestId = req_id;

    XrEventDataSpaceEraseCompleteFB ev{};
    ev.type = XR_TYPE_EVENT_DATA_SPACE_ERASE_COMPLETE_FB;
    ev.next = nullptr;
    ev.requestId = req_id;
    ev.result = XR_SUCCESS;
    ev.space = info->space;
    ev.uuid = uuid;
    ev.location = info->location;
    xr_event_queue_push(&ev, sizeof(ev));
    return XR_SUCCESS;
}

// --- XR_FB_spatial_entity_storage_batch ---

XrResult hooked_xrSaveSpaceListFB(XrSession session,
                                  const XrSpaceListSaveInfoFB* info,
                                  XrAsyncRequestIdFB* requestId) {
    if (session == XR_NULL_HANDLE || info == nullptr || requestId == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if (info->spaceCount > 0 && info->spaces == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PersistSnapshot snap;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (uint32_t i = 0; i < info->spaceCount; ++i) {
            const auto it = g_entities.find(info->spaces[i]);
            if (it != g_entities.end()) {
                it->second.saved_local = true;
                if (info->location == XR_SPACE_STORAGE_LOCATION_CLOUD_FB) {
                    it->second.saved_cloud = true;
                }
            }
        }
        snap = capture_persist_snapshot_locked();
    }
    write_persist_snapshot_unlocked(snap);

    const XrAsyncRequestIdFB req_id = xr_next_async_request_id();
    *requestId = req_id;

    XrEventDataSpaceListSaveCompleteFB ev{};
    ev.type = XR_TYPE_EVENT_DATA_SPACE_LIST_SAVE_COMPLETE_FB;
    ev.next = nullptr;
    ev.requestId = req_id;
    ev.result = XR_SUCCESS;
    xr_event_queue_push(&ev, sizeof(ev));
    return XR_SUCCESS;
}

// --- XR_FB_spatial_entity_container ---

XrResult hooked_xrGetSpaceContainerFB(XrSession session,
                                      XrSpace space,
                                      XrSpaceContainerFB* spaceContainerOutput) {
    (void)session;
    if (spaceContainerOutput == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_entities.find(space);
    if (it == g_entities.end()) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (!it->second.has_container || !entity_has_enabled_component(it->second, XR_SPACE_COMPONENT_TYPE_SPACE_CONTAINER_FB)) {
        return XR_ERROR_SPACE_COMPONENT_NOT_SUPPORTED_FB;
    }

    const auto& uuids = it->second.container_uuids;
    const uint32_t count = static_cast<uint32_t>(uuids.size());
    spaceContainerOutput->uuidCountOutput = count;
    if (spaceContainerOutput->uuidCapacityInput == 0) {
        return XR_SUCCESS;
    }
    if (spaceContainerOutput->uuidCapacityInput < count) {
        return XR_ERROR_SIZE_INSUFFICIENT;
    }
    if (spaceContainerOutput->uuids == nullptr && count > 0) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if (count > 0) {
        std::memcpy(spaceContainerOutput->uuids, uuids.data(), count * sizeof(XrUuidEXT));
    }
    return XR_SUCCESS;
}

// --- XR_FB_spatial_entity_user ---

XrResult hooked_xrCreateSpaceUserFB(XrSession session,
                                    const XrSpaceUserCreateInfoFB* info,
                                    XrSpaceUserFB* user) {
    if (session == XR_NULL_HANDLE || info == nullptr || user == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    const XrSpaceUserFB handle = alloc_user_handle();
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_space_users[handle] = {handle, session, info->userId};
    }
    *user = handle;
    return XR_SUCCESS;
}

XrResult hooked_xrGetSpaceUserIdFB(XrSpaceUserFB user, XrSpaceUserIdFB* userId) {
    if (userId == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_space_users.find(user);
    if (it == g_space_users.end()) {
        return XR_ERROR_HANDLE_INVALID;
    }
    *userId = it->second.user_id;
    return XR_SUCCESS;
}

XrResult hooked_xrDestroySpaceUserFB(XrSpaceUserFB user) {
    if (user < kSyntheticUserBase || user >= kSyntheticUserLimit) {
        return XR_ERROR_HANDLE_INVALID;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_space_users.find(user);
    if (it == g_space_users.end()) {
        return XR_ERROR_HANDLE_INVALID;
    }
    g_space_users.erase(it);
    return XR_SUCCESS;
}

// --- XR_FB_spatial_entity_sharing ---

XrResult hooked_xrShareSpacesFB(XrSession session,
                                const XrSpaceShareInfoFB* info,
                                XrAsyncRequestIdFB* requestId) {
    if (session == XR_NULL_HANDLE || info == nullptr || requestId == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if ((info->spaceCount > 0 && info->spaces == nullptr) ||
        (info->userCount > 0 && info->users == nullptr)) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (uint32_t i = 0; i < info->spaceCount; ++i) {
            const auto it = g_entities.find(info->spaces[i]);
            if (it != g_entities.end()) {
                it->second.saved_cloud = true;
            }
        }
    }

    const XrAsyncRequestIdFB req_id = xr_next_async_request_id();
    *requestId = req_id;

    XrEventDataSpaceShareCompleteFB ev{};
    ev.type = XR_TYPE_EVENT_DATA_SPACE_SHARE_COMPLETE_FB;
    ev.next = nullptr;
    ev.requestId = req_id;
    ev.result = XR_SUCCESS;
    xr_event_queue_push(&ev, sizeof(ev));
    return XR_SUCCESS;
}

// --- XR_FB_scene ---

XrResult hooked_xrGetSpaceBoundingBox2DFB(XrSession session,
                                          XrSpace space,
                                          XrRect2Df* boundingBox2DOutput) {
    (void)session;
    if (boundingBox2DOutput == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_entities.find(space);
    if (it == g_entities.end()) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (!it->second.has_bounded_2d || !entity_has_enabled_component(it->second, XR_SPACE_COMPONENT_TYPE_BOUNDED_2D_FB)) {
        return XR_ERROR_SPACE_COMPONENT_NOT_SUPPORTED_FB;
    }
    *boundingBox2DOutput = it->second.bounds_2d;
    return XR_SUCCESS;
}

XrResult hooked_xrGetSpaceBoundingBox3DFB(XrSession session,
                                          XrSpace space,
                                          XrRect3DfFB* boundingBox3DOutput) {
    (void)session;
    if (boundingBox3DOutput == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_entities.find(space);
    if (it == g_entities.end()) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (!it->second.has_bounded_3d || !entity_has_enabled_component(it->second, XR_SPACE_COMPONENT_TYPE_BOUNDED_3D_FB)) {
        return XR_ERROR_SPACE_COMPONENT_NOT_SUPPORTED_FB;
    }
    *boundingBox3DOutput = it->second.bounds_3d;
    return XR_SUCCESS;
}

XrResult hooked_xrGetSpaceSemanticLabelsFB(XrSession session,
                                           XrSpace space,
                                           XrSemanticLabelsFB* semanticLabelsOutput) {
    (void)session;
    if (semanticLabelsOutput == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_entities.find(space);
    if (it == g_entities.end()) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (!entity_has_enabled_component(it->second, XR_SPACE_COMPONENT_TYPE_SEMANTIC_LABELS_FB)) {
        return XR_ERROR_SPACE_COMPONENT_NOT_SUPPORTED_FB;
    }

    const std::string& labels = it->second.semantic_labels;
    const uint32_t count = static_cast<uint32_t>(labels.size());
    semanticLabelsOutput->bufferCountOutput = count;
    if (semanticLabelsOutput->bufferCapacityInput == 0) {
        return XR_SUCCESS;
    }
    if (semanticLabelsOutput->bufferCapacityInput < count) {
        return XR_ERROR_SIZE_INSUFFICIENT;
    }
    if (semanticLabelsOutput->buffer == nullptr && count > 0) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if (count > 0) {
        std::memcpy(semanticLabelsOutput->buffer, labels.data(), count);
    }
    return XR_SUCCESS;
}

XrResult hooked_xrGetSpaceBoundary2DFB(XrSession session,
                                       XrSpace space,
                                       XrBoundary2DFB* boundary2DOutput) {
    (void)session;
    if (boundary2DOutput == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_entities.find(space);
    if (it == g_entities.end()) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (!it->second.has_bounded_2d || !entity_has_enabled_component(it->second, XR_SPACE_COMPONENT_TYPE_BOUNDED_2D_FB)) {
        return XR_ERROR_SPACE_COMPONENT_NOT_SUPPORTED_FB;
    }

    const auto& verts = it->second.boundary_2d;
    const uint32_t count = static_cast<uint32_t>(verts.size());
    boundary2DOutput->vertexCountOutput = count;
    if (boundary2DOutput->vertexCapacityInput == 0) {
        return XR_SUCCESS;
    }
    if (boundary2DOutput->vertexCapacityInput < count) {
        return XR_ERROR_SIZE_INSUFFICIENT;
    }
    if (boundary2DOutput->vertices == nullptr && count > 0) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if (count > 0) {
        std::memcpy(boundary2DOutput->vertices, verts.data(), count * sizeof(XrVector2f));
    }
    return XR_SUCCESS;
}

XrResult hooked_xrGetSpaceRoomLayoutFB(XrSession session,
                                       XrSpace space,
                                       XrRoomLayoutFB* roomLayoutOutput) {
    (void)session;
    if (roomLayoutOutput == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_entities.find(space);
    if (it == g_entities.end()) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (!it->second.has_room_layout || !entity_has_enabled_component(it->second, XR_SPACE_COMPONENT_TYPE_ROOM_LAYOUT_FB)) {
        return XR_ERROR_SPACE_COMPONENT_NOT_SUPPORTED_FB;
    }

    roomLayoutOutput->floorUuid = it->second.floor_uuid;
    roomLayoutOutput->ceilingUuid = it->second.ceiling_uuid;

    const auto& walls = it->second.wall_uuids;
    const uint32_t count = static_cast<uint32_t>(walls.size());
    roomLayoutOutput->wallUuidCountOutput = count;
    if (roomLayoutOutput->wallUuidCapacityInput == 0) {
        return XR_SUCCESS;
    }
    if (roomLayoutOutput->wallUuidCapacityInput < count) {
        return XR_ERROR_SIZE_INSUFFICIENT;
    }
    if (roomLayoutOutput->wallUuids == nullptr && count > 0) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if (count > 0) {
        std::memcpy(roomLayoutOutput->wallUuids, walls.data(), count * sizeof(XrUuidEXT));
    }
    return XR_SUCCESS;
}

// --- XR_FB_scene_capture ---

XrResult hooked_xrRequestSceneCaptureFB(XrSession session,
                                        const XrSceneCaptureRequestInfoFB* info,
                                        XrAsyncRequestIdFB* requestId) {
    (void)info;
    if (session == XR_NULL_HANDLE || requestId == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const auto it = g_session_bounds.find(session);
        const float w = (it != g_session_bounds.end()) ? it->second.width : kDefaultRoomWidth;
        const float d = (it != g_session_bounds.end()) ? it->second.depth : kDefaultRoomDepth;
        synthesize_room_graph_locked(session, w, d);
    }

    const XrAsyncRequestIdFB req_id = xr_next_async_request_id();
    *requestId = req_id;

    XrEventDataSceneCaptureCompleteFB ev{};
    ev.type = XR_TYPE_EVENT_DATA_SCENE_CAPTURE_COMPLETE_FB;
    ev.next = nullptr;
    ev.requestId = req_id;
    ev.result = XR_SUCCESS;
    xr_event_queue_push(&ev, sizeof(ev));
    return XR_SUCCESS;
}

// --- XR_META_spatial_entity_mesh ---

XrResult hooked_xrGetSpaceTriangleMeshMETA(XrSpace space,
                                           const XrSpaceTriangleMeshGetInfoMETA* getInfo,
                                           XrSpaceTriangleMeshMETA* triangleMeshOutput) {
    (void)getInfo;
    if (triangleMeshOutput == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_entities.find(space);
    if (it == g_entities.end()) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (!it->second.has_triangle_mesh ||
        !entity_has_enabled_component(it->second, XR_SPACE_COMPONENT_TYPE_TRIANGLE_MESH_META)) {
        return XR_ERROR_SPACE_COMPONENT_NOT_SUPPORTED_FB;
    }

    const auto& verts = it->second.mesh_vertices;
    const auto& inds = it->second.mesh_indices;
    const uint32_t v_count = static_cast<uint32_t>(verts.size());
    const uint32_t i_count = static_cast<uint32_t>(inds.size());

    triangleMeshOutput->vertexCountOutput = v_count;
    triangleMeshOutput->indexCountOutput = i_count;

    if (triangleMeshOutput->vertexCapacityInput == 0 && triangleMeshOutput->indexCapacityInput == 0) {
        return XR_SUCCESS;
    }
    if (triangleMeshOutput->vertexCapacityInput < v_count || triangleMeshOutput->indexCapacityInput < i_count) {
        return XR_ERROR_SIZE_INSUFFICIENT;
    }
    if ((v_count > 0 && triangleMeshOutput->vertices == nullptr) ||
        (i_count > 0 && triangleMeshOutput->indices == nullptr)) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if (v_count > 0) {
        std::memcpy(triangleMeshOutput->vertices, verts.data(), v_count * sizeof(XrVector3f));
    }
    if (i_count > 0) {
        std::memcpy(triangleMeshOutput->indices, inds.data(), i_count * sizeof(uint32_t));
    }
    return XR_SUCCESS;
}

// --- XR_META_spatial_entity_discovery ---

XrResult hooked_xrDiscoverSpacesMETA(XrSession session,
                                     const XrSpaceDiscoveryInfoMETA* info,
                                     XrAsyncRequestIdFB* requestId) {
    if (session == XR_NULL_HANDLE || info == nullptr || requestId == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    const XrAsyncRequestIdFB req_id = xr_next_async_request_id();
    *requestId = req_id;

    std::vector<XrSpaceDiscoveryResultMETA> matched;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (const auto& [space, entity] : g_entities) {
            if (entity.session != session && entity.session != XR_NULL_HANDLE) {
                continue;
            }
            if (!matches_meta_discovery_filters(entity, info->filterCount, info->filters)) {
                continue;
            }
            matched.push_back({space, entity.uuid});
        }
        store_discovery_results_locked(req_id, session, std::move(matched));
    }

    XrEventDataSpaceDiscoveryResultsAvailableMETA avail{};
    avail.type = XR_TYPE_EVENT_DATA_SPACE_DISCOVERY_RESULTS_AVAILABLE_META;
    avail.next = nullptr;
    avail.requestId = req_id;
    xr_event_queue_push(&avail, sizeof(avail));

    XrEventDataSpaceDiscoveryCompleteMETA done{};
    done.type = XR_TYPE_EVENT_DATA_SPACE_DISCOVERY_COMPLETE_META;
    done.next = nullptr;
    done.requestId = req_id;
    done.result = XR_SUCCESS;
    xr_event_queue_push(&done, sizeof(done));

    return XR_SUCCESS;
}

XrResult hooked_xrRetrieveSpaceDiscoveryResultsMETA(XrSession session,
                                                    XrAsyncRequestIdFB requestId,
                                                    XrSpaceDiscoveryResultsMETA* results) {
    (void)session;
    if (results == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_discovery_results.find(requestId);
    if (it == g_discovery_results.end()) {
        results->resultCountOutput = 0;
        return XR_SUCCESS;
    }

    const auto& vec = it->second.results;
    const uint32_t count = static_cast<uint32_t>(vec.size());
    results->resultCountOutput = count;
    if (results->resultCapacityInput == 0) {
        return XR_SUCCESS;
    }
    if (results->resultCapacityInput < count) {
        return XR_ERROR_SIZE_INSUFFICIENT;
    }
    if (results->results == nullptr && count > 0) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if (count > 0) {
        std::memcpy(results->results, vec.data(), count * sizeof(XrSpaceDiscoveryResultMETA));
    }
    return XR_SUCCESS;
}

// --- XR_META_spatial_entity_persistence ---

XrResult hooked_xrSaveSpacesMETA(XrSession session,
                                 const XrSpacesSaveInfoMETA* info,
                                 XrAsyncRequestIdFB* requestId) {
    if (session == XR_NULL_HANDLE || info == nullptr || requestId == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if (info->spaceCount > 0 && info->spaces == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PersistSnapshot snap;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (uint32_t i = 0; i < info->spaceCount; ++i) {
            const auto it = g_entities.find(info->spaces[i]);
            if (it != g_entities.end()) {
                it->second.saved_local = true;
            }
        }
        snap = capture_persist_snapshot_locked();
    }
    write_persist_snapshot_unlocked(snap);

    const XrAsyncRequestIdFB req_id = xr_next_async_request_id();
    *requestId = req_id;

    XrEventDataSpacesSaveResultMETA ev{};
    ev.type = XR_TYPE_EVENT_DATA_SPACES_SAVE_RESULT_META;
    ev.next = nullptr;
    ev.requestId = req_id;
    ev.result = XR_SUCCESS;
    xr_event_queue_push(&ev, sizeof(ev));
    return XR_SUCCESS;
}

XrResult hooked_xrEraseSpacesMETA(XrSession session,
                                  const XrSpacesEraseInfoMETA* info,
                                  XrAsyncRequestIdFB* requestId) {
    if (session == XR_NULL_HANDLE || info == nullptr || requestId == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    if ((info->spaceCount > 0 && info->spaces == nullptr) ||
        (info->uuidCount > 0 && info->uuids == nullptr)) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PersistSnapshot snap;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (uint32_t i = 0; i < info->spaceCount; ++i) {
            const auto it = g_entities.find(info->spaces[i]);
            if (it != g_entities.end()) {
                it->second.saved_local = false;
                it->second.saved_cloud = false;
            }
        }
        const auto sess_map_it = g_uuid_to_space_by_session.find(session);
        if (sess_map_it != g_uuid_to_space_by_session.end()) {
            for (uint32_t i = 0; i < info->uuidCount; ++i) {
                const std::string key = uuid_to_string(info->uuids[i]);
                const auto map_it = sess_map_it->second.find(key);
                if (map_it != sess_map_it->second.end()) {
                    const auto ent_it = g_entities.find(map_it->second);
                    if (ent_it != g_entities.end()) {
                        ent_it->second.saved_local = false;
                        ent_it->second.saved_cloud = false;
                    }
                }
            }
        }
        snap = capture_persist_snapshot_locked();
    }
    write_persist_snapshot_unlocked(snap);

    const XrAsyncRequestIdFB req_id = xr_next_async_request_id();
    *requestId = req_id;

    XrEventDataSpacesEraseResultMETA ev{};
    ev.type = XR_TYPE_EVENT_DATA_SPACES_ERASE_RESULT_META;
    ev.next = nullptr;
    ev.requestId = req_id;
    ev.result = XR_SUCCESS;
    xr_event_queue_push(&ev, sizeof(ev));
    return XR_SUCCESS;
}

}  // namespace

// ============================================================================
// Public Spatial Scene Subsystem API
// ============================================================================

void xr_spatial_scene_apply_config(const PackageConfig& cfg) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_enabled = cfg.enable_spatial_scene;
}

void xr_spatial_scene_set_package_name(const std::string& package_name) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_package_name = package_name;
}

void xr_spatial_scene_set_storage_root(const std::string& root_dir) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_storage_root = root_dir;
}

void xr_spatial_scene_set_stage_space(XrSpace stage_space) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_stage_space = stage_space;
}

void xr_spatial_scene_on_instance_created(XrInstance instance,
                                          PFN_xrGetInstanceProcAddr gipa,
                                          const SpatialSceneNativeCaps& native_caps) {
    PFN_xrLocateSpace orig_locate = nullptr;
    if (gipa != nullptr && instance != XR_NULL_HANDLE) {
        PFN_xrVoidFunction fn = nullptr;
        if (gipa(instance, "xrLocateSpace", &fn) == XR_SUCCESS && fn != nullptr) {
            orig_locate = reinterpret_cast<PFN_xrLocateSpace>(fn);
        }
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    g_instance = instance;
    g_gipa = gipa;
    g_orig_locate_space = orig_locate;
    g_native_caps = native_caps;
    g_stage_space = XR_NULL_HANDLE;
    PQB_INFO(TAG,
             "SpatialScene init: enabled=%d native[entity=%d query=%d storage=%d scene=%d mesh=%d disc=%d pers=%d]",
             g_enabled ? 1 : 0,
             native_caps.spatial_entity ? 1 : 0,
             native_caps.query ? 1 : 0,
             native_caps.storage ? 1 : 0,
             native_caps.scene ? 1 : 0,
             native_caps.mesh ? 1 : 0,
             native_caps.discovery ? 1 : 0,
             native_caps.persistence ? 1 : 0);
}

void xr_spatial_scene_on_session_created(XrSession session, float bounds_w, float bounds_d) {
    if (session == XR_NULL_HANDLE) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_enabled) {
        return;
    }
    if (!g_native_caps.scene) {
        synthesize_room_graph_locked(session, bounds_w, bounds_d);
    }
    if (!g_native_caps.spatial_entity || !g_native_caps.storage || !g_native_caps.persistence) {
        load_saved_anchors_locked(session);
    }
}

void xr_spatial_scene_on_session_destroyed(XrSession session) {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::vector<XrSpace> spaces_to_remove;
    for (const auto& [space, entity] : g_entities) {
        if (entity.session == session) {
            spaces_to_remove.push_back(space);
        }
    }
    for (XrSpace space : spaces_to_remove) {
        g_entities.erase(space);
    }
    g_uuid_to_space_by_session.erase(session);

    std::vector<XrSpaceUserFB> users_to_remove;
    for (const auto& [handle, rec] : g_space_users) {
        if (rec.session == session) {
            users_to_remove.push_back(handle);
        }
    }
    for (XrSpaceUserFB handle : users_to_remove) {
        g_space_users.erase(handle);
    }

    for (auto it = g_query_results.begin(); it != g_query_results.end();) {
        if (it->second.session == session) {
            const XrAsyncRequestIdFB req_id = it->first;
            it = g_query_results.erase(it);
            g_query_order.erase(std::remove(g_query_order.begin(), g_query_order.end(), req_id),
                                g_query_order.end());
        } else {
            ++it;
        }
    }
    for (auto it = g_discovery_results.begin(); it != g_discovery_results.end();) {
        if (it->second.session == session) {
            const XrAsyncRequestIdFB req_id = it->first;
            it = g_discovery_results.erase(it);
            g_discovery_order.erase(
                std::remove(g_discovery_order.begin(), g_discovery_order.end(), req_id),
                g_discovery_order.end());
        } else {
            ++it;
        }
    }

    g_session_bounds.erase(session);
    g_stage_space = XR_NULL_HANDLE;
}

void xr_spatial_scene_on_instance_destroyed() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_entities.clear();
    g_uuid_to_space_by_session.clear();
    g_space_users.clear();
    g_session_bounds.clear();
    g_query_results.clear();
    g_query_order.clear();
    g_discovery_results.clear();
    g_discovery_order.clear();
    g_native_caps = {};
    g_orig_locate_space = nullptr;
    g_stage_space = XR_NULL_HANDLE;
    g_instance = XR_NULL_HANDLE;
    g_gipa = nullptr;
}

void xr_spatial_scene_fill_system_properties(void* system_properties_next) {
    if (system_properties_next == nullptr) {
        return;
    }
    bool enabled = false;
    SpatialSceneNativeCaps native_caps{};
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        enabled = g_enabled;
        native_caps = g_native_caps;
    }
    if (!enabled) {
        return;
    }

    auto* node = static_cast<XrBaseOutStructure*>(system_properties_next);
    uint32_t depth = 0;
    while (node != nullptr && depth < 64) {
        if (node->type == XR_TYPE_SYSTEM_SPATIAL_ENTITY_PROPERTIES_FB && !native_caps.spatial_entity) {
            reinterpret_cast<XrSystemSpatialEntityPropertiesFB*>(node)->supportsSpatialEntity = XR_TRUE;
        } else if (node->type == XR_TYPE_SYSTEM_SPATIAL_ENTITY_DISCOVERY_PROPERTIES_META &&
                   !native_caps.discovery) {
            reinterpret_cast<XrSystemSpatialEntityDiscoveryPropertiesMETA*>(node)
                ->supportsSpatialEntityDiscovery = XR_TRUE;
        } else if (node->type == XR_TYPE_SYSTEM_SPACE_PERSISTENCE_PROPERTIES_META &&
                   !native_caps.persistence) {
            reinterpret_cast<XrSystemSpacePersistencePropertiesMETA*>(node)
                ->supportsSpacePersistence = XR_TRUE;
        }
        node = node->next;
        ++depth;
    }
}

bool xr_spatial_scene_is_synthetic_space(XrSpace space) {
    if (space < kSyntheticSpaceBase || space >= kSyntheticSpaceLimit) {
        return false;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_entities.find(space) != g_entities.end();
}

bool xr_spatial_scene_locate_space(XrSpace space,
                                   XrSpace base_space,
                                   XrTime time,
                                   PFN_xrLocateSpace orig_locate,
                                   XrSpace stage_space,
                                   XrSpaceLocation* out_location) {
    if (out_location == nullptr) {
        return false;
    }
    const bool space_in_range = (space >= kSyntheticSpaceBase && space < kSyntheticSpaceLimit);
    const bool base_in_range = (base_space >= kSyntheticSpaceBase && base_space < kSyntheticSpaceLimit);
    if (!space_in_range && !base_in_range) {
        return false;
    }

    constexpr XrSpaceLocationFlags kValidPoseBits =
        XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
    constexpr XrSpaceLocationFlags kAllPoseBits =
        XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
        XR_SPACE_LOCATION_POSITION_VALID_BIT |
        XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT |
        XR_SPACE_LOCATION_POSITION_TRACKED_BIT;

    bool space_found = false;
    bool space_locatable = false;
    XrPosef space_in_stage{};
    bool base_found = false;
    bool base_locatable = false;
    XrPosef base_in_stage{};

    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (space_in_range) {
            const auto it = g_entities.find(space);
            if (it != g_entities.end()) {
                space_found = true;
                space_locatable =
                    entity_has_enabled_component(it->second, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB);
                space_in_stage = it->second.pose_in_stage;
            }
        }
        if (base_in_range) {
            const auto base_it = g_entities.find(base_space);
            if (base_it != g_entities.end()) {
                base_found = true;
                base_locatable =
                    entity_has_enabled_component(base_it->second, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB);
                base_in_stage = base_it->second.pose_in_stage;
            }
        }
    }

    if (!space_found && !base_found) {
        return false;
    }

    if (space_found) {
        if (!space_locatable) {
            out_location->locationFlags = 0;
            out_location->pose = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
            return true;
        }
        if (base_in_range) {
            if (!base_found || !base_locatable) {
                out_location->locationFlags = 0;
                out_location->pose = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
                return true;
            }
            out_location->pose = pose_compose(pose_invert(base_in_stage), space_in_stage);
            out_location->locationFlags = kAllPoseBits;
            return true;
        }
        if (base_space == stage_space && stage_space != XR_NULL_HANDLE) {
            out_location->pose = space_in_stage;
            out_location->locationFlags = kAllPoseBits;
            return true;
        }
        if (stage_space == XR_NULL_HANDLE || orig_locate == nullptr) {
            out_location->locationFlags = 0;
            out_location->pose = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
            return true;
        }
        XrSpaceLocation base_loc{};
        base_loc.type = XR_TYPE_SPACE_LOCATION;
        base_loc.next = nullptr;
        const XrResult res = orig_locate(base_space, stage_space, time, &base_loc);
        if (res != XR_SUCCESS || (base_loc.locationFlags & kValidPoseBits) != kValidPoseBits) {
            out_location->locationFlags = 0;
            out_location->pose = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
            return true;
        }
        out_location->pose = pose_compose(pose_invert(base_loc.pose), space_in_stage);
        out_location->locationFlags = kAllPoseBits;
        return true;
    }

    // Native space located relative to a synthetic baseSpace.
    if (!base_locatable || stage_space == XR_NULL_HANDLE || orig_locate == nullptr) {
        out_location->locationFlags = 0;
        out_location->pose = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
        return true;
    }
    XrSpaceLocation space_loc{};
    space_loc.type = XR_TYPE_SPACE_LOCATION;
    space_loc.next = nullptr;
    const XrResult res = orig_locate(space, stage_space, time, &space_loc);
    if (res != XR_SUCCESS || (space_loc.locationFlags & kValidPoseBits) != kValidPoseBits) {
        out_location->locationFlags = 0;
        out_location->pose = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
        return true;
    }
    out_location->pose = pose_compose(pose_invert(base_in_stage), space_loc.pose);
    out_location->locationFlags = space_loc.locationFlags;
    return true;
}

bool xr_spatial_scene_destroy_space(XrSpace space) {
    if (space < kSyntheticSpaceBase || space >= kSyntheticSpaceLimit) {
        return false;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_entities.find(space);
    if (it == g_entities.end()) {
        return false;
    }
    const auto sess_it = g_uuid_to_space_by_session.find(it->second.session);
    if (sess_it != g_uuid_to_space_by_session.end()) {
        sess_it->second.erase(uuid_to_string(it->second.uuid));
    }
    g_entities.erase(it);
    return true;
}

void* xr_spatial_scene_get_proc_addr(const char* name, void* orig_fn) {
    if (name == nullptr) {
        return orig_fn;
    }
    SpatialSceneNativeCaps native_caps{};
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_enabled) {
            return orig_fn;
        }
        native_caps = g_native_caps;
    }

    // XR_FB_spatial_entity (Native-First)
    if (!native_caps.spatial_entity) {
        if (std::strcmp(name, "xrCreateSpatialAnchorFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrCreateSpatialAnchorFB);
        }
        if (std::strcmp(name, "xrGetSpaceUuidFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrGetSpaceUuidFB);
        }
        if (std::strcmp(name, "xrEnumerateSpaceSupportedComponentsFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrEnumerateSpaceSupportedComponentsFB);
        }
        if (std::strcmp(name, "xrSetSpaceComponentStatusFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrSetSpaceComponentStatusFB);
        }
        if (std::strcmp(name, "xrGetSpaceComponentStatusFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrGetSpaceComponentStatusFB);
        }
    }

    // XR_FB_spatial_entity_query
    if (!native_caps.query) {
        if (std::strcmp(name, "xrQuerySpacesFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrQuerySpacesFB);
        }
        if (std::strcmp(name, "xrRetrieveSpaceQueryResultsFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrRetrieveSpaceQueryResultsFB);
        }
    }

    // XR_FB_spatial_entity_storage
    if (!native_caps.storage) {
        if (std::strcmp(name, "xrSaveSpaceFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrSaveSpaceFB);
        }
        if (std::strcmp(name, "xrEraseSpaceFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrEraseSpaceFB);
        }
    }

    // XR_FB_spatial_entity_storage_batch
    if (!native_caps.storage_batch) {
        if (std::strcmp(name, "xrSaveSpaceListFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrSaveSpaceListFB);
        }
    }

    // XR_FB_spatial_entity_container
    if (!native_caps.container) {
        if (std::strcmp(name, "xrGetSpaceContainerFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrGetSpaceContainerFB);
        }
    }

    // XR_FB_spatial_entity_user
    if (!native_caps.user) {
        if (std::strcmp(name, "xrCreateSpaceUserFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrCreateSpaceUserFB);
        }
        if (std::strcmp(name, "xrGetSpaceUserIdFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrGetSpaceUserIdFB);
        }
        if (std::strcmp(name, "xrDestroySpaceUserFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrDestroySpaceUserFB);
        }
    }

    // XR_FB_spatial_entity_sharing
    if (!native_caps.sharing) {
        if (std::strcmp(name, "xrShareSpacesFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrShareSpacesFB);
        }
    }

    // XR_FB_scene
    if (!native_caps.scene) {
        if (std::strcmp(name, "xrGetSpaceBoundingBox2DFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrGetSpaceBoundingBox2DFB);
        }
        if (std::strcmp(name, "xrGetSpaceBoundingBox3DFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrGetSpaceBoundingBox3DFB);
        }
        if (std::strcmp(name, "xrGetSpaceSemanticLabelsFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrGetSpaceSemanticLabelsFB);
        }
        if (std::strcmp(name, "xrGetSpaceBoundary2DFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrGetSpaceBoundary2DFB);
        }
        if (std::strcmp(name, "xrGetSpaceRoomLayoutFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrGetSpaceRoomLayoutFB);
        }
    }

    // XR_FB_scene_capture
    if (!native_caps.scene_capture) {
        if (std::strcmp(name, "xrRequestSceneCaptureFB") == 0) {
            return reinterpret_cast<void*>(&hooked_xrRequestSceneCaptureFB);
        }
    }

    // XR_META_spatial_entity_mesh
    if (!native_caps.mesh) {
        if (std::strcmp(name, "xrGetSpaceTriangleMeshMETA") == 0) {
            return reinterpret_cast<void*>(&hooked_xrGetSpaceTriangleMeshMETA);
        }
    }

    // XR_META_spatial_entity_discovery
    if (!native_caps.discovery) {
        if (std::strcmp(name, "xrDiscoverSpacesMETA") == 0) {
            return reinterpret_cast<void*>(&hooked_xrDiscoverSpacesMETA);
        }
        if (std::strcmp(name, "xrRetrieveSpaceDiscoveryResultsMETA") == 0) {
            return reinterpret_cast<void*>(&hooked_xrRetrieveSpaceDiscoveryResultsMETA);
        }
    }

    // XR_META_spatial_entity_persistence
    if (!native_caps.persistence) {
        if (std::strcmp(name, "xrSaveSpacesMETA") == 0) {
            return reinterpret_cast<void*>(&hooked_xrSaveSpacesMETA);
        }
        if (std::strcmp(name, "xrEraseSpacesMETA") == 0) {
            return reinterpret_cast<void*>(&hooked_xrEraseSpacesMETA);
        }
    }

    return orig_fn;
}

}  // namespace pqb
