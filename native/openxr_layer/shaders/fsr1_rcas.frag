#version 450

// AMD FidelityFX Super Resolution 1.0 — RCAS (Robust Contrast Adaptive Sharpening).
// 5-tap contrast-adaptive sharpening with noise suppression, followed by 3x3 color
// gamut matrix, gamma/contrast grading, and optional vertical flip.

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

// AMD FSR 1.0 RCAS maximum negative lobe limit (0.25 - 1/16).
const float kRcasLimit = 0.1875;

vec4 sampleSrcClamped(vec2 uv, vec2 uvMin, vec2 uvMax) {
    vec2 cUv = clamp(uv, uvMin, uvMax);
#if USE_ARRAY == 1
    return texture(uSrcTex, vec3(cUv, pc.flags.x));
#else
    return texture(uSrcTex, cUv);
#endif
}

float calcLuma(vec3 rgb) {
    return 0.5 * rgb.g + 0.25 * (rgb.r + rgb.b);
}

vec3 applyColorGrade(vec3 c) {
    vec3 m = vec3(
        dot(pc.color_row0.xyz, c),
        dot(pc.color_row1.xyz, c),
        dot(pc.color_row2.xyz, c)
    );
    m = max(m, vec3(0.0));

    float gamma = pc.color_row0.w;
    if (abs(gamma - 1.0) > 1e-4 && gamma > 0.0) {
        m = pow(m, vec3(gamma));
    }

    float contrast = pc.color_row1.w;
    if (abs(contrast - 1.0) > 1e-4) {
        m = (m - 0.5) * contrast + 0.5;
    }

    return clamp(m, vec3(0.0), vec3(1.0));
}

void main() {
    vec2 uv = vUv;
    if (pc.flags.y > 0.5) {
        uv.y = 1.0 - uv.y;
    }

    vec2 rectA = pc.src_uv_rect.xy;
    vec2 rectB = pc.src_uv_rect.xy + pc.src_uv_rect.zw;
    vec2 texelSize = pc.src_tex_size.zw;
    vec2 halfTexel = 0.5 * texelSize;
    vec2 uvMin = min(rectA, rectB) + halfTexel;
    vec2 uvMax = max(rectA, rectB) - halfTexel;

    vec2 srcUv = pc.src_uv_rect.xy + uv * pc.src_uv_rect.zw;

    // 5-tap cross layout:
    //       b
    //     d e f
    //       h
    vec4 sE = sampleSrcClamped(srcUv, uvMin, uvMax);
    vec3 cB = sampleSrcClamped(srcUv + vec2( 0.0, -1.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cD = sampleSrcClamped(srcUv + vec2(-1.0,  0.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cE = sE.rgb;
    vec3 cF = sampleSrcClamped(srcUv + vec2( 1.0,  0.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cH = sampleSrcClamped(srcUv + vec2( 0.0,  1.0) * texelSize, uvMin, uvMax).rgb;

    float bL = calcLuma(cB);
    float dL = calcLuma(cD);
    float eL = calcLuma(cE);
    float fL = calcLuma(cF);
    float hL = calcLuma(cH);

    // Local noise detection suppresses sharpening on high-frequency grain.
    float nz = 0.25 * (bL + dL + fL + hL) - eL;
    float lumaRange = max(max(max(bL, dL), max(eL, fL)), hL)
                    - min(min(min(bL, dL), min(eL, fL)), hL);
    nz = clamp(abs(nz) / max(lumaRange, 1e-5), 0.0, 1.0);
    nz = -0.5 * nz + 1.0;

    // Min and max of the 4 cardinal neighbors per channel.
    vec3 mn4 = min(min(cB, cD), min(cF, cH));
    vec3 mx4 = max(max(cB, cD), max(cF, cH));

    // Compute maximum sharpening lobe without clipping [0, 1].
    vec3 hitMin = min(mn4, cE) / max(4.0 * mx4, vec3(1e-5));
    vec3 hitMax = (1.0 - max(mx4, cE)) / min(4.0 * mn4 - 4.0, vec3(-1e-5));
    vec3 lobeRGB = max(-hitMin, hitMax);

    float sharpness = clamp(pc.color_row2.w, 0.0, 1.0);
    float lobe = max(-kRcasLimit, min(max(max(lobeRGB.r, lobeRGB.g), lobeRGB.b), 0.0)) * sharpness;
    lobe *= nz;

    // Resolve sharpened color.
    float rcpL = 1.0 / (4.0 * lobe + 1.0);
    vec3 sharpened = clamp((lobe * (cB + cD + cF + cH) + cE) * rcpL, vec3(0.0), vec3(1.0));

    oColor = vec4(applyColorGrade(sharpened), sE.a);
}
