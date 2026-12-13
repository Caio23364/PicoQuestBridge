// XR hand tracking: XR_EXT_hand_tracking (native-first, optional controller
// synthesis), XR_FB_hand_tracking_aim, _capsules and _mesh.
#include "xr_hand_tracking.hpp"

#include "logger.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace pqb {
namespace {

constexpr const char* TAG = "HandTracking";
constexpr uint32_t kJoints = 26;
constexpr uint32_t kVertsPerJoint = 4;
constexpr uint32_t kMeshVerts = kJoints * kVertsPerJoint;

using PFN_create = XrResult (*)(XrSession, const XrHandTrackerCreateInfoEXT*, XrHandTrackerEXT*);
using PFN_destroy = XrResult (*)(XrHandTrackerEXT);
using PFN_locate = XrResult (*)(XrHandTrackerEXT, const XrHandJointsLocateInfoEXT*,
                                XrHandJointLocationsEXT*);
using PFN_mesh = XrResult (*)(XrHandTrackerEXT, XrHandTrackingMeshFB*);

struct BaseOut {
    XrStructureType type;
    void* next;
};

struct Tracker {
    XrHandTrackerEXT handle;
    XrSession session;
    XrHandEXT hand;
    bool native;
};

struct CtrlState {
    XrPosef pose{{0, 0, 0, 1}, {0, 0, 0}};
    bool valid = false;
    float trigger = 0, grip = 0;
};

struct AimSmooth {
    bool init = false;
    XrPosef pose{{0, 0, 0, 1}, {0, 0, 0}};
};

struct State {
    std::mutex mu;
    bool emulate = true;
    bool fallback = false;
    std::atomic<bool> fallback_atomic{false};
    bool native_ext = false, native_aim = false, native_caps = false, native_mesh = false;
    PFN_create n_create = nullptr;
    PFN_destroy n_destroy = nullptr;
    PFN_locate n_locate = nullptr;
    PFN_mesh n_mesh = nullptr;
    std::vector<Tracker> trackers;
    uint64_t next_handle = 0x5051480000ULL;
    CtrlState ctrl[2];
    AimSmooth aim[2];
};

State& S() {
    static State s;
    return s;
}

// ---------------------------------------------------------------- math ----
XrQuaternionf qmul(const XrQuaternionf& a, const XrQuaternionf& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
XrQuaternionf qconj(const XrQuaternionf& q) { return {-q.x, -q.y, -q.z, q.w}; }
XrVector3f qrot(const XrQuaternionf& q, const XrVector3f& v) {
    const float tx = 2.0f * (q.y * v.z - q.z * v.y);
    const float ty = 2.0f * (q.z * v.x - q.x * v.z);
    const float tz = 2.0f * (q.x * v.y - q.y * v.x);
    return {v.x + q.w * tx + (q.y * tz - q.z * ty),
            v.y + q.w * ty + (q.z * tx - q.x * tz),
            v.z + q.w * tz + (q.x * ty - q.y * tx)};
}
XrQuaternionf qnorm(XrQuaternionf q) {
    float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n < 1e-6f) return {0, 0, 0, 1};
    return {q.x / n, q.y / n, q.z / n, q.w / n};
}
float clamp01(float x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }
float smoothstep(float e0, float e1, float x) {  // works for e0 > e1 (inverted)
    float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3 - 2 * t);
}
float dist(const XrVector3f& a, const XrVector3f& b) {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// ---------------------------------------------------- rest/curl skeleton ----
struct Local {
    XrVector3f pos[kJoints];
    XrQuaternionf rot[kJoints];
};

const int8_t kParents[kJoints] = {-1, 0, 1, 2, 3, 4, 1, 6, 7, 8, 9, 1, 11, 12, 13, 14,
                                  1, 16, 17, 18, 19, 1, 21, 22, 23, 24};

float joint_radius(uint32_t j) {
    if (j == 0) return 0.032f;
    if (j == 1) return 0.022f;
    uint32_t k = (j < 6) ? (j - 2) : ((j - 6) % 5);
    static const float r[5] = {0.012f, 0.010f, 0.009f, 0.008f, 0.006f};
    return r[std::min<uint32_t>(k, 4)];
}

// Builds wrist-space joint transforms. curl[0..4] = thumb, index..little in [0,1].
void build_hand(bool left, const float curl[5], Local& out) {
    const float s = left ? -1.f : 1.f;
    out.pos[1] = {0, 0, 0};
    out.rot[1] = {0, 0, 0, 1};
    out.pos[0] = {0, 0, -0.04f};
    out.rot[0] = {0, 0, 0, 1};
    // Thumb: joints 2..5 (no intermediate).
    {
        XrVector3f dir{s * 0.5f, -0.1f, -0.85f};
        float n = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
        dir = {dir.x / n, dir.y / n, dir.z / n};
        const float len[3] = {0.04f, 0.032f, 0.028f};
        const float ang[3] = {0.f, curl[0] * 0.5f, curl[0] * 1.2f};
        XrVector3f p{s * 0.02f, -0.005f, -0.01f};
        out.pos[2] = p;
        out.rot[2] = {0, 0, 0, 1};
        for (int i = 0; i < 3; ++i) {
            // Bend the direction toward the palm (-y) by ang[i].
            XrVector3f d{dir.x * std::cos(ang[i]), dir.y * std::cos(ang[i]) - std::sin(ang[i]) * 0.8f,
                         dir.z * std::cos(ang[i])};
            p = {p.x + d.x * len[i], p.y + d.y * len[i], p.z + d.z * len[i]};
            out.pos[3 + i] = p;
            out.rot[3 + i] = qnorm({-std::sin(ang[i] * 0.5f), 0, 0, std::cos(ang[i] * 0.5f)});
        }
    }
    const float xoff[4] = {0.0225f, 0.0075f, -0.0075f, -0.0225f};
    const float mcLen[4] = {0.075f, 0.078f, 0.072f, 0.064f};
    for (int f = 0; f < 4; ++f) {
        const int b = 6 + 5 * f;
        const float c = curl[1 + f];
        const float seg[3] = {0.045f, 0.026f, 0.02f};
        float a = 0;
        out.pos[b] = {s * xoff[f], 0.f, -0.01f};
        out.rot[b] = {0, 0, 0, 1};
        float prox_z = -0.01f - mcLen[f] * 0.5f;
        XrVector3f p{s * xoff[f], 0.f, -0.01f - mcLen[f]};
        (void)prox_z;
        out.pos[b + 1] = p;
        out.rot[b + 1] = qnorm({-std::sin(0.6f * c), 0, 0, std::cos(0.6f * c)});
        a = c * 1.2f;
        const float step[3] = {a, a + c * 1.5f, a + c * 1.5f + c * 0.8f};
        for (int i = 0; i < 3; ++i) {
            const float ang = step[i];
            p = {p.x, p.y - std::sin(ang) * seg[i], p.z - std::cos(ang) * seg[i]};
            out.pos[b + 2 + i] = p;
            out.rot[b + 2 + i] = qnorm({-std::sin(ang * 0.5f), 0, 0, std::cos(ang * 0.5f)});
        }
    }
}

bool is_left(XrHandEXT h) { return h == XR_HAND_LEFT_EXT; }

// ------------------------------------------------------ chain utilities ----
template <typename T>
T* find_in_chain(void* next, XrStructureType type) {
    for (auto* b = static_cast<BaseOut*>(next); b; b = static_cast<BaseOut*>(b->next))
        if (b->type == type) return reinterpret_cast<T*>(b);
    return nullptr;
}

// -------------------------------------------------------- derived data ----
void fill_aim(AimSmooth& sm, const XrHandJointLocationsEXT* loc, XrHandTrackingAimStateFB* aim) {
    aim->status = 0;
    aim->pinchStrengthIndex = aim->pinchStrengthMiddle = 0;
    aim->pinchStrengthRing = aim->pinchStrengthLittle = 0;
    if (!loc->isActive || loc->jointCount < kJoints || !loc->jointLocations) {
        aim->aimPose = {{0, 0, 0, 1}, {0, 0, 0}};
        sm.init = false;
        return;
    }
    const auto* j = loc->jointLocations;
    const bool thumb_valid =
        (j[XR_HAND_JOINT_THUMB_TIP_EXT].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0;
    const XrVector3f& thumb = j[XR_HAND_JOINT_THUMB_TIP_EXT].pose.position;
    auto pinch = [&](XrHandJointEXT tip) -> float {
        if (!thumb_valid || (j[tip].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) == 0) {
            return 0.0f;
        }
        return smoothstep(0.055f, 0.015f, dist(thumb, j[tip].pose.position));
    };
    aim->pinchStrengthIndex = pinch(XR_HAND_JOINT_INDEX_TIP_EXT);
    aim->pinchStrengthMiddle = pinch(XR_HAND_JOINT_MIDDLE_TIP_EXT);
    aim->pinchStrengthRing = pinch(XR_HAND_JOINT_RING_TIP_EXT);
    aim->pinchStrengthLittle = pinch(XR_HAND_JOINT_LITTLE_TIP_EXT);
    aim->status = XR_HAND_TRACKING_AIM_COMPUTED_BIT_FB;
    if (aim->pinchStrengthIndex > 0.8f) aim->status |= XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB;
    if (aim->pinchStrengthMiddle > 0.8f) aim->status |= XR_HAND_TRACKING_AIM_MIDDLE_PINCHING_BIT_FB;
    if (aim->pinchStrengthRing > 0.8f) aim->status |= XR_HAND_TRACKING_AIM_RING_PINCHING_BIT_FB;
    if (aim->pinchStrengthLittle > 0.8f) aim->status |= XR_HAND_TRACKING_AIM_LITTLE_PINCHING_BIT_FB;

    const XrSpaceLocationFlags wrist_req =
        XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
    if ((j[XR_HAND_JOINT_WRIST_EXT].locationFlags & wrist_req) != wrist_req ||
        (j[XR_HAND_JOINT_INDEX_PROXIMAL_EXT].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) == 0) {
        aim->aimPose = {{0, 0, 0, 1}, {0, 0, 0}};
        sm.init = false;
        return;
    }

    aim->status |= XR_HAND_TRACKING_AIM_VALID_BIT_FB;

    // Aim origin: between index proximal and wrist, orientation from the wrist.
    XrPosef target;
    const XrPosef& wrist = j[XR_HAND_JOINT_WRIST_EXT].pose;
    const XrVector3f& ip = j[XR_HAND_JOINT_INDEX_PROXIMAL_EXT].pose.position;
    target.position = {(wrist.position.x + ip.x) * 0.5f, (wrist.position.y + ip.y) * 0.5f,
                       (wrist.position.z + ip.z) * 0.5f};
    target.orientation = wrist.orientation;
    if (!sm.init) {
        sm.pose = target;
        sm.init = true;
    } else {
        const float a = 0.5f;
        XrQuaternionf q = sm.pose.orientation, t = target.orientation;
        if (q.x * t.x + q.y * t.y + q.z * t.z + q.w * t.w < 0) t = {-t.x, -t.y, -t.z, -t.w};
        sm.pose.orientation = qnorm({q.x + (t.x - q.x) * a, q.y + (t.y - q.y) * a,
                                     q.z + (t.z - q.z) * a, q.w + (t.w - q.w) * a});
        sm.pose.position = {sm.pose.position.x + (target.position.x - sm.pose.position.x) * a,
                            sm.pose.position.y + (target.position.y - sm.pose.position.y) * a,
                            sm.pose.position.z + (target.position.z - sm.pose.position.z) * a};
    }
    aim->aimPose = sm.pose;
}

void fill_capsules(const XrHandJointLocationsEXT* loc, XrHandTrackingCapsulesStateFB* caps) {
    std::memset(caps->capsules, 0, sizeof(caps->capsules));
    if (!loc->jointLocations || loc->jointCount < kJoints) return;
    const auto* j = loc->jointLocations;
    uint32_t n = 0;
    auto add = [&](uint32_t a, uint32_t b) {
        if (n >= XR_HAND_TRACKING_CAPSULE_COUNT_FB) return;
        XrHandCapsuleFB& c = caps->capsules[n++];
        XrQuaternionf inv = qconj(j[a].pose.orientation);
        XrVector3f d{j[b].pose.position.x - j[a].pose.position.x,
                     j[b].pose.position.y - j[a].pose.position.y,
                     j[b].pose.position.z - j[a].pose.position.z};
        c.points[0] = {0, 0, 0};
        c.points[1] = qrot(inv, d);
        c.radius = j[a].radius > 0 ? j[a].radius : joint_radius(a);
        c.joint = static_cast<XrHandJointEXT>(a);
    };
    add(2, 3);
    add(3, 4);
    add(4, 5);  // thumb: 3
    for (uint32_t f = 0; f < 4; ++f) {
        uint32_t b = 6 + 5 * f;
        for (uint32_t i = 0; i < 4; ++i) add(b + i, b + i + 1);  // 16
    }
}

// ------------------------------------------------------------- synthesis ----
void synth_locate(const Tracker& t, const CtrlState& c, XrHandJointLocationsEXT* loc) {
    if (!c.valid) {
        loc->isActive = XR_FALSE;
        for (uint32_t i = 0; i < loc->jointCount && loc->jointLocations; ++i)
            loc->jointLocations[i] = {0, {{0, 0, 0, 1}, {0, 0, 0}}, 0.f};
        return;
    }
    const float curl[5] = {std::max(c.trigger, c.grip) * 0.5f, clamp01(c.trigger), clamp01(c.grip),
                           clamp01(c.grip), clamp01(c.grip)};
    Local l;
    build_hand(is_left(t.hand), curl, l);
    loc->isActive = XR_TRUE;
    const XrSpaceLocationFlags f = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
                                   XR_SPACE_LOCATION_POSITION_VALID_BIT |
                                   XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT |
                                   XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    const uint32_t n = std::min<uint32_t>(loc->jointCount, kJoints);
    for (uint32_t i = 0; i < n && loc->jointLocations; ++i) {
        XrVector3f w = qrot(c.pose.orientation, l.pos[i]);
        XrHandJointLocationEXT& o = loc->jointLocations[i];
        o.locationFlags = f;
        o.pose.position = {c.pose.position.x + w.x, c.pose.position.y + w.y, c.pose.position.z + w.z};
        o.pose.orientation = qnorm(qmul(c.pose.orientation, l.rot[i]));
        o.radius = joint_radius(i);
    }
}

// -------------------------------------------------------------- the mesh ----
XrResult synth_mesh(XrHandEXT hand, XrHandTrackingMeshFB* m) {
    const bool left = is_left(hand);
    const float zero[5] = {0, 0, 0, 0, 0};
    Local l;
    build_hand(left, zero, l);
    constexpr uint32_t kIdx = (kJoints - 1) * kVertsPerJoint * 6;

    if (m->jointCapacityInput != 0 && m->jointCapacityInput < kJoints) return XR_ERROR_SIZE_INSUFFICIENT;
    if (m->vertexCapacityInput != 0 && m->vertexCapacityInput < kMeshVerts) return XR_ERROR_SIZE_INSUFFICIENT;
    if (m->indexCapacityInput != 0 && m->indexCapacityInput < kIdx) return XR_ERROR_SIZE_INSUFFICIENT;
    m->jointCountOutput = kJoints;
    m->vertexCountOutput = kMeshVerts;
    m->indexCountOutput = kIdx;

    if (m->jointCapacityInput != 0) {
        for (uint32_t j = 0; j < kJoints; ++j) {
            if (m->jointBindPoses) m->jointBindPoses[j] = {l.rot[j], l.pos[j]};
            if (m->jointRadii) m->jointRadii[j] = joint_radius(j);
            if (m->jointParents) m->jointParents[j] = kParents[j];
        }
    }
    if (m->vertexCapacityInput != 0) {
        static const float ox[4] = {1, 0, -1, 0}, oy[4] = {0, 1, 0, -1};
        for (uint32_t j = 0; j < kJoints; ++j) {
            for (uint32_t k = 0; k < kVertsPerJoint; ++k) {
                const uint32_t v = j * kVertsPerJoint + k;
                const float r = joint_radius(j);
                if (m->vertexPositions)
                    m->vertexPositions[v] = {l.pos[j].x + ox[k] * r, l.pos[j].y + oy[k] * r, l.pos[j].z};
                if (m->vertexNormals) m->vertexNormals[v] = {ox[k], oy[k], 0.f};
                if (m->vertexUVs) m->vertexUVs[v] = {k / 4.f, j / float(kJoints - 1)};
                if (m->vertexBlendIndices) m->vertexBlendIndices[v] = {int16_t(j), 0, 0, 0};
                if (m->vertexBlendWeights) m->vertexBlendWeights[v] = {1.f, 0.f, 0.f, 0.f};
            }
        }
    }
    if (m->indexCapacityInput != 0 && m->indices) {
        uint32_t n = 0;
        for (uint32_t j = 0; j < kJoints; ++j) {
            if (kParents[j] < 0) continue;
            const uint32_t p = uint32_t(kParents[j]);
            for (uint32_t k = 0; k < kVertsPerJoint; ++k) {
                const int16_t a = int16_t(p * 4 + k), b = int16_t(p * 4 + (k + 1) % 4);
                const int16_t c = int16_t(j * 4 + k), d = int16_t(j * 4 + (k + 1) % 4);
                const int16_t t[6] = {a, b, c, b, d, c};
                for (int i = 0; i < 6; i += 3) {
                    // Mirrored left hand: reverse winding.
                    m->indices[n++] = t[i];
                    m->indices[n++] = left ? t[i + 2] : t[i + 1];
                    m->indices[n++] = left ? t[i + 1] : t[i + 2];
                }
            }
        }
    }
    return XR_SUCCESS;
}

// -------------------------------------------------------------- wrappers ----
bool find_tracker(XrHandTrackerEXT h, Tracker& out) {
    State& g = S();
    std::lock_guard<std::mutex> lk(g.mu);
    for (const auto& t : g.trackers)
        if (t.handle == h) {
            out = t;
            return true;
        }
    return false;
}

XrResult hook_create(XrSession session, const XrHandTrackerCreateInfoEXT* info, XrHandTrackerEXT* out) {
    State& g = S();
    if (!info || !out || info->type != XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT) return XR_ERROR_VALIDATION_FAILURE;
    if (info->hand != XR_HAND_LEFT_EXT && info->hand != XR_HAND_RIGHT_EXT) return XR_ERROR_VALIDATION_FAILURE;
    PFN_create nc;
    bool fb;
    {
        std::lock_guard<std::mutex> lk(g.mu);
        nc = g.native_ext ? g.n_create : nullptr;
        fb = g.fallback;
    }
    if (nc) {
        XrHandTrackerEXT h = XR_NULL_HANDLE;
        XrResult r = nc(session, info, &h);
        if (r >= 0 && h != XR_NULL_HANDLE) {
            std::lock_guard<std::mutex> lk(g.mu);
            g.trackers.push_back({h, session, info->hand, true});
            *out = h;
            return r;
        }
        if (!fb) return r;
    } else if (!fb) {
        return XR_ERROR_FEATURE_UNSUPPORTED;
    }
    std::lock_guard<std::mutex> lk(g.mu);
    XrHandTrackerEXT h = ++g.next_handle;
    g.trackers.push_back({h, session, info->hand, false});
    *out = h;
    PQB_INFO(TAG, "Synthesized hand tracker %llu (hand=%d)", (unsigned long long)h, (int)info->hand);
    return XR_SUCCESS;
}

XrResult hook_destroy(XrHandTrackerEXT h) {
    State& g = S();
    Tracker t{};
    PFN_destroy nd;
    {
        std::lock_guard<std::mutex> lk(g.mu);
        auto it = std::find_if(g.trackers.begin(), g.trackers.end(),
                               [&](const Tracker& x) { return x.handle == h; });
        if (it == g.trackers.end()) return XR_ERROR_HANDLE_INVALID;
        t = *it;
        g.trackers.erase(it);
        nd = g.n_destroy;
    }
    if (t.native && nd) return nd(h);
    return XR_SUCCESS;
}

XrResult hook_locate(XrHandTrackerEXT h, const XrHandJointsLocateInfoEXT* info,
                     XrHandJointLocationsEXT* loc) {
    State& g = S();
    if (!info || !loc || loc->type != XR_TYPE_HAND_JOINT_LOCATIONS_EXT) return XR_ERROR_VALIDATION_FAILURE;
    if (loc->jointCount < kJoints || !loc->jointLocations) return XR_ERROR_VALIDATION_FAILURE;

    Tracker t{};
    PFN_locate nl = nullptr;
    bool na = false, nc = false, nm = false, em = false;
    CtrlState ctrl_snap{};
    AimSmooth aim_snap{};
    {
        std::lock_guard<std::mutex> lk(g.mu);
        auto it = std::find_if(g.trackers.begin(), g.trackers.end(),
                               [&](const Tracker& x) { return x.handle == h; });
        if (it == g.trackers.end()) return XR_ERROR_HANDLE_INVALID;
        t = *it;
        nl = g.n_locate;
        na = g.native_aim;
        nc = g.native_caps;
        nm = g.native_mesh;
        em = g.emulate;
        const int hi = is_left(t.hand) ? 0 : 1;
        ctrl_snap = g.ctrl[hi];
        aim_snap = g.aim[hi];
    }

    XrResult r = XR_SUCCESS;
    if (t.native) {
        if (!nl) return XR_ERROR_FUNCTION_UNSUPPORTED;

        // Temporarily unlink unsupported FB structs before calling native xrLocateHandJointsEXT,
        // then restore the caller's exact next pointers immediately after.
        struct SavedNext {
            BaseOut* node;
            void* orig_next;
        };
        SavedNext saved[16]{};
        size_t saved_count = 0;
        void* orig_head = loc->next;

        auto should_strip = [&](XrStructureType type) -> bool {
            if (type == XR_TYPE_HAND_TRACKING_AIM_STATE_FB && !na) return true;
            if (type == XR_TYPE_HAND_TRACKING_CAPSULES_STATE_FB && !nc) return true;
            if (type == XR_TYPE_HAND_TRACKING_SCALE_FB && !nm) return true;
            return false;
        };

        BaseOut* prev = nullptr;
        BaseOut* cur = static_cast<BaseOut*>(loc->next);
        uint32_t depth = 0;
        while (cur != nullptr && depth < 16) {
            BaseOut* nxt = static_cast<BaseOut*>(cur->next);
            if (should_strip(cur->type)) {
                if (saved_count < 16) {
                    saved[saved_count++] = {cur, cur->next};
                }
                if (prev == nullptr) {
                    loc->next = nxt;
                } else {
                    if (saved_count < 16) {
                        saved[saved_count++] = {prev, prev->next};
                    }
                    prev->next = nxt;
                }
            } else {
                prev = cur;
            }
            cur = nxt;
            ++depth;
        }

        r = nl(h, info, loc);

        loc->next = orig_head;
        for (size_t i = saved_count; i > 0; --i) {
            saved[i - 1].node->next = saved[i - 1].orig_next;
        }

        if (r < 0) return r;
    } else {
        synth_locate(t, ctrl_snap, loc);
    }

    const int hi = is_left(t.hand) ? 0 : 1;
    if (auto* v = find_in_chain<XrHandJointVelocitiesEXT>(loc->next, XR_TYPE_HAND_JOINT_VELOCITIES_EXT);
        v && !t.native && v->jointVelocities) {
        for (uint32_t i = 0; i < std::min<uint32_t>(v->jointCount, kJoints); ++i)
            v->jointVelocities[i] = {0, {0, 0, 0}, {0, 0, 0}};
    }
    if (auto* a = find_in_chain<XrHandTrackingAimStateFB>(loc->next, XR_TYPE_HAND_TRACKING_AIM_STATE_FB);
        a && ((!t.native || !na) && em)) {
        fill_aim(aim_snap, loc, a);
        std::lock_guard<std::mutex> lk(g.mu);
        g.aim[hi] = aim_snap;
    }
    if (auto* c = find_in_chain<XrHandTrackingCapsulesStateFB>(loc->next, XR_TYPE_HAND_TRACKING_CAPSULES_STATE_FB);
        c && ((!t.native || !nc) && em)) {
        fill_capsules(loc, c);
    }
    if (auto* sc = find_in_chain<XrHandTrackingScaleFB>(loc->next, XR_TYPE_HAND_TRACKING_SCALE_FB);
        sc && ((!t.native || !nm) && em)) {
        sc->sensorOutput = 1.0f;
        sc->currentOutput = (sc->overrideHandScale && std::isfinite(sc->overrideValueInput) &&
                             sc->overrideValueInput > 0.0f)
                                ? sc->overrideValueInput
                                : 1.0f;
    }
    return r;
}

XrResult hook_mesh(XrHandTrackerEXT h, XrHandTrackingMeshFB* m) {
    State& g = S();
    if (!m || m->type != XR_TYPE_HAND_TRACKING_MESH_FB) return XR_ERROR_VALIDATION_FAILURE;
    Tracker t;
    if (!find_tracker(h, t)) return XR_ERROR_HANDLE_INVALID;
    PFN_mesh nm;
    bool use_native;
    {
        std::lock_guard<std::mutex> lk(g.mu);
        nm = g.n_mesh;
        use_native = g.native_mesh && nm && t.native;
    }
    if (use_native) return nm(h, m);
    return synth_mesh(t.hand, m);
}

}  // namespace

// ------------------------------------------------------------ public API ----
void xr_hand_tracking_apply_config(const PackageConfig& cfg) {
    State& g = S();
    std::lock_guard<std::mutex> lk(g.mu);
    g.emulate = cfg.emulate_hand_tracking_ext;
    g.fallback = cfg.controller_hand_fallback;
    g.fallback_atomic.store(cfg.controller_hand_fallback, std::memory_order_release);
}

void xr_hand_tracking_on_instance_created(XrInstance instance, PFN_xrGetInstanceProcAddr gipa,
                                          bool native_ext_hand, bool native_aim, bool native_capsules,
                                          bool native_mesh) {
    State& g = S();
    std::lock_guard<std::mutex> lk(g.mu);
    g.native_ext = native_ext_hand;
    g.native_aim = native_aim;
    g.native_caps = native_capsules;
    g.native_mesh = native_mesh;
    g.n_create = nullptr;
    g.n_destroy = nullptr;
    g.n_locate = nullptr;
    g.n_mesh = nullptr;
    auto resolve = [&](const char* name, auto& dst) {
        PFN_xrVoidFunction f = nullptr;
        if (gipa && gipa(instance, name, &f) >= 0 && f) dst = reinterpret_cast<std::remove_reference_t<decltype(dst)>>(f);
    };
    if (native_ext_hand) {
        resolve("xrCreateHandTrackerEXT", g.n_create);
        resolve("xrDestroyHandTrackerEXT", g.n_destroy);
        resolve("xrLocateHandJointsEXT", g.n_locate);
        if (!g.n_create || !g.n_destroy || !g.n_locate) {
            PQB_MISSING(TAG, "native XR_EXT_hand_tracking entry points incomplete");
            g.native_ext = false;
        }
    }
    if (native_mesh) {
        resolve("xrGetHandMeshFB", g.n_mesh);
        if (!g.n_mesh) g.native_mesh = false;
    }
    PQB_INFO(TAG, "init: ext=%d aim=%d caps=%d mesh=%d fallback=%d", g.native_ext, g.native_aim,
             g.native_caps, g.native_mesh, g.fallback);
}

void xr_hand_tracking_on_instance_destroyed() {
    State& g = S();
    std::lock_guard<std::mutex> lk(g.mu);
    g.trackers.clear();
    g.native_ext = g.native_aim = g.native_caps = g.native_mesh = false;
    g.n_create = nullptr;
    g.n_destroy = nullptr;
    g.n_locate = nullptr;
    g.n_mesh = nullptr;
    g.ctrl[0] = g.ctrl[1] = CtrlState{};
    g.aim[0] = g.aim[1] = AimSmooth{};
}

void xr_hand_tracking_on_session_destroyed(XrSession session) {
    State& g = S();
    std::vector<Tracker> dead;
    PFN_destroy nd;
    {
        std::lock_guard<std::mutex> lk(g.mu);
        nd = g.n_destroy;
        auto it = std::remove_if(g.trackers.begin(), g.trackers.end(), [&](const Tracker& t) {
            if (t.session != session) return false;
            dead.push_back(t);
            return true;
        });
        g.trackers.erase(it, g.trackers.end());
        g.ctrl[0] = g.ctrl[1] = CtrlState{};
        g.aim[0] = g.aim[1] = AimSmooth{};
    }
    // Native runtime destroys its own trackers with the session; only synthetic ones are ours.
    (void)nd;
    (void)dead;
}

bool xr_hand_tracking_needs_controller_state() {
    return S().fallback_atomic.load(std::memory_order_acquire);
}

void xr_hand_tracking_update_controller_state(int hand_index, const XrPosef& pose, bool pose_valid,
                                              float trigger_val, float grip_val) {
    if (hand_index < 0 || hand_index > 1) return;
    State& g = S();
    std::lock_guard<std::mutex> lk(g.mu);
    CtrlState& c = g.ctrl[hand_index];
    c.pose = pose;
    c.valid = pose_valid;
    c.trigger = clamp01(trigger_val);
    c.grip = clamp01(grip_val);
}

void xr_hand_tracking_fill_system_properties(void* next) {
    State& g = S();
    bool ext;
    {
        std::lock_guard<std::mutex> lk(g.mu);
        ext = g.native_ext || g.fallback;
    }
    if (auto* p = find_in_chain<XrSystemHandTrackingPropertiesEXT>(next, XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT))
        p->supportsHandTracking = ext ? XR_TRUE : XR_FALSE;
}

void* xr_hand_tracking_get_proc_addr(const char* name, void* orig_fn) {
    if (!name) return nullptr;
    const bool is_ext_fn =
        !std::strcmp(name, "xrCreateHandTrackerEXT") ||
        !std::strcmp(name, "xrDestroyHandTrackerEXT") ||
        !std::strcmp(name, "xrLocateHandJointsEXT");
    const bool is_mesh_fn = !std::strcmp(name, "xrGetHandMeshFB");
    if (!is_ext_fn && !is_mesh_fn) return nullptr;

    State& g = S();
    bool ok = false;
    bool mesh_ok = false;
    {
        std::lock_guard<std::mutex> lk(g.mu);
        ok = g.native_ext || g.fallback;
        mesh_ok = g.native_mesh || (g.emulate && ok);
    }
    if (!ok) return orig_fn;
    if (!std::strcmp(name, "xrCreateHandTrackerEXT")) return reinterpret_cast<void*>(&hook_create);
    if (!std::strcmp(name, "xrDestroyHandTrackerEXT")) return reinterpret_cast<void*>(&hook_destroy);
    if (!std::strcmp(name, "xrLocateHandJointsEXT")) return reinterpret_cast<void*>(&hook_locate);
    if (is_mesh_fn) return mesh_ok ? reinterpret_cast<void*>(&hook_mesh) : orig_fn;
    return nullptr;
}

}  // namespace pqb
