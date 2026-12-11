#pragma once
// GLSL ES 3.00 sources. Lighting reproduces three.js r160 conventions (physically based light
// falloff, BRDF_Lambert = albedo / PI, sRGB output, then exp2 fog in output space) so existing
// config values (lightIntensity 1500, ambientIntensity 0.5, ...) look the same as in index.html.

namespace it::shaders {

// ----------------------------------------------------------------------------- shared
#define IT_GLSL_COMMON                                                                          \
    "const float PI = 3.141592653589793;\n"                                                     \
    "vec3 linearToSrgb(vec3 c) {\n"                                                             \
    "  return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));\n" \
    "}\n"                                                                                       \
    "float distanceFalloff(float d, float cutoff) {\n"                                          \
    "  float f = 1.0 / max(d * d, 0.01);\n"                                                     \
    "  if (cutoff > 0.0) { float r = d / cutoff; float w = clamp(1.0 - r * r * r * r, 0.0, 1.0); f *= w * w; }\n" \
    "  return f;\n"                                                                             \
    "}\n"                                                                                       \
    "vec3 applyFog(vec3 c, float density, float depth) {\n"                                     \
    "  float f = 1.0 - exp(-density * density * depth * depth);\n"                             \
    "  return mix(c, vec3(0.0), clamp(f, 0.0, 1.0));\n"                                         \
    "}\n"

// ----------------------------------------------------------------------------- card
// Image cards for floating / tunnel / grid: Lambert, double-sided, up to 8 point lights
// (caps::kMaxLightsPerDraw: 4 on the Pi, 8 on desktop).
inline const char* kCardVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
layout(location = 2) in vec2 aUv;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform mat3 uUvXform;
out vec3 vWorld;
out vec3 vNormal;
out vec2 vUv;
out float vFogDepth;
void main() {
  vec4 w = uModel * vec4(aPos, 1.0);
  vWorld = w.xyz;
  vNormal = mat3(uModel) * aNrm;
  vUv = (uUvXform * vec3(aUv, 1.0)).xy;
  vec4 mv = uView * w;
  vFogDepth = -mv.z;
  gl_Position = uProj * mv;
}
)";

inline const char* kCardFS = "#version 300 es\nprecision highp float;\n" IT_GLSL_COMMON R"(
uniform sampler2D uTex;
uniform vec3 uAmbient;
uniform int uNumLights;
uniform vec3 uLightPos[8];
uniform vec3 uLightColor[8];
uniform float uLightRange[8];
uniform float uFogDensity;
uniform float uOpacity;
uniform float uAlphaCut;
uniform float uBurn;       // Light FX: < 0 intact, 0..1 burning away
in vec3 vWorld;
in vec3 vNormal;
in vec2 vUv;
in float vFogDepth;
out vec4 fragColor;
#ifdef FX_SPOTS
// Light FX variant ("cardFx"): any light can be a spotlight, with an optional shadow map.
uniform vec3 uLightDir[8];
uniform float uLightCos[8];    // outer cone cosine; < -1.5 = point light
uniform float uLightPen[8];    // full-brightness cone cosine
uniform int uLightShadow[8];   // layer in uShadowMaps, -1 = unshadowed
uniform mat4 uShadowMats[4];
uniform highp sampler2DArrayShadow uShadowMaps;
float shadowAt(int layer) {
  vec4 s = uShadowMats[layer] * vec4(vWorld, 1.0);
  vec3 p = s.xyz / s.w;
  if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z > 1.0) return 1.0;
  return texture(uShadowMaps, vec4(p.xy, float(layer), p.z - 0.0015));
}
#endif
float hash2(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float vnoise(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  return mix(mix(hash2(i), hash2(i + vec2(1, 0)), u.x), mix(hash2(i + vec2(0, 1)), hash2(i + vec2(1, 1)), u.x), u.y);
}
void main() {
  vec4 tex = texture(uTex, vUv);
  float a = tex.a * uOpacity;
  vec3 burnGlow = vec3(0.0);
  if (uBurn >= 0.0) {
    float n = vnoise(vUv * 6.0) * 0.6 + vnoise(vUv * 17.0) * 0.3 + vnoise(vUv * 41.0) * 0.1;
    float edge = uBurn * 1.2 - 0.1;
    if (n < edge) discard;
    float d = n - edge;
    burnGlow = vec3(1.0, 0.45, 0.08) * (1.0 - smoothstep(0.0, 0.06, d)) * 1.6;
    tex.rgb *= mix(0.15, 1.0, smoothstep(0.03, 0.2, d));  // charred band behind the glowing edge
  }
  if (a < uAlphaCut) discard;
  vec3 n = normalize(vNormal);
  if (!gl_FrontFacing) n = -n;
  vec3 irr = uAmbient;
  for (int i = 0; i < 8; ++i) {
    if (i >= uNumLights) break;
    vec3 L = uLightPos[i] - vWorld;
    float d = length(L);
    float k = distanceFalloff(d, uLightRange[i]) * max(dot(n, L / max(d, 1e-4)), 0.0);
#ifdef FX_SPOTS
    if (uLightCos[i] > -1.5) {
      k *= smoothstep(uLightCos[i], uLightPen[i], dot(-L / max(d, 1e-4), uLightDir[i]));
      if (k > 0.0 && uLightShadow[i] >= 0) k *= shadowAt(uLightShadow[i]);
    }
#endif
    irr += uLightColor[i] * k;
  }
  vec3 c = linearToSrgb(tex.rgb * irr / PI) + burnGlow;
  fragColor = vec4(applyFog(c, uFogDensity, vFogDepth), a);
}
)";

// ----------------------------------------------------------------------------- prop
// Light models (fx/Models.cpp): Lambert from the nearest scene lights plus a soft fill so they read in
// dark scenes, and glowing parts (vertex colour alpha). White glowing parts take the light's colour.
inline const char* kPropVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 aColor;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;
out float vFogDepth;
void main() {
  vec4 w = uModel * vec4(aPos, 1.0);
  vWorld = w.xyz;
  vNormal = mat3(uModel) * aNrm;
  vColor = aColor;
  vec4 mv = uView * w;
  vFogDepth = -mv.z;
  gl_Position = uProj * mv;
}
)";

inline const char* kPropFS = "#version 300 es\nprecision highp float;\n" IT_GLSL_COMMON R"(
uniform vec3 uAmbient;
uniform int uNumLights;
uniform vec3 uLightPos[8];
uniform vec3 uLightColor[8];
uniform float uLightRange[8];
uniform vec3 uGlowColor;   // sRGB
uniform float uGlow;       // 0..1 (fade in, flicker)
uniform float uFogDensity;
in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;
in float vFogDepth;
out vec4 fragColor;
void main() {
  vec3 n = normalize(vNormal);
  vec3 albedo = pow(vColor.rgb, vec3(2.2));
  vec3 irr = uAmbient + vec3(0.9) * (0.55 + 0.45 * n.y);
  for (int i = 0; i < 8; ++i) {
    if (i >= uNumLights) break;
    vec3 L = uLightPos[i] - vWorld;
    float d = length(L);
    irr += uLightColor[i] * distanceFalloff(d, uLightRange[i]) * max(dot(n, L / max(d, 1e-4)), 0.0);
  }
  vec3 lit = linearToSrgb(albedo * irr / PI);
  float white = step(0.99, min(vColor.r, min(vColor.g, vColor.b)));
  vec3 glow = mix(vColor.rgb, uGlowColor, white) * (0.35 + 0.65 * uGlow);
  vec3 c = mix(lit, glow, vColor.a);
  fragColor = vec4(applyFog(c, uFogDensity, vFogDepth), 1.0);
}
)";

// ----------------------------------------------------------------------------- particle
// Instanced billboards (fx/Particles.cpp). Sparks and tracers stretch along their screen velocity.
inline const char* kParticleVS = R"(#version 300 es
layout(location = 0) in vec2 aCorner;      // -0.5 .. 0.5
layout(location = 1) in vec4 iPosSize;
layout(location = 2) in vec4 iColor;
layout(location = 3) in vec4 iVelStretch;
layout(location = 4) in vec4 iExtra;       // x: sprite index, y: 1 = line segment pos -> pos + vel
uniform mat4 uView;
uniform mat4 uProj;
uniform float uSprites;
out vec2 vUv;
out vec4 vColor;
out float vFogDepth;
out vec2 vSeg;   // x: 1 for a segment, y: -1..1 across it
void main() {
  float size = iPosSize.w;
  vSeg = vec2(0.0);
  if (iExtra.y > 0.5) {  // lightning: a quad along the segment, width = size, overlapping its ends a little
    vec4 a = uView * vec4(iPosSize.xyz, 1.0);
    vec4 b = uView * vec4(iPosSize.xyz + iVelStretch.xyz, 1.0);
    vec2 d = b.xy - a.xy;
    float len = length(d);
    vec2 dir = len > 1e-4 ? d / len : vec2(0.0, 1.0);
    float ext = size * 0.25 / max(len, 1e-4);
    vec4 c = mix(a, b, aCorner.y * (1.0 + 2.0 * ext) + 0.5);
    c.xy += vec2(-dir.y, dir.x) * aCorner.x * size;
    vSeg = vec2(1.0, aCorner.x * 2.0);
    vUv = vec2(0.0);
    vColor = iColor;
    vFogDepth = -c.z;
    gl_Position = uProj * c;
    return;
  }
  vec4 c = uView * vec4(iPosSize.xyz, 1.0);
  vec2 off = aCorner * size;
  if (iVelStretch.w > 0.0) {
    vec3 v = mat3(uView) * iVelStretch.xyz;
    float len = length(v.xy);
    if (len > 1e-3) {
      vec2 dir = v.xy / len;
      vec2 perp = vec2(-dir.y, dir.x);
      off = perp * aCorner.x * size + dir * aCorner.y * (size + len * iVelStretch.w);
    }
  }
  c.xy += off;
  vUv = vec2((aCorner.x + 0.5 + iExtra.x) / uSprites, aCorner.y + 0.5);
  vColor = iColor;
  vFogDepth = -c.z;
  gl_Position = uProj * c;
}
)";

inline const char* kParticleFS = "#version 300 es\nprecision highp float;\n" IT_GLSL_COMMON R"(
uniform sampler2D uTex;
uniform int uAdditive;
uniform float uFogDensity;
in vec2 vUv;
in vec4 vColor;
in float vFogDepth;
in vec2 vSeg;
out vec4 fragColor;
void main() {
  float a;
  if (vSeg.x > 0.5) {
    float x = 1.0 - abs(vSeg.y);   // sharp-edged core: crisp, not a soft puff
    a = x * x * vColor.a;
  } else {
    a = texture(uTex, vUv).a * vColor.a;
  }
  float f = clamp(1.0 - exp(-uFogDensity * uFogDensity * vFogDepth * vFogDepth), 0.0, 1.0);
  if (uAdditive == 1) fragColor = vec4(vColor.rgb * a * (1.0 - f), 0.0);
  else fragColor = vec4(mix(vColor.rgb, vec3(0.0), f), a);
}
)";

// ----------------------------------------------------------------------------- bloom
// Light FX glow: bright-pass at half resolution, separable blur at half and quarter resolution, added
// back onto the frame.
inline const char* kFullscreenVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;   // [0,1]^2 quad
out vec2 vUv;
void main() {
  vUv = aPos.xy;
  gl_Position = vec4(aPos.xy * 2.0 - 1.0, 0.0, 1.0);
}
)";

inline const char* kBloomBrightFS = R"(#version 300 es
precision mediump float;
uniform sampler2D uSrc;
uniform float uThreshold;
in vec2 vUv;
out vec4 fragColor;
void main() {
  vec3 c = texture(uSrc, vUv).rgb;
  float b = max(c.r, max(c.g, c.b));
  float w = smoothstep(uThreshold, 1.0, b);
  fragColor = vec4(c * w, 1.0);
}
)";

inline const char* kBloomBlurFS = R"(#version 300 es
precision mediump float;
uniform sampler2D uSrc;
uniform vec2 uStep;   // one texel along the blur direction
in vec2 vUv;
out vec4 fragColor;
void main() {
  vec3 c = texture(uSrc, vUv).rgb * 0.227027;
  c += (texture(uSrc, vUv + uStep * 1.384615).rgb + texture(uSrc, vUv - uStep * 1.384615).rgb) * 0.316216;
  c += (texture(uSrc, vUv + uStep * 3.230769).rgb + texture(uSrc, vUv - uStep * 3.230769).rgb) * 0.070270;
  fragColor = vec4(c, 1.0);
}
)";

inline const char* kBloomCompositeFS = R"(#version 300 es
precision mediump float;
uniform sampler2D uHalf;
uniform sampler2D uQuarter;
uniform float uStrength;
in vec2 vUv;
out vec4 fragColor;
void main() {
  vec3 c = texture(uHalf, vUv).rgb + texture(uQuarter, vUv).rgb * 1.2;
  fragColor = vec4(c * uStrength, 0.0);
}
)";

// ----------------------------------------------------------------------------- maze
// Walls / floor / ceiling / frames / paintings: Lambert + optional normal map. Specular is either a
// faint fixed Blinn-Phong lobe or, with a roughness map (desktop), a normalised Blinn-Phong lobe whose
// exponent comes from the texel roughness (approximating three's MeshStandardMaterial).
// Up to 6 spotlights (4 on the Pi) + exit point light; any spot can own a layer of the shadow array.
inline const char* kMazeVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 aTan;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform vec2 uUvScale;
uniform int uWorldUv;      // 1: uv from world XZ (floor/ceiling, no texture swimming)
out vec3 vWorld;
out vec3 vN;
out vec4 vT;
out vec2 vUv;
out float vFogDepth;
invariant gl_Position;  // must match kMazeDepthVS bit-for-bit (depth pre-pass)
void main() {
  vec4 w = uModel * vec4(aPos, 1.0);
  vWorld = w.xyz;
  vN = normalize(mat3(uModel) * aNrm);
  vT = vec4(normalize(mat3(uModel) * aTan.xyz), aTan.w);
  vUv = (uWorldUv == 1 ? w.xz : aUv) * uUvScale;
  vec4 mv = uView * w;
  vFogDepth = -mv.z;
  gl_Position = uProj * mv;
}
)";

inline const char* kMazeFS = "#version 300 es\nprecision highp float;\nprecision highp sampler2DArrayShadow;\n" IT_GLSL_COMMON R"(
uniform sampler2D uAlbedo;
uniform sampler2D uNormalMap;
uniform sampler2D uRoughMap;
uniform sampler2DArrayShadow uShadowMaps;
uniform int uUseNormal;
uniform int uUseRough;
uniform vec3 uTint;            // linear
uniform float uOpacity;
uniform vec3 uAmbient;         // linear irradiance
uniform vec3 uCamPos;
uniform int uNumSpots;
uniform vec3 uSpotPos[6];
uniform vec3 uSpotDir[6];
uniform vec3 uSpotColor[6];    // linear colour * intensity
uniform float uSpotCos[6];
uniform float uSpotPenCos[6];
uniform float uSpotRange[6];
uniform int uSpotShadow[6];    // layer in uShadowMaps, -1 = unshadowed
uniform mat4 uShadowMats[6];   // world -> shadow-map [0,1]^3 per spot
uniform int uHasPoint;
uniform vec3 uPointPos;
uniform vec3 uPointColor;
uniform float uPointRange;
uniform float uSpecular;
uniform float uFogDensity;
in vec3 vWorld;
in vec3 vN;
in vec4 vT;
in vec2 vUv;
in float vFogDepth;
out vec4 fragColor;

float gShininess = 32.0;
float gSpecK = 0.0;

float shadowFactor(int spot) {
  vec4 s = uShadowMats[spot] * vec4(vWorld, 1.0);
  vec3 p = s.xyz / s.w;
  if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z > 1.0) return 1.0;
  return texture(uShadowMaps, vec4(p.xy, float(uSpotShadow[spot]), p.z - 0.0015));
}

void addLight(vec3 n, vec3 v, vec3 L, vec3 radiance, inout vec3 diff, inout vec3 spec) {
  float ndl = max(dot(n, L), 0.0);
  diff += radiance * ndl;
  if (gSpecK > 0.0) {  // paintings skip the pow entirely
    vec3 h = normalize(L + v);
    spec += radiance * ndl * pow(max(dot(n, h), 0.0), gShininess);
  }
}

void main() {
  vec4 albedo = texture(uAlbedo, vUv);
  albedo.rgb *= uTint;
  vec3 n = normalize(vN);
  if (uUseNormal == 1) {
    vec3 t = normalize(vT.xyz - n * dot(n, vT.xyz));
    vec3 b = cross(n, t) * vT.w;
    vec3 m = texture(uNormalMap, vUv).xyz * 2.0 - 1.0;
    n = normalize(mat3(t, b, n) * m);
  }
  gSpecK = uSpecular;
  if (uUseRough == 1) {
    // roughness -> Blinn-Phong exponent (2/r^4 - 2), normalised, dielectric F0 = 0.04
    float r = clamp(texture(uRoughMap, vUv).g, 0.05, 1.0);
    float r4 = r * r * r * r;
    gShininess = clamp(2.0 / r4 - 2.0, 2.0, 512.0);
    gSpecK = 0.04 * (gShininess + 2.0) / 8.0;
  }
  vec3 v = normalize(uCamPos - vWorld);
  vec3 diff = uAmbient;
  vec3 spec = vec3(0.0);
  for (int i = 0; i < 6; ++i) {
    if (i >= uNumSpots) break;
    vec3 Lv = uSpotPos[i] - vWorld;
    float d = length(Lv);
    if (d >= uSpotRange[i]) continue;  // falloff is exactly zero beyond the light's range
    vec3 L = Lv / max(d, 1e-4);
    float cone = smoothstep(uSpotCos[i], uSpotPenCos[i], dot(-L, uSpotDir[i]));
    if (cone <= 0.0) continue;
    float sh = uSpotShadow[i] >= 0 ? shadowFactor(i) : 1.0;
    addLight(n, v, L, uSpotColor[i] * distanceFalloff(d, uSpotRange[i]) * cone * sh, diff, spec);
  }
  if (uHasPoint == 1) {
    vec3 Lv = uPointPos - vWorld;
    float d = length(Lv);
    if (d < uPointRange)
      addLight(n, v, Lv / max(d, 1e-4), uPointColor * distanceFalloff(d, uPointRange), diff, spec);
  }
  vec3 c = albedo.rgb * diff / PI + spec * gSpecK / PI;
  fragColor = vec4(applyFog(linearToSrgb(c), uFogDensity, vFogDepth), albedo.a * uOpacity);
}
)";

// ----------------------------------------------------------------------------- unlit
// Light orbs, spotlight housings, exit crystal, minimap, fades. uColor is sRGB (MeshBasicMaterial).
inline const char* kUnlitVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec2 aUv;
uniform mat4 uMVP;
uniform mat4 uModelView;
out vec2 vUv;
out float vFogDepth;
void main() {
  vUv = aUv;
  vFogDepth = -(uModelView * vec4(aPos, 1.0)).z;
  gl_Position = uMVP * vec4(aPos, 1.0);
}
)";

inline const char* kUnlitFS = "#version 300 es\nprecision highp float;\n" IT_GLSL_COMMON R"(
uniform vec4 uColor;
uniform float uFogDensity;
in vec2 vUv;
in float vFogDepth;
out vec4 fragColor;
void main() {
  fragColor = vec4(applyFog(uColor.rgb, uFogDensity, vFogDepth), uColor.a);
}
)";

// ----------------------------------------------------------------------------- rotated present
// Draws the logical-size frame onto the window for a monitor rotated by uRotation (degrees CW).
// aPos is the [0,1]^2 screen quad; window GL coords (fx, fy) map to texture coords as derived for a
// panel turned clockwise: 90 -> (fy, 1-fx), 180 -> (1-fx, 1-fy), 270 -> (1-fy, fx).
inline const char* kPresentVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
uniform int uRotation;
uniform vec2 uScale;    // < 1 squeezes the frame towards the centre ("flip" maze transition)
out vec2 vUv;
void main() {
  vec2 f = aPos.xy;
  if (uRotation == 90) vUv = vec2(f.y, 1.0 - f.x);
  else if (uRotation == 180) vUv = vec2(1.0 - f.x, 1.0 - f.y);
  else if (uRotation == 270) vUv = vec2(1.0 - f.y, f.x);
  else vUv = f;
  gl_Position = vec4((f * 2.0 - 1.0) * uScale, 0.0, 1.0);
}
)";

inline const char* kPresentFS = R"(#version 300 es
precision mediump float;
uniform sampler2D uTex;
in vec2 vUv;
out vec4 fragColor;
void main() { fragColor = vec4(texture(uTex, vUv).rgb, 1.0); }
)";

// ----------------------------------------------------------------------------- maze depth pre-pass
// Same position expression as kMazeVS (both invariant) so the shading pass can test LEQUAL against
// it exactly. Maze walls are one mesh in generation order; without this, walls hidden behind nearer
// walls get fully lit first (view-dependent overdraw that pushed some frames past 33 ms on the Pi).
inline const char* kMazeDepthVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
invariant gl_Position;
void main() {
  vec4 w = uModel * vec4(aPos, 1.0);
  vec4 mv = uView * w;
  gl_Position = uProj * mv;
}
)";

// ----------------------------------------------------------------------------- depth only
inline const char* kDepthVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
uniform mat4 uMVP;
void main() { gl_Position = uMVP * vec4(aPos, 1.0); }
)";

inline const char* kDepthFS = R"(#version 300 es
precision mediump float;
void main() {}
)";

#undef IT_GLSL_COMMON

}  // namespace it::shaders
