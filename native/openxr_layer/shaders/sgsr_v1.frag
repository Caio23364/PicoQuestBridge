#version 450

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

// Edge detection threshold and sharpness bounds following SGSR v1.
const float kEdgeThreshold = 8.0 / 255.0;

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

// Fast Lanczos2 polynomial approximation for squared distance x in [0, 4].
float fastLanczos2(float x) {
    float wA = x - 4.0;
    float wB = x * wA - wA;
    wA *= wA;
    return wB * wA;
}

// Computes anisotropic Lanczos2 weight for a tap at offset (dx, dy) from the
// subpixel sample position, aligned to the detected edge direction.
vec2 weightY(float dx, float dy, float c, float stdDev, vec2 dir, float aniso) {
    float x = dx * dir.x + dy * dir.y;
    float y = -dx * dir.y + dy * dir.x;
    float d2 = (x * x) * (1.0 - aniso) + (y * y) * (1.0 + aniso);
    float w = fastLanczos2(min(d2 * stdDev, 4.0));
    return vec2(w * c, w);
}

// Estimates dominant edge direction and anisotropy from the 12-tap cross luma neighborhood.
// Tap layout around 2x2 center (f, g, j, k):
//       b c
//     e f g h
//     i j k l
//       n o
void computeEdgeDirection(
    float b, float c,
    float e, float f, float g, float h,
    float i, float j, float k, float l,
    float n, float o,
    out vec2 dir,
    out float edgeStrength
) {
    // Horizontal and vertical gradient estimates across the 2x2 core and outer cross.
    float gx0 = (g - e) + (h - f);
    float gx1 = (k - i) + (l - j);
    float gy0 = (j - b) + (n - f);
    float gy1 = (k - c) + (o - g);

    float gx = 0.25 * (gx0 + gx1);
    float gy = 0.25 * (gy0 + gy1);

    // Diagonal differences refine edge orientation at 45-degree contours.
    float d1 = (k - f);
    float d2 = (j - g);
    float gradX = gx + 0.25 * (d1 - d2);
    float gradY = gy + 0.25 * (d1 + d2);

    // Edge tangent is perpendicular to the luminance gradient.
    vec2 tangent = vec2(-gradY, gradX);
    float lenSq = dot(tangent, tangent);
    float len = sqrt(lenSq);

    if (len > 1e-5) {
        dir = tangent / len;
    } else {
        dir = vec2(1.0, 0.0);
    }

    // Measure local contrast around the 2x2 core to modulate anisotropy.
    float lMin = min(min(f, g), min(j, k));
    float lMax = max(max(f, g), max(j, k));
    float contrast = lMax - lMin;
    edgeStrength = clamp((contrast - kEdgeThreshold) / max(contrast, 1e-4), 0.0, 1.0);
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

    // Base bilinear sample provides chroma and alpha.
    vec4 baseColor = sampleSrcClamped(srcUv, uvMin, uvMax);

    // Sub-texel coordinates relative to top-left texel center 'f'.
    vec2 texCoord = srcUv * pc.src_tex_size.xy - 0.5;
    vec2 baseTexel = floor(texCoord);
    vec2 pl = texCoord - baseTexel;
    vec2 fUv = (baseTexel + 0.5) * texelSize;

    // Sample 12-tap cross neighborhood.
    vec3 cB = sampleSrcClamped(fUv + vec2( 0.0, -1.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cC = sampleSrcClamped(fUv + vec2( 1.0, -1.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cE = sampleSrcClamped(fUv + vec2(-1.0,  0.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cF = sampleSrcClamped(fUv + vec2( 0.0,  0.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cG = sampleSrcClamped(fUv + vec2( 1.0,  0.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cH = sampleSrcClamped(fUv + vec2( 2.0,  0.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cI = sampleSrcClamped(fUv + vec2(-1.0,  1.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cJ = sampleSrcClamped(fUv + vec2( 0.0,  1.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cK = sampleSrcClamped(fUv + vec2( 1.0,  1.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cL = sampleSrcClamped(fUv + vec2( 2.0,  1.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cN = sampleSrcClamped(fUv + vec2( 0.0,  2.0) * texelSize, uvMin, uvMax).rgb;
    vec3 cO = sampleSrcClamped(fUv + vec2( 1.0,  2.0) * texelSize, uvMin, uvMax).rgb;

    float lB = calcLuma(cB);
    float lC = calcLuma(cC);
    float lE = calcLuma(cE);
    float lF = calcLuma(cF);
    float lG = calcLuma(cG);
    float lH = calcLuma(cH);
    float lI = calcLuma(cI);
    float lJ = calcLuma(cJ);
    float lK = calcLuma(cK);
    float lL = calcLuma(cL);
    float lN = calcLuma(cN);
    float lO = calcLuma(cO);

    vec2 edgeDir;
    float edgeStrength;
    computeEdgeDirection(
        lB, lC,
        lE, lF, lG, lH,
        lI, lJ, lK, lL,
        lN, lO,
        edgeDir,
        edgeStrength
    );

    // Adaptive kernel spread and directional anisotropy.
    float sharpness = clamp(pc.color_row2.w, 0.0, 2.0);
    float stdDev = mix(0.85, 1.15, edgeStrength);
    float aniso = 0.45 * edgeStrength;

    // Accumulate adaptive Lanczos2 luminance across the 12-tap cross.
    vec2 aWY = vec2(0.0);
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

    float lanczosLuma = (abs(aWY.y) > 1e-5) ? (aWY.x / aWY.y) : calcLuma(baseColor.rgb);

    // Local anti-ringing clamp against the 2x2 neighborhood luminance bounds.
    float minL = min(min(lF, lG), min(lJ, lK));
    float maxL = max(max(lF, lG), max(lJ, lK));
    float clampedLuma = clamp(lanczosLuma, minL, maxL);

    // Apply edge-directed luminance delta modulated by sharpness.
    float baseLuma = calcLuma(baseColor.rgb);
    float deltaLuma = (clampedLuma - baseLuma) * sharpness * mix(0.35, 1.0, edgeStrength);

    vec3 upscaled = clamp(baseColor.rgb + vec3(deltaLuma), vec3(0.0), vec3(1.0));
    oColor = vec4(applyColorGrade(upscaled), baseColor.a);
}
