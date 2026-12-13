#include "xr_composition.hpp"

#include "logger.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

namespace pqb {

namespace {

constexpr const char* kLogTag = "XR_COMPOSITION";
constexpr uint32_t kMaxStructChainDepth = 64;

using PFN_xrEnumerateColorSpacesFB = XrResult (*)(XrSession,
                                                  uint32_t,
                                                  uint32_t*,
                                                  XrColorSpaceFB*);
using PFN_xrSetColorSpaceFB = XrResult (*)(XrSession, XrColorSpaceFB);

// Local Khronos-ABI mirror of XrCompositionLayerQuad so quad layers with
// emulated next-chain structs can be copied into SanitizedFrameStorage without
// mutating caller memory.
struct XrCompositionLayerQuadInternal {
    XrStructureType type;
    const void* next;
    XrCompositionLayerFlags layerFlags;
    XrSpace space;
    int32_t eyeVisibility;
    XrSwapchainSubImage subImage;
    XrPosef pose;
    XrExtent2Df size;
};

constexpr std::array<XrColorSpaceFB, 8> kSupportedColorSpaces = {
    XR_COLOR_SPACE_UNMANAGED_FB,
    XR_COLOR_SPACE_REC2020_FB,
    XR_COLOR_SPACE_REC709_FB,
    XR_COLOR_SPACE_RIFT_CV1_FB,
    XR_COLOR_SPACE_RIFT_S_FB,
    XR_COLOR_SPACE_QUEST_FB,
    XR_COLOR_SPACE_P3_FB,
    XR_COLOR_SPACE_ADOBE_RGB_FB,
};

struct CompositionState {
    // Config fields
    ColorSpaceMode color_space_mode = ColorSpaceMode::AUTO_GAME;
    bool emulate_composition_layers = true;
    SpaceWarpMode space_warp_mode = SpaceWarpMode::DISABLED;

    // Instance / native capability flags
    XrInstance instance = XR_NULL_HANDLE;
    bool native_color_space = false;
    bool native_alpha_blend = false;
    bool native_depth_test = false;
    bool native_image_layout = false;
    bool native_settings = false;
    bool native_space_warp = false;

    // Native XR_FB_color_space entry points
    PFN_xrEnumerateColorSpacesFB native_enumerate_color_spaces = nullptr;
    PFN_xrSetColorSpaceFB native_set_color_space = nullptr;

    // Active runtime state
    XrColorSpaceFB current_color_space = XR_COLOR_SPACE_REC709_FB;
    bool native_handled_color_space = false;
    bool logged_unknown_next_warning = false;
};

std::mutex g_mutex;
CompositionState g_state;

std::atomic<bool> g_strip_alpha_blend{true};
std::atomic<bool> g_strip_depth_test{true};
std::atomic<bool> g_strip_image_layout{true};
std::atomic<bool> g_strip_settings{true};
std::atomic<bool> g_strip_space_warp{true};
std::atomic<int32_t> g_color_space_mode_atomic{static_cast<int32_t>(ColorSpaceMode::AUTO_GAME)};
std::atomic<XrColorSpaceFB> g_current_color_space_atomic{XR_COLOR_SPACE_REC709_FB};
std::atomic<bool> g_native_handled_cs_atomic{false};
std::atomic<bool> g_logged_unknown_next_atomic{false};

void refresh_policy_atomics_locked() {
    g_strip_alpha_blend.store(
        g_state.emulate_composition_layers && !g_state.native_alpha_blend,
        std::memory_order_release);
    g_strip_depth_test.store(
        g_state.emulate_composition_layers && !g_state.native_depth_test,
        std::memory_order_release);
    g_strip_image_layout.store(
        g_state.emulate_composition_layers && !g_state.native_image_layout,
        std::memory_order_release);
    g_strip_settings.store(
        g_state.emulate_composition_layers && !g_state.native_settings,
        std::memory_order_release);
    g_strip_space_warp.store(!g_state.native_space_warp, std::memory_order_release);
}

bool is_supported_color_space(XrColorSpaceFB cs) {
    return std::find(kSupportedColorSpaces.begin(), kSupportedColorSpaces.end(), cs) !=
           kSupportedColorSpaces.end();
}

const char* color_space_name(XrColorSpaceFB cs) {
    switch (cs) {
        case XR_COLOR_SPACE_UNMANAGED_FB: return "UNMANAGED";
        case XR_COLOR_SPACE_REC2020_FB: return "REC2020";
        case XR_COLOR_SPACE_REC709_FB: return "REC709";
        case XR_COLOR_SPACE_RIFT_CV1_FB: return "RIFT_CV1";
        case XR_COLOR_SPACE_RIFT_S_FB: return "RIFT_S";
        case XR_COLOR_SPACE_QUEST_FB: return "QUEST";
        case XR_COLOR_SPACE_P3_FB: return "P3";
        case XR_COLOR_SPACE_ADOBE_RGB_FB: return "ADOBE_RGB";
        default: return "UNKNOWN";
    }
}

ColorTransformParams make_identity_transform() {
    ColorTransformParams p{};
    p.row0[0] = 1.0f; p.row0[1] = 0.0f; p.row0[2] = 0.0f;
    p.row1[0] = 0.0f; p.row1[1] = 1.0f; p.row1[2] = 0.0f;
    p.row2[0] = 0.0f; p.row2[1] = 0.0f; p.row2[2] = 1.0f;
    p.gamma = 1.0f;
    p.contrast = 1.0f;
    p.is_identity = true;
    return p;
}

ColorTransformParams make_p3_to_rec709_transform() {
    // CIE 1931 Display P3 (D65) -> Rec.709 / sRGB (D65) linear gamut matrix.
    ColorTransformParams p{};
    p.row0[0] =  1.2249401f; p.row0[1] = -0.2249402f; p.row0[2] =  0.0000000f;
    p.row1[0] = -0.0420569f; p.row1[1] =  1.0420571f; p.row1[2] =  0.0000000f;
    p.row2[0] = -0.0196376f; p.row2[1] = -0.0786361f; p.row2[2] =  1.0982736f;
    p.gamma = 1.0f;
    p.contrast = 1.0f;
    p.is_identity = false;
    return p;
}

ColorTransformParams make_rec2020_to_rec709_transform() {
    // CIE 1931 Rec.2020 (D65) -> Rec.709 / sRGB (D65) linear gamut matrix.
    ColorTransformParams p{};
    p.row0[0] =  1.6604910f; p.row0[1] = -0.5876411f; p.row0[2] = -0.0728499f;
    p.row1[0] = -0.1245505f; p.row1[1] =  1.1328999f; p.row1[2] = -0.0083494f;
    p.row2[0] = -0.0181508f; p.row2[1] = -0.1005789f; p.row2[2] =  1.1187297f;
    p.gamma = 1.0f;
    p.contrast = 1.0f;
    p.is_identity = false;
    return p;
}

ColorTransformParams make_adobe_rgb_to_rec709_transform() {
    // CIE 1931 Adobe RGB (1998, D65) -> Rec.709 / sRGB (D65) linear gamut matrix.
    ColorTransformParams p{};
    p.row0[0] =  1.3983549f; p.row0[1] = -0.3983549f; p.row0[2] =  0.0000000f;
    p.row1[0] =  0.0000000f; p.row1[1] =  1.0000000f; p.row1[2] =  0.0000000f;
    p.row2[0] =  0.0000000f; p.row2[1] = -0.0429290f; p.row2[2] =  1.0429290f;
    p.gamma = 1.0f;
    p.contrast = 1.0f;
    p.is_identity = false;
    return p;
}

ColorTransformParams make_quest1_to_rec709_transform() {
    // Quest 1 wide-gamut OLED -> Rec.709 / sRGB approximation (row sums = 1.0).
    ColorTransformParams p{};
    p.row0[0] =  1.1600f; p.row0[1] = -0.1500f; p.row0[2] = -0.0100f;
    p.row1[0] = -0.0350f; p.row1[1] =  1.0450f; p.row1[2] = -0.0100f;
    p.row2[0] = -0.0150f; p.row2[1] = -0.0650f; p.row2[2] =  1.0800f;
    p.gamma = 1.02f;
    p.contrast = 1.02f;
    p.is_identity = false;
    return p;
}

ColorTransformParams make_rift_cv1_to_rec709_transform() {
    // Rift CV1 OLED -> Rec.709 / sRGB approximation (row sums = 1.0).
    ColorTransformParams p{};
    p.row0[0] =  1.1400f; p.row0[1] = -0.1300f; p.row0[2] = -0.0100f;
    p.row1[0] = -0.0300f; p.row1[1] =  1.0400f; p.row1[2] = -0.0100f;
    p.row2[0] = -0.0100f; p.row2[1] = -0.0550f; p.row2[2] =  1.0650f;
    p.gamma = 1.05f;
    p.contrast = 1.0f;
    p.is_identity = false;
    return p;
}

ColorTransformParams make_quest2_calibration_transform() {
    // Quest 2 LCD calibration profile tuned for Pico 4 LCD panel matching.
    ColorTransformParams p{};
    p.row0[0] =  1.0300f; p.row0[1] = -0.0200f; p.row0[2] = -0.0100f;
    p.row1[0] = -0.0100f; p.row1[1] =  1.0200f; p.row1[2] = -0.0100f;
    p.row2[0] = -0.0050f; p.row2[1] = -0.0250f; p.row2[2] =  1.0300f;
    p.gamma = 1.04f;
    p.contrast = 1.04f;
    p.is_identity = false;
    return p;
}

ColorTransformParams make_srgb_linear_transform() {
    // Linear-to-sRGB gamma encoding compensation (gamma = 1 / 2.2).
    ColorTransformParams p = make_identity_transform();
    p.gamma = 1.0f / 2.2f;
    p.contrast = 1.0f;
    p.is_identity = false;
    return p;
}

ColorTransformParams make_vivid_boost_transform() {
    // Luminance-preserving 1.18x saturation boost (Rec.709 luma weights)
    // paired with gentle contrast and gamma lift.
    ColorTransformParams p{};
    p.row0[0] =  1.141732f; p.row0[1] = -0.128736f; p.row0[2] = -0.012996f;
    p.row1[0] = -0.038268f; p.row1[1] =  1.051264f; p.row1[2] = -0.012996f;
    p.row2[0] = -0.038268f; p.row2[1] = -0.128736f; p.row2[2] =  1.167004f;
    p.gamma = 0.96f;
    p.contrast = 1.08f;
    p.is_identity = false;
    return p;
}

ColorTransformParams transform_for_xr_color_space(XrColorSpaceFB cs) {
    switch (cs) {
        case XR_COLOR_SPACE_P3_FB:
            return make_p3_to_rec709_transform();
        case XR_COLOR_SPACE_REC2020_FB:
            return make_rec2020_to_rec709_transform();
        case XR_COLOR_SPACE_ADOBE_RGB_FB:
            return make_adobe_rgb_to_rec709_transform();
        case XR_COLOR_SPACE_QUEST_FB:
            return make_quest1_to_rec709_transform();
        case XR_COLOR_SPACE_RIFT_CV1_FB:
            return make_rift_cv1_to_rec709_transform();
        case XR_COLOR_SPACE_REC709_FB:
        case XR_COLOR_SPACE_RIFT_S_FB:
        case XR_COLOR_SPACE_UNMANAGED_FB:
        default:
            return make_identity_transform();
    }
}

uint32_t align_quarter_dim_16(uint32_t eye_dim) {
    if (eye_dim == 0) {
        return 256u;
    }
    const uint32_t quarter = std::max<uint32_t>(16u, eye_dim / 4u);
    return ((quarter + 15u) / 16u) * 16u;
}

// ============================================================================
// XR_FB_color_space Hook Implementations
// ============================================================================

XrResult hook_xrEnumerateColorSpacesFB(XrSession session,
                                       uint32_t colorSpaceCapacityInput,
                                       uint32_t* colorSpaceCountOutput,
                                       XrColorSpaceFB* colorSpaces) {
    if (session == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (colorSpaceCountOutput == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    PFN_xrEnumerateColorSpacesFB native_fn = nullptr;
    bool use_native = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        use_native = g_state.native_color_space && g_state.native_enumerate_color_spaces != nullptr;
        native_fn = g_state.native_enumerate_color_spaces;
    }

    if (use_native) {
        const XrResult res = native_fn(session, colorSpaceCapacityInput,
                                       colorSpaceCountOutput, colorSpaces);
        if (res != XR_ERROR_FUNCTION_UNSUPPORTED) {
            return res;
        }
    }

    const uint32_t count = static_cast<uint32_t>(kSupportedColorSpaces.size());
    *colorSpaceCountOutput = count;

    if (colorSpaceCapacityInput == 0) {
        return XR_SUCCESS;
    }
    if (colorSpaceCapacityInput < count) {
        return XR_ERROR_SIZE_INSUFFICIENT;
    }
    if (colorSpaces == nullptr) {
        return XR_ERROR_VALIDATION_FAILURE;
    }

    std::memcpy(colorSpaces, kSupportedColorSpaces.data(), count * sizeof(XrColorSpaceFB));
    return XR_SUCCESS;
}

XrResult hook_xrSetColorSpaceFB(XrSession session, XrColorSpaceFB colorSpace) {
    if (session == XR_NULL_HANDLE) {
        return XR_ERROR_HANDLE_INVALID;
    }
    if (!is_supported_color_space(colorSpace)) {
        return XR_ERROR_COLOR_SPACE_UNSUPPORTED_FB;
    }

    PFN_xrSetColorSpaceFB native_fn = nullptr;
    bool use_native = false;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_state.current_color_space = colorSpace;
        g_state.native_handled_color_space = false;
        g_current_color_space_atomic.store(colorSpace, std::memory_order_release);
        g_native_handled_cs_atomic.store(false, std::memory_order_release);
        use_native = g_state.native_color_space && g_state.native_set_color_space != nullptr;
        native_fn = g_state.native_set_color_space;
    }

    if (use_native) {
        const XrResult res = native_fn(session, colorSpace);
        if (res == XR_SUCCESS) {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_state.native_handled_color_space = true;
            g_native_handled_cs_atomic.store(true, std::memory_order_release);
            return XR_SUCCESS;
        }
        if (res != XR_ERROR_COLOR_SPACE_UNSUPPORTED_FB &&
            res != XR_ERROR_FUNCTION_UNSUPPORTED) {
            return res;
        }
        // Native runtime rejected a Quest-specific color space; fall back to
        // post-process emulation cleanly.
        PQB_INFO(kLogTag,
                 "Native xrSetColorSpaceFB rejected %s (%d); falling back to shader emulation",
                 color_space_name(colorSpace), colorSpace);
        return XR_SUCCESS;
    }

    PQB_HOOK(kLogTag, "Emulated xrSetColorSpaceFB: %s (%d)",
             color_space_name(colorSpace), colorSpace);
    return XR_SUCCESS;
}

// ============================================================================
// Composition Layer Next-Chain Sanitization Helpers
// ============================================================================

struct SanitizePolicy {
    bool strip_alpha_blend = false;
    bool strip_depth_test = false;
    bool strip_image_layout = false;
    bool strip_settings = false;
    bool strip_space_warp = false;
};

SanitizePolicy snapshot_sanitize_policy() {
    SanitizePolicy p{};
    p.strip_alpha_blend = g_strip_alpha_blend.load(std::memory_order_acquire);
    p.strip_depth_test = g_strip_depth_test.load(std::memory_order_acquire);
    p.strip_image_layout = g_strip_image_layout.load(std::memory_order_acquire);
    p.strip_settings = g_strip_settings.load(std::memory_order_acquire);
    p.strip_space_warp = g_strip_space_warp.load(std::memory_order_acquire);
    return p;
}

uint8_t* alloc_aux_node(SanitizedFrameStorage& storage, size_t bytes) {
    if (storage.aux_next_used >= storage.aux_next_nodes.size()) {
        storage.aux_next_nodes.emplace_back();
    }
    std::vector<uint8_t>& buf = storage.aux_next_nodes[storage.aux_next_used++];
    buf.resize(bytes);
    return buf.data();
}

bool should_strip_next_type(XrStructureType type, const SanitizePolicy& policy) {
    switch (type) {
        case XR_TYPE_COMPOSITION_LAYER_ALPHA_BLEND_FB:
            return policy.strip_alpha_blend;
        case XR_TYPE_COMPOSITION_LAYER_DEPTH_TEST_FB:
            return policy.strip_depth_test;
        case XR_TYPE_COMPOSITION_LAYER_IMAGE_LAYOUT_FB:
            return policy.strip_image_layout;
        case XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB:
            return policy.strip_settings;
        case XR_TYPE_COMPOSITION_LAYER_SPACE_WARP_INFO_FB:
            return policy.strip_space_warp;
        default:
            return false;
    }
}

size_t known_next_struct_size(XrStructureType type) {
    switch (type) {
        case XR_TYPE_COMPOSITION_LAYER_DEPTH_INFO_KHR:
            return sizeof(XrCompositionLayerDepthInfoKHR);
        case XR_TYPE_COMPOSITION_LAYER_COLOR_SCALE_BIAS_KHR:
            return sizeof(XrCompositionLayerColorScaleBiasKHR);
        case XR_TYPE_COMPOSITION_LAYER_SECURE_CONTENT_FB:
            return sizeof(XrCompositionLayerSecureContentFB);
        case XR_TYPE_COMPOSITION_LAYER_ALPHA_BLEND_FB:
            return sizeof(XrCompositionLayerAlphaBlendFB);
        case XR_TYPE_COMPOSITION_LAYER_DEPTH_TEST_FB:
            return sizeof(XrCompositionLayerDepthTestFB);
        case XR_TYPE_COMPOSITION_LAYER_IMAGE_LAYOUT_FB:
            return sizeof(XrCompositionLayerImageLayoutFB);
        case XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB:
            return sizeof(XrCompositionLayerSettingsFB);
        case XR_TYPE_COMPOSITION_LAYER_SPACE_WARP_INFO_FB:
            return sizeof(XrCompositionLayerSpaceWarpInfoFB);
        default:
            return 0;
    }
}

size_t known_layer_struct_size(XrStructureType type) {
    switch (type) {
        case XR_TYPE_COMPOSITION_LAYER_QUAD:
            return sizeof(XrCompositionLayerQuadInternal);
        case XR_TYPE_COMPOSITION_LAYER_CUBE_KHR:
            return sizeof(XrCompositionLayerCubeKHR);
        case XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR:
            return sizeof(XrCompositionLayerCylinderKHR);
        case XR_TYPE_COMPOSITION_LAYER_EQUIRECT_KHR:
            return sizeof(XrCompositionLayerEquirectKHR);
        case XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR:
            return sizeof(XrCompositionLayerEquirect2KHR);
        default:
            return 0;
    }
}

void translate_alpha_blend_to_core_flags(const XrCompositionLayerAlphaBlendFB& ab,
                                         XrCompositionLayerFlags& layer_flags) {
    if (ab.srcFactorColor == XR_BLEND_FACTOR_ONE_FB &&
        ab.dstFactorColor == XR_BLEND_FACTOR_ZERO_FB) {
        layer_flags &= ~(XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT |
                         XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT);
        return;
    }

    if (ab.srcFactorColor == XR_BLEND_FACTOR_SRC_ALPHA_FB) {
        layer_flags |= XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT |
                       XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
        return;
    }

    if (ab.srcFactorColor == XR_BLEND_FACTOR_ONE_FB &&
        ab.dstFactorColor == XR_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA_FB) {
        layer_flags |= XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        layer_flags &= ~XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
        return;
    }

    if (ab.dstFactorColor == XR_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA_FB ||
        ab.dstFactorColor == XR_BLEND_FACTOR_ONE_FB) {
        layer_flags |= XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    }
}

struct ChainSanitizeOutcome {
    const void* new_next = nullptr;
    bool stripped_any = false;
    bool flags_modified = false;
    XrCompositionLayerFlags new_layer_flags = 0;
};

// Inspects and optionally rebuilds a pNext chain without mutating any caller
// node. Preserves all unstripped trailing nodes by direct pointer reuse and
// clones any known kept node that precedes a stripped node into aux_next_nodes.
ChainSanitizeOutcome sanitize_next_chain(const void* head_next,
                                         XrCompositionLayerFlags initial_flags,
                                         bool inspect_layer_extensions,
                                         const SanitizePolicy& policy,
                                         CompositionSanitizeResult& result,
                                         SanitizedFrameStorage& storage) {
    ChainSanitizeOutcome out{};
    out.new_next = head_next;
    out.new_layer_flags = initial_flags;

    if (head_next == nullptr) {
        return out;
    }

    const XrBaseInStructure* nodes[kMaxStructChainDepth];
    uint32_t count = 0;
    int32_t last_stripped = -1;

    const auto* cur = reinterpret_cast<const XrBaseInStructure*>(head_next);
    while (cur != nullptr && count < kMaxStructChainDepth) {
        nodes[count] = cur;
        const bool strip = should_strip_next_type(cur->type, policy);

        if (strip) {
            last_stripped = static_cast<int32_t>(count);
            out.stripped_any = true;
            result.stripped_any = true;

            if (inspect_layer_extensions) {
                switch (cur->type) {
                    case XR_TYPE_COMPOSITION_LAYER_ALPHA_BLEND_FB: {
                        const auto* ab =
                            reinterpret_cast<const XrCompositionLayerAlphaBlendFB*>(cur);
                        const XrCompositionLayerFlags before = out.new_layer_flags;
                        translate_alpha_blend_to_core_flags(*ab, out.new_layer_flags);
                        if (out.new_layer_flags != before) {
                            out.flags_modified = true;
                        }
                        break;
                    }
                    case XR_TYPE_COMPOSITION_LAYER_IMAGE_LAYOUT_FB: {
                        const auto* layout =
                            reinterpret_cast<const XrCompositionLayerImageLayoutFB*>(cur);
                        if ((layout->flags &
                             XR_COMPOSITION_LAYER_IMAGE_LAYOUT_VERTICAL_FLIP_BIT_FB) != 0) {
                            result.flip_y = true;
                        }
                        break;
                    }
                    case XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB: {
                        const auto* settings =
                            reinterpret_cast<const XrCompositionLayerSettingsFB*>(cur);
                        if ((settings->layerFlags &
                             XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SHARPENING_BIT_FB) != 0) {
                            result.sharpening_boost = std::max(result.sharpening_boost, 0.25f);
                        } else if ((settings->layerFlags &
                                    XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SHARPENING_BIT_FB) != 0) {
                            result.sharpening_boost = std::max(result.sharpening_boost, 0.15f);
                        }
                        break;
                    }
                    default:
                        break;
                }
            }
        }

        ++count;
        cur = cur->next;
    }

    if (last_stripped < 0) {
        return out;
    }

    const void* sanitized_tail =
        (static_cast<uint32_t>(last_stripped + 1) < count)
            ? static_cast<const void*>(nodes[last_stripped + 1])
            : nullptr;

    for (int32_t i = last_stripped - 1; i >= 0; --i) {
        const XrBaseInStructure* node = nodes[i];
        if (should_strip_next_type(node->type, policy)) {
            continue;
        }

        const size_t node_size = known_next_struct_size(node->type);
        if (node_size > 0) {
            uint8_t* cloned = alloc_aux_node(storage, node_size);
            std::memcpy(cloned, node, node_size);
            auto* header = reinterpret_cast<XrBaseOutStructure*>(cloned);
            header->next = const_cast<XrBaseOutStructure*>(
                reinterpret_cast<const XrBaseOutStructure*>(sanitized_tail));
            sanitized_tail = cloned;
        } else {
            if (!g_logged_unknown_next_atomic.exchange(true, std::memory_order_relaxed)) {
                PQB_INFO(kLogTag,
                         "Skipping unclonable pNext struct type=%d preceding stripped extension",
                         node->type);
            }
        }
    }

    out.new_next = sanitized_tail;
    return out;
}

}  // namespace

// ============================================================================
// Public API Implementation
// ============================================================================

void xr_composition_apply_config(const PackageConfig& cfg) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.color_space_mode = cfg.color_space_mode;
    g_state.emulate_composition_layers = cfg.emulate_composition_layers;
    g_state.space_warp_mode = cfg.space_warp_mode;
    g_color_space_mode_atomic.store(static_cast<int32_t>(cfg.color_space_mode),
                                    std::memory_order_release);
    refresh_policy_atomics_locked();

    PQB_INFO(kLogTag,
             "Applied config: color_space_mode=%d emulate_composition_layers=%d space_warp_mode=%d",
             static_cast<int32_t>(g_state.color_space_mode),
             g_state.emulate_composition_layers ? 1 : 0,
             static_cast<int32_t>(g_state.space_warp_mode));
}

void xr_composition_on_instance_created(XrInstance instance,
                                        PFN_xrGetInstanceProcAddr gipa,
                                        bool native_color_space,
                                        bool native_alpha_blend,
                                        bool native_depth_test,
                                        bool native_image_layout,
                                        bool native_settings,
                                        bool native_space_warp) {
    PFN_xrEnumerateColorSpacesFB enum_cs = nullptr;
    PFN_xrSetColorSpaceFB set_cs = nullptr;

    if (native_color_space && instance != XR_NULL_HANDLE && gipa != nullptr) {
        PFN_xrVoidFunction fn = nullptr;
        if (gipa(instance, "xrEnumerateColorSpacesFB", &fn) == XR_SUCCESS && fn != nullptr) {
            enum_cs = reinterpret_cast<PFN_xrEnumerateColorSpacesFB>(fn);
        }
        fn = nullptr;
        if (gipa(instance, "xrSetColorSpaceFB", &fn) == XR_SUCCESS && fn != nullptr) {
            set_cs = reinterpret_cast<PFN_xrSetColorSpaceFB>(fn);
        }
    }

    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.instance = instance;
    g_state.native_color_space = native_color_space;
    g_state.native_alpha_blend = native_alpha_blend;
    g_state.native_depth_test = native_depth_test;
    g_state.native_image_layout = native_image_layout;
    g_state.native_settings = native_settings;
    g_state.native_space_warp = native_space_warp;
    g_state.native_enumerate_color_spaces = enum_cs;
    g_state.native_set_color_space = set_cs;
    g_state.current_color_space = XR_COLOR_SPACE_REC709_FB;
    g_state.native_handled_color_space = false;
    g_state.logged_unknown_next_warning = false;
    g_current_color_space_atomic.store(XR_COLOR_SPACE_REC709_FB, std::memory_order_release);
    g_native_handled_cs_atomic.store(false, std::memory_order_release);
    g_logged_unknown_next_atomic.store(false, std::memory_order_relaxed);
    refresh_policy_atomics_locked();

    PQB_INFO(kLogTag,
             "Instance created: native[color_space=%d alpha_blend=%d depth_test=%d "
             "image_layout=%d settings=%d space_warp=%d]",
             native_color_space ? 1 : 0,
             native_alpha_blend ? 1 : 0,
             native_depth_test ? 1 : 0,
             native_image_layout ? 1 : 0,
             native_settings ? 1 : 0,
             native_space_warp ? 1 : 0);
}

void xr_composition_on_instance_destroyed() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state.instance = XR_NULL_HANDLE;
    g_state.native_color_space = false;
    g_state.native_alpha_blend = false;
    g_state.native_depth_test = false;
    g_state.native_image_layout = false;
    g_state.native_settings = false;
    g_state.native_space_warp = false;
    g_state.native_enumerate_color_spaces = nullptr;
    g_state.native_set_color_space = nullptr;
    g_state.current_color_space = XR_COLOR_SPACE_REC709_FB;
    g_state.native_handled_color_space = false;
    g_state.logged_unknown_next_warning = false;
    g_current_color_space_atomic.store(XR_COLOR_SPACE_REC709_FB, std::memory_order_release);
    g_native_handled_cs_atomic.store(false, std::memory_order_release);
    g_logged_unknown_next_atomic.store(false, std::memory_order_relaxed);
    refresh_policy_atomics_locked();
}

void xr_composition_fill_system_properties(void* system_properties_next,
                                           uint32_t eye_w,
                                           uint32_t eye_h) {
    if (system_properties_next == nullptr) {
        return;
    }

    bool native_cs = false;
    SpaceWarpMode sw_mode = SpaceWarpMode::DISABLED;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        native_cs = g_state.native_color_space;
        sw_mode = g_state.space_warp_mode;
    }

    auto* cur = reinterpret_cast<XrBaseOutStructure*>(system_properties_next);
    uint32_t depth = 0;
    while (cur != nullptr && depth < kMaxStructChainDepth) {
        if (cur->type == XR_TYPE_SYSTEM_COLOR_SPACE_PROPERTIES_FB) {
            auto* cs_props = reinterpret_cast<XrSystemColorSpacePropertiesFB*>(cur);
            if (!native_cs || cs_props->colorSpace == XR_COLOR_SPACE_UNMANAGED_FB) {
                cs_props->colorSpace = XR_COLOR_SPACE_REC709_FB;
            }
        } else if (cur->type == XR_TYPE_SYSTEM_SPACE_WARP_PROPERTIES_FB) {
            if (sw_mode == SpaceWarpMode::COMPAT_EMULATE) {
                auto* sw_props = reinterpret_cast<XrSystemSpaceWarpPropertiesFB*>(cur);
                sw_props->recommendedMotionVectorImageRectWidth = align_quarter_dim_16(eye_w);
                sw_props->recommendedMotionVectorImageRectHeight = align_quarter_dim_16(eye_h);
            }
        }
        cur = cur->next;
        ++depth;
    }
}

ColorTransformParams xr_composition_get_color_transform() {
    const auto mode = static_cast<ColorSpaceMode>(
        g_color_space_mode_atomic.load(std::memory_order_acquire));
    const XrColorSpaceFB current_cs =
        g_current_color_space_atomic.load(std::memory_order_acquire);
    const bool native_handled =
        g_native_handled_cs_atomic.load(std::memory_order_acquire);

    switch (mode) {
        case ColorSpaceMode::AUTO_GAME:
            if (native_handled) {
                return make_identity_transform();
            }
            return transform_for_xr_color_space(current_cs);
        case ColorSpaceMode::REC709:
            return make_identity_transform();
        case ColorSpaceMode::QUEST_2:
            return make_quest2_calibration_transform();
        case ColorSpaceMode::P3:
            return make_p3_to_rec709_transform();
        case ColorSpaceMode::SRGB_LINEAR:
            return make_srgb_linear_transform();
        case ColorSpaceMode::VIVID_BOOST:
            return make_vivid_boost_transform();
        default:
            return make_identity_transform();
    }
}

void* xr_composition_get_proc_addr(const char* name, void* orig_fn) {
    if (name == nullptr) {
        return nullptr;
    }

    if (std::strcmp(name, "xrEnumerateColorSpacesFB") == 0) {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_state.color_space_mode == ColorSpaceMode::REC709 && !g_state.native_color_space) {
            return nullptr;
        }
        if (orig_fn != nullptr && g_state.native_enumerate_color_spaces == nullptr) {
            g_state.native_enumerate_color_spaces =
                reinterpret_cast<PFN_xrEnumerateColorSpacesFB>(orig_fn);
        }
        return reinterpret_cast<void*>(&hook_xrEnumerateColorSpacesFB);
    }

    if (std::strcmp(name, "xrSetColorSpaceFB") == 0) {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_state.color_space_mode == ColorSpaceMode::REC709 && !g_state.native_color_space) {
            return nullptr;
        }
        if (orig_fn != nullptr && g_state.native_set_color_space == nullptr) {
            g_state.native_set_color_space =
                reinterpret_cast<PFN_xrSetColorSpaceFB>(orig_fn);
        }
        return reinterpret_cast<void*>(&hook_xrSetColorSpaceFB);
    }

    return nullptr;
}

CompositionSanitizeResult xr_composition_sanitize_end_frame_layers(
    const XrCompositionLayerBaseHeader* const* in_layers,
    uint32_t in_count,
    SanitizedFrameStorage& storage) {
    CompositionSanitizeResult result{};

    storage.layers.clear();
    storage.proj_copies.clear();
    storage.view_copies_used = 0;
    storage.aux_next_used = 0;

    if (in_layers == nullptr || in_count == 0) {
        return result;
    }

    // Reserve exact upper bounds so pointers taken into proj_copies and
    // view_copies remain stable for the lifetime of this frame submission.
    storage.layers.reserve(in_count);
    storage.proj_copies.reserve(in_count);
    if (storage.view_copies.size() < in_count) {
        storage.view_copies.resize(in_count);
    }

    const SanitizePolicy policy = snapshot_sanitize_policy();

    for (uint32_t i = 0; i < in_count; ++i) {
        const XrCompositionLayerBaseHeader* base = in_layers[i];
        if (base == nullptr) {
            storage.layers.push_back(nullptr);
            continue;
        }

        const ChainSanitizeOutcome layer_chain = sanitize_next_chain(
            base->next,
            base->layerFlags,
            /*inspect_layer_extensions=*/true,
            policy,
            result,
            storage);

        if (base->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
            const auto* proj = reinterpret_cast<const XrCompositionLayerProjection*>(base);

            bool any_view_stripped = false;
            if (proj->views != nullptr && proj->viewCount > 0) {
                for (uint32_t v = 0; v < proj->viewCount; ++v) {
                    const auto* cur =
                        reinterpret_cast<const XrBaseInStructure*>(proj->views[v].next);
                    uint32_t depth = 0;
                    while (cur != nullptr && depth < kMaxStructChainDepth) {
                        if (should_strip_next_type(cur->type, policy)) {
                            any_view_stripped = true;
                            break;
                        }
                        cur = cur->next;
                        ++depth;
                    }
                    if (any_view_stripped) {
                        break;
                    }
                }
            }

            if (!layer_chain.stripped_any && !layer_chain.flags_modified && !any_view_stripped) {
                storage.layers.push_back(base);
                continue;
            }

            XrCompositionLayerProjection proj_copy = *proj;
            proj_copy.next = layer_chain.new_next;
            proj_copy.layerFlags = layer_chain.new_layer_flags;

            if (any_view_stripped && proj->views != nullptr && proj->viewCount > 0) {
                if (storage.view_copies_used >= storage.view_copies.size()) {
                    storage.view_copies.resize(storage.view_copies_used + 1);
                }
                auto& views_copy = storage.view_copies[storage.view_copies_used++];
                views_copy.assign(proj->views, proj->views + proj->viewCount);
                for (uint32_t v = 0; v < proj->viewCount; ++v) {
                    const ChainSanitizeOutcome view_chain = sanitize_next_chain(
                        views_copy[v].next,
                        0,
                        /*inspect_layer_extensions=*/false,
                        policy,
                        result,
                        storage);
                    views_copy[v].next = view_chain.new_next;
                }
                proj_copy.views = views_copy.data();
            }

            storage.proj_copies.push_back(proj_copy);
            storage.layers.push_back(
                reinterpret_cast<const XrCompositionLayerBaseHeader*>(&storage.proj_copies.back()));
            continue;
        }

        const size_t layer_size = known_layer_struct_size(base->type);
        if (layer_size > 0) {
            if (!layer_chain.stripped_any && !layer_chain.flags_modified) {
                storage.layers.push_back(base);
                continue;
            }

            uint8_t* layer_buf = alloc_aux_node(storage, layer_size);
            std::memcpy(layer_buf, base, layer_size);
            auto* layer_copy = reinterpret_cast<XrCompositionLayerBaseHeader*>(layer_buf);
            layer_copy->next = layer_chain.new_next;
            layer_copy->layerFlags = layer_chain.new_layer_flags;
            storage.layers.push_back(layer_copy);
            continue;
        }

        // For any other composition layer type whose struct size is unknown,
        // never mutate caller memory; forward the original pointer as-is.
        storage.layers.push_back(base);
    }

    return result;
}

}  // namespace pqb
