#pragma once

#include "vk_upscaler.hpp"

namespace pqb {

bool gles_upscaler_init(XrSession session, const XrGraphicsBindingOpenGLESAndroidKHR* binding);
void gles_upscaler_destroy(XrSession session);
bool gles_upscaler_is_ready(XrSession session);
bool gles_upscaler_run_pass(XrSession session, const UpscalerPassParams& params);

} // namespace pqb
