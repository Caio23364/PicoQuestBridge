#version 450
precision mediump int;
precision highp float;

// Qualcomm Snapdragon Game Super Resolution (SGSR) v1 single-pass fragment shader.
// Implements 12-tap cross directional edge detection, anisotropic fast Lanczos2
// upscaling, local anti-ringing, edge sharpness control, 3x3 color gamut matrix,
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

// Edge detection threshold following SGSR v1.
const mediump float kEdgeThreshold = 8.0 / 255.0;

mediump vec4 sampleSrcClamped(vec2 uv, vec2 uvMin, vec2 uvMax) {
    vec2 cUv = clamp(uv, uvMin, uvMax);
#if USE_ARRAY == 1
    return texture(uSrcTex, vec3(cUv, pc.flags.x));
#else
    return texture(uSrcTex, cUv);
#endif
}

mediump vec4 gatherGreen(vec2 uv) {
#if USE_ARRAY == 1
    return textureGather(uSrcTex, vec3(uv, pc.flags.x), 1);
#else
    return textureGather(uSrcTex, uv, 1);
#endif
}

// Fast Lanczos2 polynomial approximation for squared distance x in [0, 4].
mediump float fastLanczos2(mediump float x) {
    mediump float wA = x - 4.0;
    mediump float wB = x * wA - wA;
    wA *= wA;
    return wB * wA;
}

// Computes anisotropic Lanczos2 weight for a tap at offset (dx, dy) from the
// subpixel sample position, aligned to the detected edge direction.
mediump vec2 weightY(mediump float dx, mediump float dy, mediump float c,
                       mediump float stdDev, mediump vec2 dir, mediump float aniso) {
    mediump float x = dx * dir.x + dy * dir.y;
    mediump float y = -dx * dir.y + dy * dir.x;
    mediump float d2 = (x * x) * (1.0 - aniso) + (y * y) * (1.0 + aniso);
    mediump float w = fastLanczos2(min(d2 * stdDev, 4.0));
    return vec2(w * c, w);
}

// Estimates dominant edge direction and anisotropy from the 12-tap cross luma neighborhood.
// Tap layout around 2x2 center (f, g, j, k):
//       b c
//     e f g h
//     i j k l
//       n o
void computeEdgeDirection(
    mediump float b, mediump float c,
    mediump float e, mediump float f, mediump float g, mediump float h,
    mediump float i, mediump float j, mediump float k, mediump float l,
    mediump float n, mediump float o,
    out mediump vec2 dir,
    out mediump float edgeStrength
) {
    // Horizontal and vertical gradient estimates across the 2x2 core and outer cross.
    mediump float gx0 = (g - e) + (h - f);
    mediump float gx1 = (k - i) + (l - j);
    mediump float gy0 = (j - b) + (n - f);
    mediump float gy1 = (k - c) + (o - g);

    mediump float gx = 0.25 * (gx0 + gx1);
    mediump float gy = 0.25 * (gy0 + gy1);

    // Diagonal differences refine edge orientation at 45-degree contours.
    mediump float d1 = (k - f);
    mediump float d2 = (j - g);
    mediump float gradX = gx + 0.25 * (d1 - d2);
    mediump float gradY = gy + 0.25 * (d1 + d2);

    // Edge tangent is perpendicular to the luminance gradient.
    mediump vec2 tangent = vec2(-gradY, gradX);
    mediump float lenSq = dot(tangent, tangent);

    if (lenSq > 1e-10) {
        dir = tangent * inversesqrt(lenSq);
    } else {
        dir = vec2(1.0, 0.0);
    }

    // Measure local contrast around the 2x2 core to modulate anisotropy.
    mediump float lMin = min(min(f, g), min(j, k));
    mediump float lMax = max(max(f, g), max(j, k));
    mediump float contrast = lMax - lMin;
    edgeStrength = clamp((contrast - kEdgeThreshold) / max(contrast, 1e-4), 0.0, 1.0);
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

    // Single bilinear sample provides interpolated RGB chroma and alpha.
    mediump vec4 baseColor = sampleSrcClamped(srcUv, uvMin, uvMax);

    // Sub-texel coordinates relative to top-left texel center 'f'.
    vec2 texCoord = srcUv * pc.src_tex_size.xy - 0.5;
    vec2 baseTexel = floor(texCoord);
    mediump vec2 pl = texCoord - baseTexel;
    vec2 fUv = (baseTexel + 0.5) * texelSize;

    // 4 textureGather calls on green channel cover the 12-tap cross neighborhood:
    //   q0: b(w) c(z) f(x) g(y)    q1: e(w) f(z) i(x) j(y)
    //   q2: g(w) h(z) k(x) l(y)    q3: j(w) k(z) n(x) o(y)
    mediump vec4 q0 = gatherGreen(clamp(fUv + vec2( 0.5, -0.5) * texelSize, gatherMin, gatherMax));
    mediump vec4 q1 = gatherGreen(clamp(fUv + vec2(-0.5,  0.5) * texelSize, gatherMin, gatherMax));
    mediump vec4 q2 = gatherGreen(clamp(fUv + vec2( 1.5,  0.5) * texelSize, gatherMin, gatherMax));
    mediump vec4 q3 = gatherGreen(clamp(fUv + vec2( 0.5,  1.5) * texelSize, gatherMin, gatherMax));

    mediump float lB = q0.w;
    mediump float lC = q0.z;
    mediump float lE = q1.w;
    mediump float lF = q0.x;
    mediump float lG = q0.y;
    mediump float lH = q2.z;
    mediump float lI = q1.x;
    mediump float lJ = q1.y;
    mediump float lK = q2.x;
    mediump float lL = q2.y;
    mediump float lN = q3.x;
    mediump float lO = q3.y;

    mediump vec2 edgeDir;
    mediump float edgeStrength;
    computeEdgeDirection(
        lB, lC,
        lE, lF, lG, lH,
        lI, lJ, lK, lL,
        lN, lO,
        edgeDir,
        edgeStrength
    );

    // Adaptive kernel spread and directional anisotropy.
    mediump float sharpness = clamp(pc.color_row2.w, 0.0, 2.0);
    mediump float stdDev = mix(0.85, 1.15, edgeStrength);
    mediump float aniso = 0.45 * edgeStrength;

    // Accumulate adaptive Lanczos2 luminance across the 12-tap cross.
    mediump vec2 aWY = vec2(0.0);
    aWY += weightY( 0.0 - pl.x, -1.0 - pl.y, lB, stdDev, edgeDir, aniso);
    aWY += weightY( 1.0 - pl.x, -1.0 - pl.y, lC, stdDev, edgeDir, aniso);
    aWY += weightY(-1.0 - pl.x,  0.0 - pl.y, lE, stdDev, edgeDir, aniso);
    aWY += weightY( 0.0 - pl.x,  0.0 - pl.y, lF, stdDev, edgeDir, aniso);
    aWY += weightY( 1.0 - pl.x,  0.0 - pl.y, lG, stdDev, edgeDir, aniso);
    aWY += weightY( 2.0 - pl.x,  0.0 - pl.y, lH, stdDev, edgeDir, aniso);
    aWY += weightY(-1.0 - pl.x,  1.0 - pl.y, lI, stdDev, edgeDir, aniso);
    aWY += weightY( 0.0 - pl.x,  1.0 - pl.y, lJ, stdDev, edgeDir, aniso);
    aWY += weightY( 1.0 - pl.x,  1.0 - pl.y, lK, stdDev, edgeDir, aniso);
    aWY += weightY( 2.0 - pl.x,  1.0 - pl.y, lL, stdDev, edgeDir, aniso);
    aWY += weightY( 0.0 - pl.x,  2.0 - pl.y, lN, stdDev, edgeDir, aniso);
    aWY += weightY( 1.0 - pl.x,  2.0 - pl.y, lO, stdDev, edgeDir, aniso);

    mediump float baseLuma = baseColor.g;
    mediump float lanczosLuma = (abs(aWY.y) > 1e-5) ? (aWY.x / aWY.y) : baseLuma;

    // Local anti-ringing clamp against the 2x2 neighborhood bounds.
    mediump float minL = min(min(lF, lG), min(lJ, lK));
    mediump float maxL = max(max(lF, lG), max(lJ, lK));
    mediump float clampedLuma = clamp(lanczosLuma, minL, maxL);

    // Always apply edge-directed Lanczos2 reconstruction even at sharpness == 0.0;
    // sharpness adds high-pass edge crispness bounded by local extrema.
    mediump float edgeLuma = mix(baseLuma, clampedLuma, mix(0.45, 1.0, edgeStrength));
    mediump float ringAvg = 0.25 * (lE + lG + lJ + lK);
    mediump float sharpGain = sharpness * mix(0.25, 0.85, edgeStrength);
    mediump float finalLuma = clamp(edgeLuma + (clampedLuma - ringAvg) * sharpGain, minL, maxL);
    mediump float deltaLuma = finalLuma - baseLuma;

    mediump vec3 upscaled = max(baseColor.rgb + vec3(deltaLuma), vec3(0.0));
    oColor = vec4(applyColorGrade(upscaled), baseColor.a);
}
