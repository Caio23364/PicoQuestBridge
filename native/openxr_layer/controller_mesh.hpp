#pragma once

#include <cstdint>
#include <vector>

namespace pqb {

struct ControllerVertex {
    float px, py, pz;
    float nx, ny, nz;
};

// Loads the original Pico Neo 3 system controller 3D mesh (.obj in centimeters -> meters).
// Falls back to a compact procedural controller mesh if the system .obj is unavailable.
bool load_system_controller_vertices(bool is_right, std::vector<ControllerVertex>& out_vertices);

// Builds a valid glTF 2.0 binary (.glb) containing the real system controller 3D mesh
// for XR_FB_render_model (xrLoadRenderModelFB).
bool build_system_controller_glb(bool is_right, std::vector<uint8_t>& out_glb);

} // namespace pqb
