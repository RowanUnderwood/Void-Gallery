#include "modes/ChristmasTreeGen.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include <glm/gtc/matrix_transform.hpp>

#include "render/MathUtil.h"

namespace it {

namespace {

using glm::mat3;
using glm::mat4;
using glm::vec2;
using glm::vec3;
using glm::vec4;

float rf(std::mt19937& rng, float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(rng);
}
int ri(std::mt19937& rng, int lo, int hi) {
    return std::uniform_int_distribution<int>(lo, hi)(rng);
}

mat4 T(float x, float y, float z) { return glm::translate(mat4(1.0f), {x, y, z}); }
mat4 T(const vec3& p) { return glm::translate(mat4(1.0f), p); }
mat4 S(float x, float y, float z) { return glm::scale(mat4(1.0f), {x, y, z}); }
mat4 S(float u) { return S(u, u, u); }
mat4 RX(float a) { return glm::rotate(mat4(1.0f), a, {1, 0, 0}); }
mat4 RY(float a) { return glm::rotate(mat4(1.0f), a, {0, 1, 0}); }
mat4 RZ(float a) { return glm::rotate(mat4(1.0f), a, {0, 0, 1}); }

struct MatProps {
    vec3 srgb{1.0f};
    float rough = 0.5f;
    float metal = 0.0f;
    float code = 0.0f;  // 0 standard, (0..0.46] glitter, [0.50..0.92] glass, >= 1.0 emissive
};

// Appends geometry `src` transformed by `xf` into `dst`, stamping per-vertex material attributes.
void stamp(prim::Geometry& dst, const prim::Geometry& src, const mat4& xf, const MatProps& m) {
    const uint32_t base = static_cast<uint32_t>(dst.verts.size());
    const mat3 nmat = glm::transpose(glm::inverse(mat3(xf)));
    const vec2 uv(m.rough, m.metal);
    const vec4 col(m.srgb, m.code);
    dst.verts.reserve(dst.verts.size() + src.verts.size());
    for (const auto& v : src.verts) {
        gl::Vertex o;
        o.pos = vec3(xf * vec4(v.pos, 1.0f));
        const vec3 nn = nmat * v.nrm;
        const float nl = glm::length(nn);
        o.nrm = nl > 1e-6f ? nn / nl : vec3(0, 1, 0);
        o.uv = uv;
        o.tan = col;
        dst.verts.push_back(o);
    }
    dst.idx.reserve(dst.idx.size() + src.idx.size());
    for (uint32_t i : src.idx) dst.idx.push_back(base + i);
}

// Tapered frustum / cone along +Y centered at Y=0.
prim::Geometry makeFrustum(float rBot, float rTop, float h, int segs, bool capBot = true, bool capTop = true) {
    prim::Geometry g;
    const float hy = h * 0.5f;
    const float slope = (rBot - rTop) / std::max(h, 1e-4f);
    for (int row = 0; row <= 1; ++row) {
        const float y = row ? hy : -hy;
        const float r = row ? rTop : rBot;
        for (int i = 0; i <= segs; ++i) {
            const float th = 2.0f * kPi * i / segs;
            const float s = std::sin(th), c = std::cos(th);
            const vec3 n = glm::normalize(vec3(s, slope, c));
            g.verts.push_back({{r * s, y, r * c}, n, {0, 0}, {1, 0, 0, 1}});
        }
    }
    const uint32_t stride = static_cast<uint32_t>(segs + 1);
    for (uint32_t i = 0; i < static_cast<uint32_t>(segs); ++i) {
        const uint32_t a = i, b = i + 1, c = stride + i, d = stride + i + 1;
        g.idx.insert(g.idx.end(), {a, b, d, a, d, c});
    }
    auto cap = [&](float y, float r, bool up) {
        if (r <= 1e-4f) return;
        const vec3 n(0, up ? 1.0f : -1.0f, 0);
        const uint32_t ctr = static_cast<uint32_t>(g.verts.size());
        g.verts.push_back({{0, y, 0}, n, {0, 0}, {1, 0, 0, 1}});
        for (int i = 0; i <= segs; ++i) {
            const float th = 2.0f * kPi * i / segs;
            g.verts.push_back({{r * std::sin(th), y, r * std::cos(th)}, n, {0, 0}, {1, 0, 0, 1}});
        }
        for (uint32_t i = 0; i < static_cast<uint32_t>(segs); ++i) {
            if (up) g.idx.insert(g.idx.end(), {ctr, ctr + 1 + i, ctr + 2 + i});
            else g.idx.insert(g.idx.end(), {ctr, ctr + 2 + i, ctr + 1 + i});
        }
    };
    if (capBot) cap(-hy, rBot, false);
    if (capTop) cap(hy, rTop, true);
    return g;
}

// Surface of revolution around +Y from (radius, y) profile points.
prim::Geometry makeLathe(const std::vector<vec2>& pts, int segs) {
    prim::Geometry g;
    const int rows = static_cast<int>(pts.size());
    for (int r = 0; r < rows; ++r) {
        const vec2 p = pts[r];
        const vec2 prev = pts[std::max(0, r - 1)];
        const vec2 next = pts[std::min(rows - 1, r + 1)];
        const vec2 tang = next - prev;
        vec2 n2(tang.y, -tang.x);
        const float nl = glm::length(n2);
        n2 = nl > 1e-5f ? n2 / nl : vec2(1, 0);
        for (int i = 0; i <= segs; ++i) {
            const float th = 2.0f * kPi * i / segs;
            const float s = std::sin(th), c = std::cos(th);
            g.verts.push_back({{p.x * s, p.y, p.x * c}, glm::normalize(vec3(n2.x * s, n2.y, n2.x * c)), {0, 0}, {1, 0, 0, 1}});
        }
    }
    const uint32_t stride = static_cast<uint32_t>(segs + 1);
    for (int r = 0; r < rows - 1; ++r)
        for (uint32_t i = 0; i < static_cast<uint32_t>(segs); ++i) {
            const uint32_t a = r * stride + i, b = a + 1, c = (r + 1) * stride + i, d = c + 1;
            g.idx.insert(g.idx.end(), {a, b, d, a, d, c});
        }
    return g;
}

prim::Geometry makeTorus(float R, float r, int majorSegs, int minorSegs) {
    prim::Geometry g;
    for (int i = 0; i <= majorSegs; ++i) {
        const float u = 2.0f * kPi * i / majorSegs;
        const float cu = std::cos(u), su = std::sin(u);
        for (int j = 0; j <= minorSegs; ++j) {
            const float v = 2.0f * kPi * j / minorSegs;
            const float cv = std::cos(v), sv = std::sin(v);
            const vec3 n(cu * cv, sv, su * cv);
            g.verts.push_back({{(R + r * cv) * cu, r * sv, (R + r * cv) * su}, n, {0, 0}, {1, 0, 0, 1}});
        }
    }
    const uint32_t stride = static_cast<uint32_t>(minorSegs + 1);
    for (uint32_t i = 0; i < static_cast<uint32_t>(majorSegs); ++i)
        for (uint32_t j = 0; j < static_cast<uint32_t>(minorSegs); ++j) {
            const uint32_t a = i * stride + j, b = (i + 1) * stride + j, c = b + 1, d = a + 1;
            g.idx.insert(g.idx.end(), {a, c, b, a, d, c});
        }
    return g;
}

// Builds a cylinder segment connecting world points p0 -> p1.
mat4 segmentTransform(const vec3& p0, const vec3& p1, float radius) {
    const vec3 d = p1 - p0;
    const float len = glm::length(d);
    if (len < 1e-5f) return T(p0) * S(radius, 0.01f, radius);
    const vec3 y = d / len;
    vec3 ref(0, 0, 1);
    if (std::abs(glm::dot(y, ref)) > 0.96f) ref = vec3(1, 0, 0);
    const vec3 x = glm::normalize(glm::cross(ref, y));
    const vec3 z = glm::cross(x, y);
    mat4 m(1.0f);
    m[0] = vec4(x * radius, 0.0f);
    m[1] = vec4(y * len, 0.0f);
    m[2] = vec4(z * radius, 0.0f);
    m[3] = vec4((p0 + p1) * 0.5f, 1.0f);
    return m;
}

// Reusable cached primitive shapes for fast procedural tree assembly.
struct ShapeCache {
    prim::Geometry sphereTiny = prim::sphere(1.0f, 6, 4);
    prim::Geometry sphereLo = prim::sphere(1.0f, 10, 7);
    prim::Geometry sphereHi = prim::sphere(1.0f, 14, 10);
    prim::Geometry cube = prim::box({1, 1, 1});
    prim::Geometry cyl8 = makeFrustum(1.0f, 1.0f, 1.0f, 8, false, false);
    prim::Geometry cyl12 = makeFrustum(1.0f, 1.0f, 1.0f, 12, true, true);
    prim::Geometry cone6 = makeFrustum(1.0f, 0.0f, 1.0f, 6, true, false);
    prim::Geometry cone10 = makeFrustum(1.0f, 0.0f, 1.0f, 10, true, false);
    prim::Geometry octa = prim::octahedron(1.0f);
    prim::Geometry ringLo = makeTorus(1.0f, 0.16f, 10, 4);
    prim::Geometry ring = makeTorus(1.0f, 0.16f, 14, 5);
    prim::Geometry finial = makeLathe(
        {{0.0f, -1.65f}, {0.10f, -1.15f}, {0.22f, -0.75f}, {0.52f, -0.35f}, {0.58f, -0.05f},
         {0.34f, 0.28f}, {0.42f, 0.58f},  {0.20f, 0.92f},  {0.24f, 1.15f},  {0.0f, 1.30f}},
        12);
    prim::Geometry bell = makeLathe(
        {{0.50f, -0.25f}, {0.72f, -0.82f}, {0.86f, -0.82f}, {0.78f, -0.68f},
         {0.56f, -0.15f}, {0.44f, 0.45f},  {0.32f, 0.80f},  {0.0f, 0.90f}},
        14);
    prim::Geometry icicle = makeLathe(
        {{0.0f, -1.8f}, {0.07f, -1.2f}, {0.14f, -0.65f}, {0.11f, -0.35f},
         {0.20f, 0.05f}, {0.16f, 0.35f}, {0.24f, 0.65f}, {0.0f, 0.85f}},
        7);
};

const ShapeCache& shapes() {
    static const ShapeCache sc;
    return sc;
}

TreeTheme buildTheme(const std::string& name, const vec3& adaptiveSrgb, std::mt19937& rng) {
    static const char* kPool[] = {"classic", "winter", "jewel", "peppermint", "woodland", "adaptive"};
    std::string pick = name;
    if (pick == "random" || pick.empty()) pick = kPool[ri(rng, 0, 5)];

    TreeTheme t;
    t.name = pick;
    if (pick == "winter") {
        t.primary = hexColor(0x6bb8ff);
        t.secondary = hexColor(0xe6f2ff);
        t.accent = hexColor(0x9bd0ff);
        t.metal = hexColor(0xd8e4f2);
        t.skirt = hexColor(0x1f3554);
        t.skirtTrim = hexColor(0xdde8f8);
        t.lightColors[0] = hexColor(0xeef6ff);
        t.lightColors[1] = hexColor(0x88ccff);
        t.lightColors[2] = hexColor(0xcce6ff);
        t.lightColors[3] = hexColor(0xfff5e4);
        t.snowFlock = rf(rng, 0.55f, 0.90f);
    } else if (pick == "jewel") {
        t.primary = hexColor(0xb8144d);
        t.secondary = hexColor(0x2855c8);
        t.accent = hexColor(0x129460);
        t.metal = hexColor(0xf0c24b);
        t.skirt = hexColor(0x3a1448);
        t.skirtTrim = hexColor(0xf0c24b);
        t.lightColors[0] = hexColor(0xffd27a);
        t.lightColors[1] = hexColor(0xff427a);
        t.lightColors[2] = hexColor(0x46c8ff);
        t.lightColors[3] = hexColor(0x52eb94);
        t.snowFlock = rf(rng, 0.0f, 0.25f);
    } else if (pick == "peppermint") {
        t.primary = hexColor(0xd91c28);
        t.secondary = hexColor(0xf8f8fa);
        t.accent = hexColor(0x22a858);
        t.metal = hexColor(0xe8eef5);
        t.skirt = hexColor(0xc41c28);
        t.skirtTrim = hexColor(0xf8f8fa);
        t.lightColors[0] = hexColor(0xfff4e0);
        t.lightColors[1] = hexColor(0xff3842);
        t.lightColors[2] = hexColor(0xffffff);
        t.lightColors[3] = hexColor(0x38e078);
        t.snowFlock = rf(rng, 0.30f, 0.60f);
    } else if (pick == "woodland") {
        t.primary = hexColor(0xb85224);
        t.secondary = hexColor(0xd8a852);
        t.accent = hexColor(0x8c2824);
        t.metal = hexColor(0xc98a4a);
        t.skirt = hexColor(0x5e422e);
        t.skirtTrim = hexColor(0xd8b478);
        t.lightColors[0] = hexColor(0xffcf82);
        t.lightColors[1] = hexColor(0xffb454);
        t.lightColors[2] = hexColor(0xffe4b2);
        t.lightColors[3] = hexColor(0xffdc9a);
        t.warmWhiteOnly = true;
        t.snowFlock = rf(rng, 0.10f, 0.40f);
    } else if (pick == "adaptive") {
        const vec3 base = glm::clamp(adaptiveSrgb, vec3(0.25f), vec3(0.95f));
        t.primary = base;
        t.secondary = glm::clamp(vec3(base.b * 0.9f + 0.15f, base.r * 0.85f + 0.15f, base.g * 0.8f + 0.2f), vec3(0.25f), vec3(1.0f));
        t.accent = glm::mix(hexColor(0xf2c85b), base, 0.45f);
        t.metal = hexColor(0xf0d078);
        t.skirt = base * 0.55f;
        t.skirtTrim = hexColor(0xf4d88a);
        t.lightColors[0] = hexColor(0xffe2a8);
        t.lightColors[1] = glm::mix(vec3(1.0f), base, 0.55f);
        t.lightColors[2] = glm::mix(vec3(1.0f), t.secondary, 0.50f);
        t.lightColors[3] = hexColor(0xfff0cc);
        t.snowFlock = rf(rng, 0.05f, 0.45f);
    } else {  // classic
        t.name = "classic";
        t.primary = hexColor(0xc81822);
        t.secondary = hexColor(0xebb834);
        t.accent = hexColor(0x186e34);
        t.metal = hexColor(0xf2c84c);
        t.skirt = hexColor(0x8a1018);
        t.skirtTrim = hexColor(0xf0c850);
        t.lightColors[0] = hexColor(0xffda8a);
        t.lightColors[1] = hexColor(0xff3b30);
        t.lightColors[2] = hexColor(0x38d968);
        t.lightColors[3] = hexColor(0xffc038);
        t.warmWhiteOnly = rf(rng, 0.0f, 1.0f) < 0.45f;
        t.snowFlock = rf(rng, 0.0f, 0.35f);
    }
    return t;
}

vec3 pickThemeColor(const TreeTheme& th, std::mt19937& rng) {
    const int k = ri(rng, 0, 3);
    vec3 c = k == 0 ? th.primary : k == 1 ? th.secondary : k == 2 ? th.accent : th.metal;
    return glm::clamp(c * vec3(rf(rng, 0.90f, 1.10f), rf(rng, 0.90f, 1.10f), rf(rng, 0.90f, 1.10f)), vec3(0.05f), vec3(1.0f));
}

// ----------------------------------------------------------------------------- ornament sculptors

void addBauble(prim::Geometry& out, const vec3& pos, float r, const TreeTheme& th, std::mt19937& rng, bool hi) {
    const int finish = ri(rng, 0, 3);  // 0 matte, 1 glossy, 2 metallic, 3 glitter
    const vec3 col = pickThemeColor(th, rng);
    MatProps mp;
    mp.srgb = col;
    if (finish == 0) {
        mp.rough = 0.72f;
        mp.metal = 0.0f;
    } else if (finish == 1) {
        mp.rough = 0.14f;
        mp.metal = 0.08f;
    } else if (finish == 2) {
        mp.rough = 0.11f;
        mp.metal = 0.94f;
    } else {
        mp.rough = 0.34f;
        mp.metal = 0.45f;
        mp.code = 0.40f;  // animated view-dependent sparkle
    }
    stamp(out, hi ? shapes().sphereHi : shapes().sphereLo, T(pos) * S(r), mp);
    // Metallic crown cap + hanging wire loop
    MatProps cap{th.metal, 0.18f, 0.92f, 0.0f};
    stamp(out, shapes().cyl12, T(pos + vec3(0, r * 0.95f, 0)) * S(r * 0.28f, r * 0.26f, r * 0.28f), cap);
    stamp(out, shapes().ring, T(pos + vec3(0, r * 1.18f, 0)) * RX(kPi * 0.5f) * S(r * 0.20f), cap);
    // Optional equatorial accent band
    if (rf(rng, 0.0f, 1.0f) < 0.32f) {
        MatProps band{th.metal, 0.22f, 0.85f, 0.30f};
        stamp(out, shapes().ring, T(pos) * S(r * 0.92f, r * 0.55f, r * 0.92f), band);
    }
}

void addFinial(prim::Geometry& out, const vec3& pos, float sc, const TreeTheme& th, std::mt19937& rng) {
    const bool glitter = rf(rng, 0.0f, 1.0f) < 0.4f;
    MatProps mp{pickThemeColor(th, rng), glitter ? 0.28f : 0.12f, glitter ? 0.65f : 0.90f, glitter ? 0.35f : 0.0f};
    stamp(out, shapes().finial, T(pos + vec3(0, -sc * 0.35f, 0)) * S(sc), mp);
    MatProps cap{th.metal, 0.18f, 0.92f, 0.0f};
    stamp(out, shapes().ring, T(pos + vec3(0, sc * 0.98f, 0)) * RX(kPi * 0.5f) * S(sc * 0.20f), cap);
}

void addIcicle(prim::Geometry& glass, prim::Geometry& metalOut, const vec3& pos, float sc, const TreeTheme& th) {
    MatProps crystal{glm::mix(hexColor(0xdaf0ff), th.secondary, 0.25f), 0.06f, 0.05f, 0.84f};
    stamp(glass, shapes().icicle, T(pos + vec3(0, -sc * 0.9f, 0)) * S(sc * 0.85f, sc * 1.35f, sc * 0.85f), crystal);
    MatProps cap{th.metal, 0.20f, 0.90f, 0.0f};
    stamp(metalOut, shapes().ring, T(pos + vec3(0, sc * 0.25f, 0)) * RX(kPi * 0.5f) * S(sc * 0.16f), cap);
}

void addSnowflake(prim::Geometry& dst, const vec3& pos, float sc, float yaw, const MatProps& mp) {
    const mat4 base = T(pos) * RY(yaw);
    for (int i = 0; i < 6; ++i) {
        const mat4 arm = base * RZ(i * kPi / 3.0f);
        stamp(dst, shapes().cube, arm * T(0, sc * 0.52f, 0) * S(sc * 0.11f, sc * 1.05f, sc * 0.08f), mp);
        // Side chevron branches
        stamp(dst, shapes().cube, arm * T(sc * 0.18f, sc * 0.66f, 0) * RZ(-0.75f) * S(sc * 0.08f, sc * 0.42f, sc * 0.07f), mp);
        stamp(dst, shapes().cube, arm * T(-sc * 0.18f, sc * 0.66f, 0) * RZ(0.75f) * S(sc * 0.08f, sc * 0.42f, sc * 0.07f), mp);
    }
    stamp(dst, shapes().octa, base * S(sc * 0.24f), mp);
}

void addCandyCane(prim::Geometry& out, const vec3& pos, float sc, float yaw, const TreeTheme& th) {
    const vec3 red = th.name == "winter" ? hexColor(0x3a90e8) : hexColor(0xd81824);
    const vec3 white = hexColor(0xf8f6f2);
    const mat4 xf = T(pos) * RY(yaw) * RZ(0.18f);
    // Straight shaft in alternating stripes
    const int nShaft = 6;
    const float segH = sc * 0.36f;
    for (int i = 0; i < nShaft; ++i) {
        MatProps mp{(i & 1) ? white : red, 0.18f, 0.04f, 0.0f};
        stamp(out, shapes().cyl8, xf * T(0, -i * segH, 0) * S(sc * 0.17f, segH * 1.03f, sc * 0.17f), mp);
    }
    // Curved hook over the top
    const int nHook = 6;
    const float hookR = sc * 0.48f;
    vec3 prev(0, segH * 0.5f, 0);
    for (int i = 1; i <= nHook; ++i) {
        const float a = kPi * static_cast<float>(i) / nHook;
        const vec3 cur(hookR * (1.0f - std::cos(a)), segH * 0.5f + hookR * std::sin(a), 0.0f);
        MatProps mp{((nShaft + i) & 1) ? white : red, 0.18f, 0.04f, 0.0f};
        stamp(out, shapes().cyl8, xf * segmentTransform(prev, cur, sc * 0.17f), mp);
        prev = cur;
    }
}

void addBell(prim::Geometry& out, const vec3& pos, float sc, float yaw, const TreeTheme& th, std::mt19937& rng) {
    const bool enameled = rf(rng, 0.0f, 1.0f) < 0.35f;
    MatProps body{enameled ? th.primary : th.metal, enameled ? 0.18f : 0.22f, enameled ? 0.15f : 0.90f, 0.0f};
    const mat4 xf = T(pos) * RY(yaw) * RZ(rf(rng, -0.25f, 0.25f));
    stamp(out, shapes().bell, xf * S(sc), body);
    MatProps clapper{th.metal * 0.85f, 0.25f, 0.88f, 0.0f};
    stamp(out, shapes().sphereLo, xf * T(0, -sc * 0.82f, 0) * S(sc * 0.22f), clapper);
    stamp(out, shapes().ring, xf * T(0, sc * 0.98f, 0) * RX(kPi * 0.5f) * S(sc * 0.22f), clapper);
}

void addJingleBell(prim::Geometry& out, const vec3& pos, float sc, const TreeTheme& th) {
    MatProps tin{glm::mix(th.metal, hexColor(0xb8a892), 0.45f), 0.36f, 0.82f, 0.0f};
    stamp(out, shapes().sphereLo, T(pos) * S(sc), tin);
    // Dark recessed equatorial slot + top ring
    MatProps slot{hexColor(0x161210), 0.92f, 0.0f, 0.0f};
    stamp(out, shapes().cube, T(pos + vec3(0, -sc * 0.2f, 0)) * S(sc * 1.92f, sc * 0.18f, sc * 0.18f), slot);
    stamp(out, shapes().ring, T(pos + vec3(0, sc * 1.02f, 0)) * RX(kPi * 0.5f) * S(sc * 0.26f), tin);
}

void addOrigami(prim::Geometry& out, const vec3& pos, float sc, float yaw, const TreeTheme& th, std::mt19937& rng) {
    MatProps paper{glm::mix(pickThemeColor(th, rng), hexColor(0xf6efe2), 0.45f), 0.84f, 0.0f, 0.0f};
    const mat4 xf = T(pos) * RY(yaw);
    // Folded 3D double-star origami polyhedron
    stamp(out, shapes().octa, xf * S(sc * 1.0f, sc * 1.25f, sc * 0.55f), paper);
    stamp(out, shapes().octa, xf * RY(kPi * 0.25f) * RZ(kPi * 0.25f) * S(sc * 0.85f, sc * 0.85f, sc * 0.85f), paper);
}

void addHoneycomb(prim::Geometry& out, const vec3& pos, float sc, const TreeTheme& th, std::mt19937& rng) {
    const vec3 c1 = glm::mix(pickThemeColor(th, rng), hexColor(0xf2e4cc), 0.35f);
    const vec3 c2 = c1 * 0.80f;
    for (int i = 0; i < 6; ++i) {
        MatProps mp{(i & 1) ? c1 : c2, 0.88f, 0.0f, 0.0f};
        stamp(out, shapes().octa, T(pos) * RY(i * kPi / 6.0f) * S(sc * 1.0f, sc * 1.25f, sc * 0.14f), mp);
    }
}

void addPinecone(prim::Geometry& out, const vec3& pos, float sc, float flock) {
    const vec3 bark = hexColor(0x6e472b);
    const vec3 tip = glm::mix(hexColor(0x9a6b44), hexColor(0xe6edf5), flock * 0.7f);
    for (int row = 0; row < 4; ++row) {
        const float y = (row - 1.5f) * sc * 0.42f;
        const float r = sc * (0.68f - std::abs(row - 1.3f) * 0.20f);
        const int scales = 6;
        for (int i = 0; i < scales; ++i) {
            const float a = (2.0f * kPi * i / scales) + row * 0.52f;
            const mat4 xf = T(pos + vec3(std::cos(a) * r * 0.48f, y, std::sin(a) * r * 0.48f)) * RY(-a) * RZ(-0.55f) *
                            S(sc * 0.36f, sc * 0.45f, sc * 0.28f);
            MatProps mp{row >= 2 ? tip : bark, 0.90f, 0.0f, 0.0f};
            stamp(out, shapes().cone6, xf, mp);
        }
    }
}

void addBotanical(prim::Geometry& out, const vec3& pos, float sc, float yaw) {
    // Dried citrus wheel + dark cinnamon stick cross
    const mat4 xf = T(pos) * RY(yaw) * RX(0.18f);
    MatProps rind{hexColor(0xc45814), 0.72f, 0.0f, 0.0f};
    MatProps flesh{hexColor(0xe88a24), 0.52f, 0.0f, 0.0f};
    MatProps bark{hexColor(0x5c321a), 0.88f, 0.0f, 0.0f};
    stamp(out, shapes().cyl12, xf * RX(kPi * 0.5f) * S(sc * 0.95f, sc * 0.14f, sc * 0.95f), rind);
    stamp(out, shapes().cyl12, xf * RX(kPi * 0.5f) * S(sc * 0.80f, sc * 0.17f, sc * 0.80f), flesh);
    stamp(out, shapes().cyl8, xf * T(0, -sc * 0.45f, sc * 0.14f) * RZ(0.55f) * S(sc * 0.12f, sc * 1.4f, sc * 0.12f), bark);
}

void addRibbonBow(prim::Geometry& out, const vec3& pos, float sc, float yaw, const vec3& color,
                  const vec3& trimColor, bool hi = true) {
    MatProps satin{color, 0.36f, 0.14f, 0.08f};
    MatProps trim{trimColor, 0.20f, 0.90f, 0.22f};
    const mat4 xf = T(pos) * RY(yaw);
    const auto& loopRing = hi ? shapes().ring : shapes().ringLo;
    const auto& knotSph = hi ? shapes().sphereLo : shapes().sphereTiny;
    // Four-loop layered satin bow (two wide outer loops + two inner loops) + pinched center knot
    for (float side : {-1.0f, 1.0f}) {
        stamp(out, loopRing,
              xf * T(side * sc * 0.68f, sc * 0.16f, 0.0f) * RX(kPi * 0.5f) * RZ(side * 0.26f) *
                  S(sc * 0.66f, sc * 0.38f, sc * 0.44f),
              satin);
        stamp(out, loopRing,
              xf * T(side * sc * 0.46f, sc * 0.32f, sc * 0.14f) * RX(kPi * 0.5f) * RZ(side * 0.45f) *
                  S(sc * 0.44f, sc * 0.28f, sc * 0.34f),
              satin);
        // Gently curving twin ribbon tails (two angled segments per tail for natural drape)
        const vec3 t0(side * sc * 0.16f, -sc * 0.10f, sc * 0.04f);
        const vec3 t1(side * sc * 0.48f, -sc * 0.88f, sc * 0.16f);
        const vec3 t2(side * sc * 0.64f, -sc * 1.65f, sc * 0.04f);
        stamp(out, shapes().cube, xf * segmentTransform(t0, t1, sc * 0.15f) * S(1.4f, 1.0f, 0.24f), satin);
        stamp(out, shapes().cube, xf * segmentTransform(t1, t2, sc * 0.14f) * S(1.3f, 1.0f, 0.22f), satin);
    }
    stamp(out, knotSph, xf * S(sc * 0.30f, sc * 0.26f, sc * 0.26f), satin);
    stamp(out, loopRing, xf * RY(kPi * 0.5f) * S(sc * 0.26f, sc * 0.26f, sc * 0.26f), trim);
}

// Continuous vertex-welded satin ribbon strip with wired metallic edge piping along any 3D curve.
void addContinuousRibbon(prim::Geometry& out, const std::vector<vec3>& pts, const std::vector<float>& widths,
                         const MatProps& satin, const MatProps& edgeTrim) {
    if (pts.size() < 2 || pts.size() != widths.size()) return;
    const size_t n = pts.size();
    std::vector<vec3> topEdge(n), botEdge(n), nrms(n);
    for (size_t i = 0; i < n; ++i) {
        const vec3 p = pts[i];
        const vec3 pPrev = pts[i > 0 ? i - 1 : 0];
        const vec3 pNext = pts[i + 1 < n ? i + 1 : n - 1];
        vec3 tang = pNext - pPrev;
        const float tl = glm::length(tang);
        tang = tl > 1e-5f ? tang / tl : vec3(1, 0, 0);
        // Outward radial normal with gentle organic wave/twist so the satin catches light smoothly.
        vec3 rad(p.x, 0.0f, p.z);
        const float rl = glm::length(rad);
        rad = rl > 1e-4f ? rad / rl : vec3(0, 0, 1);
        const float twist = std::sin(static_cast<float>(i) * 0.38f) * 0.28f;
        vec3 b = glm::cross(rad, tang);
        const float bl = glm::length(b);
        b = bl > 1e-5f ? b / bl : vec3(0, 1, 0);
        if (b.y < 0.0f) b = -b;
        const vec3 nrm = glm::normalize(rad * std::cos(twist) + b * std::sin(twist));
        const vec3 widthDir = glm::normalize(glm::cross(tang, nrm));
        const float hw = widths[i] * 0.5f;
        topEdge[i] = p + widthDir * hw;
        botEdge[i] = p - widthDir * hw;
        nrms[i] = nrm;
    }

    auto emitStrip = [&](const std::vector<vec3>& edgeA, const std::vector<vec3>& edgeB, const MatProps& mp,
                         float normalSign) {
        const uint32_t base = static_cast<uint32_t>(out.verts.size());
        const vec2 uv(mp.rough, mp.metal);
        const vec4 col(mp.srgb, mp.code);
        out.verts.reserve(out.verts.size() + n * 2);
        for (size_t i = 0; i < n; ++i) {
            const vec3 nn = nrms[i] * normalSign;
            const vec3 off = nn * 0.03f;  // subtle physical thickness prevents front/back z-fighting
            out.verts.push_back({edgeA[i] + off, nn, uv, col});
            out.verts.push_back({edgeB[i] + off, nn, uv, col});
        }
        for (size_t i = 0; i + 1 < n; ++i) {
            const uint32_t a = base + static_cast<uint32_t>(i * 2);
            const uint32_t b = a + 1, c = a + 2, d = a + 3;
            if (normalSign > 0.0f) out.idx.insert(out.idx.end(), {a, c, b, b, c, d});
            else out.idx.insert(out.idx.end(), {a, b, c, b, d, c});
        }
    };

    // Non-overlapping wired-edge metallic trim piping along top & bottom borders (zero coplanar
    // overlap with the satin center band eliminates oblique-angle z-fighting completely!).
    std::vector<vec3> topInner(n), botInner(n);
    for (size_t i = 0; i < n; ++i) {
        topInner[i] = glm::mix(topEdge[i], botEdge[i], 0.14f);
        botInner[i] = glm::mix(botEdge[i], topEdge[i], 0.14f);
    }

    // Center satin ribbon band (front & back faces with physical thickness)
    emitStrip(topInner, botInner, satin, 1.0f);
    emitStrip(topInner, botInner, satin, -1.0f);

    // Metallic gold/silver wired edges on both front & back faces sharing the exact seam vertices
    emitStrip(topEdge, topInner, edgeTrim, 1.0f);
    emitStrip(topEdge, topInner, edgeTrim, -1.0f);
    emitStrip(botInner, botEdge, edgeTrim, 1.0f);
    emitStrip(botInner, botEdge, edgeTrim, -1.0f);
}

// Continuous smooth cylindrical garland tube along a 3D curve (no gaps or stair-stepped joints).
void addContinuousTube(prim::Geometry& out, const std::vector<vec3>& pts, const std::vector<float>& radii, int segs,
                       const MatProps& mp) {
    if (pts.size() < 2 || pts.size() != radii.size()) return;
    const size_t n = pts.size();
    const uint32_t base = static_cast<uint32_t>(out.verts.size());
    const vec2 uv(mp.rough, mp.metal);
    const vec4 col(mp.srgb, mp.code);
    out.verts.reserve(out.verts.size() + n * static_cast<size_t>(segs + 1));

    vec3 prevU(0, 1, 0);
    for (size_t i = 0; i < n; ++i) {
        const vec3 pPrev = pts[i > 0 ? i - 1 : 0];
        const vec3 pNext = pts[i + 1 < n ? i + 1 : n - 1];
        vec3 tang = pNext - pPrev;
        const float tl = glm::length(tang);
        tang = tl > 1e-5f ? tang / tl : vec3(1, 0, 0);
        // Parallel-transport frame so the tube never twists awkwardly
        vec3 u = prevU - tang * glm::dot(prevU, tang);
        if (glm::length(u) < 1e-4f) u = glm::cross(tang, std::abs(tang.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0));
        u = glm::normalize(u);
        const vec3 v = glm::cross(tang, u);
        prevU = u;
        const float r = radii[i];
        for (int s = 0; s <= segs; ++s) {
            const float a = 2.0f * kPi * s / segs;
            const vec3 nrm = u * std::cos(a) + v * std::sin(a);
            out.verts.push_back({pts[i] + nrm * r, nrm, uv, col});
        }
    }
    const uint32_t stride = static_cast<uint32_t>(segs + 1);
    for (size_t i = 0; i + 1 < n; ++i) {
        for (uint32_t s = 0; s < static_cast<uint32_t>(segs); ++s) {
            const uint32_t a = base + static_cast<uint32_t>(i) * stride + s;
            const uint32_t b = a + 1, c = a + stride, d = c + 1;
            out.idx.insert(out.idx.end(), {a, b, c, b, d, c});
        }
    }
}

void addTopper(prim::Geometry& ornaments, prim::Geometry& glass, TreeTopper kind, const vec3& pos,
               const TreeTheme& th) {
    MatProps gold{th.metal, 0.16f, 0.94f, 0.28f};
    MatProps glow{glm::mix(hexColor(0xfff0b8), th.metal, 0.35f), 0.10f, 0.20f, 1.0f};
    MatProps crystal{hexColor(0xe6f4ff), 0.06f, 0.08f, 0.86f};

    if (kind == TreeTopper::Star || kind == TreeTopper::RibbonStar) {
        const float r = 6.2f;
        stamp(ornaments, shapes().sphereHi, T(pos) * S(1.8f), glow);
        // 8-point 3D Moravian / Bethlehem star spikes
        for (int i = 0; i < 8; ++i) {
            const float a = i * kPi * 0.25f;
            const float len = (i & 1) ? r * 0.76f : r * 1.15f;
            const mat4 sp = T(pos) * RZ(a) * T(0, len * 0.52f, 0) * S(1.15f, len, 0.85f);
            stamp(ornaments, shapes().cone6, sp, (i & 1) ? gold : glow);
        }
        // Forward/back star points
        stamp(ornaments, shapes().cone6, T(pos) * RX(kPi * 0.5f) * T(0, 2.2f, 0) * S(0.95f, 4.2f, 0.95f), gold);
        stamp(ornaments, shapes().cone6, T(pos) * RX(-kPi * 0.5f) * T(0, 2.2f, 0) * S(0.95f, 4.2f, 0.95f), gold);
        if (kind == TreeTopper::RibbonStar) {
            addRibbonBow(ornaments, pos + vec3(0, -4.2f, 1.2f), 3.0f, 0.0f, th.primary, th.metal);
            addRibbonBow(ornaments, pos + vec3(0, -4.2f, -1.2f), 3.0f, kPi, th.primary, th.metal);
        }
    } else if (kind == TreeTopper::Snowflake) {
        addSnowflake(glass, pos, 6.4f, 0.0f, crystal);
        addSnowflake(ornaments, pos, 4.2f, kPi / 6.0f, gold);
        stamp(ornaments, shapes().sphereHi, T(pos) * S(1.45f), glow);
    } else {  // SpireFinial
        stamp(ornaments, shapes().finial, T(pos + vec3(0, 1.5f, 0)) * S(4.2f, 6.2f, 4.2f), gold);
        stamp(ornaments, shapes().sphereHi, T(pos + vec3(0, 0.5f, 0)) * S(2.4f), glow);
        stamp(glass, shapes().sphereHi, T(pos + vec3(0, 4.2f, 0)) * S(1.9f), crystal);
    }
    // Mounting coil collar onto tree apex
    stamp(ornaments, shapes().cyl12, T(pos + vec3(0, -5.0f, 0)) * S(1.1f, 3.6f, 1.1f), gold);
}

void addFloatingSkirt(prim::Geometry& ornaments, float baseY, float baseRadius, const TreeTheme& th, bool hi) {
    const float skirtR = baseRadius * 0.72f;
    // Positioned cleanly below the lowest drooping boughs so branches and presents never clip it.
    const float skirtY = baseY - 6.0f;
    const prim::Geometry skirtGeo = makeLathe(
        {{3.8f, 0.35f}, {skirtR * 0.96f, -1.52f}, {skirtR, -1.20f}, {skirtR * 0.96f, -0.85f},
         {skirtR * 0.72f, 0.15f}, {skirtR * 0.38f, 1.0f}, {3.8f, 1.8f}},
        hi ? 32 : 22);
    stamp(ornaments, skirtGeo, T(0, skirtY, 0), {th.skirt, 0.84f, 0.04f, 0.0f});
    // Metallic trim ring + decorative embroidered studs around the perimeter
    MatProps trim{th.skirtTrim, 0.22f, 0.88f, 0.28f};
    stamp(ornaments, shapes().ring, T(0, skirtY - 1.22f, 0) * S(skirtR * 1.005f, 1.5f, skirtR * 1.005f), trim);
    const int studs = 16;
    for (int i = 0; i < studs; ++i) {
        const float a = 2.0f * kPi * i / studs;
        stamp(ornaments, shapes().octa,
              T(std::cos(a) * skirtR * 0.84f, skirtY - 0.15f, std::sin(a) * skirtR * 0.84f) * S(0.82f, 0.42f, 0.82f),
              trim);
    }
    // Turned brass stand collar gripping the trunk cleanly
    stamp(ornaments, shapes().cyl12, T(0, skirtY + 2.6f, 0) * S(4.7f, 3.6f, 4.7f), {th.metal, 0.24f, 0.88f, 0.0f});
}

void addPresents(GeneratedTree& tree, const TreeTheme& th, std::mt19937& rng, bool hi, float baseMinY) {
    const int count = hi ? ri(rng, 6, 8) : ri(rng, 4, 6);
    const float ringR = tree.baseRadius * 0.72f;
    // Strict vertical ceiling below the lowest point of the trunk, skirt, and drooping boughs/needles.
    // Accounts for foliage sway (~0.12 u) plus generous visual air gap so nothing can ever clip the base.
    constexpr float kClearanceMargin = 1.8f;
    constexpr float kTagFramePad = 0.44f;   // matches unitFrameBox_ scale padding in ChristmasMode.cpp
    constexpr float kTagFrameDepth = 0.18f;
    const float ceilingY = baseMinY - kClearanceMargin;
    const float yNominal = ceilingY - 7.0f;
    std::vector<std::pair<vec3, float>> placed;

    for (int i = 0; i < count; ++i) {
        TreePresent p;
        p.size = {rf(rng, 5.4f, 8.2f), rf(rng, 4.2f, 6.6f), rf(rng, 5.4f, 8.2f)};
        p.bobPhase = rf(rng, 0.0f, 2.0f * kPi);
        p.bobAmp = rf(rng, 0.45f, 0.85f);

        const float sx = p.size.x, sy = p.size.y, sz = p.size.z;
        const float bowSc = std::min(sx, sz) * 0.22f;
        const bool hasTag = (i < 3);
        const float tagSize = std::min(sx, sz) * 0.64f;
        const float stemBaseY = 0.51f * sy;
        const float tagTilt = -0.14f;
        const vec3 tagPos(0.0f, stemBaseY + bowSc * 0.72f + tagSize * 0.54f, sz * 0.34f);

        // Compute exact worst-case local top Y of the present (box + bow + tilted framed photo tag).
        float maxLocalTopY = 0.545f * sy + bowSc * 1.15f;
        if (hasTag) {
            const float tagHalfVert = 0.5f * (tagSize + kTagFramePad) * std::cos(std::abs(tagTilt)) +
                                      0.5f * kTagFrameDepth * std::sin(std::abs(tagTilt));
            maxLocalTopY = std::max(maxLocalTopY, tagPos.y + tagHalfVert);
        }
        const float maxBaseY = ceilingY - p.bobAmp - maxLocalTopY;
        const float boundR = 0.5f * glm::length(vec3(sx, std::max(sy, maxLocalTopY * 1.6f), sz)) + 1.2f;

        // Pick a non-overlapping position around the halo strictly below ceilingY.
        float chosenA = 2.0f * kPi * i / count;
        vec3 chosenPos(0.0f, maxBaseY, 0.0f);
        for (int attempt = 0; attempt < 20; ++attempt) {
            const float a = (2.0f * kPi * i / count) + rf(rng, -0.18f, 0.18f) + attempt * 0.11f;
            const float rad = ringR * rf(rng, 0.80f, 1.18f);
            const float candY = std::min(yNominal, maxBaseY) - rf(rng, 0.0f, 2.8f);
            const vec3 cand(std::cos(a) * rad, candY, std::sin(a) * rad);
            bool ok = true;
            for (const auto& [op, orad] : placed)
                if (glm::distance(cand, op) < boundR + orad) {
                    ok = false;
                    break;
                }
            if (ok || attempt == 19) {
                chosenA = a;
                chosenPos = cand;
                break;
            }
        }
        // Final hard clamp guarantees zero clipping regardless of size, tag height, or upward bob peak.
        chosenPos.y = std::min(chosenPos.y, maxBaseY);
        placed.push_back({chosenPos, boundR});
        p.basePos = chosenPos;
        // Face tagged presents gently outward toward the viewer (local +Z -> radial outward) with organic yaw twist.
        p.rotY = hasTag ? (std::atan2(std::cos(chosenA), std::sin(chosenA)) + rf(rng, -0.45f, 0.45f))
                        : rf(rng, 0.0f, 2.0f * kPi);

        const vec3 wrap = pickThemeColor(th, rng);
        const vec3 rib = (glm::length(wrap - th.metal) < 0.25f) ? th.primary : th.metal;
        const bool shinyWrap = rf(rng, 0.0f, 1.0f) < 0.45f;
        MatProps boxM{wrap, shinyWrap ? 0.26f : 0.74f, shinyWrap ? 0.30f : 0.0f, shinyWrap ? 0.18f : 0.0f};
        MatProps ribM{rib, 0.24f, 0.80f, 0.0f};

        // Strictly non-coplanar box body, lid, and crossed ribbons (zero Z-fighting anywhere!)
        // Body: y in [-0.50*sy, +0.40*sy]
        stamp(p.geo, shapes().cube, T(0, -0.05f * sy, 0) * S(sx, sy * 0.90f, sz), boxM);
        // Lid: y in [+0.34*sy, +0.51*sy], slightly overhanging in XZ
        stamp(p.geo, shapes().cube, T(0, 0.425f * sy, 0) * S(sx * 1.045f, sy * 0.17f, sz * 1.045f), boxM);
        // Ribbon 1 (wraps along Z): y in [-0.514*sy, +0.526*sy], Z = sz * 1.072
        const float rw = std::min(sx, sz) * 0.15f;
        stamp(p.geo, shapes().cube, T(0, 0.006f * sy, 0) * S(rw, sy * 1.040f, sz * 1.072f), ribM);
        // Ribbon 2 (wraps along X): strictly outer layer y in [-0.524*sy, +0.538*sy], X = sx * 1.084
        stamp(p.geo, shapes().cube, T(0, 0.007f * sy, 0) * S(sx * 1.084f, sy * 1.062f, rw), ribM);
        // Sculpted top bow resting cleanly above Ribbon 2
        addRibbonBow(p.geo, {0, 0.545f * sy + bowSc * 0.42f, 0}, bowSc, 0.35f, rib, th.metal, hi);

        // Attach a framed keepsake photo gift tag perched cleanly on a thin brass card-clip stem
        if (hasTag) {
            // Thin brass wire card-holder stem connecting the lid to the photo tag
            stamp(p.geo, shapes().cyl8,
                  segmentTransform({0.0f, stemBaseY, tagPos.z}, {0.0f, tagPos.y - tagSize * 0.48f, tagPos.z}, 0.09f),
                  {th.metal, 0.18f, 0.92f, 0.0f});
            TreePhotoSlot slot;
            slot.kind = TreePhotoSlot::Kind::PresentTag;
            slot.pos = tagPos;
            slot.normal = {std::cos(chosenA), 0.22f, std::sin(chosenA)};
            slot.yaw = 0.0f;  // local to present (faces +Z of present)
            slot.tilt = tagTilt;
            slot.maxSize = tagSize;
            slot.presentIndex = static_cast<int>(tree.presents.size());
            slot.frameColor = rib;
            tree.photoSlots.push_back(slot);
        }
        tree.presents.push_back(std::move(p));
    }
}

// Builds a single 3D pine-shoot prototype along +Y in [0, 1]: a thin woody twig surrounded by
// `needleCount` individual 3-sided tapered 3D pine needles arranged in a Fibonacci spiral.
prim::Geometry makeNeedleShootMesh(int needleCount) {
    prim::Geometry g;
    const int nNeedles = std::max(12, needleCount);
    g.verts.reserve(static_cast<size_t>(nNeedles) * 4 + 16);
    g.idx.reserve(static_cast<size_t>(nNeedles) * 9 + 36);

    // 1. Thin 4-sided woody central twig stem (uv.y = -1.0 flags bark in kTreeNeedleFS).
    {
        const int segs = 4;
        const float y0 = -0.04f, y1 = 0.96f;
        const float r0 = 0.026f, r1 = 0.008f;
        for (int row = 0; row <= 1; ++row) {
            const float y = row ? y1 : y0;
            const float r = row ? r1 : r0;
            for (int i = 0; i <= segs; ++i) {
                const float th = 2.0f * kPi * i / segs;
                const float s = std::sin(th), c = std::cos(th);
                g.verts.push_back({{r * s, y, r * c}, glm::normalize(vec3(s, 0.02f, c)), {0.0f, -1.0f}, {0, 0, 0, 0}});
            }
        }
        const uint32_t stride = static_cast<uint32_t>(segs + 1);
        for (uint32_t i = 0; i < static_cast<uint32_t>(segs); ++i) {
            const uint32_t a = i, b = i + 1, c = stride + i, d = stride + i + 1;
            g.idx.insert(g.idx.end(), {a, b, d, a, d, c});
        }
    }

    // 2. Individual 3D tapered 3-sided pine needles in Fibonacci golden-angle phyllotaxis.
    std::mt19937 srng(122503u + static_cast<uint32_t>(nNeedles) * 17u);
    for (int i = 0; i < nNeedles; ++i) {
        const float frac = (static_cast<float>(i) + 0.5f) / static_cast<float>(nNeedles);
        const float y = 0.02f + 0.96f * frac;
        const float theta = static_cast<float>(i) * 2.39996323f + rf(srng, -0.14f, 0.14f);
        const vec3 rad(std::cos(theta), 0.0f, std::sin(theta));
        // Sweeps forward more steeply toward the terminal shoot bud, just like real fir/spruce.
        const float fwd = glm::mix(0.62f, 1.80f, frac * frac) + rf(srng, -0.12f, 0.14f);
        const vec3 dir = glm::normalize(rad + vec3(0.0f, fwd, 0.0f));

        const float env = 0.68f + 0.38f * std::sin(frac * kPi);  // fuller in middle, tapers cleanly at tip bud
        const float nLen = 0.30f * env * rf(srng, 0.86f, 1.14f);
        const float nRad = 0.0195f * (0.85f + 0.25f * (1.0f - frac));
        const float stemR = glm::mix(0.024f, 0.008f, frac);
        const vec3 pBase(rad.x * stemR * 0.45f, y, rad.z * stemR * 0.45f);
        const vec3 pTip = pBase + dir * nLen;

        const vec3 ref = std::abs(dir.y) < 0.92f ? vec3(0, 1, 0) : vec3(1, 0, 0);
        const vec3 u = glm::normalize(glm::cross(dir, ref));
        const vec3 v = glm::cross(dir, u);  // (u, v, dir) is strictly right-handed
        const float nHash = rf(srng, 0.0f, 1.0f);

        const uint32_t baseIdx = static_cast<uint32_t>(g.verts.size());
        for (int k = 0; k < 3; ++k) {
            const float a = (2.0f * kPi * k) / 3.0f;
            const vec3 offDir = u * std::cos(a) + v * std::sin(a);
            const vec3 nrm = glm::normalize(offDir * 0.52f + rad * 0.48f);
            g.verts.push_back({pBase + offDir * nRad, nrm, {0.0f, nHash}, vec4(offDir * nRad, 0.0f)});
        }
        const vec3 tipNrm = glm::normalize(dir * 0.55f + rad * 0.45f);
        g.verts.push_back({pTip, tipNrm, {1.0f, nHash}, {0.0f, 0.0f, 0.0f, 1.0f}});

        const uint32_t b0 = baseIdx, b1 = baseIdx + 1, b2 = baseIdx + 2, tip = baseIdx + 3;
        g.idx.insert(g.idx.end(), {b0, b1, tip, b1, b2, tip, b2, b0, tip});
    }
    return g;
}

NeedleShootInstance makeShootInstance(const vec3& origin, const vec3& dir, float length, float roll,
                                      float branchFrac, float flock, float seedHash, float tierFrac) {
    const vec3 y = glm::normalize(dir);
    const vec3 ref = std::abs(y.y) < 0.92f ? vec3(0, 1, 0) : vec3(1, 0, 0);
    const vec3 x0 = glm::normalize(glm::cross(ref, y));
    const vec3 z0 = glm::cross(x0, y);  // right-handed (x0, y, z0)
    const float cr = std::cos(roll), sr = std::sin(roll);
    const vec3 c0 = (x0 * cr + z0 * sr) * length;
    const vec3 c1 = y * length;
    const vec3 c2 = (-x0 * sr + z0 * cr) * length;
    NeedleShootInstance inst;
    inst.row0 = {c0.x, c1.x, c2.x, origin.x};
    inst.row1 = {c0.y, c1.y, c2.y, origin.y};
    inst.row2 = {c0.z, c1.z, c2.z, origin.z};
    inst.style = {branchFrac, flock, seedHash, tierFrac};
    return inst;
}

// Appends a lathe surface into a bulb prototype, tagging vertex uv=(partId, ridge) and tan=(localPos, coreY).
void appendBulbLathe(prim::Geometry& dst, const std::vector<vec2>& pts, int segs, float partId, float coreY) {
    const prim::Geometry l = makeLathe(pts, segs);
    const uint32_t base = static_cast<uint32_t>(dst.verts.size());
    dst.verts.reserve(dst.verts.size() + l.verts.size());
    for (const auto& v : l.verts) {
        gl::Vertex o = v;
        o.uv = {partId, 0.5f};
        o.tan = {v.pos.x, v.pos.y, v.pos.z, coreY};
        dst.verts.push_back(o);
    }
    dst.idx.reserve(dst.idx.size() + l.idx.size());
    for (uint32_t idx : l.idx) dst.idx.push_back(base + idx);
}

// Appends a vintage 10-petal scalloped translucent crystal floral reflector cup (watertight CCW outer + inner faces).
void appendFloralReflectorCup(prim::Geometry& dst, float coreY) {
    constexpr int kPetals = 10;
    constexpr int kSegs = kPetals * 2;  // alternating petal peak & valley
    struct RingSpec {
        float rBase, rAmp, yBase, yAmp;
    };
    const RingSpec rings[4] = {
        {0.20f, 0.00f, 0.00f, 0.00f},
        {0.35f, 0.04f, 0.11f, 0.03f},
        {0.52f, 0.07f, 0.25f, 0.06f},
        {0.62f, 0.11f, 0.40f, 0.10f},
    };
    auto evalRing = [&](int ringIdx, int segIdx, float insetR, float insetY, float& ridgeOut) -> vec3 {
        const float th = 2.0f * kPi * static_cast<float>(segIdx) / kSegs;
        const float sc = 0.5f + 0.5f * std::cos(static_cast<float>(segIdx) * kPetals * (2.0f * kPi / kSegs));
        ridgeOut = sc;
        const auto& rs = rings[ringIdx];
        const float r = std::max(0.14f, rs.rBase + rs.rAmp * sc - insetR);
        const float y = rs.yBase + rs.yAmp * sc + insetY;
        return {r * std::sin(th), y, r * std::cos(th)};
    };

    // Build a continuous 9-row closed profile: outer (0..3) -> rim -> inner (3..0) so CCW winding is outward everywhere.
    struct RowCfg {
        int ring;
        float insetR, insetY;
    };
    const RowCfg rows[8] = {
        {0, 0.0f, 0.0f},    {1, 0.0f, 0.0f},    {2, 0.0f, 0.0f},    {3, 0.0f, 0.0f},
        {3, 0.035f, 0.02f}, {2, 0.035f, 0.02f}, {1, 0.030f, 0.02f}, {0, 0.015f, 0.02f},
    };
    const uint32_t base = static_cast<uint32_t>(dst.verts.size());
    const uint32_t stride = static_cast<uint32_t>(kSegs + 1);
    std::vector<vec3> grid(8 * stride);
    std::vector<float> ridges(8 * stride);
    for (int r = 0; r < 8; ++r) {
        for (int i = 0; i <= kSegs; ++i) {
            grid[r * stride + i] = evalRing(rows[r].ring, i, rows[r].insetR, rows[r].insetY, ridges[r * stride + i]);
        }
    }
    for (int r = 0; r < 8; ++r) {
        const int rPrev = std::max(0, r - 1);
        const int rNext = std::min(7, r + 1);
        for (int i = 0; i <= kSegs; ++i) {
            const int iPrev = (i == 0) ? (kSegs - 1) : (i - 1);
            const int iNext = (i == kSegs) ? 1 : (i + 1);
            const vec3 p = grid[r * stride + i];
            const vec3 tU = grid[r * stride + iNext] - grid[r * stride + iPrev];
            const vec3 tV = grid[rNext * stride + i] - grid[rPrev * stride + i];
            vec3 n = glm::cross(tU, tV);
            const float nl = glm::length(n);
            n = nl > 1e-5f ? n / nl : vec3(0, 1, 0);
            dst.verts.push_back({p, n, {2.0f, ridges[r * stride + i]}, {p.x, p.y, p.z, coreY}});
        }
    }
    for (int r = 0; r < 7; ++r) {
        for (uint32_t i = 0; i < static_cast<uint32_t>(kSegs); ++i) {
            const uint32_t a = base + static_cast<uint32_t>(r) * stride + i;
            const uint32_t b = a + 1, c = a + stride, d = c + 1;
            dst.idx.insert(dst.idx.end(), {a, b, d, a, d, c});
        }
    }
}

// Builds a physical 3D Christmas light bulb prototype (socket + glass envelope + optional floral reflector cup).
prim::Geometry makeBulbProto(TreeBulbMesh kind) {
    prim::Geometry g;
    if (kind == TreeBulbMesh::ClassicMini || kind == TreeBulbMesh::FloralCrown) {
        // Molded dark forest-green PVC socket with rounded upper rim shoulder (y in [-0.82, 0.02])
        appendBulbLathe(g,
                        {{0.0f, -0.82f}, {0.14f, -0.82f}, {0.165f, -0.22f}, {0.22f, -0.14f},
                         {0.23f, -0.02f}, {0.175f, 0.02f}, {0.13f, 0.02f}},
                        10, 0.0f, 0.30f);
        // Tapered translucent glass mini-bulb with pinched top glass pip (y in [0.00, 1.08])
        appendBulbLathe(g,
                        {{0.135f, 0.00f}, {0.178f, 0.09f}, {0.186f, 0.36f}, {0.165f, 0.68f},
                         {0.105f, 0.87f}, {0.048f, 0.94f}, {0.070f, 0.99f}, {0.055f, 1.05f}, {0.0f, 1.08f}},
                        10, 1.0f, 0.30f);
        if (kind == TreeBulbMesh::FloralCrown) appendFloralReflectorCup(g, 0.30f);
    } else if (kind == TreeBulbMesh::ClusterLed) {
        // Slim dark heat-shrink stalk collar + domed micro-LED emitter (Ref 1)
        appendBulbLathe(g, {{0.0f, -0.58f}, {0.16f, -0.58f}, {0.175f, 0.02f}, {0.145f, 0.05f}}, 8, 0.0f, 0.28f);
        appendBulbLathe(g,
                        {{0.145f, 0.03f}, {0.195f, 0.16f}, {0.205f, 0.34f}, {0.165f, 0.50f},
                         {0.095f, 0.59f}, {0.0f, 0.64f}},
                        8, 1.0f, 0.28f);
    } else {  // MicroDrop: compact crimp sleeve + bright teardrop LED bead on thin draping/fairy wire (Ref 2)
        appendBulbLathe(g, {{0.0f, -0.28f}, {0.125f, -0.28f}, {0.145f, 0.02f}, {0.115f, 0.04f}}, 8, 0.0f, 0.30f);
        appendBulbLathe(g,
                        {{0.115f, 0.02f}, {0.195f, 0.15f}, {0.205f, 0.35f}, {0.155f, 0.54f},
                         {0.075f, 0.66f}, {0.0f, 0.72f}},
                        8, 1.0f, 0.30f);
    }
    return g;
}

BulbInstance makeBulbInstance(const vec3& collarPos, const vec3& dir, float scale, float roll, const vec3& srgbColor,
                              float phase, float freq, float cascadeOrder, int channel, int section,
                              bool seriesRedTip, bool parallelRedTip, float glowGain) {
    const vec3 y = glm::normalize(dir);
    const vec3 ref = std::abs(y.y) < 0.92f ? vec3(0, 1, 0) : vec3(1, 0, 0);
    const vec3 x0 = glm::normalize(glm::cross(ref, y));
    const vec3 z0 = glm::cross(x0, y);
    const float cr = std::cos(roll), sr = std::sin(roll);
    const vec3 c0 = (x0 * cr + z0 * sr) * scale;
    const vec3 c1 = y * scale;
    const vec3 c2 = (-x0 * sr + z0 * cr) * scale;
    const int packed = (channel & 3) | ((section & 3) << 2) | (seriesRedTip ? 16 : 0) | (parallelRedTip ? 32 : 0);
    BulbInstance inst;
    inst.row0 = {c0.x, c1.x, c2.x, collarPos.x};
    inst.row1 = {c0.y, c1.y, c2.y, collarPos.y};
    inst.row2 = {c0.z, c1.z, c2.z, collarPos.z};
    inst.colorPhase = {srgbColor.r, srgbColor.g, srgbColor.b, phase};
    inst.anim = {freq, cascadeOrder, static_cast<float>(packed), glowGain};
    return inst;
}

}  // namespace

const char* topperName(TreeTopper t) {
    static const char* kNames[] = {"star", "snowflake", "spire", "ribbon star"};
    const auto i = static_cast<size_t>(t);
    return i < 4 ? kNames[i] : "star";
}

const char* lightStyleName(TreeLightStyle s) {
    static const char* kNames[] = {"string", "fairy", "cluster", "cascade"};
    const auto i = static_cast<size_t>(s);
    return i < 4 ? kNames[i] : "string";
}

const char* blinkPatternName(TreeBlinkPattern p) {
    static const char* kNames[] = {"combination", "waves",        "sequential",      "slo-glo",
                                   "chasing",     "slow fade",    "twinkle",         "steady",
                                   "red-tip",     "red-tip rand", "thermal flasher", "marquee"};
    const auto i = static_cast<size_t>(p);
    return i < 12 ? kNames[i] : "combination";
}

bool parseBlinkPattern(const std::string& id, TreeBlinkPattern& out) {
    if (id == "combination") { out = TreeBlinkPattern::Combination; return true; }
    if (id == "waves") { out = TreeBlinkPattern::InWaves; return true; }
    if (id == "sequential") { out = TreeBlinkPattern::Sequential; return true; }
    if (id == "slo_glo") { out = TreeBlinkPattern::SloGlo; return true; }
    if (id == "chasing") { out = TreeBlinkPattern::ChasingFlash; return true; }
    if (id == "slow_fade") { out = TreeBlinkPattern::SlowFade; return true; }
    if (id == "twinkle") { out = TreeBlinkPattern::TwinkleFlash; return true; }
    if (id == "steady") { out = TreeBlinkPattern::SteadyOn; return true; }
    if (id == "red_tip") { out = TreeBlinkPattern::RedTipSeries; return true; }
    if (id == "red_tip_parallel") { out = TreeBlinkPattern::RedTipParallel; return true; }
    if (id == "thermal_flasher") { out = TreeBlinkPattern::ThermalFlasher; return true; }
    if (id == "marquee") { out = TreeBlinkPattern::MarqueeChaser; return true; }
    return false;
}

namespace {
float fractf(float x) { return x - std::floor(x); }
float smoothstepf(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
// Authentic incandescent filament thermal response: fast surge on contact close, warm amber exponential cool-down on break.
float incandescentPulse(float cyc, float duty, float& warmthOut) {
    if (cyc < duty) {
        const float rise = smoothstepf(0.0f, 0.055f, cyc);
        warmthOut = (1.0f - rise) * 0.55f;
        return rise;
    }
    const float decay = std::exp(-(cyc - duty) * 14.0f);
    warmthOut = std::clamp(decay * 1.45f, 0.0f, 1.0f);
    return decay;
}
}  // namespace

float evalTreeBlink(TreeBlinkPattern pat, float time, int channel, int section, float strandU, float phase, float freq,
                    bool parallelFlasher, float* outWarmth) {
    static constexpr TreeBlinkPattern kComboSeq[11] = {
        TreeBlinkPattern::InWaves,        TreeBlinkPattern::SloGlo,        TreeBlinkPattern::Sequential,
        TreeBlinkPattern::ChasingFlash,   TreeBlinkPattern::TwinkleFlash,  TreeBlinkPattern::RedTipSeries,
        TreeBlinkPattern::MarqueeChaser,  TreeBlinkPattern::SlowFade,      TreeBlinkPattern::RedTipParallel,
        TreeBlinkPattern::ThermalFlasher, TreeBlinkPattern::SteadyOn,
    };
    TreeBlinkPattern p = pat;
    if (p == TreeBlinkPattern::Combination) {
        const int idx = static_cast<int>(std::floor(std::max(0.0f, time) / 10.0f)) % 11;
        p = kComboSeq[idx];
    }
    const int ch = channel & 3;
    const int sec = section & 3;
    float warmth = 0.0f;
    float v = 1.0f;

    switch (p) {
    case TreeBlinkPattern::InWaves: {
        const float w = 0.5f + 0.5f * std::sin(time * 2.6f - ch * 1.5707963f - strandU * 6.2831853f);
        v = 0.08f + 0.92f * (w * w);
        break;
    }
    case TreeBlinkPattern::Sequential: {
        const float cyc = fractf(time * 0.28f) * 8.0f;
        if (cyc < 4.0f) v = smoothstepf(static_cast<float>(ch) - 0.14f, static_cast<float>(ch) + 0.14f, cyc);
        else v = 1.0f - smoothstepf(static_cast<float>(ch + 4) - 0.14f, static_cast<float>(ch + 4) + 0.14f, cyc);
        v = 0.05f + 0.95f * v;
        break;
    }
    case TreeBlinkPattern::SloGlo: {
        const float w = 0.5f + 0.5f * std::sin(time * 1.5f + ((ch & 1) ? kPi : 0.0f));
        v = 0.06f + 0.94f * (w * w);
        break;
    }
    case TreeBlinkPattern::ChasingFlash: {
        const float macro = fractf(time * 0.22f);
        if (macro < 0.68f) {
            const float step = time * 5.8f;
            const int cur = static_cast<int>(std::floor(step)) & 3;
            const int prev = (cur + 3) & 3;
            const float f = fractf(step);
            if (ch == cur) v = 1.0f;
            else if (ch == prev) v = std::max(0.06f, std::exp(-f * 5.0f));
            else v = 0.06f;
        } else {
            const int tog = static_cast<int>(std::floor(time * 7.5f)) & 1;
            v = ((ch & 1) == tog) ? 1.0f : 0.08f;
        }
        break;
    }
    case TreeBlinkPattern::SlowFade: {
        const float w = 0.5f + 0.5f * std::sin(time * 1.15f);
        v = 0.04f + 0.96f * (w * w);
        break;
    }
    case TreeBlinkPattern::TwinkleFlash: {
        const float chBurst = std::pow(0.5f + 0.5f * std::sin(time * 4.8f + ch * 1.5707963f), 3.0f);
        const float spark = std::pow(0.5f + 0.5f * std::sin(time * (freq * 1.85f) + phase), 4.0f);
        v = 0.12f + 0.88f * std::max(chBurst * 0.72f, spark);
        break;
    }
    case TreeBlinkPattern::SteadyOn:
        v = 0.96f + 0.04f * std::sin(time * 1.2f + phase);
        break;
    case TreeBlinkPattern::RedTipSeries: {
        static constexpr float kPeriods[4] = {1.93f, 2.37f, 2.79f, 3.17f};
        static constexpr float kDuties[4] = {0.58f, 0.54f, 0.62f, 0.56f};
        static constexpr float kOffsets[4] = {0.11f, 0.43f, 0.71f, 0.27f};
        const float cyc = fractf(time / kPeriods[sec] + kOffsets[sec]);
        v = incandescentPulse(cyc, kDuties[sec], warmth);
        break;
    }
    case TreeBlinkPattern::RedTipParallel: {
        if (!parallelFlasher) {
            v = 0.95f + 0.05f * std::sin(time * 1.3f + phase);
        } else {
            // Unsynchronized organic thermal bimetallic period per red-tip bulb (1.2s..2.8s)
            const float period = 1.25f + 0.42f * std::clamp(freq - 1.0f, 0.0f, 4.0f);
            const float cyc = fractf(time / period + phase * (0.5f / kPi));
            const float duty = 0.46f + 0.14f * std::sin(phase * 3.1f);
            v = incandescentPulse(cyc, duty, warmth);
        }
        break;
    }
    case TreeBlinkPattern::ThermalFlasher: {
        const float cyc = fractf(time / 1.65f);
        v = incandescentPulse(cyc, 0.56f, warmth);
        break;
    }
    case TreeBlinkPattern::MarqueeChaser: {
        const int circ = ch % 3;
        const float step = time * 3.8f;
        const int active = static_cast<int>(std::floor(step)) % 3;
        const int prev = (active + 2) % 3;
        const float f = fractf(step);
        if (circ == active) {
            const float rise = smoothstepf(0.0f, 0.14f, f);
            warmth = (1.0f - rise) * 0.45f;
            v = 0.10f + 0.90f * rise;
        } else if (circ == prev) {
            const float tail = std::exp(-f * 4.5f);
            warmth = std::clamp(tail * 1.2f, 0.0f, 1.0f);
            v = 0.04f + 0.85f * tail;
        } else {
            v = 0.03f;
        }
        break;
    }
    default:
        break;
    }
    if (outWarmth) *outWarmth = warmth;
    return std::clamp(v, 0.0f, 1.0f);
}

float GeneratedTree::canopyRadiusAt(float y) const {
    const float t = std::clamp((y - baseY) / std::max(height, 1.0f), 0.0f, 1.0f);
    return std::max(1.8f, baseRadius * std::pow(1.0f - t, 0.92f));
}

GeneratedTree generateChristmasTree(const TreeGenParams& params, std::mt19937& rng) {
    GeneratedTree tree;
    tree.seed = rng();
    const bool hi = params.highDetail;
    const float dens = std::clamp(params.ornamentDensity, 0.4f, 1.6f);

    tree.theme = buildTheme(params.themeName, params.adaptiveAccentSrgb, rng);
    tree.topper = static_cast<TreeTopper>(ri(rng, 0, static_cast<int>(TreeTopper::Count) - 1));

    if (params.lightStyleName == "string") tree.lightStyle = TreeLightStyle::String;
    else if (params.lightStyleName == "fairy") tree.lightStyle = TreeLightStyle::Fairy;
    else if (params.lightStyleName == "cluster") tree.lightStyle = TreeLightStyle::Cluster;
    else if (params.lightStyleName == "cascade") tree.lightStyle = TreeLightStyle::Cascade;
    else tree.lightStyle = static_cast<TreeLightStyle>(ri(rng, 0, static_cast<int>(TreeLightStyle::Count) - 1));

    if (!parseBlinkPattern(params.blinkPatternName, tree.blinkPattern)) {
        tree.blinkPattern =
            static_cast<TreeBlinkPattern>(ri(rng, 0, static_cast<int>(TreeBlinkPattern::Count) - 1));
    }

    // Roll one of 3 distinct silhouettes so every generated tree has its own posture.
    const int sil = ri(rng, 0, 2);
    float conePow = 0.94f;
    float droopFactor = 0.24f;
    if (sil == 0) {
        tree.silhouetteName = "alpine spruce";
        tree.height = rf(rng, 92.0f, 104.0f);
        tree.baseRadius = rf(rng, 27.0f, 32.0f);
        conePow = 0.88f;
        droopFactor = 0.30f;
    } else if (sil == 1) {
        tree.silhouetteName = "classic fir";
        tree.height = rf(rng, 84.0f, 94.0f);
        tree.baseRadius = rf(rng, 34.0f, 40.0f);
        conePow = 0.96f;
        droopFactor = 0.22f;
    } else {
        tree.silhouetteName = "tiered pine";
        tree.height = rf(rng, 86.0f, 96.0f);
        tree.baseRadius = rf(rng, 32.0f, 38.0f);
        conePow = 1.06f;
        droopFactor = 0.16f;
    }
    tree.baseY = -tree.height * 0.46f;
    tree.trunkBaseR = rf(rng, 3.6f, 4.5f);
    const float topY = tree.baseY + tree.height;
    tree.topperPos = {0.0f, topY + 3.2f, 0.0f};

    auto radiusAtFrac = [&](float f) {
        return std::max(2.2f, tree.baseRadius * std::pow(std::clamp(1.0f - f, 0.0f, 1.0f), conePow));
    };

    // ------------------------------------------------------------------------- 1. Trunk & Foliage Boughs
    const int needleDetail = std::clamp(params.needleDetail, 0, 3);
    const bool useNeedles = hi && needleDetail > 0;
    {
        MatProps bark{hexColor(useNeedles ? 0x2c1b10 : 0x4a311e), 0.95f, 0.0f, 0.0f};
        const prim::Geometry trunk = makeFrustum(tree.trunkBaseR, 0.65f, tree.height + 9.0f, hi ? 12 : 8, true, true);
        stamp(tree.foliage, trunk, T(0, tree.baseY + tree.height * 0.5f - 3.5f, 0), bark);
    }

    const int tiers = hi ? ri(rng, 12, 15) : ri(rng, 9, 11);
    const vec3 pineDark = hexColor(0x0b2615);
    const vec3 pineMid = hexColor(0x164424);
    const vec3 pineBright = hexColor(0x225a2e);
    const vec3 snowCol = hexColor(0xe2ecf6);
    const float flock = tree.theme.snowFlock;

    struct BranchTip {
        vec3 base, mid, tip;
        float angle;
        float tierFrac;
        int tier;
    };
    std::vector<BranchTip> tips;
    tips.reserve(static_cast<size_t>(tiers) * 14);

    // Reserve two generous interior fly-through corridors between tiers.
    const int corridorTierA = std::max(2, tiers / 4);
    const int corridorTierB = std::max(corridorTierA + 2, tiers * 5 / 9);

    if (useNeedles) {
        const int needlesPerShoot = needleDetail == 1 ? 44 : needleDetail == 2 ? 56 : 72;
        tree.needlesPerShoot = static_cast<size_t>(needlesPerShoot);
        tree.needleProto = makeNeedleShootMesh(needlesPerShoot);
        tree.needleShoots.reserve(needleDetail == 1 ? 3000 : needleDetail == 2 ? 5400 : 8800);
    }

    auto emitShoot = [&](const vec3& origin, const vec3& dir, float len, float branchFrac, float tierFrac) {
        tree.needleShoots.push_back(makeShootInstance(origin, dir, len, rf(rng, 0.0f, 2.0f * kPi), branchFrac, flock,
                                                      rf(rng, 0.0f, 1.0f), tierFrac));
    };

    for (int ti = 0; ti < tiers; ++ti) {
        const float f = static_cast<float>(ti) / static_cast<float>(tiers);
        const float yTier = tree.baseY + 4.5f + f * (tree.height - 9.0f);
        const float tierR = radiusAtFrac(f) * rf(rng, 0.93f, 1.07f);
        const int branches = std::max(5, static_cast<int>(std::lround((hi ? 13.0f : 9.0f) * (1.0f - f * 0.55f))));
        const float tierSpin = ti * 2.39996f + rf(rng, -0.15f, 0.15f);

        if (ti == corridorTierA || ti == corridorTierB) {
            const float nextY = tree.baseY + 4.5f + ((ti + 1.0f) / tiers) * (tree.height - 9.0f);
            tree.corridors.push_back({(yTier + nextY) * 0.5f, tree.trunkBaseR * (1.0f - f * 0.7f) + 4.5f, tierR * 0.78f});
        }

        for (int bi = 0; bi < branches; ++bi) {
            const float ang = tierSpin + (2.0f * kPi * bi / branches) + rf(rng, -0.14f, 0.14f);
            const vec3 radDir(std::cos(ang), 0.0f, std::sin(ang));
            const vec3 sideDir(-radDir.z, 0.0f, radDir.x);
            const float len = tierR * rf(rng, 0.86f, 1.08f);
            const float droop = len * droopFactor * (1.0f - f * 0.45f);
            const float trunkR = tree.trunkBaseR * (1.0f - f * 0.82f);

            const vec3 p0 = radDir * (trunkR * 0.7f) + vec3(0, yTier, 0);
            const vec3 pMid = radDir * (len * 0.55f) + vec3(0, yTier - droop * 0.45f, 0);
            const vec3 pTip = radDir * len + vec3(0, yTier - droop + len * 0.07f, 0);

            if (useNeedles) {
                // Curved 2-segment woody primary bough stem (deep dark bark blends into interior shadow)
                const float stemR0 = std::max(0.20f, 0.44f * (1.0f - f * 0.62f));
                const float stemR1 = stemR0 * 0.55f;
                const MatProps barkM{hexColor(0x2c1b10), 0.95f, 0.0f, 0.0f};
                stamp(tree.foliage, shapes().cyl8, segmentTransform(p0, pMid, stemR0), barkM);
                stamp(tree.foliage, shapes().cyl8, segmentTransform(pMid, pTip, stemR1), barkM);

                // Quadratic Bezier branch curve: natural graceful droop + subtle tip upsweep.
                auto branchPt = [&](float u) {
                    const float om = 1.0f - u;
                    return om * om * p0 + 2.0f * om * u * pMid + u * u * pTip;
                };
                auto branchTan = [&](float u) {
                    const vec3 d = 2.0f * (1.0f - u) * (pMid - p0) + 2.0f * u * (pTip - pMid);
                    const float dl = glm::length(d);
                    return dl > 1e-4f ? d / dl : radDir;
                };

                const float nodeStep = needleDetail == 1 ? 4.4f : needleDetail == 2 ? 3.2f : 2.35f;
                const int nodes = std::max(3, static_cast<int>(len / nodeStep));
                const float tierScale = 1.0f - f * 0.24f;
                for (int ni = 0; ni < nodes; ++ni) {
                    // Start close to trunk (u=0.05) so no bare wooden pegs show between inner boughs.
                    const float u = 0.05f + 0.90f * (static_cast<float>(ni) + 0.35f) / static_cast<float>(nodes);
                    const vec3 bp = branchPt(u);
                    const vec3 bt = branchTan(u);
                    const float shootLen = rf(rng, 4.5f, 5.7f) * tierScale * (0.86f + 0.24f * (1.0f - u));

                    // Central stem shoot hugging the primary bough
                    emitShoot(bp - bt * 0.5f, glm::normalize(bt + vec3(0, 0.10f + f * 0.14f, 0)), shootLen * 1.05f, u, f);

                    // Paired lateral shoots fanning forward & outward along both sides of the bough
                    const float latSpread = rf(rng, 0.65f, 0.92f) * (1.05f - 0.35f * u);
                    for (float side : {-1.0f, 1.0f}) {
                        const vec3 latDir = glm::normalize(
                            bt + sideDir * (side * latSpread) + vec3(0, rf(rng, -0.10f, 0.22f) + f * 0.12f, 0));
                        const float latLen = shootLen * rf(rng, 0.88f, 1.15f);
                        emitShoot(bp, latDir, latLen, std::min(1.0f, u + 0.10f), f);

                        // Secondary fork shoot branching off outer lateral twigs for feathery spruce fullness
                        if (needleDetail >= 2 && len > 8.0f && (needleDetail == 3 || (ni & 1) == 0 || u > 0.45f)) {
                            const vec3 forkOrigin = bp + latDir * (latLen * 0.56f);
                            const vec3 forkDir = glm::normalize(
                                latDir + bt * 0.48f + sideDir * (side * rf(rng, 0.18f, 0.45f)) +
                                vec3(0, rf(rng, 0.04f, 0.22f), 0));
                            emitShoot(forkOrigin, forkDir, latLen * rf(rng, 0.72f, 0.88f),
                                      std::min(1.0f, u + 0.18f), f);
                        }
                    }

                    // Upward frost-catching shoot on upper bough face (and downward fill shoot on ultra)
                    if (needleDetail >= 2 || (ni & 1) == 0 || f > 0.60f) {
                        const vec3 upDir = glm::normalize(bt + vec3(0, rf(rng, 0.42f, 0.68f), 0) +
                                                          sideDir * rf(rng, -0.35f, 0.35f));
                        emitShoot(bp, upDir, shootLen * rf(rng, 0.74f, 0.94f), std::min(1.0f, u + 0.12f), f);
                    }
                    if (needleDetail >= 3 && u > 0.22f) {
                        const vec3 dnDir = glm::normalize(bt + vec3(0, rf(rng, -0.32f, -0.14f), 0) +
                                                          sideDir * rf(rng, -0.55f, 0.55f));
                        emitShoot(bp, dnDir, shootLen * rf(rng, 0.70f, 0.86f), u * 0.85f, f);
                    }
                }

                // Feathery 3-shoot terminal star tuft right at the branch tip
                const vec3 tipTan = branchTan(1.0f);
                const float tipLen = rf(rng, 4.0f, 5.0f) * tierScale;
                emitShoot(pTip - tipTan * 0.6f, glm::normalize(tipTan + vec3(0, 0.16f, 0)), tipLen, 1.0f, f);
                for (float side : {-1.0f, 1.0f}) {
                    const vec3 tDir = glm::normalize(tipTan + sideDir * (side * 0.52f) + vec3(0, 0.12f, 0));
                    emitShoot(pTip - tipTan * 0.8f, tDir, tipLen * 0.85f, 1.0f, f);
                }
            } else {
                // Woody inner branch stem
                stamp(tree.foliage, shapes().cyl8, segmentTransform(p0, pTip, std::max(0.22f, 0.55f * (1.0f - f * 0.6f))),
                      {hexColor(0x4a311e), 0.92f, 0.0f, 0.0f});

                // Multi-layered feathery pine bough sprays (slender layered fronds read much softer than chunky cones)
                const int sprigs = hi ? std::max(4, static_cast<int>(len / 4.8f)) : std::max(2, static_cast<int>(len / 8.5f));
                for (int si = 0; si < sprigs; ++si) {
                    const float u = (static_cast<float>(si) + 0.52f) / sprigs;
                    const vec3 sp = glm::mix(p0, pTip, u);
                    const float sprigLen = (4.6f + (1.0f - u) * 3.2f) * (1.0f - f * 0.36f);
                    const float sprigRad = sprigLen * 0.34f;
                    const vec3 baseCol = glm::mix(pineDark, glm::mix(pineMid, pineBright, u), u * 0.88f);
                    const vec3 col = glm::mix(baseCol, snowCol, flock * std::pow(u, 1.45f) * rf(rng, 0.45f, 1.0f));
                    MatProps needleM{col, 0.88f, 0.0f, 0.0f};

                    const vec3 aim = glm::normalize(pTip - p0 + vec3(0, 0.14f * sprigLen, 0));
                    stamp(tree.foliage, shapes().cone6, segmentTransform(sp - aim * 0.6f, sp + aim * sprigLen, sprigRad), needleM);
                    if (hi || (si & 1) == 0) {
                        for (float side : {-1.0f, 1.0f}) {
                            const vec3 sAim =
                                glm::normalize(aim + sideDir * (side * rf(rng, 0.55f, 0.78f)) + vec3(0, rf(rng, -0.05f, 0.16f), 0));
                            const vec3 sc2 = glm::mix(col, snowCol, flock * 0.38f);
                            stamp(tree.foliage, shapes().cone6,
                                  segmentTransform(sp, sp + sAim * (sprigLen * 0.82f), sprigRad * 0.72f),
                                  {sc2, 0.88f, 0.0f, 0.0f});
                        }
                    }
                    if (hi && (si % 2 == 0)) {
                        // Upward-feathered frost-catching needle shoot on upper bough face
                        const vec3 uAim = glm::normalize(aim + vec3(0, 0.48f, 0) + sideDir * rf(rng, -0.25f, 0.25f));
                        const vec3 scUp = glm::mix(pineBright, snowCol, flock * 0.72f);
                        stamp(tree.foliage, shapes().cone6,
                              segmentTransform(sp, sp + uAim * (sprigLen * 0.68f), sprigRad * 0.64f),
                              {scUp, 0.86f, 0.0f, 0.0f});
                    }
                }
            }
            tips.push_back({p0, pMid, pTip, ang, f, ti});
        }
    }
    // Layered evergreen crown tuft tapering naturally into the topper collar
    if (useNeedles) {
        const int crownRings = needleDetail == 1 ? 3 : 4;
        for (int r = 0; r < crownRings; ++r) {
            const float rf0 = static_cast<float>(r) / static_cast<float>(crownRings);
            const float cy = topY - 9.5f + rf0 * 6.5f;
            const int cnt = std::max(4, 8 - r);
            for (int ci = 0; ci < cnt; ++ci) {
                const float ca = ci * 2.0f * kPi / cnt + r * 0.6f;
                const float outW = glm::mix(0.75f, 0.28f, rf0);
                const vec3 dir = glm::normalize(vec3(std::cos(ca) * outW, glm::mix(0.45f, 0.92f, rf0), std::sin(ca) * outW));
                emitShoot({0.0f, cy, 0.0f}, dir, glm::mix(5.2f, 3.6f, rf0), 0.85f + 0.15f * rf0, 1.0f);
            }
        }
        emitShoot({0.0f, topY - 4.2f, 0.0f}, {0.0f, 1.0f, 0.0f}, 4.8f, 1.0f, 1.0f);
    } else {
        for (int ci = 0; ci < 5; ++ci) {
            const float ca = ci * 2.0f * kPi / 5.0f;
            const vec3 dir = glm::normalize(vec3(std::cos(ca) * 0.55f, 0.82f, std::sin(ca) * 0.55f));
            const vec3 c0(0.0f, topY - 6.8f, 0.0f);
            stamp(tree.foliage, shapes().cone6, segmentTransform(c0, c0 + dir * 7.5f, 2.2f),
                  {glm::mix(pineBright, snowCol, flock * 0.55f), 0.88f, 0.0f, 0.0f});
        }
        stamp(tree.foliage, shapes().cone6, T(0, topY - 2.2f, 0) * S(2.6f, 6.8f, 2.6f),
              {glm::mix(pineMid, snowCol, flock * 0.55f), 0.88f, 0.0f, 0.0f});
    }

    // ------------------------------------------------------------------------- 2. Topper, Skirt & Floating Presents
    addTopper(tree.ornaments, tree.glass, tree.topper, tree.topperPos, tree.theme);
    addFloatingSkirt(tree.ornaments, tree.baseY, tree.baseRadius, tree.theme, hi);

    // Measure the true lowest world Y across trunk, boughs, skirt, and needle shoots so floating presents
    // and their attached photo tags can never clip through the tree base at any bobbing peak or angle.
    float baseMinY = tree.baseY - 8.0f;
    for (const auto& v : tree.foliage.verts) baseMinY = std::min(baseMinY, v.pos.y);
    for (const auto& v : tree.ornaments.verts) baseMinY = std::min(baseMinY, v.pos.y);
    for (const auto& sh : tree.needleShoots) {
        const vec3 orig(sh.row0.w, sh.row1.w, sh.row2.w);
        const vec3 axis(sh.row0.y, sh.row1.y, sh.row2.y);
        const float len = glm::length(axis);
        baseMinY = std::min(baseMinY, std::min(orig.y, orig.y + axis.y) - len * 0.38f);
    }
    tree.baseMinY = baseMinY;
    addPresents(tree, tree.theme, rng, hi, baseMinY);

    // ------------------------------------------------------------------------- 3. Garlands (Continuous Ribbon, Tinsel, Beads, Popcorn)
    const int turns = hi ? ri(rng, 6, 8) : ri(rng, 4, 6);
    const int samplesPerTurn = hi ? 44 : 22;
    const int totalSteps = turns * samplesPerTurn;
    // Smooth cosine catenary drape (zero sharp V-cusps!)
    auto spiralPoint = [&](float t, float angleOffset, float radMult, float sagAmp) {
        const float y = tree.baseY + 6.5f + t * (tree.height - 13.5f);
        const float a = angleOffset + t * turns * 2.0f * kPi;
        const float r = radiusAtFrac(t) * radMult;
        const float sag = 0.5f * (1.0f - std::cos(t * turns * 6.0f * kPi)) * sagAmp;
        return vec3(std::cos(a) * r, y - sag, std::sin(a) * r);
    };

    // Roll 2-3 complementary garlands per tree so every tree has a distinct dressing style
    const bool useTinsel = rf(rng, 0.0f, 1.0f) < 0.72f;
    const bool useBeads = rf(rng, 0.0f, 1.0f) < 0.75f;
    const bool usePopcorn = tree.theme.name == "woodland" || tree.theme.name == "classic" || rf(rng, 0.0f, 1.0f) < 0.45f;
    const bool useRibbon = rf(rng, 0.0f, 1.0f) < 0.72f;

    if (useTinsel) {
        MatProps tinselM{tree.theme.metal, 0.16f, 0.94f, 0.44f};  // shimmering metallic micro-glitter
        std::vector<vec3> pts;
        std::vector<float> rads;
        pts.reserve(static_cast<size_t>(totalSteps) + 1);
        rads.reserve(static_cast<size_t>(totalSteps) + 1);
        for (int i = 0; i <= totalSteps; ++i) {
            const float t = 0.02f + 0.92f * static_cast<float>(i) / totalSteps;
            const vec3 p = spiralPoint(t, 0.0f, 0.96f, 1.6f);
            pts.push_back(p);
            rads.push_back(0.38f * (1.0f - t * 0.35f) * (0.85f + 0.18f * std::sin(i * 1.9f)));
            // Delicate vertical lametta fringe droplets along the strand
            if (hi && i > 0 && (i % 4 == 0)) {
                const float drop = rf(rng, 1.5f, 2.9f) * (1.0f - t * 0.3f);
                stamp(tree.ornaments, shapes().cyl8, segmentTransform(p, p - vec3(0, drop, 0), 0.065f), tinselM);
            }
        }
        addContinuousTube(tree.ornaments, pts, rads, hi ? 7 : 5, tinselM);
    }
    if (useBeads) {
        MatProps beadM{tree.theme.secondary, 0.12f, 0.90f, 0.0f};
        MatProps wireM{tree.theme.metal, 0.25f, 0.90f, 0.0f};
        std::vector<vec3> pts;
        std::vector<float> rads;
        const int nBeads = static_cast<int>(totalSteps * 1.15f);
        pts.reserve(static_cast<size_t>(nBeads));
        rads.reserve(static_cast<size_t>(nBeads));
        for (int i = 0; i < nBeads; ++i) {
            const float t = 0.03f + 0.90f * static_cast<float>(i) / std::max(1, nBeads - 1);
            const vec3 p = spiralPoint(t, 2.1f, 0.93f, 1.9f);
            pts.push_back(p);
            rads.push_back(0.08f);
            const float r = (i % 3 == 0 ? 0.54f : 0.33f) * (1.0f - t * 0.25f);
            stamp(tree.ornaments, hi ? shapes().sphereLo : shapes().sphereTiny, T(p) * S(r), beadM);
        }
        addContinuousTube(tree.ornaments, pts, rads, 4, wireM);
    }
    if (usePopcorn) {
        MatProps popM{hexColor(0xf6ecd4), 0.90f, 0.0f, 0.0f};
        MatProps berryM{hexColor(0xb81020), 0.16f, 0.06f, 0.0f};
        MatProps twineM{hexColor(0xc8b490), 0.92f, 0.0f, 0.0f};
        std::vector<vec3> pts;
        std::vector<float> rads;
        const int nPop = static_cast<int>(totalSteps * 1.05f);
        pts.reserve(static_cast<size_t>(nPop));
        rads.reserve(static_cast<size_t>(nPop));
        for (int i = 0; i < nPop; ++i) {
            const float t = 0.04f + 0.88f * static_cast<float>(i) / std::max(1, nPop - 1);
            const vec3 p = spiralPoint(t, 4.1f, 0.89f, 2.1f);
            pts.push_back(p);
            rads.push_back(0.06f);
            const auto& kernelSph = hi ? shapes().sphereLo : shapes().sphereTiny;
            if (i % 4 == 0) {
                stamp(tree.ornaments, kernelSph, T(p) * S(0.36f), berryM);
            } else {
                // Organic multi-lobed puffy popcorn kernel
                stamp(tree.ornaments, kernelSph, T(p) * S(0.38f, 0.34f, 0.42f), popM);
                if (hi) {
                    stamp(tree.ornaments, shapes().sphereLo, T(p + vec3(0.20f, 0.12f, -0.10f)) * S(0.26f), popM);
                }
            }
        }
        addContinuousTube(tree.ornaments, pts, rads, 4, twineM);
    }
    if (useRibbon) {
        MatProps ribM{tree.theme.primary, 0.34f, 0.14f, 0.14f};
        MatProps edgeM{tree.theme.metal, 0.18f, 0.92f, 0.30f};
        const int rSteps = totalSteps + 1;
        std::vector<vec3> pts;
        std::vector<float> widths;
        pts.reserve(static_cast<size_t>(rSteps));
        widths.reserve(static_cast<size_t>(rSteps));
        for (int i = 0; i < rSteps; ++i) {
            const float t = 0.05f + 0.88f * static_cast<float>(i) / std::max(1, rSteps - 1);
            const vec3 cur = spiralPoint(t, 1.1f, 1.015f, 2.3f);
            pts.push_back(cur);
            widths.push_back(1.55f * (1.0f - t * 0.36f));
            if (i > 0 && (i % (samplesPerTurn / 2) == 0)) {
                addRibbonBow(tree.ornaments, cur + glm::normalize(vec3(cur.x, 0, cur.z)) * 0.45f,
                             1.75f * (1.0f - t * 0.28f), std::atan2(cur.x, cur.z), tree.theme.primary,
                             tree.theme.metal, hi);
            }
        }
        addContinuousRibbon(tree.ornaments, pts, widths, ribM, edgeM);
    }

    // ------------------------------------------------------------------------- 4. Ornaments & Photo Slots
    std::shuffle(tips.begin(), tips.end(), rng);
    const int wantPhotos = std::max(8, params.targetPhotos - static_cast<int>(tree.photoSlots.size()));
    const int wantSnowGlobes = hi ? ri(rng, 5, 7) : ri(rng, 3, 4);
    const int wantGarlandPhotos = std::min(wantPhotos / 4, hi ? 14 : 7);
    const int wantHangingPhotos = std::max(4, wantPhotos - wantSnowGlobes - wantGarlandPhotos);

    int placedHanging = 0, placedGlobes = 0;
    const size_t maxOrnaments = static_cast<size_t>(tips.size() * std::min(1.0f, 0.85f * dens));
    std::vector<std::pair<vec3, float>> placedItems;
    auto spotClear = [&](const vec3& pos, float rad) {
        for (const auto& [op, orad] : placedItems)
            if (glm::distance(pos, op) < rad + orad + 0.5f) return false;
        return true;
    };
    auto photoBoundR = [](TreePhotoSlot::Kind kind, float maxSize, float globeRadius) {
        if (kind == TreePhotoSlot::Kind::SnowGlobe && globeRadius > 0.1f) return globeRadius * 1.15f + 0.35f;
        if (kind == TreePhotoSlot::Kind::GarlandPolaroid) return maxSize * 0.74f + 0.95f;
        if (kind == TreePhotoSlot::Kind::PresentTag) return maxSize * 0.72f + 0.50f;
        return maxSize * 0.72f + 1.10f;  // HangingFrame / Medallion (frame pad + crown hanger + sway)
    };
    auto photoWorldPos = [&](const TreePhotoSlot& sl) {
        if (sl.presentIndex >= 0 && static_cast<size_t>(sl.presentIndex) < tree.presents.size())
            return tree.presents[static_cast<size_t>(sl.presentIndex)].basePos + sl.pos;
        return sl.pos;
    };
    // Strict photo-to-photo separation guard so framed ornaments, Polaroids, and snow globes
    // never spawn overlapping or clipping into one another at any aspect ratio or sway angle.
    constexpr float kPhotoMinGap = 1.25f;
    auto photoSpotClear = [&](const vec3& pos, float boundR) {
        for (const auto& sl : tree.photoSlots) {
            const float otherR = photoBoundR(sl.kind, sl.maxSize, sl.globeRadius);
            if (glm::distance(pos, photoWorldPos(sl)) < boundR + otherR + kPhotoMinGap) return false;
        }
        return true;
    };
    MatProps hookWire{tree.theme.metal, 0.20f, 0.92f, 0.0f};

    for (size_t i = 0; i < tips.size(); ++i) {
        const auto& b = tips[i];
        const vec3 outDir = glm::normalize(vec3(b.tip.x, 0.0f, b.tip.z));
        const float outYaw = std::atan2(outDir.x, outDir.z);
        const float scale = (1.0f - b.tierFrac * 0.34f);

        // 1) Mini snow globes resting atop sturdy lower/mid branches (with photo inside!)
        if (placedGlobes < wantSnowGlobes && b.tierFrac >= 0.06f && b.tierFrac <= 0.62f && (i % 3 == 0)) {
            const float gR = rf(rng, 2.8f, 3.6f) * scale;
            const vec3 gPos = glm::mix(b.mid, b.tip, 0.72f) + vec3(0, gR * 0.86f, 0);
            const vec3 slotPos = gPos + vec3(0, 0.05f * gR, 0);
            const float gBound = photoBoundR(TreePhotoSlot::Kind::SnowGlobe, gR * 1.24f, gR * 0.86f);
            if (!spotClear(gPos, gR) || !photoSpotClear(slotPos, gBound)) continue;
            placedItems.push_back({gPos, gR});
            // Turned wood & brass pedestal base + snowy floor mound
            stamp(tree.ornaments, shapes().cyl12, T(gPos + vec3(0, -gR * 0.92f, 0)) * S(gR * 0.78f, gR * 0.45f, gR * 0.78f),
                  {hexColor(0x4a2a16), 0.42f, 0.12f, 0.0f});
            stamp(tree.ornaments, shapes().ring, T(gPos + vec3(0, -gR * 0.72f, 0)) * S(gR * 0.76f, gR * 0.25f, gR * 0.76f),
                  {tree.theme.metal, 0.18f, 0.92f, 0.0f});
            stamp(tree.ornaments, shapes().sphereLo, T(gPos + vec3(0, -gR * 0.56f, 0)) * S(gR * 0.84f, gR * 0.30f, gR * 0.84f),
                  {hexColor(0xf0f6fc), 0.86f, 0.0f, 0.0f});
            // Translucent blown-glass dome
            stamp(tree.glass, hi ? shapes().sphereHi : shapes().sphereLo, T(gPos) * S(gR),
                  {hexColor(0xeaf5ff), 0.05f, 0.04f, 0.50f});

            TreePhotoSlot slot;
            slot.kind = TreePhotoSlot::Kind::SnowGlobe;
            slot.pos = slotPos;
            slot.normal = outDir;
            slot.yaw = outYaw;
            slot.maxSize = gR * 1.24f;
            slot.globeRadius = gR * 0.86f;
            slot.frameColor = tree.theme.metal;
            tree.photoSlots.push_back(slot);
            ++placedGlobes;
            continue;
        }

        // 2) Framed keepsake photo ornaments & medallions hanging from branch tips
        if (placedHanging < wantHangingPhotos && b.tierFrac <= 0.88f) {
            const bool medallion = (placedHanging % 3 == 0);
            const float fSize = rf(rng, 5.2f, 7.6f) * scale;
            const vec3 pPos = b.tip + outDir * (useNeedles ? 2.35f : 1.05f) + vec3(0, -(fSize * 0.54f + 0.7f), 0);
            const TreePhotoSlot::Kind fKind = medallion ? TreePhotoSlot::Kind::Medallion : TreePhotoSlot::Kind::HangingFrame;
            const float fBound = photoBoundR(fKind, fSize, 0.0f);
            if (!spotClear(pPos, fSize * 0.62f) || !photoSpotClear(pPos, fBound)) continue;
            placedItems.push_back({pPos, fSize * 0.68f});
            // Delicate metallic hanging hook connecting branch tip to top of frame
            stamp(tree.ornaments, shapes().cyl8,
                  segmentTransform(b.tip + outDir * (useNeedles ? 1.25f : 0.35f), pPos + vec3(0, fSize * 0.50f, 0), 0.07f),
                  hookWire);
            TreePhotoSlot slot;
            slot.kind = fKind;
            slot.pos = pPos;
            slot.normal = outDir;
            slot.yaw = outYaw + rf(rng, -0.25f, 0.25f);
            slot.tilt = rf(rng, -0.10f, 0.10f);
            slot.maxSize = fSize;
            slot.frameColor = (placedHanging % 4 == 0) ? hexColor(0x52301a) : tree.theme.metal;
            tree.photoSlots.push_back(slot);
            ++placedHanging;
            continue;
        }

        if (i >= maxOrnaments) continue;

        // 3) Sculpted procedural ornaments spanning the full catalog (hung cleanly below branch tips!)
        const vec3 hangPos = b.tip + vec3(0, -2.5f * scale, 0);
        if (!spotClear(hangPos, 2.0f * scale)) continue;
        placedItems.push_back({hangPos, 1.9f * scale});
        const int roll = ri(rng, 0, 17);
        if (roll <= 5) {
            // Baubles / globes (matte, glossy, metallic, glitter)
            const float br = rf(rng, 1.45f, 2.45f) * scale;
            const vec3 bPos = b.tip + vec3(0, -(br + 0.72f), 0);
            stamp(tree.ornaments, shapes().cyl8, segmentTransform(b.tip, bPos + vec3(0, br * 1.15f, 0), 0.06f), hookWire);
            addBauble(tree.ornaments, bPos, br, tree.theme, rng, hi);
        } else if (roll <= 7) {
            addFinial(tree.ornaments, hangPos, rf(rng, 1.55f, 2.25f) * scale, tree.theme, rng);
        } else if (roll <= 9) {
            addIcicle(tree.glass, tree.ornaments, b.tip, rf(rng, 1.6f, 2.5f) * scale, tree.theme);
        } else if (roll == 10) {
            const bool crystal = rf(rng, 0.0f, 1.0f) < 0.55f;
            if (crystal) addSnowflake(tree.glass, hangPos, rf(rng, 1.7f, 2.4f) * scale, outYaw, {hexColor(0xe6f4ff), 0.06f, 0.08f, 0.85f});
            else addSnowflake(tree.ornaments, hangPos, rf(rng, 1.7f, 2.4f) * scale, outYaw, {tree.theme.metal, 0.18f, 0.92f, 0.36f});
        } else if (roll == 11) {
            addCandyCane(tree.ornaments, b.tip + vec3(0, -0.4f, 0), rf(rng, 1.35f, 1.95f) * scale, outYaw, tree.theme);
        } else if (roll == 12) {
            addBell(tree.ornaments, hangPos, rf(rng, 1.4f, 2.0f) * scale, outYaw, tree.theme, rng);
        } else if (roll == 13) {
            addJingleBell(tree.ornaments, hangPos, rf(rng, 1.15f, 1.65f) * scale, tree.theme);
        } else if (roll == 14) {
            addOrigami(tree.ornaments, hangPos, rf(rng, 1.5f, 2.1f) * scale, outYaw, tree.theme, rng);
        } else if (roll == 15) {
            addHoneycomb(tree.ornaments, hangPos, rf(rng, 1.4f, 2.0f) * scale, tree.theme, rng);
        } else if (roll == 16) {
            addPinecone(tree.ornaments, glm::mix(b.mid, b.tip, 0.68f) + vec3(0, -1.2f, 0), rf(rng, 1.4f, 2.0f) * scale, flock);
        } else {
            addBotanical(tree.ornaments, hangPos, rf(rng, 1.5f, 2.1f) * scale, outYaw);
        }

        // Secondary inner-bough bauble so the interior fly-through sees glowing ornaments inside the tree too!
        if (hi && b.tierFrac < 0.72f && rf(rng, 0.0f, 1.0f) < 0.45f * dens) {
            addBauble(tree.ornaments, b.mid + vec3(0, -1.5f, 0), rf(rng, 1.2f, 1.9f) * scale, tree.theme, rng, false);
        }
    }

    // 4) Garland-clipped Polaroid keepsake photos spiraling around the tree (nudge along spiral to avoid overlaps)
    static constexpr float kGarlandNudges[] = {0.0f, 0.014f, -0.014f, 0.028f, -0.028f, 0.045f, -0.045f, 0.065f, -0.065f};
    for (int i = 0; i < wantGarlandPhotos; ++i) {
        const float baseT = 0.08f + 0.76f * (static_cast<float>(i) + 0.5f) / std::max(1, wantGarlandPhotos);
        const float pSizeBase = rf(rng, 4.8f, 6.4f);
        bool placed = false;
        // First prefer a spot clear of both photos and sculpted ornaments; fall back to strictly photo-clear.
        for (int pass = 0; pass < 2 && !placed; ++pass) {
            for (float dt : kGarlandNudges) {
                const float t = baseT + dt;
                if (t < 0.05f || t > 0.88f) continue;
                const vec3 p = spiralPoint(t, 1.1f, 1.03f, 2.2f);
                const vec3 outDir = glm::normalize(vec3(p.x, 0.0f, p.z));
                const vec3 candPos = p + outDir * (useNeedles ? 1.85f : 0.75f) + vec3(0, -1.8f, 0);
                const float pSize = pSizeBase * (1.0f - t * 0.25f);
                const float pBound = photoBoundR(TreePhotoSlot::Kind::GarlandPolaroid, pSize, 0.0f);
                if (!photoSpotClear(candPos, pBound)) continue;
                if (pass == 0 && !spotClear(candPos, pSize * 0.55f)) continue;
                TreePhotoSlot slot;
                slot.kind = TreePhotoSlot::Kind::GarlandPolaroid;
                slot.pos = candPos;
                slot.normal = outDir;
                slot.yaw = std::atan2(outDir.x, outDir.z) + rf(rng, -0.18f, 0.18f);
                slot.tilt = rf(rng, -0.12f, 0.12f);
                slot.maxSize = pSize;
                slot.frameColor = hexColor(0xf6f3ec);  // crisp Polaroid mat
                tree.photoSlots.push_back(slot);
                placedItems.push_back({candPos, pSize * 0.62f});
                placed = true;
                break;
            }
        }
    }

    // Trim or prune any pine-needle shoots whose outer tips would poke through a framed photo,
    // Polaroid, or glass snow-globe dome (keeps every photo face and dome crystal-clear!).
    if (useNeedles && !tree.needleShoots.empty()) {
        struct PhotoClearance {
            bool isSphere = false;
            vec3 center{0.0f};
            mat3 invRot{1.0f};
            vec3 halfExt{1.0f};
            float radius = 1.0f;
            float boundR = 1.0f;
        };
        std::vector<PhotoClearance> clearances;
        clearances.reserve(tree.photoSlots.size());
        for (const auto& sl : tree.photoSlots) {
            if (sl.presentIndex >= 0) continue;  // presents sit safely below baseMinY
            PhotoClearance c;
            c.center = sl.pos;
            if (sl.kind == TreePhotoSlot::Kind::SnowGlobe && sl.globeRadius > 0.1f) {
                c.isSphere = true;
                c.radius = sl.globeRadius * 1.14f + 0.42f;
                c.boundR = c.radius;
            } else {
                c.isSphere = false;
                c.invRot = glm::transpose(mat3(RY(sl.yaw) * RX(sl.tilt)));
                c.halfExt = {sl.maxSize * 0.56f + 0.45f, sl.maxSize * 0.58f + 0.55f, 0.85f};
                c.boundR = glm::length(c.halfExt);
            }
            clearances.push_back(c);
        }

        auto pointHits = [](const PhotoClearance& c, const vec3& pt, float pad) {
            const vec3 d = pt - c.center;
            if (c.isSphere) return glm::dot(d, d) < (c.radius + pad) * (c.radius + pad);
            const vec3 lp = c.invRot * d;
            return std::abs(lp.x) < c.halfExt.x + pad && std::abs(lp.y) < c.halfExt.y + pad &&
                   std::abs(lp.z) < c.halfExt.z + pad;
        };

        std::vector<NeedleShootInstance> kept;
        kept.reserve(tree.needleShoots.size());
        static constexpr float kSamples[] = {0.0f, 0.22f, 0.44f, 0.66f, 0.88f, 1.08f, 1.28f};
        for (NeedleShootInstance sh : tree.needleShoots) {
            const vec3 orig(sh.row0.w, sh.row1.w, sh.row2.w);
            const vec3 axis(sh.row0.y, sh.row1.y, sh.row2.y);
            const float L = glm::length(axis);
            if (L < 1e-4f) continue;
            const vec3 mid = orig + axis * 0.64f;

            bool keep = true;
            float maxScale = 1.0f;
            for (const auto& c : clearances) {
                const float maxD = c.boundR + L * 0.98f;
                const vec3 dm = mid - c.center;
                if (glm::dot(dm, dm) > maxD * maxD) continue;
                for (float s : kSamples) {
                    const float pad = (s < 0.05f ? 0.16f : 0.30f) * L;
                    if (pointHits(c, orig + axis * s, pad)) {
                        if (s <= 0.44f) {
                            keep = false;
                        } else {
                            maxScale = std::min(maxScale, (s - 0.16f) / 1.28f);
                            if (maxScale < 0.42f) keep = false;
                        }
                        break;
                    }
                }
                if (!keep) break;
            }
            if (!keep) continue;
            if (maxScale < 0.999f) {
                sh.row0 = vec4(vec3(sh.row0) * maxScale, sh.row0.w);
                sh.row1 = vec4(vec3(sh.row1) * maxScale, sh.row1.w);
                sh.row2 = vec4(vec3(sh.row2) * maxScale, sh.row2.w);
            }
            kept.push_back(sh);
        }
        tree.needleShoots = std::move(kept);
    }

    // ------------------------------------------------------------------------- 5. Tree Lights (4 Styles + UBO Clusters)
    auto pickBulbColor = [&](int idx) {
        if (tree.theme.warmWhiteOnly) return tree.theme.lightColors[0];
        return tree.theme.lightColors[idx % 4];
    };

    if (!hi) {
        // Raspberry Pi 5 path: lightweight billboard lights (unchanged for steady 30+ fps on VideoCore VII).
        if (tree.lightStyle == TreeLightStyle::String) {
            const int n = 210;
            const float lTurns = 9.0f;
            for (int i = 0; i < n; ++i) {
                const float t = 0.02f + 0.95f * static_cast<float>(i) / n;
                const float a = t * lTurns * 2.0f * kPi;
                const float r = radiusAtFrac(t) * rf(rng, 0.88f, 1.04f);
                const float y = tree.baseY + 4.5f + t * (tree.height - 8.0f) - std::abs(std::sin(a * 2.5f)) * 1.4f;
                const uint8_t ch = static_cast<uint8_t>(i & 3);
                const uint8_t sec = static_cast<uint8_t>(std::clamp(static_cast<int>(t * 4.0f), 0, 3));
                tree.bulbs.push_back({{std::cos(a) * r, y, std::sin(a) * r}, pickBulbColor(i), rf(rng, 1.05f, 1.45f),
                                      rf(rng, 0.0f, 2.0f * kPi), rf(rng, 1.4f, 3.2f), 1.0f - t, (i % 5 == 0), ch, sec,
                                      (i % 3 == 0)});
            }
        } else if (tree.lightStyle == TreeLightStyle::Fairy) {
            const int n = 380;
            for (int i = 0; i < n; ++i) {
                const float t = std::pow(rf(rng, 0.0f, 1.0f), 0.78f);
                const float y = tree.baseY + 4.0f + t * (tree.height - 6.0f);
                const float r = radiusAtFrac(t) * rf(rng, 0.42f, 1.02f);
                const float a = rf(rng, 0.0f, 2.0f * kPi);
                const vec3 c = glm::mix(hexColor(0xffe4aa), pickBulbColor(i), 0.25f);
                const uint8_t ch = static_cast<uint8_t>(i & 3);
                const uint8_t sec = static_cast<uint8_t>(std::clamp(static_cast<int>(t * 4.0f), 0, 3));
                tree.bulbs.push_back({{std::cos(a) * r, y, std::sin(a) * r}, c, rf(rng, 0.52f, 0.88f),
                                      rf(rng, 0.0f, 2.0f * kPi), rf(rng, 2.4f, 5.5f), 1.0f - t, (i % 6 == 0), ch, sec,
                                      (i % 3 == 0)});
            }
        } else if (tree.lightStyle == TreeLightStyle::Cluster) {
            const int n = 320;
            const float lTurns = 7.5f;
            for (int i = 0; i < n; ++i) {
                const float t = 0.03f + 0.93f * static_cast<float>(i) / n;
                const float a = t * lTurns * 2.0f * kPi;
                const float r = radiusAtFrac(t) * 0.92f;
                const float y = tree.baseY + 5.0f + t * (tree.height - 9.0f);
                const vec3 jitter(rf(rng, -1.6f, 1.6f), rf(rng, -1.4f, 1.4f), rf(rng, -1.6f, 1.6f));
                const uint8_t ch = static_cast<uint8_t>(i & 3);
                const uint8_t sec = static_cast<uint8_t>(std::clamp(static_cast<int>(t * 4.0f), 0, 3));
                tree.bulbs.push_back({vec3(std::cos(a) * r, y, std::sin(a) * r) + jitter, pickBulbColor(i),
                                      rf(rng, 0.78f, 1.22f), rf(rng, 0.0f, 2.0f * kPi), rf(rng, 1.8f, 4.2f), 1.0f - t,
                                      (i % 4 == 0), ch, sec, (i % 3 == 0)});
            }
        } else {
            const int strands = 13;
            const int perStrand = 20;
            for (int s = 0; s < strands; ++s) {
                const float baseA = (2.0f * kPi * s / strands) + rf(rng, -0.06f, 0.06f);
                const float twist = rf(rng, -0.25f, 0.25f);
                for (int k = 0; k < perStrand; ++k) {
                    const float u = static_cast<float>(k) / static_cast<float>(perStrand - 1);
                    const float f = 1.0f - u;
                    const float y = tree.baseY + 4.5f + f * (tree.height - 6.0f);
                    const float r = radiusAtFrac(f) * (1.03f + 0.05f * std::sin(u * kPi));
                    const float a = baseA + twist * u;
                    const uint8_t ch = static_cast<uint8_t>((s + k) & 3);
                    const uint8_t sec = static_cast<uint8_t>(s & 3);
                    tree.bulbs.push_back({{std::cos(a) * r, y, std::sin(a) * r}, pickBulbColor(s + (k / 4)),
                                          rf(rng, 0.70f, 1.12f), s * 0.45f, 3.0f, u, (k % 5 == 0), ch, sec,
                                          ((s + k) % 3 == 0)});
                }
            }
        }
    } else {
        // Desktop path: physical 3D glass bulbs, dark PVC sockets, vintage floral reflector cups,
        // and insulated / braided / draping / micro-wire cables matching real tree light strands.
        const MatProps wireDark{hexColor(0x132216), 0.42f, 0.05f, 0.0f};
        const MatProps wireMicro{tree.theme.metal, 0.22f, 0.90f, 0.0f};
        bool sectionHasRedTip[4] = {false, false, false, false};
        auto claimSeriesRedTip = [&](int sec, int idxInSec) {
            if (sec >= 0 && sec < 4 && !sectionHasRedTip[sec] && idxInSec >= 6) {
                sectionHasRedTip[sec] = true;
                return true;
            }
            return false;
        };

        if (tree.lightStyle == TreeLightStyle::String) {
            bool floral = rf(rng, 0.0f, 1.0f) < 0.50f;
            if (params.bulbStyleName == "floral") floral = true;
            else if (params.bulbStyleName == "mini") floral = false;
            if (const char* envB = std::getenv("IT_TREE_BULB_STYLE"); envB && *envB) {
                if (std::string(envB) == "floral") floral = true;
                else if (std::string(envB) == "mini") floral = false;
            }
            tree.bulbMeshKind = floral ? TreeBulbMesh::FloralCrown : TreeBulbMesh::ClassicMini;
            tree.bulbProto = makeBulbProto(tree.bulbMeshKind);

            const int n = 420;
            const float lTurns = 9.0f;
            std::vector<vec3> wirePts;
            std::vector<float> wireRads;
            wirePts.reserve(static_cast<size_t>(n));
            wireRads.reserve(static_cast<size_t>(n));
            tree.bulbInstances.reserve(static_cast<size_t>(n));
            const float radBase = useNeedles ? 1.005f : 0.965f;
            for (int i = 0; i < n; ++i) {
                const float t = 0.02f + 0.95f * static_cast<float>(i) / static_cast<float>(n - 1);
                const float a = t * lTurns * 2.0f * kPi;
                const float r = radiusAtFrac(t) * (radBase + 0.032f * std::sin(a * 3.0f + t * 11.0f));
                const float sag = 0.5f * (1.0f - std::cos(a * 5.0f)) * 1.15f;
                const float y = tree.baseY + 4.8f + t * (tree.height - 8.4f) - sag;
                const vec3 p(std::cos(a) * r, y, std::sin(a) * r);
                wirePts.push_back(p);
                wireRads.push_back(0.078f);

                const vec3 outDir = glm::normalize(vec3(p.x, 0.0f, p.z));
                const vec3 tangDir(-outDir.z, 0.0f, outDir.x);
                const vec3 bulbDir = glm::normalize(outDir * rf(rng, 0.62f, 0.95f) + vec3(0, rf(rng, 0.25f, 0.72f), 0) +
                                                    tangDir * rf(rng, -0.35f, 0.35f));
                const float sc = (floral ? rf(rng, 0.78f, 1.00f) : rf(rng, 0.76f, 0.96f)) * (1.0f - t * 0.24f);
                // Seat socket bottom (local y = -0.82) snugly onto the spiral wire.
                const vec3 collarPos = p + bulbDir * (0.76f * sc);
                const vec3 col = pickBulbColor(i);
                const float phase = rf(rng, 0.0f, 2.0f * kPi);
                const float freq = rf(rng, 1.4f, 3.2f);
                const int ch = i & 3;
                const int sec = std::clamp(static_cast<int>(t * 4.0f), 0, 3);
                const bool sRed = claimSeriesRedTip(sec, i % (n / 4));
                const bool pRed = (i % 3 == 0);
                tree.bulbInstances.push_back(makeBulbInstance(collarPos, bulbDir, sc, rf(rng, 0.0f, 2.0f * kPi), col,
                                                              phase, freq, 1.0f - t, ch, sec, sRed, pRed, 1.0f));
                const vec3 filPos = collarPos + bulbDir * (0.34f * sc);
                tree.bulbs.push_back({filPos, col, rf(rng, 0.92f, 1.24f) * (1.0f - t * 0.18f), phase, freq, 1.0f - t,
                                      (i % 5 == 0), static_cast<uint8_t>(ch), static_cast<uint8_t>(sec), pRed});
            }
            addContinuousTube(tree.ornaments, wirePts, wireRads, 5, wireDark);
        } else if (tree.lightStyle == TreeLightStyle::Cluster) {
            // Twisted twin dark-green core cables with radial angled stalks tipped with glowing micro-LEDs (Ref 1).
            tree.bulbMeshKind = TreeBulbMesh::ClusterLed;
            tree.bulbProto = makeBulbProto(tree.bulbMeshKind);

            const int n = 720;
            const float lTurns = 7.5f;
            const int cableSteps = 320;
            std::vector<vec3> strandA, strandB;
            std::vector<float> radA, radB;
            strandA.reserve(cableSteps + 1);
            strandB.reserve(cableSteps + 1);
            radA.reserve(cableSteps + 1);
            radB.reserve(cableSteps + 1);
            auto cablePt = [&](float t) {
                const float a = t * lTurns * 2.0f * kPi;
                const float r = radiusAtFrac(t) * (useNeedles ? 0.96f : 0.92f);
                const float sag = 0.5f * (1.0f - std::cos(a * 4.0f)) * 0.95f;
                const float y = tree.baseY + 5.0f + t * (tree.height - 9.0f) - sag;
                return vec3(std::cos(a) * r, y, std::sin(a) * r);
            };
            for (int i = 0; i <= cableSteps; ++i) {
                const float t = 0.03f + 0.93f * static_cast<float>(i) / static_cast<float>(cableSteps);
                const vec3 c = cablePt(t);
                const vec3 outDir = glm::normalize(vec3(c.x, 0.0f, c.z));
                const float twA = static_cast<float>(i) * 0.85f;
                const vec3 off = outDir * (std::cos(twA) * 0.085f) + vec3(0.0f, std::sin(twA) * 0.085f, 0.0f);
                strandA.push_back(c + off);
                strandB.push_back(c - off);
                radA.push_back(0.095f);
                radB.push_back(0.090f);
            }
            addContinuousTube(tree.ornaments, strandA, radA, 5, wireDark);
            addContinuousTube(tree.ornaments, strandB, radB, 5, wireDark);

            tree.bulbInstances.reserve(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) {
                const float t = 0.03f + 0.93f * static_cast<float>(i) / static_cast<float>(n - 1);
                const vec3 c = cablePt(t);
                const vec3 cNext = cablePt(std::min(0.97f, t + 0.002f));
                const vec3 tang = glm::normalize(cNext - c);
                const vec3 outDir = glm::normalize(vec3(c.x, 0.0f, c.z));
                const vec3 upOrtho = glm::normalize(glm::cross(tang, outDir));
                // Fan stalks radially around the twisted core cable (biased slightly outward so bulbs show clearly)
                const float fanA = static_cast<float>(i) * 2.39996f + rf(rng, -0.25f, 0.25f);
                const vec3 stalkDir = glm::normalize(outDir * (0.55f + 0.65f * std::cos(fanA)) +
                                                     upOrtho * std::sin(fanA) + tang * rf(rng, -0.38f, 0.38f));
                const float stalkLen = rf(rng, 0.72f, 1.48f) * (1.0f - t * 0.22f);
                const vec3 tipBase = c + stalkDir * stalkLen;
                stamp(tree.ornaments, shapes().cyl8, segmentTransform(c, tipBase, 0.056f), wireDark);

                const float sc = rf(rng, 0.68f, 0.92f) * (1.0f - t * 0.20f);
                const vec3 collarPos = tipBase + stalkDir * (0.28f * sc);
                const vec3 col = pickBulbColor(i);
                const float phase = rf(rng, 0.0f, 2.0f * kPi);
                const float freq = rf(rng, 1.8f, 4.2f);
                const int ch = i & 3;
                const int sec = std::clamp(static_cast<int>(t * 4.0f), 0, 3);
                const bool sRed = claimSeriesRedTip(sec, i % (n / 4));
                const bool pRed = (i % 3 == 0);
                tree.bulbInstances.push_back(makeBulbInstance(collarPos, stalkDir, sc, rf(rng, 0.0f, 2.0f * kPi), col,
                                                              phase, freq, 1.0f - t, ch, sec, sRed, pRed, 1.08f));
                const vec3 filPos = collarPos + stalkDir * (0.30f * sc);
                tree.bulbs.push_back({filPos, col, rf(rng, 0.68f, 1.02f), phase, freq, 1.0f - t, (i % 4 == 0),
                                      static_cast<uint8_t>(ch), static_cast<uint8_t>(sec), pRed});
            }
        } else if (tree.lightStyle == TreeLightStyle::Cascade) {
            // 22 delicate vertical dark wires draping from the crown down the outer silhouette (Ref 2).
            tree.bulbMeshKind = TreeBulbMesh::MicroDrop;
            tree.bulbProto = makeBulbProto(tree.bulbMeshKind);

            const int strands = 22;
            const int perStrand = 34;
            tree.bulbInstances.reserve(static_cast<size_t>(strands * perStrand));
            for (int s = 0; s < strands; ++s) {
                const float baseA = (2.0f * kPi * s / strands) + rf(rng, -0.05f, 0.05f);
                const float twist = rf(rng, -0.22f, 0.22f);
                std::vector<vec3> pts;
                std::vector<float> rads;
                pts.reserve(static_cast<size_t>(perStrand + 1));
                rads.reserve(static_cast<size_t>(perStrand + 1));
                pts.push_back({std::cos(baseA) * 1.4f, topY - 1.5f, std::sin(baseA) * 1.4f});
                rads.push_back(0.052f);
                for (int k = 0; k < perStrand; ++k) {
                    const float u = static_cast<float>(k) / static_cast<float>(perStrand - 1);
                    const float f = 1.0f - u;
                    const float y = tree.baseY + 4.5f + f * (tree.height - 6.0f);
                    const float r = radiusAtFrac(f) * ((useNeedles ? 1.055f : 1.03f) + 0.045f * std::sin(u * kPi));
                    const float a = baseA + twist * u;
                    const vec3 p(std::cos(a) * r, y, std::sin(a) * r);
                    pts.push_back(p);
                    rads.push_back(0.052f);

                    const vec3 outDir = glm::normalize(vec3(p.x, 0.0f, p.z));
                    const vec3 tangDir(-outDir.z, 0.0f, outDir.x);
                    const vec3 bulbDir = glm::normalize(outDir * 0.85f + vec3(0, -0.32f, 0) +
                                                        tangDir * ((k & 1) ? 0.35f : -0.35f));
                    const float sc = rf(rng, 0.62f, 0.84f);
                    const vec3 collarPos = p + bulbDir * (0.24f * sc);
                    const vec3 col = pickBulbColor(s + (k / 4));
                    const float phase = s * 0.45f;
                    const int ch = (s + k) & 3;
                    const int sec = s & 3;
                    const bool sRed = claimSeriesRedTip(sec, k);
                    const bool pRed = ((s + k) % 3 == 0);
                    tree.bulbInstances.push_back(makeBulbInstance(collarPos, bulbDir, sc, rf(rng, 0.0f, 2.0f * kPi),
                                                                  col, phase, 3.0f, u, ch, sec, sRed, pRed, 1.12f));
                    const vec3 filPos = collarPos + bulbDir * (0.34f * sc);
                    tree.bulbs.push_back({filPos, col, rf(rng, 0.64f, 0.96f), phase, 3.0f, u, (k % 5 == 0),
                                          static_cast<uint8_t>(ch), static_cast<uint8_t>(sec), pRed});
                }
                addContinuousTube(tree.ornaments, pts, rads, 4, wireDark);
            }
        } else {
            // Fairy: 10 gleaming metallic micro-wire strands weaving organically deep inside & across the canopy.
            tree.bulbMeshKind = TreeBulbMesh::MicroDrop;
            tree.bulbProto = makeBulbProto(tree.bulbMeshKind);

            const int strands = 10;
            const int perStrand = 92;
            tree.bulbInstances.reserve(static_cast<size_t>(strands * perStrand));
            for (int s = 0; s < strands; ++s) {
                const float startA = 2.0f * kPi * s / strands + rf(rng, -0.2f, 0.2f);
                const float turnsS = rf(rng, 1.6f, 2.6f) * ((s & 1) ? 1.0f : -1.0f);
                const float radDepth = glm::mix(0.62f, useNeedles ? 1.01f : 0.98f, static_cast<float>(s % 4) / 3.0f);
                std::vector<vec3> pts;
                std::vector<float> rads;
                pts.reserve(static_cast<size_t>(perStrand));
                rads.reserve(static_cast<size_t>(perStrand));
                for (int k = 0; k < perStrand; ++k) {
                    const float u = static_cast<float>(k) / static_cast<float>(perStrand - 1);
                    const float t = 0.03f + 0.93f * std::pow(u, 0.86f);
                    const float a = startA + turnsS * u * 2.0f * kPi;
                    const float wobble = 1.0f + 0.08f * std::sin(u * 19.0f + s * 1.7f);
                    const float r = radiusAtFrac(t) * radDepth * wobble;
                    const float y = tree.baseY + 4.4f + t * (tree.height - 7.0f) + std::sin(u * 14.0f + s) * 0.9f;
                    const vec3 p(std::cos(a) * r, y, std::sin(a) * r);
                    pts.push_back(p);
                    rads.push_back(0.036f);

                    const vec3 outDir = glm::normalize(vec3(p.x, 0.0f, p.z));
                    const vec3 bulbDir = glm::normalize(outDir + vec3(rf(rng, -0.45f, 0.45f), rf(rng, -0.35f, 0.55f),
                                                                      rf(rng, -0.45f, 0.45f)));
                    const float sc = rf(rng, 0.48f, 0.68f);
                    const vec3 collarPos = p + bulbDir * (0.20f * sc);
                    const vec3 col = glm::mix(hexColor(0xffe4aa), pickBulbColor(s * perStrand + k), 0.25f);
                    const float phase = rf(rng, 0.0f, 2.0f * kPi);
                    const float freq = rf(rng, 2.4f, 5.5f);
                    const int ch = (s + k) & 3;
                    const int sec = std::clamp(static_cast<int>(t * 4.0f), 0, 3);
                    const bool sRed = claimSeriesRedTip(sec, k);
                    const bool pRed = ((s + k) % 3 == 0);
                    tree.bulbInstances.push_back(makeBulbInstance(collarPos, bulbDir, sc, rf(rng, 0.0f, 2.0f * kPi),
                                                                  col, phase, freq, 1.0f - t, ch, sec, sRed, pRed, 1.15f));
                    const vec3 filPos = collarPos + bulbDir * (0.32f * sc);
                    tree.bulbs.push_back({filPos, col, rf(rng, 0.48f, 0.78f), phase, freq, 1.0f - t, (k % 6 == 0),
                                          static_cast<uint8_t>(ch), static_cast<uint8_t>(sec), pRed});
                }
                addContinuousTube(tree.ornaments, pts, rads, 4, wireMicro);
            }
        }
    }

    // Representative dynamic UBO cluster lights so the tree's lights illuminate foliage, baubles & photos.
    // Place outer cluster lights slightly outside the canopy/photo perimeter (r = 1.24 * R) so the FRONT
    // faces of outward-facing photo ornaments, Polaroids, snow globes, and presents receive direct warm
    // tree light instead of sitting in shadow behind interior-only lights (while inner lights illuminate
    // the back faces and interior fly-through!).
    tree.clusterLights.push_back(
        {tree.topperPos, srgbToLinear(glm::mix(hexColor(0xffe8a4), tree.theme.metal, 0.35f)) * 1.45f,
         hi ? 78.0f : 90.0f, 0.0f, true});
    const int nClusters = hi ? 15 : 3;
    const float clRange = hi ? 68.0f : 94.0f;
    const float clGain = hi ? 0.95f : 1.18f;
    for (int i = 0; i < nClusters; ++i) {
        const float f = (static_cast<float>(i) + 0.35f) / nClusters;
        const float y = tree.baseY + 2.0f + f * (tree.height - 8.0f);
        const float a = i * (hi ? 2.39996f : (2.0f * kPi / 3.0f));
        const float r = hi ? ((i & 1) ? (radiusAtFrac(f) * 1.16f + 5.0f) : (radiusAtFrac(f) * 0.62f))
                           : (radiusAtFrac(f) * 1.15f + 4.5f);
        tree.clusterLights.push_back({{std::cos(a) * r, y, std::sin(a) * r},
                                      srgbToLinear(pickBulbColor(i)) * clGain, clRange, rf(rng, 0.0f, 2.0f * kPi), false});
    }

    return tree;
}

}  // namespace it
