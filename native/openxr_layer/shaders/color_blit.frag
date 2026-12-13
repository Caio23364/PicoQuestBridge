#version 450
precision mediump int;
precision highp float;

// Lightweight single-tap bilinear blit with 3x3 color gamut matrix,
// gamma/contrast grading, and optional vertical flip.

#ifndef USE_ARRAY
#define USE_ARRAY 0
#endif

layout(push_constant) uniform PushConstants {
    vec4 src_uv_rect;   // u0, v0, u_scale, v_scale
    vec4 src_tex_size;  // src_w, src_h, 1/src_w, 1/src_h
    vec4 color_row0;    // m00, m01, m02, gamma
    vec4 color_row1;    // m10, m11, m12, contrast
    vec4 color_row2;    // m20, m21, m22, sharpness
    vec4 flags;         // array_layer, flip_y (0 or 1), dst_w, dst_h
} pc;

#if USE_ARRAY == 1
layout(set = 0, binding = 0) uniform sampler2DArray uSrcTex;
#else
layout(set = 0, binding = 0) uniform sampler2D uSrcTex;
#endif

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oColor;

vec4 sampleSrc(vec2 uv) {
#if USE_ARRAY == 1
    return texture(uSrcTex, vec3(uv, pc.flags.x));
#else
    return texture(uSrcTex, uv);
#endif
}

mediump vec3 applyColorGrade(mediump vec3 c) {
    mediump vec3 m = vec3(
        dot(pc.color_row0.xyz, c),
        dot(pc.color_row1.xyz, c),
        dot(pc.color_row2.xyz, c)
    );
    m = max(m, vec3(0.0));

    mediump float gamma = pc.color_row0.w;
    if (abs(gamma - 1.0) > 1e-4 && gamma > 0.0) {
        m = pow(max(m, vec3(1e-6)), vec3(gamma));
    }

    mediump float contrast = pc.color_row1.w;
    if (abs(contrast - 1.0) > 1e-4) {
        m = max((m - 0.5) * contrast + 0.5, vec3(0.0));
    }

    return m;
}

void main() {
    vec2 uv = vUv;
    if (pc.flags.y > 0.5) {
        uv.y = 1.0 - uv.y;
    }

    vec2 srcUv = pc.src_uv_rect.xy + uv * pc.src_uv_rect.zw;
    mediump vec4 texel = sampleSrc(srcUv);
    oColor = vec4(applyColorGrade(texel.rgb), texel.a);
}
