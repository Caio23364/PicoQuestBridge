#include "xr_social_tracking.hpp"
#include "logger.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace pqb {
namespace {

constexpr const char* kLogTag = "XR_SOCIAL";
constexpr float kPi = 3.14159265358979f;

using PFN_xrLocateSpace = XrResult (*)(XrSpace, XrSpace, XrTime, XrSpaceLocation*);

std::mutex g_mu;
std::atomic<bool> g_needs_poses{false};
bool g_emulate = true;
bool g_nat_body = false, g_nat_face2 = false, g_nat_face1 = false, g_nat_eye = false;
bool g_nat_full_body = false, g_nat_body_fidelity = false, g_nat_body_calibration = false;
PFN_xrLocateSpace g_orig_locate_space = nullptr;
XrSpace g_view_space = XR_NULL_HANDLE;
XrSpace g_stage_space = XR_NULL_HANDLE;
XrSpace g_local_space = XR_NULL_HANDLE;
XrSpace g_head_ref_space = XR_NULL_HANDLE;
uint64_t g_next_handle = 0x50514200ULL;

struct Tracker {
    XrSession session;
    int kind;  // 0 body, 1 face2, 2 face1, 3 eye
    int joints;
};
std::unordered_map<uint64_t, Tracker> g_trackers;

void refresh_needs_poses_locked() {
    if (!g_emulate) {
        g_needs_poses.store(false, std::memory_order_release);
        return;
    }
    bool needed = false;
    for (const auto& kv : g_trackers) {
        if ((kv.second.kind == 0 && !g_nat_body) || (kv.second.kind == 3 && !g_nat_eye)) {
            needed = true;
            break;
        }
    }
    g_needs_poses.store(needed, std::memory_order_release);
}

XrPosef g_head{{0, 0, 0, 1}, {0, 1.70f, 0}};
XrPosef g_hand[2]{{{0, 0, 0, 1}, {-0.25f, 1.0f, -0.3f}}, {{0, 0, 0, 1}, {0.25f, 1.0f, -0.3f}}};
bool g_hand_valid[2] = {false, false};

using V3 = XrVector3f;
V3 v(float x, float y, float z) { return V3{x, y, z}; }
V3 add(V3 a, V3 b) { return v(a.x + b.x, a.y + b.y, a.z + b.z); }
V3 sub(V3 a, V3 b) { return v(a.x - b.x, a.y - b.y, a.z - b.z); }
V3 mul(V3 a, float s) { return v(a.x * s, a.y * s, a.z * s); }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return v(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
bool finite3(V3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

V3 rotate(const XrQuaternionf& q, V3 p) {
    V3 qv = v(q.x, q.y, q.z);
    V3 t = mul(cross(qv, p), 2.0f);
    return add(add(p, mul(t, q.w)), cross(qv, t));
}

XrQuaternionf yaw_quat(float yaw) { return XrQuaternionf{0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f)}; }

float head_yaw(const XrQuaternionf& q) {
    V3 f = rotate(q, v(0, 0, -1));
    if (!finite3(f) || (f.x * f.x + f.z * f.z) < 1e-6f) return 0.0f;
    return std::atan2(-f.x, -f.z);
}

XrPosef pose(const XrQuaternionf& q, V3 p) { return XrPosef{q, p}; }

XrQuaternionf quat_norm(const XrQuaternionf& q) {
    const float n2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!std::isfinite(n2) || n2 < 1e-12f) return {0, 0, 0, 1};
    const float inv = 1.0f / std::sqrt(n2);
    return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

XrQuaternionf quat_mul(const XrQuaternionf& a, const XrQuaternionf& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}

XrPosef pose_invert(const XrPosef& p) {
    const XrQuaternionf q = quat_norm(p.orientation);
    const XrQuaternionf qi{-q.x, -q.y, -q.z, q.w};
    return {qi, rotate(qi, v(-p.position.x, -p.position.y, -p.position.z))};
}

XrPosef pose_compose(const XrPosef& a, const XrPosef& b) {
    const XrQuaternionf qa = quat_norm(a.orientation);
    const XrQuaternionf qb = quat_norm(b.orientation);
    return {quat_norm(quat_mul(qa, qb)), add(a.position, rotate(qa, b.position))};
}

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ---- Skeleton definition (parent index + rest offset at 1.70 m) ----
struct JointDef { int parent; float x, y, z; };

JointDef joint_def(int j) {
    switch (j) {
        case 0: return {-1, 0, 0, 0};
        case 1: return {0, 0, 0.95f, 0};
        case 2: return {1, 0, 0.08f, 0};
        case 3: return {2, 0, 0.10f, 0};
        case 4: return {3, 0, 0.10f, 0};
        case 5: return {4, 0, 0.10f, 0};
        case 6: return {5, 0, 0.12f, 0};
        case 7: return {6, 0, 0.10f, 0};
        case 8: return {5, -0.04f, 0.10f, 0};
        case 9: return {8, -0.06f, 0, 0};
        case 10: return {9, -0.08f, 0, 0};
        case 11: return {10, -0.29f, 0, 0};
        case 12: return {11, -0.27f, 0, 0};
        case 13: return {5, 0.04f, 0.10f, 0};
        case 14: return {13, 0.06f, 0, 0};
        case 15: return {14, 0.08f, 0, 0};
        case 16: return {15, 0.29f, 0, 0};
        case 17: return {16, 0.27f, 0, 0};
        case 18: return {19, -0.04f, 0, 0};
        case 19: return {12, 0, 0, 0};
        case 43: return {44, 0.04f, 0, 0};
        case 44: return {17, 0, 0, 0};
        case 70: return {1, -0.09f, -0.05f, 0};
        case 71: return {70, 0, -0.42f, 0};
        case 72: return {71, 0, -0.42f, 0};
        case 73: return {72, 0, 0, 0};
        case 74: return {73, 0, 0, 0};
        case 75: return {73, 0, 0, 0};
        case 76: return {75, 0, -0.04f, -0.12f};
        case 77: return {1, 0.09f, -0.05f, 0};
        case 78: return {77, 0, -0.42f, 0};
        case 79: return {78, 0, -0.42f, 0};
        case 80: return {79, 0, 0, 0};
        case 81: return {80, 0, 0, 0};
        case 82: return {80, 0, 0, 0};
        case 83: return {82, 0, -0.04f, -0.12f};
        default: return {(j >= 20 && j <= 42) ? 19 : 44, 0, 0, 0};  // fingers
    }
}

float clamp_height(float hmd_y) {
    if (!std::isfinite(hmd_y)) return 1.70f;
    return std::clamp(hmd_y, 1.30f, 2.10f);
}

// Law-of-cosines elbow placement with explicit pole hint.
void solve_ik(const V3& s, const V3& target, const V3& pole, float a, float b, V3& elbow, V3& wrist) {
    a = std::isfinite(a) && a > 1e-4f ? a : 1e-4f;
    b = std::isfinite(b) && b > 1e-4f ? b : 1e-4f;
    V3 sh = finite3(s) ? s : v(0, 0, 0);
    V3 tg = finite3(target) ? target : add(sh, v(0, -(a + b), 0));
    V3 d = sub(tg, sh);
    float len = std::sqrt(dot(d, d));
    V3 dir = len > 1e-6f ? mul(d, 1.0f / len) : v(0, -1, 0);
    float maxr = a + b - 1e-4f, minr = std::fabs(a - b) + 1e-4f;
    float r = std::clamp(len, std::min(minr, maxr), maxr);
    float cx = std::clamp((a * a + r * r - b * b) / (2.0f * a * r), -1.0f, 1.0f);
    float along = a * cx;
    float h = std::sqrt(std::max(0.0f, a * a - along * along));
    V3 p = finite3(pole) ? pole : v(0, -1, 0);
    V3 perp = sub(p, mul(dir, dot(p, dir)));
    float pl = std::sqrt(dot(perp, perp));
    if (pl < 1e-5f) {
        V3 alt = std::fabs(dir.y) < 0.9f ? v(0, 1, 0) : v(1, 0, 0);
        perp = sub(alt, mul(dir, dot(alt, dir)));
        pl = std::sqrt(dot(perp, perp));
        if (pl < 1e-6f) { perp = v(0, 0, 1); pl = 1.0f; }
    }
    perp = mul(perp, 1.0f / pl);
    elbow = add(add(sh, mul(dir, along)), mul(perp, h));
    wrist = add(sh, mul(dir, r));
}

struct Body {
    V3 pos[84];
    XrQuaternionf rot[84];
};

void solve_body(Body& out, const XrPosef& head, const XrPosef (&hand)[2],
                const bool (&hand_valid)[2], float height) {
    const float s = height / 1.70f;
    const float yaw = head_yaw(head.orientation);
    const XrQuaternionf yq = yaw_quat(yaw);
    const V3 right = v(std::cos(yaw), 0, -std::sin(yaw));
    const V3 fwd = v(-std::sin(yaw), 0, -std::cos(yaw));
    for (int i = 0; i < 84; ++i) { out.pos[i] = head.position; out.rot[i] = yq; }

    V3 hp = head.position;
    V3 hips = v(hp.x, hp.y * 0.58f, hp.z);
    V3 neck = sub(hp, mul(v(0, 1, 0), 0.10f * s));
    out.pos[0] = v(hp.x, 0, hp.z);
    out.pos[1] = hips;
    for (int i = 2; i <= 5; ++i) {
        float t = float(i - 1) / 5.0f;
        out.pos[i] = v(hips.x + (neck.x - hips.x) * t, hips.y + (neck.y - hips.y) * t, hips.z + (neck.z - hips.z) * t);
    }
    out.pos[6] = neck;
    out.pos[7] = hp;
    out.rot[7] = head.orientation;
    out.rot[6] = head.orientation;
    V3 chest = out.pos[5];

    const float ua = 0.29f * s, la = 0.27f * s;
    for (int side = 0; side < 2; ++side) {
        float sg = side == 0 ? -1.0f : 1.0f;
        int base = side == 0 ? 8 : 13;
        int hand_first = side == 0 ? 18 : 43;
        int wrist_j = side == 0 ? 19 : 44;
        V3 sh = add(add(chest, mul(right, sg * 0.18f * s)), v(0, 0.05f * s, 0));
        V3 target = hand_valid[side]
                        ? hand[side].position
                        : add(add(sh, mul(right, sg * 0.05f * s)), add(v(0, -0.55f * s, 0), mul(fwd, 0.05f * s)));
        V3 pole = add(add(mul(right, sg * 0.3f), v(0, -1.0f, 0)), mul(fwd, -0.5f));
        V3 el, wr;
        solve_ik(sh, target, pole, ua, la, el, wr);
        XrQuaternionf hq = hand_valid[side] ? hand[side].orientation : yq;
        out.pos[base] = add(chest, mul(right, sg * 0.04f * s));
        out.pos[base + 1] = add(chest, mul(right, sg * 0.10f * s));
        out.pos[base + 2] = sh;
        out.pos[base + 3] = el;
        out.pos[base + 4] = wr;
        out.rot[base + 4] = hq;
        for (int j = hand_first; j < (side == 0 ? 43 : 70); ++j) { out.pos[j] = wr; out.rot[j] = hq; }
        out.pos[wrist_j] = wr;
    }

    for (int side = 0; side < 2; ++side) {
        float sg = side == 0 ? -1.0f : 1.0f;
        int b = side == 0 ? 70 : 77;
        V3 hip = add(hips, mul(right, sg * 0.09f * s));
        V3 ankle = add(add(v(hip.x, 0.08f * s, hip.z), mul(right, sg * 0.01f * s)), mul(fwd, 0.0f));
        V3 kn, an;
        solve_ik(hip, ankle, add(fwd, v(0, 0.0f, 0)), 0.42f * s, 0.42f * s, kn, an);
        an.y = std::max(an.y, 0.08f * s);
        out.pos[b] = hip;
        out.pos[b + 1] = kn;
        out.pos[b + 2] = an;
        out.pos[b + 3] = an;
        out.pos[b + 4] = an;
        out.pos[b + 5] = an;
        out.pos[b + 6] = v(an.x + fwd.x * 0.12f * s, 0.0f, an.z + fwd.z * 0.12f * s);
    }
}

void fill_nat_flag(void* chain_head, bool emulate_body, bool emulate_full_body,
                   bool emulate_face2, bool emulate_face1, bool emulate_eye) {
    struct Hdr { XrStructureType type; void* next; };
    for (Hdr* h = static_cast<Hdr*>(chain_head); h; h = static_cast<Hdr*>(h->next)) {
        switch (h->type) {
            case XR_TYPE_SYSTEM_BODY_TRACKING_PROPERTIES_FB:
                if (emulate_body) reinterpret_cast<XrSystemBodyTrackingPropertiesFB*>(h)->supportsBodyTracking = 1;
                break;
            case XR_TYPE_SYSTEM_PROPERTIES_BODY_TRACKING_FULL_BODY_META:
                if (emulate_full_body) reinterpret_cast<XrSystemPropertiesBodyTrackingFullBodyMETA*>(h)->supportsFullBodyTracking = 1;
                break;
            case XR_TYPE_SYSTEM_FACE_TRACKING_PROPERTIES2_FB:
                if (emulate_face2) {
                    auto* p = reinterpret_cast<XrSystemFaceTrackingProperties2FB*>(h);
                    p->supportsVisualFaceTracking = 1;
                    p->supportsAudioFaceTracking = 1;
                }
                break;
            case XR_TYPE_SYSTEM_FACE_TRACKING_PROPERTIES_FB:
                if (emulate_face1) reinterpret_cast<XrSystemFaceTrackingPropertiesFB*>(h)->supportsFaceTracking = 1;
                break;
            case XR_TYPE_SYSTEM_EYE_TRACKING_PROPERTIES_FB:
                if (emulate_eye) reinterpret_cast<XrSystemEyeTrackingPropertiesFB*>(h)->supportsEyeTracking = 1;
                break;
            default: break;
        }
    }
}

uint64_t add_tracker(XrSession s, int kind, int joints) {
    std::lock_guard<std::mutex> lk(g_mu);
    uint64_t h = ++g_next_handle;
    g_trackers[h] = Tracker{s, kind, joints};
    refresh_needs_poses_locked();
    return h;
}

bool find_tracker(uint64_t h, int kind, Tracker& out) {
    std::lock_guard<std::mutex> lk(g_mu);
    auto it = g_trackers.find(h);
    if (it == g_trackers.end() || it->second.kind != kind) return false;
    out = it->second;
    return true;
}

XrResult destroy_tracker(uint64_t h, int kind) {
    if (h == XR_NULL_HANDLE) return XR_ERROR_HANDLE_INVALID;
    std::lock_guard<std::mutex> lk(g_mu);
    auto it = g_trackers.find(h);
    if (it == g_trackers.end() || it->second.kind != kind) return XR_ERROR_HANDLE_INVALID;
    g_trackers.erase(it);
    refresh_needs_poses_locked();
    return XR_SUCCESS;
}

float blink_weight() {
    float phase = float(now_ms() % 4200);
    return phase < 140.0f ? std::sin(kPi * phase / 140.0f) : 0.0f;
}

void fill_weights(float* w, uint32_t cap, uint32_t n, float* conf, uint32_t ccap) {
    if (w) {
        for (uint32_t i = 0; i < std::min(cap, n); ++i) w[i] = 0.0f;
        float b = blink_weight();
        if (cap > 13) { w[12] = b; w[13] = b; }
    }
    if (conf) for (uint32_t i = 0; i < std::min(ccap, 2u); ++i) conf[i] = 1.0f;
}

// ---- Hooked entry points ----
XrResult hook_create_body(XrSession s, const XrBodyTrackerCreateInfoFB* ci, XrBodyTrackerFB* out) {
    if (s == XR_NULL_HANDLE) return XR_ERROR_HANDLE_INVALID;
    if (!ci || !out || ci->type != XR_TYPE_BODY_TRACKER_CREATE_INFO_FB) return XR_ERROR_VALIDATION_FAILURE;
    int n;
    if (ci->bodyJointSet == XR_BODY_JOINT_SET_DEFAULT_FB) n = int(XR_BODY_JOINT_COUNT_FB);
    else if (ci->bodyJointSet == XR_BODY_JOINT_SET_FULL_BODY_META) n = int(XR_FULL_BODY_JOINT_COUNT_META);
    else return XR_ERROR_VALIDATION_FAILURE;
    *out = add_tracker(s, 0, n);
    return XR_SUCCESS;
}
XrResult hook_destroy_body(XrBodyTrackerFB t) { return destroy_tracker(t, 0); }

XrResult hook_get_skeleton(XrBodyTrackerFB t, XrBodySkeletonFB* sk) {
    if (!sk || sk->type != XR_TYPE_BODY_SKELETON_FB) return XR_ERROR_VALIDATION_FAILURE;
    Tracker tr;
    if (!find_tracker(t, 0, tr)) return XR_ERROR_HANDLE_INVALID;
    if (sk->jointCount < uint32_t(tr.joints)) return XR_ERROR_SIZE_INSUFFICIENT;
    if (!sk->joints) return XR_ERROR_VALIDATION_FAILURE;
    float height;
    { std::lock_guard<std::mutex> lk(g_mu); height = clamp_height(g_head.position.y); }
    const float s = height / 1.70f;
    V3 world[84]{};
    bool computed[84]{};
    auto compute_joint = [&](auto& self, int idx) -> V3 {
        if (idx < 0 || idx >= tr.joints) return v(0, 0, 0);
        if (computed[idx]) return world[idx];
        computed[idx] = true;  // Cycle guard
        const JointDef d = joint_def(idx);
        const V3 off = mul(v(d.x, d.y, d.z), s);
        world[idx] = (d.parent >= 0 && d.parent < tr.joints)
                         ? add(self(self, d.parent), off)
                         : off;
        return world[idx];
    };
    for (int i = 0; i < tr.joints; ++i) {
        const JointDef d = joint_def(i);
        const V3 pos = compute_joint(compute_joint, i);
        sk->joints[i].joint = i;
        sk->joints[i].parentJoint = d.parent;
        sk->joints[i].pose = pose(XrQuaternionf{0, 0, 0, 1}, pos);
    }
    sk->jointCount = uint32_t(tr.joints);
    return XR_SUCCESS;
}

XrResult hook_locate_body(XrBodyTrackerFB t, const XrBodyJointsLocateInfoFB* info, XrBodyJointLocationsFB* loc) {
    if (!info || !loc ||
        info->type != XR_TYPE_BODY_JOINTS_LOCATE_INFO_FB ||
        loc->type != XR_TYPE_BODY_JOINT_LOCATIONS_FB) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    Tracker tr;
    XrPosef head_snap{};
    XrPosef hand_snap[2]{};
    bool hand_valid_snap[2]{};
    XrSpace view_sp = XR_NULL_HANDLE;
    XrSpace head_ref_sp = XR_NULL_HANDLE;
    PFN_xrLocateSpace orig_locate = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_trackers.find(t);
        if (it == g_trackers.end() || it->second.kind != 0) return XR_ERROR_HANDLE_INVALID;
        tr = it->second;
        head_snap = g_head;
        hand_snap[0] = g_hand[0];
        hand_snap[1] = g_hand[1];
        hand_valid_snap[0] = g_hand_valid[0];
        hand_valid_snap[1] = g_hand_valid[1];
        view_sp = g_view_space;
        head_ref_sp = g_head_ref_space != XR_NULL_HANDLE
                          ? g_head_ref_space
                          : (g_stage_space != XR_NULL_HANDLE ? g_stage_space : g_local_space);
        orig_locate = g_orig_locate_space;
    }
    if (loc->jointCount < uint32_t(tr.joints)) return XR_ERROR_SIZE_INSUFFICIENT;
    if (!loc->jointLocations) return XR_ERROR_VALIDATION_FAILURE;

    Body b;
    solve_body(b, head_snap, hand_snap, hand_valid_snap, clamp_height(head_snap.position.y));

    bool apply_xform = false;
    XrPosef world_to_base{{0, 0, 0, 1}, {0, 0, 0}};
    if (info->baseSpace != XR_NULL_HANDLE && info->baseSpace == view_sp) {
        world_to_base = pose_invert(head_snap);
        apply_xform = true;
    } else if (info->baseSpace != XR_NULL_HANDLE && head_ref_sp != XR_NULL_HANDLE &&
               info->baseSpace != head_ref_sp && orig_locate != nullptr) {
        XrSpaceLocation base_loc{XR_TYPE_SPACE_LOCATION, nullptr, 0, {}};
        constexpr XrSpaceLocationFlags kValidBits =
            XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
        if (orig_locate(info->baseSpace, head_ref_sp, info->time, &base_loc) == XR_SUCCESS &&
            (base_loc.locationFlags & kValidBits) == kValidBits) {
            world_to_base = pose_invert(base_loc.pose);
            apply_xform = true;
        }
    }

    const XrSpaceLocationFlags all = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT |
                                     XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    for (int i = 0; i < tr.joints; ++i) {
        loc->jointLocations[i].locationFlags = all;
        const XrPosef jp = pose(b.rot[i], b.pos[i]);
        loc->jointLocations[i].pose = apply_xform ? pose_compose(world_to_base, jp) : jp;
    }
    loc->isActive = 1;
    loc->confidence = 1.0f;
    loc->jointCount = uint32_t(tr.joints);
    loc->skeletonChangedCount = 0;
    loc->time = info->time;
    return XR_SUCCESS;
}

bool valid_body_handle_for_meta(XrBodyTrackerFB t) {
    if (t == XR_NULL_HANDLE) return false;
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_nat_body) return true;
    auto it = g_trackers.find(t);
    return it != g_trackers.end() && it->second.kind == 0;
}

XrResult hook_body_fidelity(XrBodyTrackerFB t, int32_t) {
    return valid_body_handle_for_meta(t) ? XR_SUCCESS : XR_ERROR_HANDLE_INVALID;
}
XrResult hook_body_calib_suggest(XrBodyTrackerFB t, const void* calib_info) {
    if (!valid_body_handle_for_meta(t)) return XR_ERROR_HANDLE_INVALID;
    if (!calib_info) return XR_ERROR_VALIDATION_FAILURE;
    return XR_SUCCESS;
}
XrResult hook_body_calib_reset(XrBodyTrackerFB t) {
    return valid_body_handle_for_meta(t) ? XR_SUCCESS : XR_ERROR_HANDLE_INVALID;
}

XrResult hook_create_face2(XrSession s, const XrFaceTrackerCreateInfo2FB* ci, XrFaceTracker2FB* out) {
    if (s == XR_NULL_HANDLE) return XR_ERROR_HANDLE_INVALID;
    if (!ci || !out || ci->type != XR_TYPE_FACE_TRACKER_CREATE_INFO2_FB) return XR_ERROR_VALIDATION_FAILURE;
    *out = add_tracker(s, 1, 0);
    return XR_SUCCESS;
}
XrResult hook_destroy_face2(XrFaceTracker2FB t) { return destroy_tracker(t, 1); }
XrResult hook_weights2(XrFaceTracker2FB t, const XrFaceExpressionInfo2FB* info, XrFaceExpressionWeights2FB* w) {
    if (!info || !w ||
        info->type != XR_TYPE_FACE_EXPRESSION_INFO2_FB ||
        w->type != XR_TYPE_FACE_EXPRESSION_WEIGHTS2_FB) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    Tracker tr;
    if (!find_tracker(t, 1, tr)) return XR_ERROR_HANDLE_INVALID;
    if (w->weightCount < XR_FACE_EXPRESSION2_COUNT_FB || w->confidenceCount < XR_FACE_CONFIDENCE2_COUNT_FB)
        return XR_ERROR_SIZE_INSUFFICIENT;
    if (!w->weights || !w->confidences) return XR_ERROR_VALIDATION_FAILURE;
    fill_weights(w->weights, w->weightCount, XR_FACE_EXPRESSION2_COUNT_FB, w->confidences, w->confidenceCount);
    w->isValid = 1;
    w->isEyeFollowingBlendshapesValid = 1;
    w->dataSource = XR_FACE_TRACKING_DATA_SOURCE2_VISUAL_FB;
    w->time = info->time;
    return XR_SUCCESS;
}

XrResult hook_create_face1(XrSession s, const XrFaceTrackerCreateInfoFB* ci, XrFaceTrackerFB* out) {
    if (s == XR_NULL_HANDLE) return XR_ERROR_HANDLE_INVALID;
    if (!ci || !out || ci->type != XR_TYPE_FACE_TRACKER_CREATE_INFO_FB) return XR_ERROR_VALIDATION_FAILURE;
    *out = add_tracker(s, 2, 0);
    return XR_SUCCESS;
}
XrResult hook_destroy_face1(XrFaceTrackerFB t) { return destroy_tracker(t, 2); }
XrResult hook_weights1(XrFaceTrackerFB t, const XrFaceExpressionInfoFB* info, XrFaceExpressionWeightsFB* w) {
    if (!info || !w ||
        info->type != XR_TYPE_FACE_EXPRESSION_INFO_FB ||
        w->type != XR_TYPE_FACE_EXPRESSION_WEIGHTS_FB) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    Tracker tr;
    if (!find_tracker(t, 2, tr)) return XR_ERROR_HANDLE_INVALID;
    if (w->weightCount < XR_FACE_EXPRESSION_COUNT_FB || w->confidenceCount < XR_FACE_CONFIDENCE_COUNT_FB)
        return XR_ERROR_SIZE_INSUFFICIENT;
    if (!w->weights || !w->confidences) return XR_ERROR_VALIDATION_FAILURE;
    fill_weights(w->weights, w->weightCount, XR_FACE_EXPRESSION_COUNT_FB, w->confidences, w->confidenceCount);
    w->status.isValid = 1;
    w->status.isEyeFollowingBlendshapesValid = 1;
    w->time = info->time;
    return XR_SUCCESS;
}

XrResult hook_create_eye(XrSession s, const XrEyeTrackerCreateInfoFB* ci, XrEyeTrackerFB* out) {
    if (s == XR_NULL_HANDLE) return XR_ERROR_HANDLE_INVALID;
    if (!ci || !out || ci->type != XR_TYPE_EYE_TRACKER_CREATE_INFO_FB) return XR_ERROR_VALIDATION_FAILURE;
    *out = add_tracker(s, 3, 0);
    return XR_SUCCESS;
}
XrResult hook_destroy_eye(XrEyeTrackerFB t) { return destroy_tracker(t, 3); }
XrResult hook_get_gazes(XrEyeTrackerFB t, const XrEyeGazesInfoFB* info, XrEyeGazesFB* g) {
    if (!info || !g ||
        info->type != XR_TYPE_EYE_GAZES_INFO_FB ||
        g->type != XR_TYPE_EYE_GAZES_FB) {
        return XR_ERROR_VALIDATION_FAILURE;
    }
    XrPosef head;
    XrSpace view_sp = XR_NULL_HANDLE;
    XrSpace head_ref_sp = XR_NULL_HANDLE;
    PFN_xrLocateSpace orig_locate = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_trackers.find(t);
        if (it == g_trackers.end() || it->second.kind != 3) return XR_ERROR_HANDLE_INVALID;
        head = g_head;
        view_sp = g_view_space;
        head_ref_sp = g_head_ref_space != XR_NULL_HANDLE
                          ? g_head_ref_space
                          : (g_stage_space != XR_NULL_HANDLE ? g_stage_space : g_local_space);
        orig_locate = g_orig_locate_space;
    }
    XrPosef head_in_base = head;
    if (info->baseSpace != XR_NULL_HANDLE && info->baseSpace == view_sp) {
        head_in_base = XrPosef{{0, 0, 0, 1}, {0, 0, 0}};
    } else if (info->baseSpace != XR_NULL_HANDLE && head_ref_sp != XR_NULL_HANDLE &&
               info->baseSpace != head_ref_sp && orig_locate != nullptr) {
        XrSpaceLocation base_loc{XR_TYPE_SPACE_LOCATION, nullptr, 0, {}};
        constexpr XrSpaceLocationFlags kValidBits =
            XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
        if (orig_locate(info->baseSpace, head_ref_sp, info->time, &base_loc) == XR_SUCCESS &&
            (base_loc.locationFlags & kValidBits) == kValidBits) {
            head_in_base = pose_compose(pose_invert(base_loc.pose), head);
        }
    }
    for (int i = 0; i < 2; ++i) {
        float x = i == 0 ? -0.032f : 0.032f;
        g->gaze[i].isValid = 1;
        g->gaze[i].gazePose = pose(head_in_base.orientation,
                                    add(head_in_base.position, rotate(head_in_base.orientation, v(x, 0, 0))));
        g->gaze[i].gazeConfidence = 1.0f;
    }
    g->time = info->time;
    return XR_SUCCESS;
}

}  // namespace

void xr_social_tracking_apply_config(const PackageConfig& cfg) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_emulate = cfg.emulate_social_tracking;
    refresh_needs_poses_locked();
}

void xr_social_tracking_on_instance_created(XrInstance instance, PFN_xrGetInstanceProcAddr gipa, bool native_body,
                                            bool native_face2, bool native_face1, bool native_eye,
                                            bool native_full_body, bool native_body_fidelity,
                                            bool native_body_calibration) {
    PFN_xrLocateSpace orig_locate = nullptr;
    if (gipa && instance != XR_NULL_HANDLE) {
        PFN_xrVoidFunction fn = nullptr;
        if (gipa(instance, "xrLocateSpace", &fn) == XR_SUCCESS && fn) {
            orig_locate = reinterpret_cast<PFN_xrLocateSpace>(fn);
        }
    }
    std::lock_guard<std::mutex> lk(g_mu);
    g_nat_body = native_body;
    g_nat_full_body = native_full_body;
    g_nat_body_fidelity = native_body_fidelity;
    g_nat_body_calibration = native_body_calibration;
    g_nat_face2 = native_face2;
    g_nat_face1 = native_face1;
    g_nat_eye = native_eye;
    g_orig_locate_space = orig_locate;
    g_view_space = XR_NULL_HANDLE;
    g_stage_space = XR_NULL_HANDLE;
    g_local_space = XR_NULL_HANDLE;
    g_head_ref_space = XR_NULL_HANDLE;
    g_trackers.clear();
    refresh_needs_poses_locked();
    PQB_INFO(kLogTag, "social tracking: emulate=%d native body=%d full=%d fid=%d cal=%d face2=%d face1=%d eye=%d",
             int(g_emulate), int(native_body), int(native_full_body), int(native_body_fidelity),
             int(native_body_calibration), int(native_face2), int(native_face1), int(native_eye));
}

void xr_social_tracking_on_instance_destroyed() {
    std::lock_guard<std::mutex> lk(g_mu);
    g_trackers.clear();
    g_nat_body = g_nat_full_body = g_nat_body_fidelity = g_nat_body_calibration = false;
    g_nat_face2 = g_nat_face1 = g_nat_eye = false;
    g_orig_locate_space = nullptr;
    g_view_space = XR_NULL_HANDLE;
    g_stage_space = XR_NULL_HANDLE;
    g_local_space = XR_NULL_HANDLE;
    g_head_ref_space = XR_NULL_HANDLE;
    g_head = XrPosef{{0, 0, 0, 1}, {0, 1.70f, 0}};
    g_hand_valid[0] = g_hand_valid[1] = false;
    refresh_needs_poses_locked();
}

void xr_social_tracking_on_session_destroyed(XrSession session) {
    std::lock_guard<std::mutex> lk(g_mu);
    for (auto it = g_trackers.begin(); it != g_trackers.end();) {
        if (it->second.session == session) it = g_trackers.erase(it);
        else ++it;
    }
    g_view_space = XR_NULL_HANDLE;
    g_stage_space = XR_NULL_HANDLE;
    g_local_space = XR_NULL_HANDLE;
    g_head_ref_space = XR_NULL_HANDLE;
    refresh_needs_poses_locked();
}

void xr_social_tracking_set_spaces(XrSpace view_space, XrSpace stage_space, XrSpace local_space) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_view_space = view_space;
    g_stage_space = stage_space;
    g_local_space = local_space;
}

bool xr_social_tracking_needs_poses() {
    return g_needs_poses.load(std::memory_order_acquire);
}

void xr_social_tracking_update_poses(const XrPosef& head_pose, bool head_valid, const XrPosef& left_hand,
                                     bool left_valid, const XrPosef& right_hand, bool right_valid,
                                     XrSpace head_ref_space) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (head_valid && finite3(head_pose.position)) {
        g_head = head_pose;
        if (head_ref_space != XR_NULL_HANDLE) {
            g_head_ref_space = head_ref_space;
        }
    }
    g_hand_valid[0] = left_valid && finite3(left_hand.position);
    g_hand_valid[1] = right_valid && finite3(right_hand.position);
    if (g_hand_valid[0]) g_hand[0] = left_hand;
    if (g_hand_valid[1]) g_hand[1] = right_hand;
}

void xr_social_tracking_fill_system_properties(void* chain) {
    if (!chain) return;
    bool em;
    bool nb, nfb, nf2, nf1, ne;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        em = g_emulate;
        nb = g_nat_body;
        nfb = g_nat_full_body;
        nf2 = g_nat_face2;
        nf1 = g_nat_face1;
        ne = g_nat_eye;
    }
    if (!em) return;
    fill_nat_flag(chain, !nb, !nfb, !nf2, !nf1, !ne);
}

void* xr_social_tracking_get_proc_addr(const char* name, void* orig_fn) {
    if (!name) return nullptr;
    bool em, nb, nf2, nf1, ne, nfid, ncal;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        em = g_emulate;
        nb = g_nat_body;
        nf2 = g_nat_face2;
        nf1 = g_nat_face1;
        ne = g_nat_eye;
        nfid = g_nat_body_fidelity;
        ncal = g_nat_body_calibration;
    }
    struct E { const char* n; void* fn; int fam; };
    static const E table[] = {
        {"xrCreateBodyTrackerFB", (void*)&hook_create_body, 0},
        {"xrDestroyBodyTrackerFB", (void*)&hook_destroy_body, 0},
        {"xrGetBodySkeletonFB", (void*)&hook_get_skeleton, 0},
        {"xrLocateBodyJointsFB", (void*)&hook_locate_body, 0},
        {"xrRequestBodyTrackingFidelityMETA", (void*)&hook_body_fidelity, 4},
        {"xrSuggestBodyTrackingCalibrationOverrideMETA", (void*)&hook_body_calib_suggest, 5},
        {"xrResetBodyTrackingCalibrationMETA", (void*)&hook_body_calib_reset, 5},
        {"xrCreateFaceTracker2FB", (void*)&hook_create_face2, 1},
        {"xrDestroyFaceTracker2FB", (void*)&hook_destroy_face2, 1},
        {"xrGetFaceExpressionWeights2FB", (void*)&hook_weights2, 1},
        {"xrCreateFaceTrackerFB", (void*)&hook_create_face1, 2},
        {"xrDestroyFaceTrackerFB", (void*)&hook_destroy_face1, 2},
        {"xrGetFaceExpressionWeightsFB", (void*)&hook_weights1, 2},
        {"xrCreateEyeTrackerFB", (void*)&hook_create_eye, 3},
        {"xrDestroyEyeTrackerFB", (void*)&hook_destroy_eye, 3},
        {"xrGetEyeGazesFB", (void*)&hook_get_gazes, 3},
    };
    for (const E& e : table) {
        if (std::strcmp(e.n, name) != 0) continue;
        bool native = false;
        switch (e.fam) {
            case 0: native = nb; break;
            case 1: native = nf2; break;
            case 2: native = nf1; break;
            case 3: native = ne; break;
            case 4: native = nfid; break;
            case 5: native = ncal; break;
            default: break;
        }
        if (native) return orig_fn;       // Native-First
        if (em) return e.fn;              // procedural fallback
        return nullptr;
    }
    return nullptr;
}

void xr_social_solve_two_bone_ik(const XrVector3f& shoulder, const XrVector3f& target_wrist, const XrVector3f& pole_dir,
                                 float upper_len, float lower_len, XrVector3f& out_elbow, XrVector3f& out_wrist) {
    solve_ik(shoulder, target_wrist, pole_dir, upper_len, lower_len, out_elbow, out_wrist);
}

}  // namespace pqb
