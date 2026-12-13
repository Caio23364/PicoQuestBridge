#include "openxr_defs.hpp"
#include "xr_haptics_touch.hpp"
#include "xr_social_tracking.hpp"

#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>

static_assert(sizeof(pqb::XrEyeGazeFB) == 36 && alignof(pqb::XrEyeGazeFB) == 4,
              "XrEyeGazeFB ABI mismatch");
static_assert(sizeof(pqb::XrEyeGazesFB) == 96 && alignof(pqb::XrEyeGazesFB) == 8,
              "XrEyeGazesFB ABI mismatch");
static_assert(pqb::XR_TYPE_SPACE_TRIANGLE_MESH_GET_INFO_META == 1000269001,
              "XR_TYPE_SPACE_TRIANGLE_MESH_GET_INFO_META mismatch");
static_assert(pqb::XR_TYPE_SPACE_TRIANGLE_MESH_META == 1000269002,
              "XR_TYPE_SPACE_TRIANGLE_MESH_META mismatch");

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

bool finite(const pqb::XrVector3f& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool approx(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

}  // namespace

int main() {
    require(pqb::xr_haptics_is_quest_touch_profile("/interaction_profiles/meta/touch_plus_controller"),
            "Touch Plus profile should be recognized");
    std::string translated;
    require(pqb::xr_haptics_translate_touch_binding(
                "/user/hand/left/input/trigger/value", translated),
            "standard Touch binding should be retained");
    require(translated == "/user/hand/left/input/trigger/value",
            "standard Touch binding should remain unchanged");
    require(pqb::xr_haptics_translate_touch_binding(
                "/user/hand/left/input/trigger/force", translated),
            "trigger/force should rewrite to trigger/value");
    require(translated == "/user/hand/left/input/trigger/value",
            "trigger/force should map to trigger/value");
    require(!pqb::xr_haptics_translate_touch_binding(
                "/user/hand/left/input/thumbrest/force", translated),
            "float thumbrest/force should be dropped rather than mapped to boolean touch");
    require(!pqb::xr_haptics_translate_touch_binding(
                "/user/hand/left/input/stylus_fb/force", translated),
            "unsupported stylus force binding should be dropped");

    const float samples[] = {0.0f, 0.5f, -0.5f, std::numeric_limits<float>::quiet_NaN()};
    const auto pcm = pqb::xr_haptics_convert_pcm(samples, 4, 320.0f);
    require(pcm.samples_consumed == 4, "PCM sample count should be preserved");
    require(pcm.amplitude > 0.0f && pcm.amplitude <= 1.0f, "PCM amplitude should be clamped");
    require(pcm.duration_ns > 0, "PCM duration should be positive");

    const float envelope[] = {0.0f, 0.4f, 1.5f};
    const auto pulse = pqb::xr_haptics_convert_amplitude_envelope(envelope, 3, 1000000);
    require(pulse.samples_consumed == 3, "Envelope sample count should be preserved");
    require(pulse.amplitude > 0.0f && pulse.amplitude <= 1.0f, "Envelope amplitude should be clamped");

    pqb::XrVector3f elbow{};
    pqb::XrVector3f wrist{};
    pqb::xr_social_solve_two_bone_ik(
        {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -0.5f}, {0.0f, 0.0f, 0.0f}, 0.3f, 0.25f,
        elbow, wrist);
    require(finite(elbow) && finite(wrist), "IK should remain finite for a zero pole vector");

    // Verify social tracking skeleton topological order, head pose updates, gazeConfidence, and VIEW baseSpace.
    pqb::PackageConfig cfg{};
    cfg.emulate_social_tracking = true;
    pqb::xr_social_tracking_apply_config(cfg);
    pqb::xr_social_tracking_on_instance_created(1, nullptr, false, false, false, false, false, false, false);

    constexpr pqb::XrSpace kViewSpace = 0x1001;
    constexpr pqb::XrSpace kStageSpace = 0x1002;
    pqb::xr_social_tracking_set_spaces(kViewSpace, kStageSpace);

    using PFN_create_body = pqb::XrResult (*)(pqb::XrSession, const pqb::XrBodyTrackerCreateInfoFB*, pqb::XrBodyTrackerFB*);
    using PFN_get_skel = pqb::XrResult (*)(pqb::XrBodyTrackerFB, pqb::XrBodySkeletonFB*);
    using PFN_locate_body = pqb::XrResult (*)(pqb::XrBodyTrackerFB, const pqb::XrBodyJointsLocateInfoFB*, pqb::XrBodyJointLocationsFB*);
    using PFN_destroy_body = pqb::XrResult (*)(pqb::XrBodyTrackerFB);
    using PFN_fidelity = pqb::XrResult (*)(pqb::XrBodyTrackerFB, int32_t);
    using PFN_create_eye = pqb::XrResult (*)(pqb::XrSession, const pqb::XrEyeTrackerCreateInfoFB*, pqb::XrEyeTrackerFB*);
    using PFN_get_gazes = pqb::XrResult (*)(pqb::XrEyeTrackerFB, const pqb::XrEyeGazesInfoFB*, pqb::XrEyeGazesFB*);
    using PFN_destroy_eye = pqb::XrResult (*)(pqb::XrEyeTrackerFB);

    auto create_body = reinterpret_cast<PFN_create_body>(pqb::xr_social_tracking_get_proc_addr("xrCreateBodyTrackerFB", nullptr));
    auto get_skel = reinterpret_cast<PFN_get_skel>(pqb::xr_social_tracking_get_proc_addr("xrGetBodySkeletonFB", nullptr));
    auto locate_body = reinterpret_cast<PFN_locate_body>(pqb::xr_social_tracking_get_proc_addr("xrLocateBodyJointsFB", nullptr));
    auto destroy_body = reinterpret_cast<PFN_destroy_body>(pqb::xr_social_tracking_get_proc_addr("xrDestroyBodyTrackerFB", nullptr));
    auto set_fidelity = reinterpret_cast<PFN_fidelity>(pqb::xr_social_tracking_get_proc_addr("xrRequestBodyTrackingFidelityMETA", nullptr));
    auto create_eye = reinterpret_cast<PFN_create_eye>(pqb::xr_social_tracking_get_proc_addr("xrCreateEyeTrackerFB", nullptr));
    auto get_gazes = reinterpret_cast<PFN_get_gazes>(pqb::xr_social_tracking_get_proc_addr("xrGetEyeGazesFB", nullptr));
    auto destroy_eye = reinterpret_cast<PFN_destroy_eye>(pqb::xr_social_tracking_get_proc_addr("xrDestroyEyeTrackerFB", nullptr));
    require(create_body && get_skel && locate_body && destroy_body && set_fidelity && create_eye && get_gazes && destroy_eye,
            "Social tracking entry points should resolve");

    pqb::XrBodyTrackerFB body = pqb::XR_NULL_HANDLE;
    pqb::XrBodyTrackerCreateInfoFB bci{pqb::XR_TYPE_BODY_TRACKER_CREATE_INFO_FB, nullptr, pqb::XR_BODY_JOINT_SET_FULL_BODY_META};
    require(create_body(1, &bci, &body) == pqb::XR_SUCCESS && body != pqb::XR_NULL_HANDLE,
            "Full body tracker creation should succeed");
    require(set_fidelity(body, 1) == pqb::XR_SUCCESS, "Body tracking fidelity hook should succeed");

    pqb::XrBodySkeletonJointFB skel_joints[pqb::XR_FULL_BODY_JOINT_COUNT_META]{};
    pqb::XrBodySkeletonFB skel{pqb::XR_TYPE_BODY_SKELETON_FB, nullptr, pqb::XR_FULL_BODY_JOINT_COUNT_META, skel_joints};
    require(get_skel(body, &skel) == pqb::XR_SUCCESS, "xrGetBodySkeletonFB should succeed");
    for (uint32_t i = 0; i < pqb::XR_FULL_BODY_JOINT_COUNT_META; ++i) {
        require(finite(skel_joints[i].pose.position), "Skeleton joint position must be finite");
    }
    // Joints 18 (left palm, parent 19) and 43 (right palm, parent 44) must compute after parents 19 and 44.
    require(approx(skel_joints[18].pose.position.x, skel_joints[19].pose.position.x - 0.04f),
            "Left palm joint 18 must match wrist 19 + offset");
    require(approx(skel_joints[43].pose.position.x, skel_joints[44].pose.position.x + 0.04f),
            "Right palm joint 43 must match wrist 44 + offset");

    const pqb::XrPosef head_pose{{0.0f, 0.0f, 0.0f, 1.0f}, {0.5f, 1.65f, -0.3f}};
    pqb::xr_social_tracking_update_poses(head_pose, true, {}, false, {}, false, kStageSpace);

    pqb::XrBodyJointLocationFB body_locs[pqb::XR_FULL_BODY_JOINT_COUNT_META]{};
    pqb::XrBodyJointsLocateInfoFB bli{pqb::XR_TYPE_BODY_JOINTS_LOCATE_INFO_FB, nullptr, kStageSpace, 1000};
    pqb::XrBodyJointLocationsFB blo{pqb::XR_TYPE_BODY_JOINT_LOCATIONS_FB, nullptr, 0, 0.0f, pqb::XR_FULL_BODY_JOINT_COUNT_META, body_locs, 0, 0};
    require(locate_body(body, &bli, &blo) == pqb::XR_SUCCESS, "xrLocateBodyJointsFB should succeed");
    require(approx(body_locs[7].pose.position.x, 0.5f) &&
            approx(body_locs[7].pose.position.y, 1.65f) &&
            approx(body_locs[7].pose.position.z, -0.3f),
            "Body head joint should track updated HMD pose");

    pqb::XrEyeTrackerFB eye = pqb::XR_NULL_HANDLE;
    pqb::XrEyeTrackerCreateInfoFB eci{pqb::XR_TYPE_EYE_TRACKER_CREATE_INFO_FB, nullptr};
    require(create_eye(1, &eci, &eye) == pqb::XR_SUCCESS && eye != pqb::XR_NULL_HANDLE,
            "Eye tracker creation should succeed");

    pqb::XrEyeGazesFB gazes{};
    gazes.type = pqb::XR_TYPE_EYE_GAZES_FB;
    pqb::XrEyeGazesInfoFB egi_stage{pqb::XR_TYPE_EYE_GAZES_INFO_FB, nullptr, kStageSpace, 1000};
    require(get_gazes(eye, &egi_stage, &gazes) == pqb::XR_SUCCESS, "xrGetEyeGazesFB (stage) should succeed");
    require(approx(gazes.gaze[0].gazeConfidence, 1.0f) && approx(gazes.gaze[1].gazeConfidence, 1.0f),
            "gazeConfidence should be 1.0");
    require(approx(gazes.gaze[0].gazePose.position.x, 0.5f - 0.032f) &&
            approx(gazes.gaze[0].gazePose.position.y, 1.65f),
            "Stage-space eye gaze should follow head pose");

    pqb::XrEyeGazesInfoFB egi_view{pqb::XR_TYPE_EYE_GAZES_INFO_FB, nullptr, kViewSpace, 1000};
    require(get_gazes(eye, &egi_view, &gazes) == pqb::XR_SUCCESS, "xrGetEyeGazesFB (VIEW) should succeed");
    require(approx(gazes.gaze[0].gazePose.position.x, -0.032f) &&
            approx(gazes.gaze[0].gazePose.position.y, 0.0f) &&
            approx(gazes.gaze[1].gazePose.position.x, 0.032f),
            "VIEW-space eye gaze should be centered around origin");

    // Validation failure check
    require(get_gazes(eye, nullptr, &gazes) == pqb::XR_ERROR_VALIDATION_FAILURE,
            "Null info in xrGetEyeGazesFB should return XR_ERROR_VALIDATION_FAILURE");

    require(destroy_eye(eye) == pqb::XR_SUCCESS, "Destroy eye tracker");
    require(destroy_body(body) == pqb::XR_SUCCESS, "Destroy body tracker");
    pqb::xr_social_tracking_on_instance_destroyed();
    return 0;
}
