#version 450
precision mediump int;
precision highp float;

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

#if USE_ARRAY == 1
#define gatherSrc(uv, comp) textureGather(uSrcTex, vec3((uv), pc.flags.x), (comp))
#else
#define gatherSrc(uv, comp) textureGather(uSrcTex, (uv), (comp))
#endif

mediump float calcLuma(mediump vec3 rgb) {
    return 0.5 * rgb.g + 0.25 * (rgb.r + rgb.b);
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

// Accumulates a single 5-tap cross stencil's edge direction and gradient length.
void fsrEasuSet(
    inout mediump vec2 dir,
    inout mediump float len,
    mediump float w,
    mediump float lA, mediump float lB, mediump float lC, mediump float lD, mediump float lE
) {
    // Horizontal direction and gradient magnitude.
    mediump float lenX = max(abs(lD - lC), abs(lC - lB));
    mediump float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = clamp(abs(dirX) / max(lenX, 1e-5), 0.0, 1.0);
    lenX *= lenX;
    len += lenX * w;

    // Vertical direction and gradient magnitude.
    mediump float lenY = max(abs(lE - lC), abs(lC - lA));
    mediump float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = clamp(abs(dirY) / max(lenY, 1e-5), 0.0, 1.0);
    lenY *= lenY;
    len += lenY * w;
}

// Accumulates one filtered tap using AMD FSR 1.0's anisotropic Lanczos2 approximation.
void fsrEasuTap(
    inout mediump vec3 aC,
    inout mediump float aW,
    mediump vec2 off,
    mediump vec2 dir,
    mediump vec2 len,
    mediump float lob,
    mediump float clp,
    mediump vec3 c
) {
    // Rotate offset into the edge-aligned frame.
    mediump vec2 v;
    v.x = (off.x * dir.x) + (off.y * dir.y);
    v.y = (off.x * (-dir.y)) + (off.y * dir.x);
    v *= len;

    mediump float d2 = min(dot(v, v), clp);

    // Approximation of Lanczos2: ((2/5 * x - 1)^2 - 1) * (lob * x - 1)^2.
    mediump float wB = 0.4 * d2 - 1.0;
    mediump float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = (25.0 / 16.0) * wB - (25.0 / 16.0 - 1.0);
    mediump float w = wB * wA;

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
    vec2 midUv = 0.5 * (uvMin + uvMax);
    vec2 gatherMin = min(uvMin + 0.51 * texelSize, midUv);
    vec2 gatherMax = max(uvMax - 0.51 * texelSize, midUv);

    vec2 srcUv = pc.src_uv_rect.xy + uv * pc.src_uv_rect.zw;

    // Locate top-left texel center 'f' and subpixel fractional position 'fxy'.
    vec2 pp = srcUv * pc.src_tex_size.xy - 0.5;
    vec2 fp = floor(pp);
    mediump vec2 fxy = pp - fp;
    vec2 fUv = (fp + 0.5) * texelSize;

    // 12-tap cross layout covered by 4 textureGather quads:
    //   q0: b(w) c(z) f(x) g(y)    q1: e(w) f(z) i(x) j(y)
    //   q2: g(w) h(z) k(x) l(y)    q3: j(w) k(z) n(x) o(y)
    vec2 q0Uv = clamp(fUv + vec2( 0.5, -0.5) * texelSize, gatherMin, gatherMax);
    vec2 q1Uv = clamp(fUv + vec2(-0.5,  0.5) * texelSize, gatherMin, gatherMax);
    vec2 q2Uv = clamp(fUv + vec2( 1.5,  0.5) * texelSize, gatherMin, gatherMax);
    vec2 q3Uv = clamp(fUv + vec2( 0.5,  1.5) * texelSize, gatherMin, gatherMax);

    mediump vec4 q0R = gatherSrc(q0Uv, 0);
    mediump vec4 q0G = gatherSrc(q0Uv, 1);
    mediump vec4 q0B = gatherSrc(q0Uv, 2);

    mediump vec4 q1R = gatherSrc(q1Uv, 0);
    mediump vec4 q1G = gatherSrc(q1Uv, 1);
    mediump vec4 q1B = gatherSrc(q1Uv, 2);

    mediump vec4 q2R = gatherSrc(q2Uv, 0);
    mediump vec4 q2G = gatherSrc(q2Uv, 1);
    mediump vec4 q2B = gatherSrc(q2Uv, 2);

    mediump vec4 q3R = gatherSrc(q3Uv, 0);
    mediump vec4 q3G = gatherSrc(q3Uv, 1);
    mediump vec4 q3B = gatherSrc(q3Uv, 2);

    mediump vec3 sB = vec3(q0R.w, q0G.w, q0B.w);
    mediump vec3 sC = vec3(q0R.z, q0G.z, q0B.z);
    mediump vec3 sE = vec3(q1R.w, q1G.w, q1B.w);
    mediump vec3 sF = vec3(q0R.x, q0G.x, q0B.x);
    mediump vec3 sG = vec3(q0R.y, q0G.y, q0B.y);
    mediump vec3 sH = vec3(q2R.z, q2G.z, q2B.z);
    mediump vec3 sI = vec3(q1R.x, q1G.x, q1B.x);
    mediump vec3 sJ = vec3(q1R.y, q1G.y, q1B.y);
    mediump vec3 sK = vec3(q2R.x, q2G.x, q2B.x);
    mediump vec3 sL = vec3(q2R.y, q2G.y, q2B.y);
    mediump vec3 sN = vec3(q3R.x, q3G.x, q3B.x);
    mediump vec3 sO = vec3(q3R.y, q3G.y, q3B.y);

    mediump float bL = calcLuma(sB);
    mediump float cL = calcLuma(sC);
    mediump float eL = calcLuma(sE);
    mediump float fL = calcLuma(sF);
    mediump float gL = calcLuma(sG);
    mediump float hL = calcLuma(sH);
    mediump float iL = calcLuma(sI);
    mediump float jL = calcLuma(sJ);
    mediump float kL = calcLuma(sK);
    mediump float lL = calcLuma(sL);
    mediump float nL = calcLuma(sN);
    mediump float oL = calcLuma(sO);

    // Bilinearly blend edge direction and gradient length across the 2x2 core.
    mediump vec2 dir = vec2(0.0);
    mediump float len = 0.0;
    fsrEasuSet(dir, len, (1.0 - fxy.x) * (1.0 - fxy.y), bL, eL, fL, gL, jL);
    fsrEasuSet(dir, len,        fxy.x  * (1.0 - fxy.y), cL, fL, gL, hL, kL);
    fsrEasuSet(dir, len, (1.0 - fxy.x) *        fxy.y , fL, iL, jL, kL, nL);
    fsrEasuSet(dir, len,        fxy.x  *        fxy.y , gL, jL, kL, lL, oL);

    // Normalize edge direction safely.
    mediump float dirR = dot(dir, dir);
    if (dirR < (1.0 / 32768.0)) {
        dir = vec2(1.0, 0.0);
    } else {
        dir *= inversesqrt(dirR);
    }

    // Compute anisotropic kernel stretching and negative lobe strength.
    len *= 0.5;
    len *= len;
    mediump float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));
    mediump vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    mediump float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    mediump float clp = 1.0 / lob;

    // Accumulate 12-tap anisotropic Lanczos2 filter.
    mediump vec3 aC = vec3(0.0);
    mediump float aW = 0.0;
    fsrEasuTap(aC, aW, vec2( 0.0, -1.0) - fxy, dir, len2, lob, clp, sB);
    fsrEasuTap(aC, aW, vec2( 1.0, -1.0) - fxy, dir, len2, lob, clp, sC);
    fsrEasuTap(aC, aW, vec2(-1.0,  0.0) - fxy, dir, len2, lob, clp, sE);
    fsrEasuTap(aC, aW, vec2( 0.0,  0.0) - fxy, dir, len2, lob, clp, sF);
    fsrEasuTap(aC, aW, vec2( 1.0,  0.0) - fxy, dir, len2, lob, clp, sG);
    fsrEasuTap(aC, aW, vec2( 2.0,  0.0) - fxy, dir, len2, lob, clp, sH);
    fsrEasuTap(aC, aW, vec2(-1.0,  1.0) - fxy, dir, len2, lob, clp, sI);
    fsrEasuTap(aC, aW, vec2( 0.0,  1.0) - fxy, dir, len2, lob, clp, sJ);
    fsrEasuTap(aC, aW, vec2( 1.0,  1.0) - fxy, dir, len2, lob, clp, sK);
    fsrEasuTap(aC, aW, vec2( 2.0,  1.0) - fxy, dir, len2, lob, clp, sL);
    fsrEasuTap(aC, aW, vec2( 0.0,  2.0) - fxy, dir, len2, lob, clp, sN);
    fsrEasuTap(aC, aW, vec2( 1.0,  2.0) - fxy, dir, len2, lob, clp, sO);

    // Local deringing clamp against the 2x2 core taps (f, g, j, k).
    mediump vec3 min4 = min(min(sF, sG), min(sJ, sK));
    mediump vec3 max4 = max(max(sF, sG), max(sJ, sK));
    mediump vec3 color = clamp(aC / max(aW, 1e-5), min4, max4);

    // Bilinearly interpolate alpha across the 2x2 core (f, g, j, k).
    vec2 coreUv = clamp(fUv + 0.5 * texelSize, gatherMin, gatherMax);
    mediump vec4 coreA = gatherSrc(coreUv, 3);
    mediump float alphaTop = mix(coreA.w, coreA.z, fxy.x);
    mediump float alphaBot = mix(coreA.x, coreA.y, fxy.x);
    mediump float alpha = mix(alphaTop, alphaBot, fxy.y);

    oColor = vec4(applyColorGrade(color), alpha);
}
