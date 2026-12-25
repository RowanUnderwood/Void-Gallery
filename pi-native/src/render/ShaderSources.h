#pragma once
// GLSL ES 3.00 sources (rewritten to #version 330 core + #define IT_DESKTOP_GL 1 on desktop).
// Supports both linear HDR rendering (tone-mapped + dithered in kPostFS) and legacy SDR fallback.

namespace it::shaders {

// ----------------------------------------------------------------------------- shared
#define IT_GLSL_COMMON                                                                          \
    "const float PI = 3.141592653589793;\n"                                                     \
    "vec3 linearToSrgb(vec3 c) {\n"                                                             \
    "  c = max(c, vec3(0.0));\n"                                                                \
    "  return mix(c * 12.92, 1.055 * pow(max(c, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));\n" \
    "}\n"                                                                                       \
    "vec3 srgbToLin(vec3 c) {\n"                                                                \
    "  c = max(c, vec3(0.0));\n"                                                                \
    "  return mix(c / 12.92, pow(max((c + 0.055) / 1.055, vec3(1e-6)), vec3(2.4)), step(vec3(0.04045), c));\n" \
    "}\n"                                                                                       \
    "float safePow(float x, float y) { return x > 1e-6 ? pow(x, y) : 0.0; }\n"                  \
    "float distanceFalloff(float d, float cutoff) {\n"                                          \
    "  float f = 1.0 / max(d * d, 0.01);\n"                                                     \
    "  if (cutoff > 0.0) { float r = d / cutoff; float w = clamp(1.0 - r * r * r * r, 0.0, 1.0); f *= w * w; }\n" \
    "  return f;\n"                                                                             \
    "}\n"                                                                                       \
    "vec3 applyFogColor(vec3 c, vec3 fogCol, float density, float depth) {\n"                   \
    "  float f = 1.0 - exp(-density * density * depth * depth);\n"                             \
    "  return mix(c, fogCol, clamp(f, 0.0, 1.0));\n"                                            \
    "}\n"                                                                                       \
    "float ign(vec2 p) {\n"                                                                     \
    "  return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));\n"               \
    "}\n"

#define IT_GLSL_LIGHT_UBO                                                                       \
    "layout(std140) uniform LightBlock {\n"                                                     \
    "  vec4 uLPosRange[28];\n"                                                                  \
    "  vec4 uLColorPow[28];\n"                                                                  \
    "  vec4 uLDirCos[28];\n"                                                                    \
    "  vec4 uLPenShad[28];\n"                                                                   \
    "  ivec4 uLCounts;\n"                                                                       \
    "};\n"

#define IT_GLSL_PCF                                                                             \
    "float sampleShadowPcf(highp sampler2DArrayShadow smap, vec3 p, float layer, int soft) {\n" \
    "  if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z > 1.0) return 1.0;\n"       \
    "  float z = p.z - 0.0012;\n"                                                               \
    "  if (soft == 0) return texture(smap, vec4(p.xy, layer, z));\n"                            \
    "  vec2 texel = 1.0 / vec2(textureSize(smap, 0).xy);\n"                                     \
    "  float a = ign(gl_FragCoord.xy) * 6.2831853;\n"                                           \
    "  float ca = cos(a), sa = sin(a);\n"                                                       \
    "  mat2 rot = mat2(ca, -sa, sa, ca);\n"                                                     \
    "#ifdef IT_DESKTOP_GL\n"                                                                    \
    "  const vec2 POISSON[9] = vec2[9](\n"                                                      \
    "    vec2(-0.70, -0.35), vec2(0.15, -0.82), vec2(0.74, -0.24),\n"                           \
    "    vec2(-0.22, 0.14),  vec2(0.32, 0.18),  vec2(-0.80, 0.45),\n"                           \
    "    vec2(-0.18, 0.78),  vec2(0.56, 0.64),  vec2(0.02, -0.25));\n"                          \
    "  float sum = 0.0;\n"                                                                      \
    "  for (int k = 0; k < 9; ++k)\n"                                                           \
    "    sum += texture(smap, vec4(p.xy + (rot * POISSON[k]) * texel * 2.2, layer, z));\n"      \
    "  return sum * (1.0 / 9.0);\n"                                                             \
    "#else\n"                                                                                   \
    "  const vec2 POISSON4[4] = vec2[4](\n"                                                     \
    "    vec2(-0.65, -0.35), vec2(0.65, -0.45), vec2(-0.45, 0.65), vec2(0.55, 0.55));\n"        \
    "  float sum = 0.0;\n"                                                                      \
    "  for (int k = 0; k < 4; ++k)\n"                                                           \
    "    sum += texture(smap, vec4(p.xy + (rot * POISSON4[k]) * texel * 1.6, layer, z));\n"     \
    "  return sum * 0.25;\n"                                                                    \
    "#endif\n"                                                                                  \
    "}\n"

// ----------------------------------------------------------------------------- card
// Image cards for floating / tunnel / grid: Lambert + subtle bevel + UBO lights + optional wormhole bend.
inline const char* kCardVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
layout(location = 2) in vec2 aUv;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform mat3 uUvXform;
uniform vec2 uBend;  // procedural tunnel wormhole curvature (0,0 = off)
out vec3 vWorld;
out vec3 vNormal;
out vec2 vUv;
out vec2 vLocalUv;
out float vFogDepth;
void main() {
  vec4 w = uModel * vec4(aPos, 1.0);
  if (abs(uBend.x) + abs(uBend.y) > 1e-6) {
    float dz = max(0.0, -w.z);
    float f = dz * dz * 0.00018;
    w.xy += uBend * f;
  }
  vWorld = w.xyz;
  vNormal = mat3(uModel) * aNrm;
  vLocalUv = aUv;
  vUv = (uUvXform * vec3(aUv, 1.0)).xy;
  vec4 mv = uView * w;
  vFogDepth = -mv.z;
  gl_Position = uProj * mv;
}
)";

inline const char* kCardFS = "#version 300 es\nprecision highp float;\n" IT_GLSL_COMMON IT_GLSL_LIGHT_UBO R"(
uniform sampler2D uTex;
uniform vec3 uAmbient;
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform float uOpacity;
uniform float uAlphaCut;
uniform float uBurn;       // Light FX: < 0 intact, 0..1 burning away
uniform int uHdrOut;       // 1 = linear HDR output, 0 = legacy sRGB
uniform int uSoftShadows;
uniform int uBevel;        // 1 = subtle framing bevel edge on opaque cards
uniform int uUseLightIdx;  // 1 = index LightBlock via uLightIdx (Pi), 0 = iterate all active lights
uniform int uNumIdx;
uniform int uLightIdx[8];
in vec3 vWorld;
in vec3 vNormal;
in vec2 vUv;
in vec2 vLocalUv;
in float vFogDepth;
out vec4 fragColor;
#ifdef FX_SPOTS
uniform mat4 uShadowMats[4];
uniform highp sampler2DArrayShadow uShadowMaps;
)" IT_GLSL_PCF R"(
float shadowAt(int layer, vec3 n) {
  vec4 s = uShadowMats[layer] * vec4(vWorld + n * 0.35, 1.0);
  vec3 p = s.xyz / s.w;
  return sampleShadowPcf(uShadowMaps, p, float(layer), uSoftShadows);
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
    float glowScale = uHdrOut == 1 ? 4.2 : 1.6;
    burnGlow = vec3(1.0, 0.38, 0.04) * (1.0 - smoothstep(0.0, 0.06, d)) * glowScale;
    tex.rgb *= mix(0.12, 1.0, smoothstep(0.03, 0.2, d));
  }
  if (a < uAlphaCut) discard;
  if (uBevel == 1 && tex.a > 0.98) {
    vec2 e = min(vLocalUv, 1.0 - vLocalUv);
    float edge = min(e.x, e.y);
    float frame = smoothstep(0.0, 0.018, edge);
    tex.rgb *= mix(0.28, 1.0, frame);
  }
  vec3 n = normalize(vNormal);
  if (!gl_FrontFacing) n = -n;
  vec3 irr = uAmbient;
#ifdef IT_DESKTOP_GL
  int count = uLCounts.x;
  for (int i = 0; i < 28; ++i) {
    if (i >= count) break;
    vec4 pr = uLPosRange[i];
    vec3 L = pr.xyz - vWorld;
    float d2 = dot(L, L);
    if (pr.w > 0.0 && d2 >= pr.w * pr.w) continue;
    float d = sqrt(max(d2, 1e-8));
    vec3 ldir = L / d;
    float ndl = max(dot(n, ldir), 0.0);
    if (ndl <= 0.0) continue;
    float k = distanceFalloff(d, pr.w) * ndl;
#ifdef FX_SPOTS
    vec4 dc = uLDirCos[i];
    if (dc.w > -1.5) {
      vec4 ps = uLPenShad[i];
      k *= smoothstep(dc.w, ps.x, dot(-ldir, dc.xyz));
      int sl = int(ps.y + 0.5);
      if (k > 0.0 && sl >= 0) k *= shadowAt(sl, n);
    }
#endif
    irr += uLColorPow[i].rgb * k;
  }
#else
  // GLES (Pi 5): direct loop over the active lights (<= 8 + flashes) without indirect UBO indexing
  // so VideoCore VII avoids register spills.
  int count = min(uLCounts.x, uLCounts.y > 0 ? uLCounts.y : 8);
  for (int i = 0; i < 8; ++i) {
    if (i >= count) break;
    vec4 pr = uLPosRange[i];
    vec3 L = pr.xyz - vWorld;
    float d2 = dot(L, L);
    if (pr.w > 0.0 && d2 >= pr.w * pr.w) continue;
    float d = sqrt(max(d2, 1e-8));
    vec3 ldir = L / d;
    float ndl = max(dot(n, ldir), 0.0);
    if (ndl <= 0.0) continue;
    float k = distanceFalloff(d, pr.w) * ndl;
#ifdef FX_SPOTS
    vec4 dc = uLDirCos[i];
    if (dc.w > -1.5) {
      vec4 ps = uLPenShad[i];
      k *= smoothstep(dc.w, ps.x, dot(-ldir, dc.xyz));
      int sl = int(ps.y + 0.5);
      if (k > 0.0 && sl >= 0) k *= shadowAt(sl, n);
    }
#endif
    irr += uLColorPow[i].rgb * k;
  }
#endif
  vec3 lin = tex.rgb * irr / PI + burnGlow;
  if (uHdrOut == 1) {
    fragColor = vec4(applyFogColor(lin, uFogColor, uFogDensity, vFogDepth), a);
  } else {
    fragColor = vec4(applyFogColor(linearToSrgb(lin), linearToSrgb(uFogColor), uFogDensity, vFogDepth), a);
  }
}
)";

// ----------------------------------------------------------------------------- prop
// Light models (fx/Models.cpp): sculpted Lambert + Fresnel rim + specular highlight + HDR emissive glow.
inline const char* kPropVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 aColor;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform vec2 uBend;
out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;
out float vFogDepth;
void main() {
  vec4 w = uModel * vec4(aPos, 1.0);
  if (abs(uBend.x) + abs(uBend.y) > 1e-6) {
    float dz = max(0.0, -w.z);
    w.xy += uBend * (dz * dz * 0.00018);
  }
  vWorld = w.xyz;
  vNormal = mat3(uModel) * aNrm;
  vColor = aColor;
  vec4 mv = uView * w;
  vFogDepth = -mv.z;
  gl_Position = uProj * mv;
}
)";

inline const char* kPropFS = "#version 300 es\nprecision highp float;\n" IT_GLSL_COMMON IT_GLSL_LIGHT_UBO R"(
uniform vec3 uAmbient;
uniform vec3 uCamPos;
uniform vec3 uFogColor;
uniform vec3 uGlowColor;   // sRGB
uniform float uGlow;       // 0..1 (fade in, flicker)
uniform float uFogDensity;
uniform int uSelfIndex;    // index in LightBlock to skip (this model's own interior light)
uniform int uHdrOut;
in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;
in float vFogDepth;
out vec4 fragColor;
void main() {
  vec3 n = normalize(vNormal);
  vec3 v = normalize(uCamPos - vWorld);
  vec3 albedo = srgbToLin(vColor.rgb);
  vec3 diff = uAmbient + vec3(0.85) * (0.55 + 0.45 * n.y);
  vec3 spec = vec3(0.0);
  int count = min(uLCounts.x, 12);
  for (int i = 0; i < 12; ++i) {
    if (i >= count) break;
    if (i == uSelfIndex) continue;
    vec4 pr = uLPosRange[i];
    vec3 L = pr.xyz - vWorld;
    float d2 = dot(L, L);
    if (pr.w > 0.0 && d2 >= pr.w * pr.w) continue;
    float d = sqrt(max(d2, 1e-8));
    vec3 ldir = L / d;
    float ndl = max(dot(n, ldir), 0.0);
    vec3 rad = uLColorPow[i].rgb * distanceFalloff(d, pr.w);
    diff += rad * ndl;
    vec3 h = normalize(ldir + v);
    spec += rad * ndl * safePow(max(dot(n, h), 0.0), 32.0) * 0.22;
  }
  // Subtle Fresnel rim tinted by the prop's own glow colour so silhouettes pop in dark scenes.
  vec3 glowLin = srgbToLin(uGlowColor);
  float rim = safePow(1.0 - max(dot(n, v), 0.0), 3.0) * (0.28 * uGlow);
  vec3 litLin = albedo * diff / PI + spec / PI + glowLin * rim;
  float white = step(0.99, min(vColor.r, min(vColor.g, vColor.b)));
  vec3 emissiveSrgb = mix(vColor.rgb, uGlowColor, white);
  vec3 emissiveLin = srgbToLin(emissiveSrgb) * (0.35 + 0.65 * uGlow) * (uHdrOut == 1 ? 2.8 : 1.0);
  vec3 c = mix(litLin, emissiveLin, vColor.a);
  if (uHdrOut == 1) {
    fragColor = vec4(applyFogColor(c, uFogColor, uFogDensity, vFogDepth), 1.0);
  } else {
    vec3 s = mix(linearToSrgb(litLin), emissiveSrgb * (0.35 + 0.65 * uGlow), vColor.a);
    fragColor = vec4(applyFogColor(s, linearToSrgb(uFogColor), uFogDensity, vFogDepth), 1.0);
  }
}
)";

// ----------------------------------------------------------------------------- Christmas tree & ornaments
// Vertex layout: aPos, aNrm, aUv = (roughness, metallic), aColor = (sRGB albedo, materialCode).
// materialCode: 0 = standard PBR, (0..0.48] = glitter sparkle, [0.5..0.95] = translucent glass/crystal,
// >= 0.98 = HDR emissive (topper / glowing accents).
inline const char* kTreeVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 aColor;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform float uTime;
uniform float uSway;
out vec3 vWorld;
out vec3 vLocal;
out vec3 vNormal;
out vec2 vMat;
out vec4 vColor;
out float vFogDepth;
invariant gl_Position;
void main() {
  vec3 pos = aPos;
  if (uSway > 0.0) {
    float r = length(pos.xz);
    float phase = pos.y * 0.14 + pos.x * 0.09 + pos.z * 0.07;
    float s = uSway * clamp(r * 0.035, 0.0, 1.0);
    pos.x += sin(uTime * 0.95 + phase) * s;
    pos.y += cos(uTime * 0.72 + phase * 1.3) * (s * 0.35);
  }
  vec4 wPos = uModel * vec4(pos, 1.0);
  vWorld = wPos.xyz;
  vLocal = aPos;
  vNormal = normalize(mat3(uModel) * aNrm);
  vMat = aUv;
#ifdef IT_DESKTOP_GL
  vColor = aColor;
#else
  // Pre-linearize non-emissive vertex color once per vertex instead of per fragment on GLES.
  vColor = aColor.a >= 0.96 ? aColor : vec4(pow(max(aColor.rgb, vec3(0.0)), vec3(2.2)), aColor.a);
#endif
  vec4 mv = uView * wPos;
  vFogDepth = -mv.z;
  gl_Position = uProj * mv;
}
)";

// Depth pre-pass matching kTreeVS sway bit-for-bit (eliminates opaque foliage/ornament overdraw).
inline const char* kTreeDepthVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
uniform float uTime;
uniform float uSway;
invariant gl_Position;
void main() {
  vec3 pos = aPos;
  if (uSway > 0.0) {
    float r = length(pos.xz);
    float phase = pos.y * 0.14 + pos.x * 0.09 + pos.z * 0.07;
    float s = uSway * clamp(r * 0.035, 0.0, 1.0);
    pos.x += sin(uTime * 0.95 + phase) * s;
    pos.y += cos(uTime * 0.72 + phase * 1.3) * (s * 0.35);
  }
  vec4 wPos = uModel * vec4(pos, 1.0);
  vec4 mv = uView * wPos;
  gl_Position = uProj * mv;
}
)";

inline const char* kTreeFS = "#version 300 es\nprecision highp float;\n" IT_GLSL_COMMON IT_GLSL_LIGHT_UBO R"(
uniform vec3 uCamPos;
uniform vec3 uAmbient;
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform float uTime;
uniform float uEmissiveScale;
uniform int uHdrOut;
in vec3 vWorld;
in vec3 vLocal;
in vec3 vNormal;
in vec2 vMat;
in vec4 vColor;
in float vFogDepth;
out vec4 fragColor;

float hash3(vec3 p) {
  p = fract(p * vec3(443.897, 441.423, 437.195));
  p += dot(p, p.yzx + 19.19);
  return fract((p.x + p.y) * p.z);
}

vec3 evalTreeGgx(vec3 n, vec3 v, vec3 L, vec3 albedo, float rough, float metal, vec3 F0, float ndv) {
  float ndl = max(dot(n, L), 0.0);
  if (ndl <= 0.0) return vec3(0.0);
  vec3 h = normalize(L + v);
  float ndh = max(dot(n, h), 0.0);
  float vdh = max(dot(v, h), 0.0);
  float a = rough * rough;
  float a2 = a * a;
  float denom = ndh * ndh * (a2 - 1.0) + 1.0;
  float D = a2 / max(PI * denom * denom, 1e-5);
  float k = (rough + 1.0);
  k = (k * k) * 0.125;
  float gv = ndv / (ndv * (1.0 - k) + k);
  float gl = ndl / (ndl * (1.0 - k) + k);
  vec3 F = F0 + (1.0 - F0) * safePow(clamp(1.0 - vdh, 0.0, 1.0), 5.0);
  vec3 spec = (D * gv * gl * F) / max(4.0 * ndv * ndl, 1e-4);
  vec3 kd = (vec3(1.0) - F) * (1.0 - metal);
  return (kd * albedo / PI + spec) * ndl;
}

void main() {
  vec3 n = normalize(vNormal);
  if (!gl_FrontFacing) n = -n;
  vec3 v = normalize(uCamPos - vWorld);
  float ndv = max(dot(n, v), 1e-4);

#ifdef IT_DESKTOP_GL
  vec3 albedo = srgbToLin(vColor.rgb);
#else
  vec3 albedo = vColor.rgb;  // pre-linearized in kTreeVS for non-emissive vertices
#endif
  float rough = clamp(vMat.x, 0.05, 0.98);
  float metal = clamp(vMat.y, 0.0, 1.0);
  float code = vColor.a;

  // Emissive topper / glowing star accents
  if (code >= 0.96) {
    float boost = (uHdrOut == 1 ? 3.8 : 1.15) * uEmissiveScale;
    vec3 em = (uHdrOut == 1 ? srgbToLin(vColor.rgb) : vColor.rgb) * boost;
    vec3 fc = uHdrOut == 1 ? uFogColor : linearToSrgb(uFogColor);
    fragColor = vec4(applyFogColor(em, fc, uFogDensity, vFogDepth), 1.0);
    return;
  }

  bool isGlass = (code >= 0.48 && code < 0.96);
  float glitter = (code > 0.01 && code < 0.48) ? (code / 0.46) : 0.0;

  vec3 F0 = mix(vec3(0.04), albedo, metal);
  // Subtle hemisphere fill + warm core bounce so dark boughs & chrome baubles catch reflections.
  vec3 envUp = vec3(0.10, 0.14, 0.24) + uAmbient * 0.45;
  vec3 envDown = vec3(0.18, 0.12, 0.06) + uAmbient * 0.25;
  vec3 hemi = mix(envDown, envUp, 0.5 + 0.5 * n.y);
  vec3 albedoPi = albedo * (1.0 / PI);
  vec3 col = albedoPi * (uAmbient + hemi * (1.0 - metal * 0.65));

  // Fake environment specular sheen for metallic baubles, bells, tinsel, and glass.
  float oneMinusNdv = clamp(1.0 - ndv, 0.0, 1.0);
  float om2 = oneMinusNdv * oneMinusNdv;
  vec3 R = reflect(-v, n);
  vec3 envSpec = mix(vec3(0.14, 0.10, 0.06), vec3(0.32, 0.36, 0.48), clamp(R.y * 0.5 + 0.5, 0.0, 1.0));
  vec3 Fenv = F0 + (max(vec3(1.0 - rough), F0) - F0) * (om2 * om2);
  col += envSpec * Fenv * (0.25 + 0.95 * metal + (isGlass ? 0.85 : 0.0));

#ifdef IT_DESKTOP_GL
  int count = min(uLCounts.x, 20);
  float isFoliage = (1.0 - metal) * step(0.80, rough);
  for (int i = 0; i < 20; ++i) {
    if (i >= count) break;
    vec4 pr = uLPosRange[i];
    vec3 L = pr.xyz - vWorld;
    float d2 = dot(L, L);
    if (pr.w > 0.0 && d2 >= pr.w * pr.w) continue;
    float d = sqrt(max(d2, 1e-8));
    vec3 ldir = L / d;
    vec3 rad = uLColorPow[i].rgb * distanceFalloff(d, pr.w);
    col += rad * evalTreeGgx(n, v, ldir, albedo, rough, metal, F0, ndv);
    // Warm wrapped subsurface glow through matte pine needles from internal fairy/string lights
    if (isFoliage > 0.5) {
      float wrap = max((dot(n, ldir) + 0.45) / 1.45, 0.0);
      col += rad * albedoPi * (wrap * 0.24);
    }
  }
#else
  int maxL = uLCounts.y > 0 ? min(uLCounts.y, 4) : 4;
  int count = min(uLCounts.x, maxL);
  float isFoliage = (1.0 - metal) * step(0.80, rough);
  float diffScale = 1.0 - metal * 0.7;
  bool doSpec = rough < 0.75;
  float shin = mix(96.0, 12.0, rough);
  vec3 specTint = (F0 * 2.5 + vec3(0.08)) * (1.0 / PI);
  for (int i = 0; i < 4; ++i) {
    if (i >= count) break;
    vec4 pr = uLPosRange[i];
    vec3 L = pr.xyz - vWorld;
    float d2 = dot(L, L);
    if (pr.w > 0.0 && d2 >= pr.w * pr.w) continue;
    float d = sqrt(max(d2, 1e-8));
    vec3 ldir = L / d;
    float rawNdl = dot(n, ldir);
    float ndl = max(rawNdl, 0.0);
    vec3 rad = uLColorPow[i].rgb * distanceFalloff(d, pr.w);
    if (ndl > 0.0) {
      col += rad * albedoPi * (diffScale * ndl);
      if (doSpec) {
        vec3 h = normalize(ldir + v);
        float ndh = max(dot(n, h), 0.0);
        if (ndh > 0.02) col += rad * (ndl * pow(ndh, shin)) * specTint;
      }
    }
    if (isFoliage > 0.5) {
      float wrap = max((rawNdl + 0.45) * 0.69, 0.0);
      col += rad * albedoPi * (wrap * 0.22);
    }
  }
#endif

  // Animated view-dependent micro-glitter / tinsel sparkle (fine circular diamond flecks).
  if (glitter > 0.01) {
    vec3 gPos = vLocal * 22.0 + v * 1.1;
    vec3 cell = floor(gPos);
    vec3 f = fract(gPos) - 0.5;
    float dotMask = smoothstep(0.42, 0.12, length(f));
    float h1 = hash3(cell);
    float h2 = hash3(cell + vec3(13.7, 7.1, 29.3));
    float tw = 0.5 + 0.5 * sin(uTime * (2.5 + h2 * 5.5) + h1 * 40.0);
    float spark = step(0.80, h1) * dotMask * (tw * tw * tw) * glitter;
    col += mix(albedo, vec3(1.0, 0.96, 0.86), 0.7) * spark * (uHdrOut == 1 ? 3.8 : 1.5);
  }

  float alpha = 1.0;
  if (isGlass) {
    float fres = om2 * oneMinusNdv;
    float glassTint = (code - 0.48) / 0.47;  // 0 = crystal-clear snow globe dome, 1 = frosted crystal icicle
    col = mix(col * 0.35, col, glassTint);
    col += mix(vec3(0.75, 0.88, 1.0), albedo, 0.35) * fres * (0.45 + 0.45 * glassTint);
    alpha = clamp(mix(0.04, 0.28, glassTint) + fres * mix(0.50, 0.64, glassTint), 0.03, 0.86);
  }

  if (uHdrOut == 1) {
    fragColor = vec4(applyFogColor(col, uFogColor, uFogDensity, vFogDepth), alpha);
  } else {
    fragColor = vec4(applyFogColor(linearToSrgb(col), linearToSrgb(uFogColor), uFogDensity, vFogDepth), alpha);
  }
}
)";

// ----------------------------------------------------------------------------- instanced 3D pine needle shoots
// Prototype mesh layout: aPos (local shoot space, y in [0,1]), aNrm (blended needle/shoot normal),
// aMeta (x = tipFrac 0..1, y = per-needle hash [0..1] or -1 for woody twig), aTan (xyz = radial offset for far-AA).
// Per-instance attributes (divisor 1): iRow0..2 = 3x4 affine world transform (uniform scale * rot + pos),
// iStyle = (branchFrac 0..1, snowFlock 0..1, shootSeed 0..1, tierFrac 0..1).
#define IT_TREE_NEEDLE_POS_MATH                                                                 \
    "  vec3 baseWorld = vec3(iRow0.w, iRow1.w, iRow2.w);\n"                                     \
    "  float camDist = length(uCamPos - baseWorld);\n"                                          \
    "  float widen = clamp((camDist - 24.0) * 0.015, 0.0, 1.35);\n"                             \
    "  vec3 lp = aPos + aTan.xyz * widen;\n"                                                    \
    "  vec3 wPos = vec3(dot(iRow0, vec4(lp, 1.0)), dot(iRow1, vec4(lp, 1.0)), dot(iRow2, vec4(lp, 1.0)));\n" \
    "  if (uSway > 0.0) {\n"                                                                    \
    "    float r = length(wPos.xz);\n"                                                          \
    "    float phase = wPos.y * 0.14 + wPos.x * 0.09 + wPos.z * 0.07;\n"                        \
    "    float s = uSway * clamp(r * 0.035, 0.0, 1.0);\n"                                       \
    "    wPos.x += sin(uTime * 0.95 + phase) * s;\n"                                            \
    "    wPos.y += cos(uTime * 0.72 + phase * 1.3) * (s * 0.35);\n"                             \
    "    float flutter = aMeta.x * 0.08 * uSway * sin(uTime * 2.6 + iStyle.z * 25.0 + wPos.y * 0.4);\n" \
    "    wPos.xz += vec2(flutter, -flutter * 0.6);\n"                                           \
    "  }\n"

inline const char* kTreeNeedleDepthVS = "#version 300 es\n"
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 2) in vec2 aMeta;\n"
    "layout(location = 3) in vec4 aTan;\n"
    "layout(location = 4) in vec4 iRow0;\n"
    "layout(location = 5) in vec4 iRow1;\n"
    "layout(location = 6) in vec4 iRow2;\n"
    "layout(location = 7) in vec4 iStyle;\n"
    "uniform mat4 uView;\n"
    "uniform mat4 uProj;\n"
    "uniform vec3 uCamPos;\n"
    "uniform float uTime;\n"
    "uniform float uSway;\n"
    "invariant gl_Position;\n"
    "void main() {\n"
    IT_TREE_NEEDLE_POS_MATH
    "  gl_Position = uProj * (uView * vec4(wPos, 1.0));\n"
    "}\n";

inline const char* kTreeNeedleVS = "#version 300 es\n"
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 1) in vec3 aNrm;\n"
    "layout(location = 2) in vec2 aMeta;\n"
    "layout(location = 3) in vec4 aTan;\n"
    "layout(location = 4) in vec4 iRow0;\n"
    "layout(location = 5) in vec4 iRow1;\n"
    "layout(location = 6) in vec4 iRow2;\n"
    "layout(location = 7) in vec4 iStyle;\n"
    "uniform mat4 uView;\n"
    "uniform mat4 uProj;\n"
    "uniform vec3 uCamPos;\n"
    "uniform float uTime;\n"
    "uniform float uSway;\n"
    "out vec3 vWorld;\n"
    "out vec3 vNormal;\n"
    "out vec2 vMeta;\n"
    "out vec4 vStyle;\n"
    "out float vFogDepth;\n"
    "invariant gl_Position;\n"
    "void main() {\n"
    IT_TREE_NEEDLE_POS_MATH
    "  vWorld = wPos;\n"
    "  vec3 wn = vec3(dot(iRow0.xyz, aNrm), dot(iRow1.xyz, aNrm), dot(iRow2.xyz, aNrm));\n"
    "  vNormal = normalize(wn);\n"
    "  vMeta = aMeta;\n"
    "  vStyle = iStyle;\n"
    "  vec4 mv = uView * vec4(wPos, 1.0);\n"
    "  vFogDepth = -mv.z;\n"
    "  gl_Position = uProj * mv;\n"
    "}\n";

#undef IT_TREE_NEEDLE_POS_MATH

inline const char* kTreeNeedleFS = "#version 300 es\nprecision highp float;\n" IT_GLSL_COMMON IT_GLSL_LIGHT_UBO R"(
uniform vec3 uCamPos;
uniform vec3 uAmbient;
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform int uHdrOut;
in vec3 vWorld;
in vec3 vNormal;
in vec2 vMeta;
in vec4 vStyle;
in float vFogDepth;
out vec4 fragColor;

void main() {
  vec3 n = normalize(vNormal);
  if (!gl_FrontFacing) n = -n;
  vec3 v = normalize(uCamPos - vWorld);

  float tip = clamp(vMeta.x, 0.0, 1.0);
  bool isBark = vMeta.y < -0.5;
  float nHash = clamp(vMeta.y, 0.0, 1.0);
  float branchFrac = clamp(vStyle.x, 0.0, 1.0);
  float flock = clamp(vStyle.y, 0.0, 1.0);
  float shootHash = vStyle.z;

  // Botanical pine needle palette (linear): deep inner spruce -> rich mid fir -> vibrant fresh-growth tip.
  vec3 pineInner = vec3(0.0045, 0.024, 0.0085);
  vec3 pineMid   = vec3(0.014,  0.068, 0.021);
  vec3 pineTip   = vec3(0.036,  0.125, 0.034);
  vec3 barkCol   = vec3(0.055,  0.024, 0.010);

  vec3 albedo;
  float frost = 0.0;
  float specScale = 0.28;
  float sssWeight = 0.28;
  if (isBark) {
    albedo = barkCol * (0.80 + 0.35 * shootHash);
    specScale = 0.04;
    sssWeight = 0.0;
  } else {
    float growth = clamp(branchFrac * 0.62 + tip * 0.45 + (nHash - 0.5) * 0.22, 0.0, 1.0);
    albedo = mix(pineInner, mix(pineMid, pineTip, smoothstep(0.35, 1.0, growth)), smoothstep(0.0, 0.65, growth));
    // Subtle living hue variation between blue-spruce and warm-fir needles
    albedo *= mix(vec3(0.88, 1.02, 1.12), vec3(1.10, 1.02, 0.86), fract(nHash * 3.7 + shootHash));
    // Upward-facing frosted snow dust settling naturally on outer needle tips
    float upMask = smoothstep(0.12, 0.72, n.y);
    float tipMask = smoothstep(0.22, 0.92, tip);
    float outerMask = smoothstep(0.18, 0.82, branchFrac);
    frost = clamp(flock * upMask * tipMask * outerMask * (0.65 + 0.55 * nHash), 0.0, 0.92);
    vec3 snowLin = vec3(0.76, 0.84, 0.94);
    albedo = mix(albedo, snowLin, frost);
    specScale = mix(0.32, 0.48, frost);
    sssWeight = (1.0 - frost * 0.7) * (0.14 + 0.34 * tip);
  }

  // Deep-interior to outer-tip ambient occlusion gives the boughs rich 3D volume.
  float ao = mix(0.26, 1.0, clamp(branchFrac * 0.62 + tip * 0.38, 0.0, 1.0));
  vec3 envUp = vec3(0.11, 0.16, 0.25) + uAmbient * 0.55;
  vec3 envDown = vec3(0.18, 0.12, 0.06) + uAmbient * 0.25;
  vec3 hemi = mix(envDown, envUp, 0.5 + 0.5 * n.y);
  vec3 albedoPi = albedo * (1.0 / PI);
  vec3 col = albedoPi * (uAmbient * 1.15 + hemi) * ao;

  // Evaluate dynamic tree cluster lights: wrapped diffuse + waxy needle cuticle glint + backlit SSS glow.
  int count = min(uLCounts.x, 16);
  vec3 specCol = mix(vec3(0.85, 0.96, 0.88), vec3(1.0), frost) * (specScale * (0.35 / PI));
  float wrapGain = 0.55 + 0.45 * ao;
  for (int i = 0; i < 16; ++i) {
    if (i >= count) break;
    vec4 pr = uLPosRange[i];
    vec3 L = pr.xyz - vWorld;
    float d2 = dot(L, L);
    float rMax = pr.w;
    if (rMax > 0.0 && d2 >= rMax * rMax) continue;
    float invD = inversesqrt(max(d2, 1e-8));
    vec3 ldir = L * invD;
    float f = 1.0 / max(d2, 0.01);
    if (rMax > 0.0) {
      float r2 = d2 / (rMax * rMax);
      float w = clamp(1.0 - r2 * r2, 0.0, 1.0);
      f *= w * w;
    }
    vec3 rad = uLColorPow[i].rgb * f;
    float rawNdl = dot(n, ldir);
    float ndl = max(rawNdl, 0.0);
    float wrap = max((rawNdl + 0.42) * 0.704, 0.0);
    col += rad * albedoPi * (wrap * wrapGain);
    if (ndl > 0.0 && specScale > 0.01) {
      vec3 h = normalize(ldir + v);
      float ndh = dot(n, h);
      if (ndh > 0.35) {
        float s2 = ndh * ndh;
        float s4 = s2 * s2;
        float s8 = s4 * s4;
        float s16 = s8 * s8;
        col += rad * specCol * (s16 * s8 * s4 * ndl);
      }
    }
    if (sssWeight > 0.01) {
      float back = max(dot(-ldir, v), 0.0);
      float sss = (back * back * back * 0.65 + max(-rawNdl, 0.0) * 0.35) * sssWeight;
      col += rad * albedoPi * sss;
    }
  }

  if (uHdrOut == 1) {
    fragColor = vec4(applyFogColor(col, uFogColor, uFogDensity, vFogDepth), 1.0);
  } else {
    fragColor = vec4(applyFogColor(linearToSrgb(col), linearToSrgb(uFogColor), uFogDensity, vFogDepth), 1.0);
  }
}
)";

// ----------------------------------------------------------------------------- Christmas physical 3D light bulbs
// Hardware-instanced 3D sockets, tapered glass mini-bulbs, vintage floral reflector cups,
// cluster micro-LEDs, and cascade/fairy drops seated on physical tree wires (desktop).
inline const char* kTreeBulbVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
layout(location = 2) in vec2 aMeta;       // x: partId (0 socket, 1 glass bulb, 2 floral cup), y: facet/petal ridge
layout(location = 3) in vec4 aLocal;      // xyz: local pos, w: filament core height
layout(location = 4) in vec4 iRow0;
layout(location = 5) in vec4 iRow1;
layout(location = 6) in vec4 iRow2;
layout(location = 7) in vec4 iColorPhase; // rgb: sRGB tint, w: twinkle phase
layout(location = 8) in vec4 iAnim;       // x: freq, y: cascadeOrder, z: style (0..3), w: glowGain
uniform mat4 uView;
uniform mat4 uProj;
out vec3 vWorld;
out vec3 vNormal;
out vec2 vMeta;
out vec4 vLocal;
out vec4 vColorPhase;
out vec4 vAnim;
out float vFogDepth;
void main() {
  vec4 lp = vec4(aPos, 1.0);
  vec3 wPos = vec3(dot(iRow0, lp), dot(iRow1, lp), dot(iRow2, lp));
  vWorld = wPos;
  vec3 wn = vec3(dot(iRow0.xyz, aNrm), dot(iRow1.xyz, aNrm), dot(iRow2.xyz, aNrm));
  vNormal = normalize(wn);
  vMeta = aMeta;
  vLocal = aLocal;
  vColorPhase = iColorPhase;
  vAnim = iAnim;
  vec4 mv = uView * vec4(wPos, 1.0);
  vFogDepth = -mv.z;
  gl_Position = uProj * mv;
}
)";

inline const char* kTreeBulbFS = "#version 300 es\nprecision highp float;\n" IT_GLSL_COMMON IT_GLSL_LIGHT_UBO R"(
uniform vec3 uCamPos;
uniform vec3 uAmbient;
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform float uTime;
uniform float uAudioBoost;
uniform int uBlinkPattern;
uniform int uHdrOut;
in vec3 vWorld;
in vec3 vNormal;
in vec2 vMeta;
in vec4 vLocal;
in vec4 vColorPhase;
in vec4 vAnim;
in float vFogDepth;
out vec4 fragColor;

// Authentic incandescent thermal snap ON + warm amber exponential cool-down OFF.
vec2 incandescentPulse(float cyc, float duty) {
  if (cyc < duty) {
    float rise = smoothstep(0.0, 0.055, cyc);
    return vec2(rise, (1.0 - rise) * 0.55);
  }
  float decay = exp(-(cyc - duty) * 14.0);
  return vec2(decay, clamp(decay * 1.45, 0.0, 1.0));
}

void main() {
  vec3 n = normalize(vNormal);
  if (!gl_FrontFacing) n = -n;
  vec3 v = normalize(uCamPos - vWorld);
  float ndv = max(dot(n, v), 1e-4);
  float om = clamp(1.0 - ndv, 0.0, 1.0);
  float fres = om * om * om;

  vec3 bulbLin = srgbToLin(vColorPhase.rgb);
  float phase = vColorPhase.w;
  float freq = vAnim.x;
  float strandU = vAnim.y;
  int flags = int(vAnim.z + 0.5);
  int ch = flags & 3;
  int sec = (flags >> 2) & 3;
  bool isSeriesRedTip = ((flags & 16) != 0);
  bool isParallelRedTip = ((flags & 32) != 0);
  float gain = vAnim.w;

  // Resolve active pattern (0 = Combination auto-cycles through all 11 modern & retro modes every 10 s).
  int pat = uBlinkPattern;
  if (pat == 0) {
    int idx = int(mod(floor(max(uTime, 0.0) * 0.1), 11.0));
    if (idx == 0) pat = 1;
    else if (idx == 1) pat = 3;
    else if (idx == 2) pat = 2;
    else if (idx == 3) pat = 4;
    else if (idx == 4) pat = 6;
    else if (idx == 5) pat = 8;
    else if (idx == 6) pat = 11;
    else if (idx == 7) pat = 5;
    else if (idx == 8) pat = 9;
    else if (idx == 9) pat = 10;
    else pat = 7;
  }

  float tw = 1.0;
  float warmth = 0.0;
  if (pat == 1) {  // In Waves
    float w = 0.5 + 0.5 * sin(uTime * 2.6 - float(ch) * 1.5707963 - strandU * 6.2831853);
    tw = 0.08 + 0.92 * (w * w);
  } else if (pat == 2) {  // Sequential
    float cyc = fract(uTime * 0.28) * 8.0;
    float fch = float(ch);
    float s = cyc < 4.0 ? smoothstep(fch - 0.14, fch + 0.14, cyc)
                        : (1.0 - smoothstep(fch + 3.86, fch + 4.14, cyc));
    tw = 0.05 + 0.95 * s;
  } else if (pat == 3) {  // Slo-Glo
    float w = 0.5 + 0.5 * sin(uTime * 1.5 + (((ch & 1) != 0) ? PI : 0.0));
    tw = 0.06 + 0.94 * (w * w);
  } else if (pat == 4) {  // Chasing / Flash
    float macro = fract(uTime * 0.22);
    if (macro < 0.68) {
      float st = uTime * 5.8;
      int cur = int(mod(floor(st), 4.0));
      int prev = (cur + 3) & 3;
      float f = fract(st);
      if (ch == cur) tw = 1.0;
      else if (ch == prev) tw = max(0.06, exp(-f * 5.0));
      else tw = 0.06;
    } else {
      int tog = int(mod(floor(uTime * 7.5), 2.0));
      tw = ((ch & 1) == tog) ? 1.0 : 0.08;
    }
  } else if (pat == 5) {  // Slow Fade
    float w = 0.5 + 0.5 * sin(uTime * 1.15);
    tw = 0.04 + 0.96 * (w * w);
  } else if (pat == 6) {  // Twinkle / Flash
    float chB = 0.5 + 0.5 * sin(uTime * 4.8 + float(ch) * 1.5707963);
    float sp = 0.5 + 0.5 * sin(uTime * (freq * 1.85) + phase);
    float sp2 = sp * sp;
    tw = 0.12 + 0.88 * max((chB * chB * chB) * 0.72, sp2 * sp2);
  } else if (pat == 7) {  // Steady On
    tw = 0.96 + 0.04 * sin(uTime * 1.2 + phase);
  } else if (pat == 8) {  // Retro: Red-Tip Bimetallic Flasher (4 series-wired sections)
    float per = sec == 0 ? 1.93 : sec == 1 ? 2.37 : sec == 2 ? 2.79 : 3.17;
    float dut = sec == 0 ? 0.58 : sec == 1 ? 0.54 : sec == 2 ? 0.62 : 0.56;
    float off = sec == 0 ? 0.11 : sec == 1 ? 0.43 : sec == 2 ? 0.71 : 0.27;
    vec2 pw = incandescentPulse(fract(uTime / per + off), dut);
    tw = pw.x;
    warmth = pw.y;
  } else if (pat == 9) {  // Retro: Red-Tip Bimetallic Flasher (parallel organic random twinkle)
    if (!isParallelRedTip) {
      tw = 0.95 + 0.05 * sin(uTime * 1.3 + phase);
    } else {
      float per = 1.25 + 0.42 * clamp(freq - 1.0, 0.0, 4.0);
      float dut = 0.46 + 0.14 * sin(phase * 3.1);
      vec2 pw = incandescentPulse(fract(uTime / per + phase * 0.15915494), dut);
      tw = pw.x;
      warmth = pw.y;
    }
  } else if (pat == 10) {  // Retro: Plug-In Thermal Flasher (whole tree pulse)
    vec2 pw = incandescentPulse(fract(uTime / 1.65), 0.56);
    tw = pw.x;
    warmth = pw.y;
  } else {  // 11: Retro Marquee Chaser (3-circuit rotary switch + filament persistence)
    int circ = ch - (ch / 3) * 3;
    float st = uTime * 3.8;
    int act = int(mod(floor(st), 3.0));
    int prev = act == 0 ? 2 : (act - 1);
    float f = fract(st);
    if (circ == act) {
      float rise = smoothstep(0.0, 0.14, f);
      warmth = (1.0 - rise) * 0.45;
      tw = 0.10 + 0.90 * rise;
    } else if (circ == prev) {
      float tail = exp(-f * 4.5);
      warmth = clamp(tail * 1.2, 0.0, 1.0);
      tw = 0.04 + 0.85 * tail;
    } else {
      tw = 0.03;
    }
  }

  float glow = tw * uAudioBoost * gain;
  // Warm amber filament color-temperature shift as retro incandescent bulbs cool down.
  vec3 litTint = mix(bulbLin, vec3(1.0, 0.28, 0.03), warmth * 0.68);
  bool paintRedTip = (pat == 8 && isSeriesRedTip) || (pat == 9 && isParallelRedTip);

  vec3 col = vec3(0.0);
  if (vMeta.x < 0.5) {
    // Molded dark forest-green PVC socket / heat-shrink collar with realistic self-spill glow on top shoulder.
    vec3 pvc = vec3(0.008, 0.022, 0.011);
    vec3 envUp = vec3(0.10, 0.14, 0.22) + uAmbient * 0.5;
    vec3 envDown = vec3(0.14, 0.10, 0.06) + uAmbient * 0.25;
    vec3 hemi = mix(envDown, envUp, 0.5 + 0.5 * n.y);
    col = pvc * (uAmbient + hemi) * (1.0 / PI);
    col += vec3(0.18, 0.22, 0.20) * (fres * 0.45);
    float shoulder = smoothstep(-0.36, 0.04, vLocal.y);
    float upCatch = 0.35 + 0.65 * max(dot(n, normalize(vec3(vLocal.x, 0.85, vLocal.z))), 0.0);
    col += litTint * (shoulder * upCatch * 0.62 * glow);
  } else if (vMeta.x < 1.5) {
    // Tapered colored glass bulb envelope with bright white-hot inner filament core & pinched-pip highlight.
    float redCap = paintRedTip ? smoothstep(0.54, 0.70, vLocal.y) : 0.0;
    vec3 glassTint = mix(bulbLin, vec3(0.78, 0.014, 0.010), redCap);
    vec3 emitTint = mix(litTint, vec3(0.95, 0.035, 0.018), redCap * 0.88);
    float coreY = vLocal.w > 0.01 ? vLocal.w : 0.30;
    float dy = (vLocal.y - coreY) * 3.6;
    float coreBand = exp(-dy * dy);
    float coreView = pow(ndv, 1.65) * coreBand;
    float pipGlint = smoothstep(0.84, 1.04, vLocal.y) * (0.45 + 0.75 * fres);
    vec3 glassBase = glassTint * (0.14 + 0.30 * fres + 0.22 * redCap) + vec3(0.32, 0.36, 0.42) * (fres * fres);
    float bodyGain = uHdrOut == 1 ? 1.15 : 0.90;
    vec3 glassBody = emitTint * (0.72 + 0.95 * (1.0 - ndv * 0.45) + 0.85 * fres) * bodyGain * glow;
    float coreGain = uHdrOut == 1 ? 5.8 : 1.75;
    vec3 hotCore = mix(emitTint, vec3(1.0, 0.98, 0.92), 0.72 * (1.0 - warmth * 0.55)) * coreView * coreGain * glow;
    vec3 tipSpark = mix(emitTint, vec3(1.0), 0.42) * pipGlint * (uHdrOut == 1 ? 1.25 : 0.60) * glow;
    col = glassBase + glassBody + hotCore + tipSpark;
  } else {
    // Vintage faceted scalloped floral-crown reflector cup catching refractive jewel light & beaded sparkles.
    float ridge = clamp(vMeta.y, 0.0, 1.0);
    float rDist = length(vLocal.xz);
    float innerHeat = exp(-rDist * 3.4) * smoothstep(-0.05, 0.22, vLocal.y);
    float beadRim = smoothstep(0.32, 0.62, rDist) * (0.45 + 0.85 * smoothstep(0.45, 0.95, ridge));
    float facetSpec = smoothstep(0.55, 0.98, ridge) * (0.30 + 0.95 * fres);
    float cupGain = uHdrOut == 1 ? 0.92 : 0.78;
    vec3 jewelBody = litTint * (0.28 + 1.05 * innerHeat + 0.90 * beadRim + 0.55 * fres) * cupGain * glow;
    vec3 crystalSpark = mix(litTint, vec3(1.0, 0.99, 0.96), 0.58 * (1.0 - warmth * 0.5)) *
                        (facetSpec * 1.15 + innerHeat * 0.85) * (uHdrOut == 1 ? 1.25 : 0.65) * glow;
    col = bulbLin * 0.08 + jewelBody + crystalSpark;
  }

  if (uHdrOut == 1) {
    fragColor = vec4(applyFogColor(col, uFogColor, uFogDensity, vFogDepth), 1.0);
  } else {
    fragColor = vec4(applyFogColor(linearToSrgb(col), linearToSrgb(uFogColor), uFogDensity, vFogDepth), 1.0);
  }
}
)";

// ----------------------------------------------------------------------------- particle
// Instanced billboards (fx/Particles.cpp). Sparks and tracers stretch along their screen velocity.
inline const char* kParticleVS = R"(#version 300 es
layout(location = 0) in vec2 aCorner;      // -0.5 .. 0.5
layout(location = 1) in vec4 iPosSize;
layout(location = 2) in vec4 iColor;
layout(location = 3) in vec4 iVelStretch;
layout(location = 4) in vec4 iExtra;       // x: sprite index, y: 1 = segment, z: HDR emissive boost
uniform mat4 uView;
uniform mat4 uProj;
uniform vec2 uBend;
uniform float uSprites;
out vec2 vUv;
out vec4 vColor;
out float vFogDepth;
out vec2 vSeg;   // x: 1 for a segment, y: -1..1 across it
out float vBoost;
vec3 applyBend(vec3 w) {
  if (abs(uBend.x) + abs(uBend.y) > 1e-6) {
    float dz = max(0.0, -w.z);
    w.xy += uBend * (dz * dz * 0.00018);
  }
  return w;
}
void main() {
  float size = iPosSize.w;
  vSeg = vec2(0.0);
  vBoost = iExtra.z > 0.0 ? iExtra.z : (iExtra.y > 0.5 ? 4.5 : 2.4);
  if (iExtra.y > 0.5) {
    vec4 a = uView * vec4(applyBend(iPosSize.xyz), 1.0);
    vec4 b = uView * vec4(applyBend(iPosSize.xyz + iVelStretch.xyz), 1.0);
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
  vec4 c = uView * vec4(applyBend(iPosSize.xyz), 1.0);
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
uniform vec3 uFogColor;
uniform int uHdrOut;
uniform float uNearFade;
in vec2 vUv;
in vec4 vColor;
in float vFogDepth;
in vec2 vSeg;
in float vBoost;
out vec4 fragColor;
void main() {
  float a;
  if (vSeg.x > 0.5) {
    float x = 1.0 - abs(vSeg.y);
    a = x * x * vColor.a;
  } else {
    a = texture(uTex, vUv).a * vColor.a;
  }
  if (uNearFade > 0.0) {
    a *= smoothstep(uNearFade * 0.25, uNearFade, vFogDepth);
  }
  float f = clamp(1.0 - exp(-uFogDensity * uFogDensity * vFogDepth * vFogDepth), 0.0, 1.0);
  vec3 col = uHdrOut == 1 ? srgbToLin(vColor.rgb) : vColor.rgb;
  if (uAdditive == 1) {
    float boost = uHdrOut == 1 ? vBoost : 1.0;
    fragColor = vec4(col * boost * a * (1.0 - f), 0.0);
  } else {
    vec3 fc = uHdrOut == 1 ? uFogColor : linearToSrgb(uFogColor);
    fragColor = vec4(mix(col, fc, f), a);
  }
}
)";

// ----------------------------------------------------------------------------- volumetric light cone
// Analytical ray-cone intersection + optional jittered raymarching with 3D mist noise,
// soft scene-depth intersection fade, and shadow-map crepuscular god-rays.
inline const char* kVolumetricVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProj;
out vec3 vWorld;
void main() {
  vec4 w = uModel * vec4(aPos, 1.0);
  vWorld = w.xyz;
  gl_Position = uProj * (uView * w);
}
)";

inline const char* kVolumetricFS = "#version 300 es\nprecision highp float;\nprecision highp sampler2DArrayShadow;\n" IT_GLSL_COMMON R"(
uniform mat4 uInvModel;
uniform vec3 uCamPos;
uniform vec3 uCamFwd;
uniform vec3 uConeDir;
uniform float uConeLen;
uniform float uNearZ;
uniform float uFarZ;
uniform vec2 uTargetSize;
uniform vec3 uColor;      // linear light color
uniform float uIntensity; // cone brightness/opacity
uniform float uTime;
uniform float uFogDensity;
uniform int uHdrOut;
uniform int uQuality;     // 0 = analytic, 1 = raymarched, 2 = raymarched + shadowed god-rays
uniform int uHasDepth;
uniform sampler2D uSceneDepth;
uniform int uShadowLayer;
uniform mat4 uShadowMat;
uniform highp sampler2DArrayShadow uShadowMaps;
in vec3 vWorld;
out vec4 fragColor;

float linearizeVolDepth(float d) {
  float z = d * 2.0 - 1.0;
  return (2.0 * uNearZ * uFarZ) / max(uFarZ + uNearZ - z * (uFarZ - uNearZ), 1e-4);
}

// Smooth, lightweight 3D volumetric mist density modulation.
float mist3D(vec3 p) {
  float a = sin(p.x * 1.1 + p.z * 0.7) * cos(p.y * 1.3 - p.x * 0.5);
  float b = sin(p.y * 2.1 + p.z * 1.9 + 1.7) * cos(p.z * 1.5 - p.x * 1.8);
  return 0.78 + 0.16 * a + 0.09 * b;
}

void main() {
  vec3 toFrag = vWorld - uCamPos;
  float fragDist = length(toFrag);
  if (fragDist < 1e-4) discard;
  vec3 worldRd = toFrag / fragDist;

  // Transform ray into unit-cone space where x^2 + y^2 <= z^2, z in [0, 1].
  // Because worldRd is unit-length, parameter t remains in world units.
  vec3 o = (uInvModel * vec4(uCamPos, 1.0)).xyz;
  vec3 d = (uInvModel * vec4(worldRd, 0.0)).xyz;

  float tMin = 1e20;
  float tMax = -1.0;

  if (o.z >= 0.0 && o.z <= 1.0 && (o.x * o.x + o.y * o.y) <= o.z * o.z) {
    tMin = 0.0;
    tMax = 0.0;
  }

  float A = d.x * d.x + d.y * d.y - d.z * d.z;
  float B = 2.0 * (o.x * d.x + o.y * d.y - o.z * d.z);
  float C = o.x * o.x + o.y * o.y - o.z * o.z;

  if (abs(A) > 1e-7) {
    float disc = B * B - 4.0 * A * C;
    if (disc >= 0.0) {
      float sq = sqrt(disc);
      float inv2A = 0.5 / A;
      float ta = (-B - sq) * inv2A;
      float tb = (-B + sq) * inv2A;
      if (ta >= 0.0) {
        float za = o.z + d.z * ta;
        if (za >= 0.0 && za <= 1.0) { tMin = min(tMin, ta); tMax = max(tMax, ta); }
      }
      if (tb >= 0.0) {
        float zb = o.z + d.z * tb;
        if (zb >= 0.0 && zb <= 1.0) { tMin = min(tMin, tb); tMax = max(tMax, tb); }
      }
    }
  } else if (abs(B) > 1e-7) {
    float t = -C / B;
    if (t >= 0.0) {
      float z = o.z + d.z * t;
      if (z >= 0.0 && z <= 1.0) { tMin = min(tMin, t); tMax = max(tMax, t); }
    }
  }

  if (abs(d.z) > 1e-7) {
    float tc = (1.0 - o.z) / d.z;
    if (tc >= 0.0) {
      vec2 xy = o.xy + d.xy * tc;
      if (dot(xy, xy) <= 1.0) { tMin = min(tMin, tc); tMax = max(tMax, tc); }
    }
  }

  float tScene = uFarZ;
  if (uHasDepth == 1) {
    vec2 duv = clamp(gl_FragCoord.xy / uTargetSize, vec2(0.0005), vec2(0.9995));
    float db = texture(uSceneDepth, duv).r;
    if (db < 0.99999) {
      float zView = linearizeVolDepth(db);
      tScene = zView / max(dot(worldRd, uCamFwd), 1e-4);
    }
    tMax = min(tMax, tScene);
  }

  if (tMax <= tMin + 1e-3) discard;

  float noise = ign(gl_FragCoord.xy);
  int steps = uQuality >= 2 ? 24 : (uQuality == 1 ? 14 : 3);
  float dt = (tMax - tMin) / float(steps);
  float accum = 0.0;
  vec3 drift = vec3(uTime * 0.16, -uTime * 0.22, uTime * 0.11);

  for (int i = 0; i < 24; ++i) {
    if (i >= steps) break;
    float t = tMin + (float(i) + noise) * dt;
    vec3 lp = o + d * t;
    float z = clamp(lp.z, 0.0, 1.0);
    float r2 = (lp.x * lp.x + lp.y * lp.y) / max(z * z, 1e-4);
#ifdef IT_DESKTOP_GL
    float radial = safePow(clamp(1.0 - r2, 0.0, 1.0), 1.9);
    if (radial <= 1e-4) continue;
    float axial = smoothstep(0.015, 0.10, z) * safePow(1.0 - z, 1.8) / (0.26 + z * z * 2.1);
#else
    float r1 = clamp(1.0 - r2, 0.0, 1.0);
    float radial = r1 * r1;
    if (radial <= 1e-4) continue;
    float omz = 1.0 - z;
    float axial = smoothstep(0.015, 0.10, z) * (omz * omz) / (0.26 + z * z * 2.1);
#endif
    vec3 wp = uCamPos + worldRd * t;
    float mist = uQuality >= 1 ? mist3D(wp * 0.085 + drift) : 1.0;
    float sh = 1.0;
    if (uQuality >= 2 && uShadowLayer >= 0) {
      vec4 sp = uShadowMat * vec4(wp, 1.0);
      if (sp.w > 1e-4) {
        vec3 p = sp.xyz / sp.w;
        if (p.x >= 0.0 && p.x <= 1.0 && p.y >= 0.0 && p.y <= 1.0 && p.z >= 0.0 && p.z <= 1.0) {
          sh = texture(uShadowMaps, vec4(p.xy, float(uShadowLayer), p.z - 0.002));
        }
      }
    }
    float softDepth = uHasDepth == 1 ? clamp((tScene - t) * 0.22, 0.0, 1.0) : 1.0;
    float fogF = exp(-uFogDensity * uFogDensity * t * t);
    accum += radial * axial * mist * sh * softDepth * fogF;
  }

  // Subtle forward-scattering boost when viewing toward the light beam.
  float cosTheta = dot(worldRd, normalize(uConeDir));
  float fwdScatter = max(-cosTheta, 0.0);
  float phase = 0.82 + 0.42 * (fwdScatter * fwdScatter);
  float normPath = dt / max(uConeLen * 0.34, 1.0);
  float a = accum * normPath * phase * uIntensity;
  if (a <= 1e-5) discard;

  vec3 col = uHdrOut == 1 ? uColor * a : linearToSrgb(uColor) * a;
  // Subtle triangular IGN dither eliminates dark-end banding in both HDR and SDR.
  float dither = (noise - ign(gl_FragCoord.xy + vec2(17.0, 31.0))) * (uHdrOut == 1 ? 0.0005 : 0.0025);
  col = max(col + col * dither * 12.0, vec3(0.0));
  fragColor = vec4(col, 0.0);
}
)";

// ----------------------------------------------------------------------------- Dual Kawase bloom
inline const char* kFullscreenVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;   // [0,1]^2 quad
out vec2 vUv;
void main() {
  vUv = aPos.xy;
  gl_Position = vec4(aPos.xy * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Fused bright-pass + Karis-averaged 5-tap Dual Kawase downsample (anti-flicker in HDR).
inline const char* kBloomDownFS = R"(#version 300 es
precision highp float;
uniform sampler2D uSrc;
uniform vec2 uHalfPixel;
uniform float uThreshold;  // > 0 on first pass (bright extract), <= 0 on subsequent pyramid passes
uniform float uKnee;
in vec2 vUv;
out vec4 fragColor;
vec3 prefilter(vec3 c) {
  // Sanitize any non-finite or negative half-float values before pyramid downsampling.
  c = clamp(c, vec3(0.0), vec3(32.0));
  if (any(isnan(c))) c = vec3(0.0);
  if (uThreshold <= 0.0) return c;
  float br = max(c.r, max(c.g, c.b));
  float soft = clamp(br - uThreshold + uKnee, 0.0, 2.0 * uKnee);
  soft = (soft * soft) / max(4.0 * uKnee, 1e-4);
  float contrib = max(soft, br - uThreshold) / max(br, 1e-4);
  return c * max(contrib, 0.0);
}
float karisWeight(vec3 c) { return 1.0 / (1.0 + max(c.r, max(c.g, c.b))); }
void main() {
  vec2 hp = uHalfPixel;
  vec3 c0 = prefilter(texture(uSrc, vUv).rgb);
  vec3 c1 = prefilter(texture(uSrc, vUv + vec2(-hp.x, -hp.y)).rgb);
  vec3 c2 = prefilter(texture(uSrc, vUv + vec2( hp.x, -hp.y)).rgb);
  vec3 c3 = prefilter(texture(uSrc, vUv + vec2(-hp.x,  hp.y)).rgb);
  vec3 c4 = prefilter(texture(uSrc, vUv + vec2( hp.x,  hp.y)).rgb);
  if (uThreshold > 0.0) {
    float w0 = karisWeight(c0) * 4.0;
    float w1 = karisWeight(c1), w2 = karisWeight(c2), w3 = karisWeight(c3), w4 = karisWeight(c4);
    fragColor = vec4((c0 * w0 + c1 * w1 + c2 * w2 + c3 * w3 + c4 * w4) / max(w0 + w1 + w2 + w3 + w4, 1e-4), 1.0);
  } else {
    fragColor = vec4((c0 * 4.0 + c1 + c2 + c3 + c4) * 0.125, 1.0);
  }
}
)";

// 8-tap tent Dual Kawase upsample (added into destination via GL_ONE, GL_ONE blending).
inline const char* kBloomUpFS = R"(#version 300 es
precision highp float;
uniform sampler2D uSrc;
uniform vec2 uHalfPixel;
uniform float uWeight;
in vec2 vUv;
out vec4 fragColor;
void main() {
  vec2 hp = uHalfPixel;
  vec3 s = texture(uSrc, vUv + vec2(-hp.x * 2.0, 0.0)).rgb;
  s += texture(uSrc, vUv + vec2(-hp.x,  hp.y)).rgb * 2.0;
  s += texture(uSrc, vUv + vec2(0.0,    hp.y * 2.0)).rgb;
  s += texture(uSrc, vUv + vec2( hp.x,  hp.y)).rgb * 2.0;
  s += texture(uSrc, vUv + vec2( hp.x * 2.0, 0.0)).rgb;
  s += texture(uSrc, vUv + vec2( hp.x, -hp.y)).rgb * 2.0;
  s += texture(uSrc, vUv + vec2(0.0,   -hp.y * 2.0)).rgb;
  s += texture(uSrc, vUv + vec2(-hp.x, -hp.y)).rgb * 2.0;
  fragColor = vec4(s * (uWeight / 12.0), 1.0);
}
)";

// ----------------------------------------------------------------------------- post-process / tone map
// Unified resolve: optional sharpened SSAA, optional DoF bokeh, HDR bloom composite, exposure,
// AgX / Khronos PBR Neutral / ACES tone mapping, sRGB encode, crossfade/warp, IGN dithering.
inline const char* kPostVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
uniform int uRotation;
uniform vec2 uScale;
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

inline const char* kPostFS = "#version 300 es\nprecision highp float;\n" IT_GLSL_COMMON R"(
uniform sampler2D uScene;
uniform sampler2D uBloom;
uniform sampler2D uDepth;
uniform sampler2D uPrev;
uniform vec2 uSceneTexel;
uniform int uHdrIn;         // 1 = scene is linear HDR, 0 = already sRGB
uniform int uHasBloom;
uniform float uBloomStrength;
uniform int uToneMap;       // 0 = none, 1 = AgX, 2 = PBR Neutral, 3 = ACES
uniform float uExposure;
uniform int uSupersampled;  // 1 = sharpened 4-tap resolve for renderScale > 1
uniform float uDofStrength; // > 0 = depth-of-field bokeh (uses uDepth)
uniform float uDofFocus;    // focal depth in view units
uniform float uNearZ;
uniform float uFarZ;
uniform float uCrossfade;   // 0..1: blend from uPrev into current frame
uniform float uWarp;        // 0..1: radial zoom/bloom warp during transitions
in vec2 vUv;
out vec4 fragColor;

vec3 agxDefaultContrastApprox(vec3 x) {
  vec3 x2 = x * x;
  vec3 x4 = x2 * x2;
  return + 15.5     * x4 * x2
         - 40.14    * x4 * x
         + 31.96    * x4
         - 6.868    * x2 * x
         + 0.4298   * x2
         + 0.1191   * x
         - 0.00232;
}

vec3 toneMapAgX(vec3 val) {
  const mat3 agxMat = mat3(
    0.842479062253094,  0.0423282422610123, 0.0423756549057051,
    0.0784335999999992, 0.878468636469772,  0.0784336,
    0.0792237451477643, 0.0791661274605434, 0.879142973793104);
  const mat3 agxMatInv = mat3(
    1.19687900512017,   -0.0528968517574562, -0.0529716355144438,
    -0.0980208811401368, 1.15190312990417,   -0.0980434501171241,
    -0.0990297440797205,-0.0989611768448433,  1.15107367264116);
  val = agxMat * max(val, vec3(0.0));
  val = clamp(log2(max(val, vec3(1e-6))), -12.47393, 4.026069);
  val = (val + 12.47393) / (4.026069 + 12.47393);
  val = agxDefaultContrastApprox(val);
  val = agxMatInv * val;
  return clamp(val, 0.0, 1.0);
}

vec3 toneMapPbrNeutral(vec3 color) {
  const float startCompression = 0.8 - 0.04;
  const float desaturation = 0.15;
  float x = min(color.r, min(color.g, color.b));
  float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
  color -= offset;
  float peak = max(color.r, max(color.g, color.b));
  if (peak < startCompression) return max(color, vec3(0.0));
  const float d = 1.0 - startCompression;
  float newPeak = 1.0 - d * d / (peak + d - startCompression);
  color *= newPeak / peak;
  float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
  return mix(color, vec3(newPeak), g);
}

vec3 toneMapAces(vec3 x) {
  const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
  return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

float linearizeDepth(float d) {
  float z = d * 2.0 - 1.0;
  return (2.0 * uNearZ * uFarZ) / max(uFarZ + uNearZ - z * (uFarZ - uNearZ), 1e-4);
}

vec3 sampleScene(vec2 uv) {
  vec3 c = texture(uScene, uv).rgb;
  if (uSupersampled == 1) {
    // 4-tap unsharp-assisted resolve preserves crisp edges when downsampling 2x supersampled frames.
    vec2 t = uSceneTexel * 0.75;
    vec3 n = (texture(uScene, uv + vec2(-t.x, -t.y)).rgb + texture(uScene, uv + vec2( t.x, -t.y)).rgb +
              texture(uScene, uv + vec2(-t.x,  t.y)).rgb + texture(uScene, uv + vec2( t.x,  t.y)).rgb) * 0.25;
    c = max(c + (c - n) * 0.22, vec3(0.0));
  }
  return c;
}

void main() {
  vec2 uv = vUv;
  if (uWarp > 0.001) {
    vec2 d = uv - 0.5;
    uv = 0.5 + d * (1.0 - uWarp * 0.35);
  }
  vec3 col = sampleScene(uv);
  if (uDofStrength > 0.001) {
    float z = linearizeDepth(texture(uDepth, uv).r);
    float coc = clamp(abs(z - uDofFocus) / max(uDofFocus * 1.4, 1.0), 0.0, 1.0) * uDofStrength * 5.0;
    if (coc > 0.35) {
      vec3 acc = col;
      float wsum = 1.0;
      float ang = ign(gl_FragCoord.xy) * 6.2831853;
      for (int k = 0; k < 8; ++k) {
        float a = ang + float(k) * 0.78539816;
        vec2 off = vec2(cos(a), sin(a)) * uSceneTexel * coc * 2.2;
        acc += texture(uScene, clamp(uv + off, vec2(0.001), vec2(0.999))).rgb;
        wsum += 1.0;
      }
      col = acc / wsum;
    }
  }
  if (uHasBloom == 1) {
    col += texture(uBloom, uv).rgb * (uBloomStrength + uWarp * 0.8);
  }
  if (uHdrIn == 1) {
    col = max(col, vec3(0.0)) * uExposure * (1.0 + uWarp * 0.7);
    if (uToneMap == 1) col = toneMapAgX(col);  // AgX contrast curve already outputs sRGB-encoded display values
    else if (uToneMap == 2) col = linearToSrgb(toneMapPbrNeutral(col));
    else if (uToneMap == 3) col = linearToSrgb(toneMapAces(col));
    else col = linearToSrgb(col);
  }
  if (uCrossfade > 0.001) {
    vec3 prev = texture(uPrev, vUv).rgb;
    col = mix(col, prev, uCrossfade);
  }
  // Triangular IGN dither (+/- 0.5 LSB) eliminates 8-bit dark fog banding.
  float d1 = ign(gl_FragCoord.xy);
  float d2 = ign(gl_FragCoord.xy + vec2(17.0, 31.0));
  col += (d1 - d2) * (1.0 / 255.0);
  fragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
)";

// ----------------------------------------------------------------------------- maze
// Walls / floor / ceiling / frames / paintings: Cook-Torrance GGX PBR + normal/roughness/AO maps,
// optional desktop Parallax Occlusion Mapping, rotated Poisson PCF soft shadows, HDR output.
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

inline const char* kMazeFS = "#version 300 es\nprecision highp float;\nprecision highp sampler2DArrayShadow;\n" IT_GLSL_COMMON IT_GLSL_PCF R"(
uniform sampler2D uAlbedo;
uniform sampler2D uNormalMap;
uniform sampler2D uRoughMap;
uniform sampler2D uAoMap;
uniform sampler2DArrayShadow uShadowMaps;
uniform int uUseNormal;
uniform int uUseRough;
uniform int uUseAo;
uniform int uSoftShadows;
uniform int uHdrOut;
uniform vec3 uTint;            // linear
uniform vec3 uFogColor;        // linear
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
uniform float uSpecular;       // > 0 enables specular; roughness derived when uUseRough == 0
uniform float uMetallic;       // 0 = dielectric, > 0 for brass/dark-wood frames
uniform float uFogDensity;
in vec3 vWorld;
in vec3 vN;
in vec4 vT;
in vec2 vUv;
in float vFogDepth;
out vec4 fragColor;

float shadowFactor(int spot, vec3 geomN) {
  vec4 s = uShadowMats[spot] * vec4(vWorld + geomN * 0.12, 1.0);
  vec3 p = s.xyz / s.w;
  return sampleShadowPcf(uShadowMaps, p, float(uSpotShadow[spot]), uSoftShadows);
}

// Cook-Torrance GGX specular BRDF (Schlick Fresnel + Smith height-correlated visibility).
vec3 evalGgx(vec3 n, vec3 v, vec3 L, vec3 albedo, float rough, vec3 F0, float ndv) {
  float ndl = max(dot(n, L), 0.0);
  if (ndl <= 0.0) return vec3(0.0);
  vec3 h = normalize(L + v);
  float ndh = max(dot(n, h), 0.0);
  float vdh = max(dot(v, h), 0.0);
  float a = rough * rough;
  float a2 = a * a;
  float denom = ndh * ndh * (a2 - 1.0) + 1.0;
  float D = a2 / max(PI * denom * denom, 1e-6);
  float k = (rough + 1.0);
  k = (k * k) * 0.125;
  float gv = ndv / (ndv * (1.0 - k) + k);
  float gl = ndl / (ndl * (1.0 - k) + k);
  vec3 F = F0 + (1.0 - F0) * safePow(clamp(1.0 - vdh, 0.0, 1.0), 5.0);
  vec3 spec = (D * gv * gl * F) / max(4.0 * ndv * ndl, 1e-4);
  vec3 kd = (vec3(1.0) - F) * (1.0 - uMetallic);
  return (kd * albedo / PI + spec) * ndl;
}

void main() {
  vec4 albedo = texture(uAlbedo, vUv);
  albedo.rgb *= uTint;
  float ao = uUseAo == 1 ? texture(uAoMap, vUv).r : 1.0;
  vec3 geomN = normalize(vN);
  vec3 n = geomN;
  if (uUseNormal == 1) {
    vec3 t = normalize(vT.xyz - n * dot(n, vT.xyz));
    vec3 b = cross(n, t) * vT.w;
    vec3 m = texture(uNormalMap, vUv).xyz * 2.0 - 1.0;
    n = normalize(mat3(t, b, n) * m);
  }
  float rough = uUseRough == 1 ? clamp(texture(uRoughMap, vUv).g, 0.08, 0.98)
                               : (uSpecular > 0.0 ? clamp(0.85 - uSpecular * 1.4, 0.18, 0.92) : 0.95);
  vec3 F0 = mix(vec3(0.04), albedo.rgb, uMetallic);
  vec3 v = normalize(uCamPos - vWorld);
  float ndv = max(dot(n, v), 1e-4);
  vec3 col = albedo.rgb * uAmbient * ao / PI;
  for (int i = 0; i < 6; ++i) {
    if (i >= uNumSpots) break;
    vec3 Lv = uSpotPos[i] - vWorld;
    float d = length(Lv);
    if (d >= uSpotRange[i]) continue;
    vec3 L = Lv / max(d, 1e-4);
    float cone = smoothstep(uSpotCos[i], uSpotPenCos[i], dot(-L, uSpotDir[i]));
    if (cone <= 0.0) continue;
    float sh = uSpotShadow[i] >= 0 ? shadowFactor(i, geomN) : 1.0;
    vec3 rad = uSpotColor[i] * distanceFalloff(d, uSpotRange[i]) * cone * sh;
#ifdef IT_DESKTOP_GL
    if (uUseRough == 1 || uSpecular > 0.0) col += rad * evalGgx(n, v, L, albedo.rgb, rough, F0, ndv);
    else col += rad * (albedo.rgb / PI) * max(dot(n, L), 0.0);
#else
    float ndl = max(dot(n, L), 0.0);
    col += rad * (albedo.rgb / PI) * ndl;
    if (uSpecular > 0.0 && ndl > 0.0) {
      vec3 h = normalize(L + v);
      col += rad * ndl * safePow(max(dot(n, h), 0.0), 32.0) * (uSpecular / PI);
    }
#endif
  }
  if (uHasPoint == 1) {
    vec3 Lv = uPointPos - vWorld;
    float d = length(Lv);
    if (d < uPointRange) {
      vec3 L = Lv / max(d, 1e-4);
      vec3 rad = uPointColor * distanceFalloff(d, uPointRange);
#ifdef IT_DESKTOP_GL
      if (uUseRough == 1 || uSpecular > 0.0) col += rad * evalGgx(n, v, L, albedo.rgb, rough, F0, ndv);
      else col += rad * (albedo.rgb / PI) * max(dot(n, L), 0.0);
#else
      col += rad * (albedo.rgb / PI) * max(dot(n, L), 0.0);
#endif
    }
  }
  if (uHdrOut == 1) {
    fragColor = vec4(applyFogColor(col, uFogColor, uFogDensity, vFogDepth), albedo.a * uOpacity);
  } else {
    fragColor = vec4(applyFogColor(linearToSrgb(col), linearToSrgb(uFogColor), uFogDensity, vFogDepth),
                     albedo.a * uOpacity);
  }
}
)";

// ----------------------------------------------------------------------------- unlit
// Light orbs, spotlight housings, exit crystal, minimap, fades. uColor is sRGB.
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
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform float uEmissiveBoost;
uniform int uHdrOut;
in vec2 vUv;
in float vFogDepth;
out vec4 fragColor;
void main() {
  if (uHdrOut == 1) {
    vec3 lin = srgbToLin(uColor.rgb) * uEmissiveBoost;
    fragColor = vec4(applyFogColor(lin, uFogColor, uFogDensity, vFogDepth), uColor.a);
  } else {
    fragColor = vec4(applyFogColor(uColor.rgb, linearToSrgb(uFogColor), uFogDensity, vFogDepth), uColor.a);
  }
}
)";

// ----------------------------------------------------------------------------- rotated present
inline const char* kPresentVS = R"(#version 300 es
layout(location = 0) in vec3 aPos;
uniform int uRotation;
uniform vec2 uScale;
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
#undef IT_GLSL_LIGHT_UBO
#undef IT_GLSL_PCF

}  // namespace it::shaders
