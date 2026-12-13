#pragma once

#include "config.hpp"
#include "openxr_defs.hpp"

#include <cstdint>
#include <mutex>

namespace pqb {

struct UpscalerPassParams {
    uint64_t src_image = 0;        // VkImage handle or GLuint texture id
    uint64_t dst_image = 0;        // VkImage handle or GLuint texture id
    int64_t format = 0;            // VkFormat or GLenum internalformat
    uint32_t src_width = 0;
    uint32_t src_height = 0;
    uint32_t dst_width = 0;
    uint32_t dst_height = 0;
    int32_t src_rect_x = 0;
    int32_t src_rect_y = 0;
    int32_t src_rect_w = 0;
    int32_t src_rect_h = 0;
    int32_t dst_rect_x = 0;
    int32_t dst_rect_y = 0;
    int32_t dst_rect_w = 0;
    int32_t dst_rect_h = 0;
    uint32_t array_size = 1;       // 1 = 2D, >1 = 2D_ARRAY
    uint32_t array_index = 0;
    UpscalerMode mode = UpscalerMode::OFF; // OFF here means ColorBlit only
    float sharpness = 0.5f;
    float color_row0[3] = {1.0f, 0.0f, 0.0f};
    float color_row1[3] = {0.0f, 1.0f, 0.0f};
    float color_row2[3] = {0.0f, 0.0f, 1.0f};
    float gamma = 1.0f;
    float contrast = 1.0f;
    bool flip_y = false;
};

bool vk_upscaler_init(XrSession session, const XrGraphicsBindingVulkanKHR* binding);
void vk_upscaler_destroy(XrSession session);
bool vk_upscaler_is_ready(XrSession session);
bool vk_upscaler_run_pass(XrSession session, const UpscalerPassParams& params);
bool vk_upscaler_run_passes(XrSession session, const UpscalerPassParams* passes, uint32_t count);
void vk_upscaler_evict_images(XrSession session, const uint64_t* images, uint32_t count);

// Shared per-VkQueue mutex for serializing external vkQueueSubmit calls across
// vk_upscaler and vk_overlay. Never hold across vkWaitForFences.
std::mutex& vk_get_queue_mutex(uint64_t vk_queue);

} // namespace pqb
