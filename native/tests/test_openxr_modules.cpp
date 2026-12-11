#include "xr_haptics_touch.hpp"
#include "xr_social_tracking.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>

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

}

int main() {
    require(pqb::xr_haptics_is_quest_touch_profile("/interaction_profiles/meta/touch_plus_controller"),
            "Touch Plus profile should be recognized");
    std::string translated;
    require(pqb::xr_haptics_translate_touch_binding(
                "/user/hand/left/input/trigger/value", translated),
            "standard Touch binding should be retained");
    require(translated == "/user/hand/left/input/trigger/value", "standard Touch binding should remain unchanged");
    require(!pqb::xr_haptics_translate_touch_binding(
                "/user/hand/left/input/trigger/force", translated),
            "unsupported force binding should be dropped");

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
    return 0;
}
