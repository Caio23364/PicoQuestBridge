#include "gles_upscaler.hpp"
#include "logger.hpp"

#include <EGL/egl.h>
#include <GLES3/gl3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace pqb {

namespace {

constexpr const char* TAG = "GlesUpscaler";
constexpr GLenum kGlFramebufferSrgbExt = 0x8DB9;

enum class GlesProgramKind : size_t {
    SGSR_2D = 0,
    SGSR_ARRAY = 1,
    FSR_EASU_2D = 2,
    FSR_EASU_ARRAY = 3,
    FSR_RCAS_2D = 4,
    COLOR_BLIT_2D = 5,
    COLOR_BLIT_ARRAY = 6,
    COUNT = 7
};

constexpr size_t kProgramCount = static_cast<size_t>(GlesProgramKind::COUNT);

struct FboCacheKey {
    GLuint texture = 0;
    uint32_t layer = 0;
    bool is_array = false;

    bool operator==(const FboCacheKey& o) const = default;
};

struct FboCacheKeyHash {
    size_t operator()(const FboCacheKey& k) const noexcept {
        size_t h = std::hash<uint32_t>{}(k.texture);
        h ^= std::hash<uint32_t>{}(k.layer) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        h ^= std::hash<bool>{}(k.is_array) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return h;
    }
};

// Function pointer types for dynamic GLES3/EGL resolution (zero DT_NEEDED)
using PFN_eglGetProcAddress_t = void* (*)(const char*);
using PFN_eglGetCurrentContext_t = EGLContext (*)(void);

using PFN_glGetStringi_t = const GLubyte* (*)(GLenum, GLuint);
using PFN_glGetIntegerv_t = void (*)(GLenum, GLint*);
using PFN_glGetBooleanv_t = void (*)(GLenum, GLboolean*);
using PFN_glIsEnabled_t = GLboolean (*)(GLenum);
using PFN_glEnable_t = void (*)(GLenum);
using PFN_glDisable_t = void (*)(GLenum);
using PFN_glColorMask_t = void (*)(GLboolean, GLboolean, GLboolean, GLboolean);
using PFN_glViewport_t = void (*)(GLint, GLint, GLsizei, GLsizei);
using PFN_glScissor_t = void (*)(GLint, GLint, GLsizei, GLsizei);

using PFN_glGenFramebuffers_t = void (*)(GLsizei, GLuint*);
using PFN_glDeleteFramebuffers_t = void (*)(GLsizei, const GLuint*);
using PFN_glBindFramebuffer_t = void (*)(GLenum, GLuint);
using PFN_glFramebufferTexture2D_t = void (*)(GLenum, GLenum, GLenum, GLuint, GLint);
using PFN_glFramebufferTextureLayer_t = void (*)(GLenum, GLenum, GLuint, GLint, GLint);
using PFN_glCheckFramebufferStatus_t = GLenum (*)(GLenum);
using PFN_glInvalidateFramebuffer_t = void (*)(GLenum, GLsizei, const GLenum*);

using PFN_glGenTextures_t = void (*)(GLsizei, GLuint*);
using PFN_glDeleteTextures_t = void (*)(GLsizei, const GLuint*);
using PFN_glActiveTexture_t = void (*)(GLenum);
using PFN_glBindTexture_t = void (*)(GLenum, GLuint);
using PFN_glTexImage2D_t = void (*)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum,
                                    const void*);
using PFN_glTexParameteri_t = void (*)(GLenum, GLenum, GLint);

using PFN_glGenSamplers_t = void (*)(GLsizei, GLuint*);
using PFN_glDeleteSamplers_t = void (*)(GLsizei, const GLuint*);
using PFN_glBindSampler_t = void (*)(GLuint, GLuint);
using PFN_glSamplerParameteri_t = void (*)(GLuint, GLenum, GLint);

using PFN_glGenVertexArrays_t = void (*)(GLsizei, GLuint*);
using PFN_glDeleteVertexArrays_t = void (*)(GLsizei, const GLuint*);
using PFN_glBindVertexArray_t = void (*)(GLuint);

using PFN_glCreateShader_t = GLuint (*)(GLenum);
using PFN_glDeleteShader_t = void (*)(GLuint);
using PFN_glShaderSource_t = void (*)(GLuint, GLsizei, const GLchar* const*, const GLint*);
using PFN_glCompileShader_t = void (*)(GLuint);
using PFN_glGetShaderiv_t = void (*)(GLuint, GLenum, GLint*);
using PFN_glGetShaderInfoLog_t = void (*)(GLuint, GLsizei, GLsizei*, GLchar*);

using PFN_glCreateProgram_t = GLuint (*)(void);
using PFN_glDeleteProgram_t = void (*)(GLuint);
using PFN_glAttachShader_t = void (*)(GLuint, GLuint);
using PFN_glLinkProgram_t = void (*)(GLuint);
using PFN_glGetProgramiv_t = void (*)(GLuint, GLenum, GLint*);
using PFN_glGetProgramInfoLog_t = void (*)(GLuint, GLsizei, GLsizei*, GLchar*);
using PFN_glUseProgram_t = void (*)(GLuint);
using PFN_glGetUniformLocation_t = GLint (*)(GLuint, const GLchar*);
using PFN_glUniform1i_t = void (*)(GLint, GLint);
using PFN_glUniform4f_t = void (*)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
using PFN_glDrawArrays_t = void (*)(GLenum, GLint, GLsizei);

struct GlesProcs {
    PFN_eglGetProcAddress_t eglGetProcAddress = nullptr;
    PFN_eglGetCurrentContext_t eglGetCurrentContext = nullptr;

    PFN_glGetStringi_t glGetStringi = nullptr;
    PFN_glGetIntegerv_t glGetIntegerv = nullptr;
    PFN_glGetBooleanv_t glGetBooleanv = nullptr;
    PFN_glIsEnabled_t glIsEnabled = nullptr;
    PFN_glEnable_t glEnable = nullptr;
    PFN_glDisable_t glDisable = nullptr;
    PFN_glColorMask_t glColorMask = nullptr;
    PFN_glViewport_t glViewport = nullptr;
    PFN_glScissor_t glScissor = nullptr;

    PFN_glGenFramebuffers_t glGenFramebuffers = nullptr;
    PFN_glDeleteFramebuffers_t glDeleteFramebuffers = nullptr;
    PFN_glBindFramebuffer_t glBindFramebuffer = nullptr;
    PFN_glFramebufferTexture2D_t glFramebufferTexture2D = nullptr;
    PFN_glFramebufferTextureLayer_t glFramebufferTextureLayer = nullptr;
    PFN_glCheckFramebufferStatus_t glCheckFramebufferStatus = nullptr;
    PFN_glInvalidateFramebuffer_t glInvalidateFramebuffer = nullptr;

    PFN_glGenTextures_t glGenTextures = nullptr;
    PFN_glDeleteTextures_t glDeleteTextures = nullptr;
    PFN_glActiveTexture_t glActiveTexture = nullptr;
    PFN_glBindTexture_t glBindTexture = nullptr;
    PFN_glTexImage2D_t glTexImage2D = nullptr;
    PFN_glTexParameteri_t glTexParameteri = nullptr;

    PFN_glGenSamplers_t glGenSamplers = nullptr;
    PFN_glDeleteSamplers_t glDeleteSamplers = nullptr;
    PFN_glBindSampler_t glBindSampler = nullptr;
    PFN_glSamplerParameteri_t glSamplerParameteri = nullptr;

    PFN_glGenVertexArrays_t glGenVertexArrays = nullptr;
    PFN_glDeleteVertexArrays_t glDeleteVertexArrays = nullptr;
    PFN_glBindVertexArray_t glBindVertexArray = nullptr;

    PFN_glCreateShader_t glCreateShader = nullptr;
    PFN_glDeleteShader_t glDeleteShader = nullptr;
    PFN_glShaderSource_t glShaderSource = nullptr;
    PFN_glCompileShader_t glCompileShader = nullptr;
    PFN_glGetShaderiv_t glGetShaderiv = nullptr;
    PFN_glGetShaderInfoLog_t glGetShaderInfoLog = nullptr;

    PFN_glCreateProgram_t glCreateProgram = nullptr;
    PFN_glDeleteProgram_t glDeleteProgram = nullptr;
    PFN_glAttachShader_t glAttachShader = nullptr;
    PFN_glLinkProgram_t glLinkProgram = nullptr;
    PFN_glGetProgramiv_t glGetProgramiv = nullptr;
    PFN_glGetProgramInfoLog_t glGetProgramInfoLog = nullptr;
    PFN_glUseProgram_t glUseProgram = nullptr;
    PFN_glGetUniformLocation_t glGetUniformLocation = nullptr;
    PFN_glUniform1i_t glUniform1i = nullptr;
    PFN_glUniform4f_t glUniform4f = nullptr;
    PFN_glDrawArrays_t glDrawArrays = nullptr;
};

struct GlProgramHandle {
    GLuint program = 0;
    GLint loc_src_uv_rect = -1;
    GLint loc_src_tex_size = -1;
    GLint loc_color_row0 = -1;
    GLint loc_color_row1 = -1;
    GLint loc_color_row2 = -1;
    GLint loc_flags = -1;
    GLint loc_tex = -1;
};

struct GlesUpscalerSession {
    bool procs_loaded = false;
    bool gl_objects_ready = false;
    bool failed = false;
    bool srgb_ext_checked = false;
    bool srgb_ext_supported = false;

    GlesProcs fn{};

    GLuint vao = 0;
    GLuint linear_sampler = 0;
    GLuint inter_fbo = 0;
    GLuint inter_tex = 0;
    uint32_t inter_width = 0;
    uint32_t inter_height = 0;
    GLenum inter_internal_format = 0;

    std::unordered_map<FboCacheKey, GLuint, FboCacheKeyHash> dst_fbo_cache;
    std::vector<GLuint> pending_delete_fbos;

    std::array<GlProgramHandle, kProgramCount> programs{};
};

std::mutex g_gles_mutex;
std::unordered_map<XrSession, std::unique_ptr<GlesUpscalerSession>> g_gles_sessions;

// ============================================================================
// Embedded GLSL ES 3.00 Shaders (compatible with ES 3.0 and ES 3.1)
// ============================================================================

constexpr const char* kFullscreenVertGlsl = R"GLSL(#version 300 es
precision highp float;

uniform vec4 u_src_uv_rect; // u0, v0, u_scale, v_scale
uniform vec4 u_flags;       // array_layer, flip_y, dst_w, dst_h

out vec2 v_uv;

void main() {
    float x = (gl_VertexID == 1) ? 3.0 : -1.0;
    float y = (gl_VertexID == 2) ? 3.0 : -1.0;
    gl_Position = vec4(x, y, 0.0, 1.0);

    vec2 base_uv = vec2((x + 1.0) * 0.5, (y + 1.0) * 0.5);
    base_uv.y = mix(base_uv.y, 1.0 - base_uv.y, u_flags.y);
    v_uv = u_src_uv_rect.xy + base_uv * u_src_uv_rect.zw;
}
)GLSL";

constexpr const char* kFragCommonHeader = R"GLSL(
precision highp float;
precision highp sampler2D;
precision highp sampler2DArray;

uniform vec4 u_src_uv_rect;  // u0, v0, u_scale, v_scale
uniform vec4 u_src_tex_size; // src_w, src_h, 1/src_w, 1/src_h
uniform vec4 u_color_row0;   // m00, m01, m02, gamma
uniform vec4 u_color_row1;   // m10, m11, m12, contrast
uniform vec4 u_color_row2;   // m20, m21, m22, sharpness
uniform vec4 u_flags;        // array_layer, flip_y, dst_w, dst_h

#if PQ_USE_ARRAY
uniform sampler2DArray u_tex;
vec4 sample_src(vec2 uv) {
    vec2 clamped = clamp(uv, u_src_uv_rect.xy + 0.5 * u_src_tex_size.zw,
                         u_src_uv_rect.xy + u_src_uv_rect.zw - 0.5 * u_src_tex_size.zw);
    return texture(u_tex, vec3(clamped, u_flags.x));
}
#else
uniform sampler2D u_tex;
vec4 sample_src(vec2 uv) {
    vec2 clamped = clamp(uv, u_src_uv_rect.xy + 0.5 * u_src_tex_size.zw,
                         u_src_uv_rect.xy + u_src_uv_rect.zw - 0.5 * u_src_tex_size.zw);
    return texture(u_tex, clamped);
}
#endif

in vec2 v_uv;
out vec4 frag_color;

mediump vec3 apply_color_grade(mediump vec3 c) {
    mediump vec3 m = vec3(
        dot(u_color_row0.xyz, c),
        dot(u_color_row1.xyz, c),
        dot(u_color_row2.xyz, c)
    );
    m = max(m, vec3(0.0));
    mediump float gamma = u_color_row0.w;
    if (abs(gamma - 1.0) > 1e-4 && gamma > 0.0) {
        m = pow(max(m, vec3(1e-6)), vec3(gamma));
    }
    mediump float contrast = u_color_row1.w;
    if (abs(contrast - 1.0) > 1e-4) {
        m = max((m - 0.5) * contrast + 0.5, vec3(0.0));
    }
    return m;
}
)GLSL";

constexpr const char* kColorBlitBody = R"GLSL(
void main() {
    mediump vec4 s = sample_src(v_uv);
    frag_color = vec4(apply_color_grade(s.rgb), s.a);
}
)GLSL";

constexpr const char* kSgsrV1Body = R"GLSL(
mediump float fast_lanczos2(mediump float x) {
    mediump float w_a = x - 4.0;
    mediump float w_b = x * w_a - w_a;
    w_a *= w_a;
    return w_b * w_a;
}

mediump vec2 weight_y(mediump float dx, mediump float dy, mediump float c,
                      mediump float std_dev, mediump vec2 dir, mediump float aniso) {
    mediump float x = dx * dir.x + dy * dir.y;
    mediump float y = -dx * dir.y + dy * dir.x;
    mediump float d2 = (x * x) * (1.0 - aniso) + (y * y) * (1.0 + aniso);
    mediump float w = fast_lanczos2(min(d2 * std_dev, 4.0));
    return vec2(w * c, w);
}

void main() {
    vec2 inv_size = u_src_tex_size.zw;
    vec2 tex_pos = v_uv * u_src_tex_size.xy - 0.5;
    vec2 base_pos = floor(tex_pos);
    mediump vec2 f = tex_pos - base_pos;
    vec2 base_uv = (base_pos + 0.5) * inv_size;

    // 1 bilinear center + 8 unique cross taps (zero duplicate fetches: e==c10, s==c01)
    mediump vec4 center = sample_src(v_uv);
    mediump vec3 c00 = sample_src(base_uv).rgb;
    mediump vec3 c10 = sample_src(base_uv + vec2( inv_size.x,  0.0)).rgb;
    mediump vec3 c01 = sample_src(base_uv + vec2( 0.0,         inv_size.y)).rgb;
    mediump vec3 c11 = sample_src(base_uv + vec2( inv_size.x,  inv_size.y)).rgb;
    mediump vec3 n   = sample_src(base_uv + vec2( 0.0,        -inv_size.y)).rgb;
    mediump vec3 w   = sample_src(base_uv + vec2(-inv_size.x,  0.0)).rgb;
    mediump vec3 e2  = sample_src(base_uv + vec2( 2.0 * inv_size.x, 0.0)).rgb;
    mediump vec3 s2  = sample_src(base_uv + vec2( 0.0,  2.0 * inv_size.y)).rgb;

    const mediump vec3 luma_w = vec3(0.25, 0.5, 0.25);
    mediump float l00 = dot(c00, luma_w);
    mediump float l10 = dot(c10, luma_w);
    mediump float l01 = dot(c01, luma_w);
    mediump float l11 = dot(c11, luma_w);
    mediump float ln  = dot(n,   luma_w);
    mediump float lw  = dot(w,   luma_w);
    mediump float le2 = dot(e2,  luma_w);
    mediump float ls2 = dot(s2,  luma_w);

    mediump float min_l = min(min(l00, l10), min(l01, l11));
    mediump float max_l = max(max(l00, l10), max(l01, l11));
    mediump float edge_contrast = max_l - min_l;

    // Edge tangent direction and anisotropy across the 2x2 core + outer cross
    mediump float gx = 0.5 * ((l10 - lw) + (le2 - l00));
    mediump float gy = 0.5 * ((l01 - ln) + (ls2 - l00));
    mediump float d1 = l11 - l00;
    mediump float d2 = l01 - l10;
    mediump vec2 tangent = vec2(-(gy + 0.25 * (d1 + d2)), gx + 0.25 * (d1 - d2));
    mediump float len_sq = dot(tangent, tangent);
    mediump vec2 edge_dir = (len_sq > 1e-10) ? (tangent * inversesqrt(len_sq)) : vec2(1.0, 0.0);

    mediump float edge_str = clamp((edge_contrast - 0.03137) / max(edge_contrast, 1e-4), 0.0, 1.0);
    mediump float std_dev = mix(0.85, 1.15, edge_str);
    mediump float aniso = 0.45 * edge_str;

    mediump vec2 acc = vec2(0.0);
    acc += weight_y( 0.0 - f.x, -1.0 - f.y, ln,  std_dev, edge_dir, aniso);
    acc += weight_y(-1.0 - f.x,  0.0 - f.y, lw,  std_dev, edge_dir, aniso);
    acc += weight_y( 0.0 - f.x,  0.0 - f.y, l00, std_dev, edge_dir, aniso);
    acc += weight_y( 1.0 - f.x,  0.0 - f.y, l10, std_dev, edge_dir, aniso);
    acc += weight_y( 2.0 - f.x,  0.0 - f.y, le2, std_dev, edge_dir, aniso);
    acc += weight_y( 0.0 - f.x,  1.0 - f.y, l01, std_dev, edge_dir, aniso);
    acc += weight_y( 1.0 - f.x,  1.0 - f.y, l11, std_dev, edge_dir, aniso);
    acc += weight_y( 0.0 - f.x,  2.0 - f.y, ls2, std_dev, edge_dir, aniso);

    mediump float base_l = dot(center.rgb, luma_w);
    mediump float lanczos_l = (abs(acc.y) > 1e-5) ? (acc.x / acc.y) : base_l;
    mediump float clamped_l = clamp(lanczos_l, min_l, max_l);

    // Always run edge-directed upscaling even when sharpness == 0.0;
    // sharpness adds high-pass edge crispness bounded by local extrema.
    mediump float sharpness = clamp(u_color_row2.w, 0.0, 1.0);
    mediump float edge_l = mix(base_l, clamped_l, mix(0.45, 1.0, edge_str));
    mediump float avg_ring = 0.25 * (ln + lw + l10 + l01);
    mediump float sharp_gain = sharpness * mix(0.25, 0.85, edge_str);
    mediump float final_l = clamp(edge_l + (clamped_l - avg_ring) * sharp_gain, min_l, max_l);

    mediump vec3 rgb = max(center.rgb + vec3(final_l - base_l), vec3(0.0));
    frag_color = vec4(apply_color_grade(rgb), center.a);
}
)GLSL";

constexpr const char* kFsr1EasuBody = R"GLSL(
mediump float easu_luma(mediump vec3 c) {
    return c.g * 0.5 + (c.r + c.b) * 0.25;
}

void easu_tap(inout mediump vec3 a_c, inout mediump float a_w, mediump vec2 off,
              mediump vec2 dir, mediump vec2 len, mediump float lob, mediump float clp,
              mediump vec3 c) {
    mediump vec2 v;
    v.x = (off.x * dir.x) + (off.y * dir.y);
    v.y = (off.x * (-dir.y)) + (off.y * dir.x);
    v *= len;
    mediump float d2 = min(dot(v, v), clp);
    mediump float w_b = 0.4 * d2 - 1.0;
    mediump float w_a = lob * d2 - 1.0;
    w_b *= w_b;
    w_a *= w_a;
    w_b = 1.5625 * w_b - 0.5625;
    mediump float w = w_b * w_a;
    a_c += c * w;
    a_w += w;
}

void easu_set(inout mediump vec2 dir, inout mediump float len, mediump vec2 pp,
              bool bi_s, bool bi_t, bool bi_u, bool bi_v,
              mediump float l_a, mediump float l_b, mediump float l_c,
              mediump float l_d, mediump float l_e) {
    mediump float w = 0.0;
    if (bi_s) w = (1.0 - pp.x) * (1.0 - pp.y);
    if (bi_t) w = pp.x * (1.0 - pp.y);
    if (bi_u) w = (1.0 - pp.x) * pp.y;
    if (bi_v) w = pp.x * pp.y;

    mediump float dc = l_d - l_c;
    mediump float cb = l_c - l_b;
    mediump float len_x = max(abs(dc), abs(cb));
    len_x = (len_x > 1e-5) ? (1.0 / len_x) : 0.0;
    mediump float dir_x = l_d - l_b;
    dir.x += dir_x * w;
    len_x = clamp(abs(dir_x) * len_x, 0.0, 1.0);
    len_x *= len_x;
    len += len_x * w;

    mediump float ec = l_e - l_c;
    mediump float ca = l_c - l_a;
    mediump float len_y = max(abs(ec), abs(ca));
    len_y = (len_y > 1e-5) ? (1.0 / len_y) : 0.0;
    mediump float dir_y = l_e - l_a;
    dir.y += dir_y * w;
    len_y = clamp(abs(dir_y) * len_y, 0.0, 1.0);
    len_y *= len_y;
    len += len_y * w;
}

void main() {
    vec2 inv_size = u_src_tex_size.zw;
    vec2 pp_full = v_uv * u_src_tex_size.xy - 0.5;
    vec2 fp = floor(pp_full);
    mediump vec2 pp = pp_full - fp;
    vec2 base_uv = (fp + 0.5) * inv_size;

    // 12-tap EASU neighborhood:
    //       b c
    //     e f g h
    //     i j k l
    //       n o
    mediump vec3 b = sample_src(base_uv + vec2( 0.0, -1.0) * inv_size).rgb;
    mediump vec3 c = sample_src(base_uv + vec2( 1.0, -1.0) * inv_size).rgb;
    mediump vec3 e = sample_src(base_uv + vec2(-1.0,  0.0) * inv_size).rgb;
    mediump vec4 f4 = sample_src(base_uv);
    mediump vec4 g4 = sample_src(base_uv + vec2( 1.0,  0.0) * inv_size);
    mediump vec3 h = sample_src(base_uv + vec2( 2.0,  0.0) * inv_size).rgb;
    mediump vec3 i = sample_src(base_uv + vec2(-1.0,  1.0) * inv_size).rgb;
    mediump vec4 j4 = sample_src(base_uv + vec2( 0.0,  1.0) * inv_size);
    mediump vec4 k4 = sample_src(base_uv + vec2( 1.0,  1.0) * inv_size);
    mediump vec3 l = sample_src(base_uv + vec2( 2.0,  1.0) * inv_size).rgb;
    mediump vec3 n = sample_src(base_uv + vec2( 0.0,  2.0) * inv_size).rgb;
    mediump vec3 o = sample_src(base_uv + vec2( 1.0,  2.0) * inv_size).rgb;

    mediump vec3 f = f4.rgb;
    mediump vec3 g = g4.rgb;
    mediump vec3 j = j4.rgb;
    mediump vec3 k = k4.rgb;

    mediump float lb = easu_luma(b);
    mediump float lc = easu_luma(c);
    mediump float le = easu_luma(e);
    mediump float lf = easu_luma(f);
    mediump float lg = easu_luma(g);
    mediump float lh = easu_luma(h);
    mediump float li = easu_luma(i);
    mediump float lj = easu_luma(j);
    mediump float lk = easu_luma(k);
    mediump float ll = easu_luma(l);
    mediump float ln = easu_luma(n);
    mediump float lo = easu_luma(o);

    mediump vec2 dir = vec2(0.0);
    mediump float len = 0.0;
    easu_set(dir, len, pp, true,  false, false, false, lb, le, lf, lg, lj);
    easu_set(dir, len, pp, false, true,  false, false, lc, lf, lg, lh, lk);
    easu_set(dir, len, pp, false, false, true,  false, lf, li, lj, lk, ln);
    easu_set(dir, len, pp, false, false, false, true,  lg, lj, lk, ll, lo);

    mediump float dir_r = dot(dir, dir);
    if (dir_r < 1.0 / 32768.0) {
        dir = vec2(1.0, 0.0);
    } else {
        dir *= inversesqrt(dir_r);
    }

    len = len * 0.5;
    len *= len;
    mediump float stretch = (dir.x * dir.x + dir.y * dir.y) / max(abs(dir.x), abs(dir.y));
    mediump vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    mediump float lob = 0.5 + (1.0 / 4.0 - 0.04 - 0.5) * len;
    mediump float clp = 1.0 / lob;

    mediump vec3 min4 = min(min(f, g), min(j, k));
    mediump vec3 max4 = max(max(f, g), max(j, k));

    mediump vec3 a_c = vec3(0.0);
    mediump float a_w = 0.0;
    easu_tap(a_c, a_w, vec2( 0.0, -1.0) - pp, dir, len2, lob, clp, b);
    easu_tap(a_c, a_w, vec2( 1.0, -1.0) - pp, dir, len2, lob, clp, c);
    easu_tap(a_c, a_w, vec2(-1.0,  0.0) - pp, dir, len2, lob, clp, e);
    easu_tap(a_c, a_w, vec2( 0.0,  0.0) - pp, dir, len2, lob, clp, f);
    easu_tap(a_c, a_w, vec2( 1.0,  0.0) - pp, dir, len2, lob, clp, g);
    easu_tap(a_c, a_w, vec2( 2.0,  0.0) - pp, dir, len2, lob, clp, h);
    easu_tap(a_c, a_w, vec2(-1.0,  1.0) - pp, dir, len2, lob, clp, i);
    easu_tap(a_c, a_w, vec2( 0.0,  1.0) - pp, dir, len2, lob, clp, j);
    easu_tap(a_c, a_w, vec2( 1.0,  1.0) - pp, dir, len2, lob, clp, k);
    easu_tap(a_c, a_w, vec2( 2.0,  1.0) - pp, dir, len2, lob, clp, l);
    easu_tap(a_c, a_w, vec2( 0.0,  2.0) - pp, dir, len2, lob, clp, n);
    easu_tap(a_c, a_w, vec2( 1.0,  2.0) - pp, dir, len2, lob, clp, o);

    mediump vec3 rgb = (abs(a_w) > 1e-5) ? (a_c / a_w) : f;
    rgb = clamp(rgb, min4, max4);

    // Bilinearly interpolate alpha across the 2x2 core (f, g, j, k)
    mediump float alpha_top = mix(f4.a, g4.a, pp.x);
    mediump float alpha_bot = mix(j4.a, k4.a, pp.x);
    mediump float alpha = mix(alpha_top, alpha_bot, pp.y);

    frag_color = vec4(apply_color_grade(rgb), alpha);
}
)GLSL";

constexpr const char* kFsr1RcasBody = R"GLSL(
mediump float rcas_luma(mediump vec3 c) {
    return c.g * 0.5 + (c.r + c.b) * 0.25;
}

void main() {
    vec2 inv_size = u_src_tex_size.zw;

    mediump vec4 e4 = sample_src(v_uv);
    mediump vec3 e = e4.rgb;
    mediump vec3 b = sample_src(v_uv + vec2( 0.0, -inv_size.y)).rgb;
    mediump vec3 d = sample_src(v_uv + vec2(-inv_size.x,  0.0)).rgb;
    mediump vec3 f = sample_src(v_uv + vec2( inv_size.x,  0.0)).rgb;
    mediump vec3 h = sample_src(v_uv + vec2( 0.0,  inv_size.y)).rgb;

    mediump float lb = rcas_luma(b);
    mediump float ld = rcas_luma(d);
    mediump float le = rcas_luma(e);
    mediump float lf = rcas_luma(f);
    mediump float lh = rcas_luma(h);

    // Noise detection
    mediump float nz = 0.25 * (lb + ld + lf + lh) - le;
    mediump float max_l = max(max(max(lb, ld), max(lf, lh)), le);
    mediump float min_l = min(min(min(lb, ld), min(lf, lh)), le);
    nz = clamp(abs(nz) / max(max_l - min_l, 1e-5), 0.0, 1.0);
    nz = -0.5 * nz + 1.0;

    // Min/max of 5-tap ring including center e
    mediump vec3 mn4 = min(min(min(b, d), min(f, h)), e);
    mediump vec3 mx4 = max(max(max(b, d), max(f, h)), e);

    // Limiters for no overshoot (min on negative denominator)
    mediump vec3 hit_min = mn4 / max(4.0 * mx4, vec3(1e-5));
    mediump vec3 hit_max = (1.0 - mx4) / min(4.0 * mn4 - 4.0, vec3(-1e-5));
    mediump vec3 lobe_rgb = max(-hit_min, hit_max);
    mediump float lobe = max(-0.1875, min(max(lobe_rgb.r, max(lobe_rgb.g, lobe_rgb.b)), 0.0));

    // Sharpness scale (0.0 = off, 1.0 = max)
    mediump float sharp = clamp(u_color_row2.w, 0.0, 1.0);
    lobe *= sharp * nz;

    mediump float rcp_w = 1.0 / (4.0 * lobe + 1.0);
    mediump vec3 rgb = max(((b + d + f + h) * lobe + e) * rcp_w, vec3(0.0));

    frag_color = vec4(apply_color_grade(rgb), e4.a);
}
)GLSL";

// ============================================================================
// Dynamic Proc Loading
// ============================================================================

bool load_gles_procs(GlesProcs& fn) {
    void* gles_lib = dlopen("libGLESv3.so", RTLD_NOW | RTLD_NOLOAD);
    if (!gles_lib) {
        gles_lib = dlopen("libGLESv3.so", RTLD_LAZY);
    }
    void* egl_lib = dlopen("libEGL.so", RTLD_NOW | RTLD_NOLOAD);
    if (!egl_lib) {
        egl_lib = dlopen("libEGL.so", RTLD_LAZY);
    }
    if (!gles_lib || !egl_lib) {
        PQB_ERROR(TAG, "Failed to dlopen libGLESv3.so (%p) or libEGL.so (%p)", gles_lib, egl_lib);
        return false;
    }

    fn.eglGetProcAddress =
        reinterpret_cast<PFN_eglGetProcAddress_t>(dlsym(egl_lib, "eglGetProcAddress"));
    fn.eglGetCurrentContext =
        reinterpret_cast<PFN_eglGetCurrentContext_t>(dlsym(egl_lib, "eglGetCurrentContext"));
    if (!fn.eglGetProcAddress || !fn.eglGetCurrentContext) {
        PQB_ERROR(TAG, "Failed to resolve EGL base procs");
        return false;
    }

    auto load = [&](const char* name, auto& out_fn) {
        void* p = dlsym(gles_lib, name);
        if (!p && fn.eglGetProcAddress) {
            p = fn.eglGetProcAddress(name);
        }
        out_fn = reinterpret_cast<std::decay_t<decltype(out_fn)>>(p);
        if (!out_fn) {
            PQB_ERROR(TAG, "Missing GLES3 proc: %s", name);
            return false;
        }
        return true;
    };

    return load("glGetStringi", fn.glGetStringi) &&
           load("glGetIntegerv", fn.glGetIntegerv) &&
           load("glGetBooleanv", fn.glGetBooleanv) &&
           load("glIsEnabled", fn.glIsEnabled) &&
           load("glEnable", fn.glEnable) &&
           load("glDisable", fn.glDisable) &&
           load("glColorMask", fn.glColorMask) &&
           load("glViewport", fn.glViewport) &&
           load("glScissor", fn.glScissor) &&
           load("glGenFramebuffers", fn.glGenFramebuffers) &&
           load("glDeleteFramebuffers", fn.glDeleteFramebuffers) &&
           load("glBindFramebuffer", fn.glBindFramebuffer) &&
           load("glFramebufferTexture2D", fn.glFramebufferTexture2D) &&
           load("glFramebufferTextureLayer", fn.glFramebufferTextureLayer) &&
           load("glCheckFramebufferStatus", fn.glCheckFramebufferStatus) &&
           load("glInvalidateFramebuffer", fn.glInvalidateFramebuffer) &&
           load("glGenTextures", fn.glGenTextures) &&
           load("glDeleteTextures", fn.glDeleteTextures) &&
           load("glActiveTexture", fn.glActiveTexture) &&
           load("glBindTexture", fn.glBindTexture) &&
           load("glTexImage2D", fn.glTexImage2D) &&
           load("glTexParameteri", fn.glTexParameteri) &&
           load("glGenSamplers", fn.glGenSamplers) &&
           load("glDeleteSamplers", fn.glDeleteSamplers) &&
           load("glBindSampler", fn.glBindSampler) &&
           load("glSamplerParameteri", fn.glSamplerParameteri) &&
           load("glGenVertexArrays", fn.glGenVertexArrays) &&
           load("glDeleteVertexArrays", fn.glDeleteVertexArrays) &&
           load("glBindVertexArray", fn.glBindVertexArray) &&
           load("glCreateShader", fn.glCreateShader) &&
           load("glDeleteShader", fn.glDeleteShader) &&
           load("glShaderSource", fn.glShaderSource) &&
           load("glCompileShader", fn.glCompileShader) &&
           load("glGetShaderiv", fn.glGetShaderiv) &&
           load("glGetShaderInfoLog", fn.glGetShaderInfoLog) &&
           load("glCreateProgram", fn.glCreateProgram) &&
           load("glDeleteProgram", fn.glDeleteProgram) &&
           load("glAttachShader", fn.glAttachShader) &&
           load("glLinkProgram", fn.glLinkProgram) &&
           load("glGetProgramiv", fn.glGetProgramiv) &&
           load("glGetProgramInfoLog", fn.glGetProgramInfoLog) &&
           load("glUseProgram", fn.glUseProgram) &&
           load("glGetUniformLocation", fn.glGetUniformLocation) &&
           load("glUniform1i", fn.glUniform1i) &&
           load("glUniform4f", fn.glUniform4f) &&
           load("glDrawArrays", fn.glDrawArrays);
}

// ============================================================================
// Strict GL State Save / Restore Guard
// ============================================================================

class GlStateGuard {
public:
    explicit GlStateGuard(GlesUpscalerSession& session) : s_(session) {
        const auto& fn = s_.fn;

        fn.glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fbo_);
        fn.glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_fbo_);
        fn.glGetIntegerv(GL_CURRENT_PROGRAM, &program_);
        fn.glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao_);
        fn.glGetIntegerv(GL_ACTIVE_TEXTURE, &active_tex_);

        fn.glActiveTexture(GL_TEXTURE0);
        fn.glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex2d_unit0_);
        fn.glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &tex2d_array_unit0_);
        fn.glGetIntegerv(GL_SAMPLER_BINDING, &sampler_unit0_);

        fn.glGetIntegerv(GL_VIEWPORT, viewport_);
        fn.glGetIntegerv(GL_SCISSOR_BOX, scissor_box_);
        scissor_test_ = fn.glIsEnabled(GL_SCISSOR_TEST);
        blend_ = fn.glIsEnabled(GL_BLEND);
        depth_test_ = fn.glIsEnabled(GL_DEPTH_TEST);
        cull_face_ = fn.glIsEnabled(GL_CULL_FACE);
        rasterizer_discard_ = fn.glIsEnabled(GL_RASTERIZER_DISCARD);
        stencil_test_ = fn.glIsEnabled(GL_STENCIL_TEST);
        sample_alpha_to_coverage_ = fn.glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
        sample_coverage_ = fn.glIsEnabled(GL_SAMPLE_COVERAGE);
        fn.glGetBooleanv(GL_COLOR_WRITEMASK, color_mask_);

        if (s_.srgb_ext_supported) {
            framebuffer_srgb_ = fn.glIsEnabled(kGlFramebufferSrgbExt);
        }
    }

    ~GlStateGuard() {
        const auto& fn = s_.fn;

        fn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(draw_fbo_));
        fn.glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(read_fbo_));
        fn.glUseProgram(static_cast<GLuint>(program_));
        fn.glBindVertexArray(static_cast<GLuint>(vao_));

        fn.glActiveTexture(GL_TEXTURE0);
        fn.glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tex2d_unit0_));
        fn.glBindTexture(GL_TEXTURE_2D_ARRAY, static_cast<GLuint>(tex2d_array_unit0_));
        fn.glBindSampler(0, static_cast<GLuint>(sampler_unit0_));
        fn.glActiveTexture(static_cast<GLenum>(active_tex_));

        fn.glViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);
        fn.glScissor(scissor_box_[0], scissor_box_[1], scissor_box_[2], scissor_box_[3]);

        if (scissor_test_) fn.glEnable(GL_SCISSOR_TEST); else fn.glDisable(GL_SCISSOR_TEST);
        if (blend_) fn.glEnable(GL_BLEND); else fn.glDisable(GL_BLEND);
        if (depth_test_) fn.glEnable(GL_DEPTH_TEST); else fn.glDisable(GL_DEPTH_TEST);
        if (cull_face_) fn.glEnable(GL_CULL_FACE); else fn.glDisable(GL_CULL_FACE);
        if (rasterizer_discard_) fn.glEnable(GL_RASTERIZER_DISCARD); else fn.glDisable(GL_RASTERIZER_DISCARD);
        if (stencil_test_) fn.glEnable(GL_STENCIL_TEST); else fn.glDisable(GL_STENCIL_TEST);
        if (sample_alpha_to_coverage_) fn.glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE); else fn.glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
        if (sample_coverage_) fn.glEnable(GL_SAMPLE_COVERAGE); else fn.glDisable(GL_SAMPLE_COVERAGE);
        fn.glColorMask(color_mask_[0], color_mask_[1], color_mask_[2], color_mask_[3]);

        if (s_.srgb_ext_supported) {
            if (framebuffer_srgb_) {
                fn.glEnable(kGlFramebufferSrgbExt);
            } else {
                fn.glDisable(kGlFramebufferSrgbExt);
            }
        }
    }

    GlStateGuard(const GlStateGuard&) = delete;
    GlStateGuard& operator=(const GlStateGuard&) = delete;

private:
    GlesUpscalerSession& s_;
    GLint draw_fbo_ = 0;
    GLint read_fbo_ = 0;
    GLint program_ = 0;
    GLint vao_ = 0;
    GLint active_tex_ = GL_TEXTURE0;
    GLint tex2d_unit0_ = 0;
    GLint tex2d_array_unit0_ = 0;
    GLint sampler_unit0_ = 0;
    GLint viewport_[4] = {0, 0, 0, 0};
    GLint scissor_box_[4] = {0, 0, 0, 0};
    GLboolean scissor_test_ = GL_FALSE;
    GLboolean blend_ = GL_FALSE;
    GLboolean depth_test_ = GL_FALSE;
    GLboolean cull_face_ = GL_FALSE;
    GLboolean rasterizer_discard_ = GL_FALSE;
    GLboolean stencil_test_ = GL_FALSE;
    GLboolean sample_alpha_to_coverage_ = GL_FALSE;
    GLboolean sample_coverage_ = GL_FALSE;
    GLboolean color_mask_[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    GLboolean framebuffer_srgb_ = GL_FALSE;
};

// ============================================================================
// Shader Compilation & GL Resource Helpers
// ============================================================================

GLuint compile_shader(const GlesProcs& fn, GLenum type, const char* src) {
    GLuint shader = fn.glCreateShader(type);
    if (!shader) return 0;

    fn.glShaderSource(shader, 1, &src, nullptr);
    fn.glCompileShader(shader);

    GLint ok = 0;
    fn.glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512]{};
        GLsizei len = 0;
        fn.glGetShaderInfoLog(shader, static_cast<GLsizei>(sizeof(log) - 1), &len, log);
        PQB_ERROR(TAG, "GLSL shader compile failed (type=0x%x): %s", type, log);
        fn.glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GlProgramHandle build_program(const GlesProcs& fn, const char* frag_body, bool is_array) {
    GlProgramHandle handle{};

    std::string frag_src = "#version 300 es\n#define PQ_USE_ARRAY ";
    frag_src += is_array ? "1\n" : "0\n";
    frag_src += kFragCommonHeader;
    frag_src += frag_body;

    GLuint vs = compile_shader(fn, GL_VERTEX_SHADER, kFullscreenVertGlsl);
    if (!vs) return handle;
    GLuint fs = compile_shader(fn, GL_FRAGMENT_SHADER, frag_src.c_str());
    if (!fs) {
        fn.glDeleteShader(vs);
        return handle;
    }

    GLuint prog = fn.glCreateProgram();
    if (!prog) {
        fn.glDeleteShader(vs);
        fn.glDeleteShader(fs);
        return handle;
    }

    fn.glAttachShader(prog, vs);
    fn.glAttachShader(prog, fs);
    fn.glLinkProgram(prog);
    fn.glDeleteShader(vs);
    fn.glDeleteShader(fs);

    GLint ok = 0;
    fn.glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512]{};
        GLsizei len = 0;
        fn.glGetProgramInfoLog(prog, static_cast<GLsizei>(sizeof(log) - 1), &len, log);
        PQB_ERROR(TAG, "GLSL program link failed: %s", log);
        fn.glDeleteProgram(prog);
        return handle;
    }

    handle.program = prog;
    handle.loc_src_uv_rect = fn.glGetUniformLocation(prog, "u_src_uv_rect");
    handle.loc_src_tex_size = fn.glGetUniformLocation(prog, "u_src_tex_size");
    handle.loc_color_row0 = fn.glGetUniformLocation(prog, "u_color_row0");
    handle.loc_color_row1 = fn.glGetUniformLocation(prog, "u_color_row1");
    handle.loc_color_row2 = fn.glGetUniformLocation(prog, "u_color_row2");
    handle.loc_flags = fn.glGetUniformLocation(prog, "u_flags");
    handle.loc_tex = fn.glGetUniformLocation(prog, "u_tex");
    return handle;
}

GlProgramHandle* get_or_create_program(GlesUpscalerSession& s, GlesProgramKind kind) {
    const size_t idx = static_cast<size_t>(kind);
    if (s.programs[idx].program != 0) {
        return &s.programs[idx];
    }

    const char* body = kColorBlitBody;
    bool is_array = false;
    switch (kind) {
        case GlesProgramKind::SGSR_2D:         body = kSgsrV1Body;   is_array = false; break;
        case GlesProgramKind::SGSR_ARRAY:      body = kSgsrV1Body;   is_array = true;  break;
        case GlesProgramKind::FSR_EASU_2D:     body = kFsr1EasuBody; is_array = false; break;
        case GlesProgramKind::FSR_EASU_ARRAY:  body = kFsr1EasuBody; is_array = true;  break;
        case GlesProgramKind::FSR_RCAS_2D:     body = kFsr1RcasBody; is_array = false; break;
        case GlesProgramKind::COLOR_BLIT_2D:   body = kColorBlitBody; is_array = false; break;
        case GlesProgramKind::COLOR_BLIT_ARRAY:body = kColorBlitBody; is_array = true;  break;
        default: break;
    }

    s.programs[idx] = build_program(s.fn, body, is_array);
    return (s.programs[idx].program != 0) ? &s.programs[idx] : nullptr;
}

void detect_gles_extensions(GlesUpscalerSession& s) {
    if (s.srgb_ext_checked) {
        return;
    }
    s.srgb_ext_checked = true;
    s.srgb_ext_supported = false;
    GLint num_exts = 0;
    s.fn.glGetIntegerv(GL_NUM_EXTENSIONS, &num_exts);
    for (GLint i = 0; i < num_exts; ++i) {
        const auto* ext = reinterpret_cast<const char*>(
            s.fn.glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (ext && std::strcmp(ext, "GL_EXT_sRGB_write_control") == 0) {
            s.srgb_ext_supported = true;
            break;
        }
    }
}

void flush_pending_delete_fbos(GlesUpscalerSession& s) {
    if (!s.pending_delete_fbos.empty()) {
        s.fn.glDeleteFramebuffers(static_cast<GLsizei>(s.pending_delete_fbos.size()),
                                  s.pending_delete_fbos.data());
        s.pending_delete_fbos.clear();
    }
}

bool ensure_gl_base_objects(GlesUpscalerSession& s) {
    if (s.gl_objects_ready) {
        return true;
    }
    const auto& fn = s.fn;

    fn.glGenVertexArrays(1, &s.vao);
    fn.glGenFramebuffers(1, &s.inter_fbo);
    fn.glGenSamplers(1, &s.linear_sampler);

    if (!s.vao || !s.inter_fbo || !s.linear_sampler) {
        PQB_ERROR(TAG, "Failed to generate base GLES objects");
        return false;
    }

    fn.glSamplerParameteri(s.linear_sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    fn.glSamplerParameteri(s.linear_sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    fn.glSamplerParameteri(s.linear_sampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    fn.glSamplerParameteri(s.linear_sampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    s.gl_objects_ready = true;
    return true;
}

GLenum pick_intermediate_internal_format(int64_t format) {
    const GLenum fmt = static_cast<GLenum>(format);
    switch (fmt) {
        case GL_RGBA16F:
        case GL_SRGB8_ALPHA8:
        case GL_RGBA8:
        case GL_RGB10_A2:
            return fmt;
        default:
            return GL_RGBA8;
    }
}

bool ensure_intermediate_texture(GlesUpscalerSession& s, uint32_t width, uint32_t height,
                                 GLenum internal_format) {
    if (s.inter_tex != 0 &&
        s.inter_width == width &&
        s.inter_height == height &&
        s.inter_internal_format == internal_format) {
        return true;
    }

    const auto& fn = s.fn;
    if (s.inter_tex == 0) {
        fn.glGenTextures(1, &s.inter_tex);
        if (s.inter_tex == 0) {
            PQB_ERROR(TAG, "Failed to allocate intermediate GL texture");
            return false;
        }
    }

    GLenum pixel_type = GL_UNSIGNED_BYTE;
    if (internal_format == GL_RGBA16F) {
        pixel_type = GL_HALF_FLOAT;
    } else if (internal_format == GL_RGB10_A2) {
        pixel_type = GL_UNSIGNED_INT_2_10_10_10_REV;
    }

    fn.glBindTexture(GL_TEXTURE_2D, s.inter_tex);
    fn.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    fn.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    fn.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    fn.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    fn.glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internal_format),
                    static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
                    GL_RGBA, pixel_type, nullptr);

    fn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s.inter_fbo);
    fn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                              GL_TEXTURE_2D, s.inter_tex, 0);
    GLenum status = fn.glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        PQB_ERROR(TAG, "Intermediate FBO incomplete: 0x%x", status);
        return false;
    }

    s.inter_width = width;
    s.inter_height = height;
    s.inter_internal_format = internal_format;
    return true;
}

GLuint get_or_create_dst_fbo(GlesUpscalerSession& s, GLuint dst_tex, bool is_array,
                             uint32_t array_idx) {
    const FboCacheKey key{dst_tex, is_array ? array_idx : 0u, is_array};
    auto it = s.dst_fbo_cache.find(key);
    if (it != s.dst_fbo_cache.end()) {
        return it->second;
    }

    const auto& fn = s.fn;
    GLuint fbo = 0;
    fn.glGenFramebuffers(1, &fbo);
    if (!fbo) {
        return 0;
    }

    fn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
    if (is_array) {
        fn.glFramebufferTextureLayer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                     dst_tex, 0, static_cast<GLint>(array_idx));
    } else {
        fn.glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                  GL_TEXTURE_2D, dst_tex, 0);
    }

    const GLenum fb_status = fn.glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
    if (fb_status != GL_FRAMEBUFFER_COMPLETE) {
        PQB_ERROR(TAG, "Destination FBO incomplete: 0x%x (dst_tex=%u, is_array=%d, layer=%u)",
                  fb_status, dst_tex, is_array ? 1 : 0, array_idx);
        fn.glDeleteFramebuffers(1, &fbo);
        return 0;
    }

    s.dst_fbo_cache.emplace(key, fbo);
    return fbo;
}

void destroy_gl_resources(GlesUpscalerSession& s) {
    if (!s.procs_loaded) return;
    if (s.fn.eglGetCurrentContext() == EGL_NO_CONTEXT) {
        s.dst_fbo_cache.clear();
        s.pending_delete_fbos.clear();
        return;
    }

    flush_pending_delete_fbos(s);
    for (const auto& [k, fbo] : s.dst_fbo_cache) {
        if (fbo) {
            s.fn.glDeleteFramebuffers(1, &fbo);
        }
    }
    s.dst_fbo_cache.clear();

    for (auto& p : s.programs) {
        if (p.program) {
            s.fn.glDeleteProgram(p.program);
            p.program = 0;
        }
    }
    if (s.inter_tex) {
        s.fn.glDeleteTextures(1, &s.inter_tex);
        s.inter_tex = 0;
    }
    if (s.inter_fbo) {
        s.fn.glDeleteFramebuffers(1, &s.inter_fbo);
        s.inter_fbo = 0;
    }
    if (s.linear_sampler) {
        s.fn.glDeleteSamplers(1, &s.linear_sampler);
        s.linear_sampler = 0;
    }
    if (s.vao) {
        s.fn.glDeleteVertexArrays(1, &s.vao);
        s.vao = 0;
    }
    s.gl_objects_ready = false;
}

void bind_uniforms_and_draw(const GlesProcs& fn, const GlProgramHandle& prog,
                            GLenum src_target, GLuint src_tex, GLuint sampler,
                            const float uv_rect[4], const float tex_size[4],
                            const float row0[4], const float row1[4], const float row2[4],
                            const float flags[4],
                            int32_t vp_x, int32_t vp_y, uint32_t vp_w, uint32_t vp_h) {
    fn.glUseProgram(prog.program);
    if (prog.loc_src_uv_rect >= 0) {
        fn.glUniform4f(prog.loc_src_uv_rect, uv_rect[0], uv_rect[1], uv_rect[2], uv_rect[3]);
    }
    if (prog.loc_src_tex_size >= 0) {
        fn.glUniform4f(prog.loc_src_tex_size, tex_size[0], tex_size[1], tex_size[2], tex_size[3]);
    }
    if (prog.loc_color_row0 >= 0) {
        fn.glUniform4f(prog.loc_color_row0, row0[0], row0[1], row0[2], row0[3]);
    }
    if (prog.loc_color_row1 >= 0) {
        fn.glUniform4f(prog.loc_color_row1, row1[0], row1[1], row1[2], row1[3]);
    }
    if (prog.loc_color_row2 >= 0) {
        fn.glUniform4f(prog.loc_color_row2, row2[0], row2[1], row2[2], row2[3]);
    }
    if (prog.loc_flags >= 0) {
        fn.glUniform4f(prog.loc_flags, flags[0], flags[1], flags[2], flags[3]);
    }
    if (prog.loc_tex >= 0) {
        fn.glUniform1i(prog.loc_tex, 0);
    }

    fn.glActiveTexture(GL_TEXTURE0);
    fn.glBindTexture(src_target, src_tex);
    fn.glBindSampler(0, sampler);

    fn.glViewport(vp_x, vp_y, static_cast<GLsizei>(vp_w), static_cast<GLsizei>(vp_h));
    fn.glScissor(vp_x, vp_y, static_cast<GLsizei>(vp_w), static_cast<GLsizei>(vp_h));
    fn.glDrawArrays(GL_TRIANGLES, 0, 3);
}

} // namespace

bool gles_upscaler_init(XrSession session, const XrGraphicsBindingOpenGLESAndroidKHR* binding) {
    if (session == XR_NULL_HANDLE || !binding) {
        PQB_ERROR(TAG, "Invalid arguments to gles_upscaler_init");
        return false;
    }

    std::lock_guard<std::mutex> lock(g_gles_mutex);

    auto existing = g_gles_sessions.find(session);
    if (existing != g_gles_sessions.end()) {
        destroy_gl_resources(*existing->second);
        g_gles_sessions.erase(existing);
    }

    auto state = std::make_unique<GlesUpscalerSession>();
    if (!load_gles_procs(state->fn)) {
        state->failed = true;
        return false;
    }
    state->procs_loaded = true;

    g_gles_sessions.emplace(session, std::move(state));
    PQB_INFO(TAG, "GLES3 upscaler initialized for session 0x%llx",
             static_cast<unsigned long long>(session));
    return true;
}

void gles_upscaler_destroy(XrSession session) {
    std::lock_guard<std::mutex> lock(g_gles_mutex);
    auto it = g_gles_sessions.find(session);
    if (it == g_gles_sessions.end()) {
        return;
    }
    destroy_gl_resources(*it->second);
    g_gles_sessions.erase(it);
    PQB_INFO(TAG, "GLES3 upscaler destroyed for session 0x%llx",
             static_cast<unsigned long long>(session));
}

bool gles_upscaler_is_ready(XrSession session) {
    std::lock_guard<std::mutex> lock(g_gles_mutex);
    auto it = g_gles_sessions.find(session);
    return it != g_gles_sessions.end() && it->second->procs_loaded && !it->second->failed;
}

void gles_upscaler_evict_images(XrSession session, const uint64_t* images, uint32_t count) {
    if (session == XR_NULL_HANDLE || images == nullptr || count == 0) {
        return;
    }

    std::lock_guard<std::mutex> lock(g_gles_mutex);
    auto it = g_gles_sessions.find(session);
    if (it == g_gles_sessions.end() || !it->second->procs_loaded) {
        return;
    }

    GlesUpscalerSession& s = *it->second;
    auto matches_any = [images, count](GLuint tex) {
        const uint64_t tex_u64 = static_cast<uint64_t>(tex);
        for (uint32_t i = 0; i < count; ++i) {
            if (images[i] != 0 && images[i] == tex_u64) {
                return true;
            }
        }
        return false;
    };

    const bool has_ctx = (s.fn.eglGetCurrentContext() != EGL_NO_CONTEXT);
    for (auto fit = s.dst_fbo_cache.begin(); fit != s.dst_fbo_cache.end();) {
        if (matches_any(fit->first.texture)) {
            if (fit->second) {
                if (has_ctx) {
                    s.fn.glDeleteFramebuffers(1, &fit->second);
                } else {
                    s.pending_delete_fbos.push_back(fit->second);
                }
            }
            fit = s.dst_fbo_cache.erase(fit);
        } else {
            ++fit;
        }
    }
    if (has_ctx) {
        flush_pending_delete_fbos(s);
    }
}

bool gles_upscaler_run_pass(XrSession session, const UpscalerPassParams& params) {
    std::lock_guard<std::mutex> lock(g_gles_mutex);
    auto it = g_gles_sessions.find(session);
    if (it == g_gles_sessions.end() || !it->second->procs_loaded || it->second->failed) {
        return false;
    }

    GlesUpscalerSession& s = *it->second;
    if (s.fn.eglGetCurrentContext() == EGL_NO_CONTEXT) {
        return false;
    }

    if (params.src_image == 0 || params.dst_image == 0 ||
        params.src_width == 0 || params.src_height == 0 ||
        params.dst_width == 0 || params.dst_height == 0) {
        return false;
    }

    detect_gles_extensions(s);
    GlStateGuard guard(s);
    flush_pending_delete_fbos(s);

    if (!ensure_gl_base_objects(s)) {
        s.failed = true;
        return false;
    }

    const int32_t src_rx = params.src_rect_x;
    const int32_t src_ry = params.src_rect_y;
    const int32_t src_rw = params.src_rect_w > 0 ? params.src_rect_w
                                                 : static_cast<int32_t>(params.src_width);
    const int32_t src_rh = params.src_rect_h > 0 ? params.src_rect_h
                                                 : static_cast<int32_t>(params.src_height);

    const int32_t dst_rx = params.dst_rect_x;
    const int32_t dst_ry = params.dst_rect_y;
    const uint32_t dst_rw = params.dst_rect_w > 0 ? static_cast<uint32_t>(params.dst_rect_w)
                                                  : params.dst_width;
    const uint32_t dst_rh = params.dst_rect_h > 0 ? static_cast<uint32_t>(params.dst_rect_h)
                                                  : params.dst_height;

    const bool is_array = params.array_size > 1;
    const uint32_t layer_count = std::max(1u, params.array_size);
    const uint32_t array_idx = std::min(params.array_index, layer_count - 1);
    const bool two_pass = (params.mode == UpscalerMode::FSR_1_EASU_RCAS);
    const bool full_dst_cover = (dst_rx == 0 && dst_ry == 0 &&
                                 dst_rw == params.dst_width && dst_rh == params.dst_height);

    GlesProgramKind pass1_kind = GlesProgramKind::COLOR_BLIT_2D;
    switch (params.mode) {
        case UpscalerMode::SGSR_V1:
            pass1_kind = is_array ? GlesProgramKind::SGSR_ARRAY : GlesProgramKind::SGSR_2D;
            break;
        case UpscalerMode::FSR_1_EASU_ONLY:
        case UpscalerMode::FSR_1_EASU_RCAS:
            pass1_kind = is_array ? GlesProgramKind::FSR_EASU_ARRAY : GlesProgramKind::FSR_EASU_2D;
            break;
        case UpscalerMode::OFF:
        default:
            pass1_kind =
                is_array ? GlesProgramKind::COLOR_BLIT_ARRAY : GlesProgramKind::COLOR_BLIT_2D;
            break;
    }

    GlProgramHandle* pass1_prog = get_or_create_program(s, pass1_kind);
    if (!pass1_prog) {
        return false;
    }

    GlProgramHandle* pass2_prog = nullptr;
    if (two_pass) {
        pass2_prog = get_or_create_program(s, GlesProgramKind::FSR_RCAS_2D);
        if (!pass2_prog) {
            return false;
        }
        const GLenum inter_fmt = pick_intermediate_internal_format(params.format);
        if (!ensure_intermediate_texture(s, params.dst_width, params.dst_height, inter_fmt)) {
            return false;
        }
    }

    // Configure clean pipeline state (all restored by GlStateGuard)
    const auto& fn = s.fn;
    fn.glDisable(GL_BLEND);
    fn.glDisable(GL_DEPTH_TEST);
    fn.glDisable(GL_CULL_FACE);
    fn.glDisable(GL_RASTERIZER_DISCARD);
    fn.glDisable(GL_STENCIL_TEST);
    fn.glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    fn.glDisable(GL_SAMPLE_COVERAGE);
    fn.glEnable(GL_SCISSOR_TEST);
    fn.glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    fn.glBindVertexArray(s.vao);

    if (s.srgb_ext_supported) {
        if (static_cast<GLenum>(params.format) == GL_SRGB8_ALPHA8) {
            fn.glEnable(kGlFramebufferSrgbExt);
        } else {
            fn.glDisable(kGlFramebufferSrgbExt);
        }
    }

    const float inv_src_w = 1.0f / static_cast<float>(params.src_width);
    const float inv_src_h = 1.0f / static_cast<float>(params.src_height);

    const float uv_rect1[4] = {
        static_cast<float>(src_rx) * inv_src_w,
        static_cast<float>(src_ry) * inv_src_h,
        static_cast<float>(src_rw) * inv_src_w,
        static_cast<float>(src_rh) * inv_src_h
    };
    const float tex_size1[4] = {
        static_cast<float>(params.src_width),
        static_cast<float>(params.src_height),
        inv_src_w,
        inv_src_h
    };
    const float color_row0[4] = {
        params.color_row0[0], params.color_row0[1], params.color_row0[2], params.gamma
    };
    const float color_row1[4] = {
        params.color_row1[0], params.color_row1[1], params.color_row1[2], params.contrast
    };
    const float color_row2[4] = {
        params.color_row2[0], params.color_row2[1], params.color_row2[2], params.sharpness
    };
    const float flags1[4] = {
        static_cast<float>(array_idx),
        params.flip_y ? 1.0f : 0.0f,
        static_cast<float>(dst_rw),
        static_cast<float>(dst_rh)
    };

    const GLenum src_target = is_array ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
    const GLuint src_tex = static_cast<GLuint>(params.src_image);
    const GLuint dst_tex = static_cast<GLuint>(params.dst_image);
    const GLenum invalidate_att = GL_COLOR_ATTACHMENT0;

    if (two_pass) {
        // Pass 1: EASU into intermediate FBO (identity color grade; color grade runs in Pass 2)
        const float id_row0[4] = {1.0f, 0.0f, 0.0f, 1.0f};
        const float id_row1[4] = {0.0f, 1.0f, 0.0f, 1.0f};
        const float id_row2[4] = {0.0f, 0.0f, 1.0f, params.sharpness};

        fn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s.inter_fbo);
        fn.glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER, 1, &invalidate_att);
        bind_uniforms_and_draw(fn, *pass1_prog, src_target, src_tex, s.linear_sampler,
                               uv_rect1, tex_size1, id_row0, id_row1, id_row2, flags1,
                               0, 0, dst_rw, dst_rh);
    }

    const GLuint dst_fbo = get_or_create_dst_fbo(s, dst_tex, is_array, array_idx);
    if (!dst_fbo) {
        return false;
    }

    fn.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst_fbo);
    // Invalidate GMEM before drawing when overwriting the whole target (never on partial SBS halves)
    if (full_dst_cover) {
        fn.glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER, 1, &invalidate_att);
    }

    if (!two_pass) {
        bind_uniforms_and_draw(fn, *pass1_prog, src_target, src_tex, s.linear_sampler,
                               uv_rect1, tex_size1, color_row0, color_row1, color_row2, flags1,
                               dst_rx, dst_ry, dst_rw, dst_rh);
    } else {
        // Pass 2: RCAS + color grading from intermediate texture into dst_fbo
        const float inv_inter_w = 1.0f / static_cast<float>(s.inter_width);
        const float inv_inter_h = 1.0f / static_cast<float>(s.inter_height);

        const float uv_rect2[4] = {
            0.0f,
            0.0f,
            static_cast<float>(dst_rw) * inv_inter_w,
            static_cast<float>(dst_rh) * inv_inter_h
        };
        const float tex_size2[4] = {
            static_cast<float>(s.inter_width),
            static_cast<float>(s.inter_height),
            inv_inter_w,
            inv_inter_h
        };
        const float flags2[4] = {
            0.0f,
            0.0f, // flip_y already applied in Pass 1
            static_cast<float>(dst_rw),
            static_cast<float>(dst_rh)
        };

        bind_uniforms_and_draw(fn, *pass2_prog, GL_TEXTURE_2D, s.inter_tex, s.linear_sampler,
                               uv_rect2, tex_size2, color_row0, color_row1, color_row2, flags2,
                               dst_rx, dst_ry, dst_rw, dst_rh);
    }

    return true;
}

} // namespace pqb
