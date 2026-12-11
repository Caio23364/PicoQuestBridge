#version 450

// AMD FidelityFX Super Resolution 1.0 — EASU (Edge Adaptive Spatial Upsampling).
// 12-tap cross directional edge-adaptive upscaling with local deringing.
// Handles vertical flip (pc.flags.y) when used standalone, or passes clean color to RCAS.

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

// Accumulates a single 5-tap cross stencil's edge direction and gradient length.
void fsrEasuSet(
    inout vec2 dir,
    inout float len,
    float w,
    float lA, float lB, float lC, float lD, float lE
) {
    // Horizontal direction and gradient magnitude.
    float lenX = max(abs(lD - lC), abs(lC - lB));
    float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = clamp(abs(dirX) / max(lenX, 1e-5), 0.0, 1.0);
    lenX *= lenX;
    len += lenX * w;

    // Vertical direction and gradient magnitude.
    float lenY = max(abs(lE - lC), abs(lC - lA));
    float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = clamp(abs(dirY) / max(lenY, 1e-5), 0.0, 1.0);
    lenY *= lenY;
    len += lenY * w;
}

// Accumulates one filtered tap using AMD FSR 1.0's anisotropic Lanczos2 approximation.
void fsrEasuTap(
    inout vec3 aC,
    inout float aW,
    vec2 off,
    vec2 dir,
    vec2 len,
    float lob,
    float clp,
    vec3 c
) {
    // Rotate offset into the edge-aligned frame.
    vec2 v;
    v.x = (off.x * dir.x) + (off.y * dir.y);
    v.y = (off.x * (-dir.y)) + (off.y * dir.x);
    v *= len;

    float d2 = min(dot(v, v), clp);

    // Approximation of Lanczos2: ((2/5 * x - 1)^2 - 1) * (lob * x - 1)^2.
    float wB = 0.4 * d2 - 1.0;
    float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = (25.0 / 16.0) * wB - (25.0 / 16.0 - 1.0);
    float w = wB * wA;

    aC += c * w;
    aW += w;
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

    // Locate top-left texel center 'f' and subpixel fractional position 'fxy'.
    vec2 pp = srcUv * pc.src_tex_size.xy - 0.5;
    vec2 fp = floor(pp);
    vec2 fxy = pp - fp;
    vec2 fUv = (fp + 0.5) * texelSize;

    // 12-tap cross layout:
    //       b c
    //     e f g h
    //     i j k l
    //       n o
    vec4 sB = sampleSrcClamped(fUv + vec2( 0.0, -1.0) * texelSize, uvMin, uvMax);
    vec4 sC = sampleSrcClamped(fUv + vec2( 1.0, -1.0) * texelSize, uvMin, uvMax);
    vec4 sE = sampleSrcClamped(fUv + vec2(-1.0,  0.0) * texelSize, uvMin, uvMax);
    vec4 sF = sampleSrcClamped(fUv + vec2( 0.0,  0.0) * texelSize, uvMin, uvMax);
    vec4 sG = sampleSrcClamped(fUv + vec2( 1.0,  0.0) * texelSize, uvMin, uvMax);
    vec4 sH = sampleSrcClamped(fUv + vec2( 2.0,  0.0) * texelSize, uvMin, uvMax);
    vec4 sI = sampleSrcClamped(fUv + vec2(-1.0,  1.0) * texelSize, uvMin, uvMax);
    vec4 sJ = sampleSrcClamped(fUv + vec2( 0.0,  1.0) * texelSize, uvMin, uvMax);
    vec4 sK = sampleSrcClamped(fUv + vec2( 1.0,  1.0) * texelSize, uvMin, uvMax);
    vec4 sL = sampleSrcClamped(fUv + vec2( 2.0,  1.0) * texelSize, uvMin, uvMax);
    vec4 sN = sampleSrcClamped(fUv + vec2( 0.0,  2.0) * texelSize, uvMin, uvMax);
    vec4 sO = sampleSrcClamped(fUv + vec2( 1.0,  2.0) * texelSize, uvMin, uvMax);

    float bL = calcLuma(sB.rgb);
    float cL = calcLuma(sC.rgb);
    float eL = calcLuma(sE.rgb);
    float fL = calcLuma(sF.rgb);
    float gL = calcLuma(sG.rgb);
    float hL = calcLuma(sH.rgb);
    float iL = calcLuma(sI.rgb);
    float jL = calcLuma(sJ.rgb);
    float kL = calcLuma(sK.rgb);
    float lL = calcLuma(sL.rgb);
    float nL = calcLuma(sN.rgb);
    float oL = calcLuma(sO.rgb);

    // Bilinearly blend edge direction and gradient length across the 2x2 core.
    vec2 dir = vec2(0.0);
    float len = 0.0;
    fsrEasuSet(dir, len, (1.0 - fxy.x) * (1.0 - fxy.y), bL, eL, fL, gL, jL);
    fsrEasuSet(dir, len,        fxy.x  * (1.0 - fxy.y), cL, fL, gL, hL, kL);
    fsrEasuSet(dir, len, (1.0 - fxy.x) *        fxy.y , fL, iL, jL, kL, nL);
    fsrEasuSet(dir, len,        fxy.x  *        fxy.y , gL, jL, kL, lL, oL);

    // Normalize edge direction safely.
    float dirR = dot(dir, dir);
    if (dirR < (1.0 / 32768.0)) {
        dir = vec2(1.0, 0.0);
    } else {
        dir *= inversesqrt(dirR);
    }

    // Compute anisotropic kernel stretching and negative lobe strength.
    len *= 0.5;
    len *= len;
    float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));
    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    float clp = 1.0 / lob;

    // Accumulate 12-tap anisotropic Lanczos2 filter.
    vec3 aC = vec3(0.0);
    float aW = 0.0;
    fsrEasuTap(aC, aW, vec2( 0.0, -1.0) - fxy, dir, len2, lob, clp, sB.rgb);
    fsrEasuTap(aC, aW, vec2( 1.0, -1.0) - fxy, dir, len2, lob, clp, sC.rgb);
    fsrEasuTap(aC, aW, vec2(-1.0,  0.0) - fxy, dir, len2, lob, clp, sE.rgb);
    fsrEasuTap(aC, aW, vec2( 0.0,  0.0) - fxy, dir, len2, lob, clp, sF.rgb);
    fsrEasuTap(aC, aW, vec2( 1.0,  0.0) - fxy, dir, len2, lob, clp, sG.rgb);
    fsrEasuTap(aC, aW, vec2( 2.0,  0.0) - fxy, dir, len2, lob, clp, sH.rgb);
    fsrEasuTap(aC, aW, vec2(-1.0,  1.0) - fxy, dir, len2, lob, clp, sI.rgb);
    fsrEasuTap(aC, aW, vec2( 0.0,  1.0) - fxy, dir, len2, lob, clp, sJ.rgb);
    fsrEasuTap(aC, aW, vec2( 1.0,  1.0) - fxy, dir, len2, lob, clp, sK.rgb);
    fsrEasuTap(aC, aW, vec2( 2.0,  1.0) - fxy, dir, len2, lob, clp, sL.rgb);
    fsrEasuTap(aC, aW, vec2( 0.0,  2.0) - fxy, dir, len2, lob, clp, sN.rgb);
    fsrEasuTap(aC, aW, vec2( 1.0,  2.0) - fxy, dir, len2, lob, clp, sO.rgb);

    // Local deringing clamp against the 2x2 core taps (f, g, j, k).
    vec3 min4 = min(min(sF.rgb, sG.rgb), min(sJ.rgb, sK.rgb));
    vec3 max4 = max(max(sF.rgb, sG.rgb), max(sJ.rgb, sK.rgb));
    vec3 color = clamp(aC / max(aW, 1e-5), min4, max4);

    // Bilinearly interpolate alpha across the 2x2 core.
    float alphaTop = mix(sF.a, sG.a, fxy.x);
    float alphaBot = mix(sJ.a, sK.a, fxy.x);
    float alpha = mix(alphaTop, alphaBot, fxy.y);

    oColor = vec4(color, alpha);
}
