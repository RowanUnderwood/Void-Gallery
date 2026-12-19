#include "modes/ChristmasTreeGen.h"

#include <algorithm>
#include <cmath>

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
            g.idx.insert(g.idx.end(), {a, b, c, a, c, d});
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
    prim::Geometry sphereLo = prim::sphere(1.0f, 10, 7);
    prim::Geometry sphereHi = prim::sphere(1.0f, 14, 10);
    prim::Geometry cube = prim::box({1, 1, 1});
    prim::Geometry cyl8 = makeFrustum(1.0f, 1.0f, 1.0f, 8, false, false);
    prim::Geometry cyl12 = makeFrustum(1.0f, 1.0f, 1.0f, 12, true, true);
    prim::Geometry cone6 = makeFrustum(1.0f, 0.0f, 1.0f, 6, true, false);
    prim::Geometry cone10 = makeFrustum(1.0f, 0.0f, 1.0f, 10, true, false);
    prim::Geometry octa = prim::octahedron(1.0f);
    prim::Geometry ring = makeTorus(1.0f, 0.16f, 14, 5);
    prim::Geometry finial = makeLathe(
        {{0.0f, -1.65f}, {0.10f, -1.15f}, {0.22f, -0.75f}, {0.52f, -0.35f}, {0.58f, -0.05f},
         {0.34f, 0.28f}, {0.42f, 0.58f},  {0.20f, 0.92f},  {0.24f, 1.15f},  {0.0f, 1.30f}},
        12);
    prim::Geometry bell = makeLathe(
        {{0.0f, 0.90f}, {0.32f, 0.80f}, {0.44f, 0.45f}, {0.56f, -0.15f}, {0.78f, -0.68f},
         {0.86f, -0.82f}, {0.72f, -0.82f}, {0.50f, -0.25f}},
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

void addRibbonBow(prim::Geometry& out, const vec3& pos, float sc, float yaw, const vec3& color) {
    MatProps satin{color, 0.42f, 0.12f, 0.0f};
    const mat4 xf = T(pos) * RY(yaw);
    // Two puffy loops + center knot + two hanging tails
    stamp(out, shapes().ring, xf * T(sc * 0.72f, sc * 0.15f, 0) * RX(kPi * 0.5f) * RZ(0.25f) * S(sc * 0.72f, sc * 0.42f, sc * 0.48f), satin);
    stamp(out, shapes().ring, xf * T(-sc * 0.72f, sc * 0.15f, 0) * RX(kPi * 0.5f) * RZ(-0.25f) * S(sc * 0.72f, sc * 0.42f, sc * 0.48f), satin);
    stamp(out, shapes().sphereLo, xf * S(sc * 0.28f), satin);
    stamp(out, shapes().cube, xf * T(sc * 0.42f, -sc * 0.95f, 0) * RZ(0.24f) * S(sc * 0.34f, sc * 1.65f, sc * 0.07f), satin);
    stamp(out, shapes().cube, xf * T(-sc * 0.42f, -sc * 0.95f, 0) * RZ(-0.24f) * S(sc * 0.34f, sc * 1.65f, sc * 0.07f), satin);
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
            addRibbonBow(ornaments, pos + vec3(0, -4.2f, 1.2f), 3.2f, 0.0f, th.primary);
            addRibbonBow(ornaments, pos + vec3(0, -4.2f, -1.2f), 3.2f, kPi, th.primary);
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

void addFloatingSkirt(prim::Geometry& ornaments, float baseY, float baseRadius, const TreeTheme& th) {
    const float skirtR = baseRadius * 0.68f;
    const float skirtY = baseY - 3.0f;
    // Gently draped conical velvet skirt with scalloped gold trim
    const prim::Geometry skirtGeo = makeLathe(
        {{3.8f, 1.6f}, {skirtR * 0.38f, 0.9f}, {skirtR * 0.72f, 0.1f}, {skirtR * 0.96f, -0.9f},
         {skirtR, -1.25f}, {skirtR * 0.96f, -1.45f}, {3.8f, 0.5f}},
        28);
    stamp(ornaments, skirtGeo, T(0, skirtY, 0), {th.skirt, 0.82f, 0.04f, 0.0f});
    // Metallic trim ring + decorative embroidered studs around the perimeter
    MatProps trim{th.skirtTrim, 0.24f, 0.88f, 0.30f};
    stamp(ornaments, shapes().ring, T(0, skirtY - 1.15f, 0) * S(skirtR * 0.99f, 1.6f, skirtR * 0.99f), trim);
    const int studs = 16;
    for (int i = 0; i < studs; ++i) {
        const float a = 2.0f * kPi * i / studs;
        stamp(ornaments, shapes().octa,
              T(std::cos(a) * skirtR * 0.85f, skirtY - 0.35f, std::sin(a) * skirtR * 0.85f) * S(0.85f, 0.45f, 0.85f),
              trim);
    }
    // Turned brass stand collar gripping the trunk
    stamp(ornaments, shapes().cyl12, T(0, skirtY + 2.2f, 0) * S(4.8f, 3.2f, 4.8f), {th.metal, 0.26f, 0.88f, 0.0f});
}

void addPresents(GeneratedTree& tree, const TreeTheme& th, std::mt19937& rng, bool hi) {
    const int count = hi ? ri(rng, 6, 8) : ri(rng, 4, 6);
    const float ringR = tree.baseRadius * 0.64f;
    const float yBase = tree.baseY - 7.8f;
    for (int i = 0; i < count; ++i) {
        const float a = (2.0f * kPi * i / count) + rf(rng, -0.22f, 0.22f);
        const float rad = ringR * rf(rng, 0.72f, 1.18f);
        TreePresent p;
        p.size = {rf(rng, 5.2f, 8.6f), rf(rng, 4.2f, 7.2f), rf(rng, 5.2f, 8.6f)};
        p.basePos = {std::cos(a) * rad, yBase - rf(rng, 0.0f, 3.2f), std::sin(a) * rad};
        p.rotY = rf(rng, 0.0f, 2.0f * kPi);
        p.bobPhase = rf(rng, 0.0f, 2.0f * kPi);
        p.bobAmp = rf(rng, 0.55f, 1.15f);

        const vec3 wrap = pickThemeColor(th, rng);
        const vec3 rib = (glm::length(wrap - th.metal) < 0.25f) ? th.primary : th.metal;
        const bool shinyWrap = rf(rng, 0.0f, 1.0f) < 0.45f;
        MatProps boxM{wrap, shinyWrap ? 0.25f : 0.72f, shinyWrap ? 0.35f : 0.0f, shinyWrap ? 0.22f : 0.0f};
        MatProps ribM{rib, 0.26f, 0.78f, 0.0f};

        stamp(p.geo, shapes().cube, S(p.size.x, p.size.y, p.size.z), boxM);
        // Slightly wider box lid
        stamp(p.geo, shapes().cube, T(0, p.size.y * 0.44f, 0) * S(p.size.x * 1.05f, p.size.y * 0.18f, p.size.z * 1.05f),
              boxM);
        // Crossed ribbons wrapping all four sides + top
        const float rw = std::min(p.size.x, p.size.z) * 0.16f;
        stamp(p.geo, shapes().cube, S(rw, p.size.y * 1.06f, p.size.z * 1.07f), ribM);
        stamp(p.geo, shapes().cube, S(p.size.x * 1.07f, p.size.y * 1.06f, rw), ribM);
        // Top bow
        addRibbonBow(p.geo, {0, p.size.y * 0.58f, 0}, std::min(p.size.x, p.size.z) * 0.24f, 0.35f, rib);

        // Attach a framed photo keepsake gift tag on top of the first 3 presents
        if (i < 3) {
            TreePhotoSlot slot;
            slot.kind = TreePhotoSlot::Kind::PresentTag;
            slot.pos = {0.0f, p.size.y * 0.56f + 2.4f, 0.0f};  // local to present!
            slot.normal = {std::cos(a), 0.25f, std::sin(a)};
            slot.yaw = std::atan2(std::cos(a), std::sin(a));
            slot.tilt = -0.18f;
            slot.maxSize = std::min(p.size.x, p.size.z) * 0.72f;
            slot.presentIndex = static_cast<int>(tree.presents.size());
            slot.frameColor = rib;
            tree.photoSlots.push_back(slot);
        }
        tree.presents.push_back(std::move(p));
    }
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
    {
        MatProps bark{hexColor(0x4a311e), 0.92f, 0.0f, 0.0f};
        const prim::Geometry trunk = makeFrustum(tree.trunkBaseR, 0.65f, tree.height + 4.0f, hi ? 12 : 8, true, true);
        stamp(tree.foliage, trunk, T(0, tree.baseY + tree.height * 0.5f - 1.5f, 0), bark);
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

            // Woody inner branch stem
            stamp(tree.foliage, shapes().cyl8, segmentTransform(p0, pTip, std::max(0.22f, 0.55f * (1.0f - f * 0.6f))),
                  {hexColor(0x4a311e), 0.92f, 0.0f, 0.0f});

            // Multi-layered needle fronds along the branch (layered angled cones read as rich pine sprays)
            const int sprigs = hi ? std::max(3, static_cast<int>(len / 6.0f)) : std::max(2, static_cast<int>(len / 9.0f));
            for (int si = 0; si < sprigs; ++si) {
                const float u = (static_cast<float>(si) + 0.55f) / sprigs;
                const vec3 sp = glm::mix(p0, pTip, u);
                const float sprigLen = (4.8f + (1.0f - u) * 3.8f) * (1.0f - f * 0.38f);
                const float sprigRad = sprigLen * 0.44f;
                const vec3 baseCol = glm::mix(pineDark, glm::mix(pineMid, pineBright, u), u * 0.85f);
                const vec3 col = glm::mix(baseCol, snowCol, flock * std::pow(u, 1.5f) * rf(rng, 0.45f, 1.0f));
                MatProps needleM{col, 0.88f, 0.0f, 0.0f};

                // Center spray + two fanned lateral pine twigs
                const vec3 aim = glm::normalize(pTip - p0 + vec3(0, 0.12f * sprigLen, 0));
                stamp(tree.foliage, shapes().cone6, segmentTransform(sp - aim * 0.8f, sp + aim * sprigLen, sprigRad), needleM);
                if (hi || (si & 1) == 0) {
                    for (float side : {-1.0f, 1.0f}) {
                        const vec3 sAim = glm::normalize(aim + sideDir * (side * 0.62f) + vec3(0, -0.08f, 0));
                        const vec3 sc2 = glm::mix(col, snowCol, flock * 0.35f);
                        stamp(tree.foliage, shapes().cone6,
                              segmentTransform(sp, sp + sAim * (sprigLen * 0.78f), sprigRad * 0.78f),
                              {sc2, 0.88f, 0.0f, 0.0f});
                    }
                }
            }
            tips.push_back({p0, pMid, pTip, ang, f, ti});
        }
    }
    // Layered evergreen crown tuft tapering naturally into the topper collar
    for (int ci = 0; ci < 5; ++ci) {
        const float ca = ci * 2.0f * kPi / 5.0f;
        const vec3 dir = glm::normalize(vec3(std::cos(ca) * 0.55f, 0.82f, std::sin(ca) * 0.55f));
        const vec3 c0(0.0f, topY - 6.8f, 0.0f);
        stamp(tree.foliage, shapes().cone6, segmentTransform(c0, c0 + dir * 7.5f, 2.2f),
              {glm::mix(pineBright, snowCol, flock * 0.55f), 0.88f, 0.0f, 0.0f});
    }
    stamp(tree.foliage, shapes().cone6, T(0, topY - 2.2f, 0) * S(2.6f, 6.8f, 2.6f),
          {glm::mix(pineMid, snowCol, flock * 0.55f), 0.88f, 0.0f, 0.0f});

    // ------------------------------------------------------------------------- 2. Topper, Skirt & Floating Presents
    addTopper(tree.ornaments, tree.glass, tree.topper, tree.topperPos, tree.theme);
    addFloatingSkirt(tree.ornaments, tree.baseY, tree.baseRadius, tree.theme);
    addPresents(tree, tree.theme, rng, hi);

    // ------------------------------------------------------------------------- 3. Garlands (Tinsel, Beads, Popcorn, Ribbon)
    const int turns = hi ? ri(rng, 6, 8) : ri(rng, 4, 6);
    const int samplesPerTurn = hi ? 34 : 22;
    const int totalSteps = turns * samplesPerTurn;
    auto spiralPoint = [&](float t, float angleOffset, float radMult, float sagAmp) {
        const float y = tree.baseY + 5.5f + t * (tree.height - 12.5f);
        const float a = angleOffset + t * turns * 2.0f * kPi;
        const float r = radiusAtFrac(t) * radMult;
        const float sag = std::abs(std::sin(t * turns * 5.0f * kPi)) * sagAmp;
        return vec3(std::cos(a) * r, y - sag, std::sin(a) * r);
    };

    // Roll 2-3 complementary garlands per tree so every tree has a distinct dressing style
    const bool useTinsel = rf(rng, 0.0f, 1.0f) < 0.72f;
    const bool useBeads = rf(rng, 0.0f, 1.0f) < 0.75f;
    const bool usePopcorn = tree.theme.name == "woodland" || tree.theme.name == "classic" || rf(rng, 0.0f, 1.0f) < 0.45f;
    const bool useRibbon = rf(rng, 0.0f, 1.0f) < 0.70f;

    if (useTinsel) {
        MatProps tinselM{tree.theme.metal, 0.16f, 0.94f, 0.44f};  // high glitter shimmer!
        vec3 prev = spiralPoint(0.02f, 0.0f, 0.96f, 1.6f);
        for (int i = 1; i <= totalSteps; ++i) {
            const float t = 0.02f + 0.92f * static_cast<float>(i) / totalSteps;
            const vec3 cur = spiralPoint(t, 0.0f, 0.96f, 1.6f);
            stamp(tree.ornaments, shapes().cyl8, segmentTransform(prev, cur, 0.36f * (1.0f - t * 0.35f)), tinselM);
            // Delicate vertical lametta fringe droplets along the strand
            if (hi && (i % 3 == 0)) {
                const float drop = rf(rng, 1.6f, 3.2f) * (1.0f - t * 0.3f);
                stamp(tree.ornaments, shapes().cyl8, segmentTransform(cur, cur - vec3(0, drop, 0), 0.08f), tinselM);
            }
            prev = cur;
        }
    }
    if (useBeads) {
        MatProps beadM{tree.theme.secondary, 0.12f, 0.88f, 0.0f};
        const int nBeads = static_cast<int>(totalSteps * 1.45f);
        for (int i = 0; i < nBeads; ++i) {
            const float t = 0.03f + 0.90f * static_cast<float>(i) / nBeads;
            const vec3 p = spiralPoint(t, 2.1f, 0.92f, 2.0f);
            const float r = (i % 3 == 0 ? 0.56f : 0.34f) * (1.0f - t * 0.25f);
            stamp(tree.ornaments, shapes().sphereLo, T(p) * S(r), beadM);
        }
    }
    if (usePopcorn) {
        MatProps popM{hexColor(0xf6ecd4), 0.90f, 0.0f, 0.0f};
        MatProps berryM{hexColor(0xb81020), 0.16f, 0.06f, 0.0f};
        const int nPop = static_cast<int>(totalSteps * 1.2f);
        for (int i = 0; i < nPop; ++i) {
            const float t = 0.04f + 0.88f * static_cast<float>(i) / nPop;
            const vec3 p = spiralPoint(t, 4.1f, 0.88f, 2.2f);
            const bool berry = (i % 4 == 0);
            stamp(tree.ornaments, shapes().sphereLo, T(p) * S(berry ? 0.36f : 0.46f), berry ? berryM : popM);
        }
    }
    if (useRibbon) {
        MatProps ribM{tree.theme.primary, 0.38f, 0.16f, 0.18f};
        vec3 prev = spiralPoint(0.05f, 1.1f, 1.01f, 2.5f);
        for (int i = 1; i <= totalSteps; ++i) {
            const float t = 0.05f + 0.88f * static_cast<float>(i) / totalSteps;
            const vec3 cur = spiralPoint(t, 1.1f, 1.01f, 2.5f);
            const vec3 mid = (prev + cur) * 0.5f;
            const vec3 d = cur - prev;
            const float len = glm::length(d);
            if (len > 1e-4f) {
                const float yaw = std::atan2(mid.x, mid.z);
                stamp(tree.ornaments, shapes().cube, T(mid) * RY(yaw) * S(len * 1.05f, 1.45f * (1.0f - t * 0.35f), 0.12f),
                      ribM);
            }
            if (i % (samplesPerTurn / 2) == 0) {
                addRibbonBow(tree.ornaments, cur + glm::normalize(vec3(cur.x, 0, cur.z)) * 0.6f, 1.85f * (1.0f - t * 0.28f),
                             std::atan2(cur.x, cur.z), tree.theme.primary);
            }
            prev = cur;
        }
    }

    // ------------------------------------------------------------------------- 4. Ornaments & Photo Slots
    std::shuffle(tips.begin(), tips.end(), rng);
    const int wantPhotos = std::max(8, params.targetPhotos - static_cast<int>(tree.photoSlots.size()));
    const int wantSnowGlobes = hi ? ri(rng, 5, 7) : ri(rng, 3, 4);
    const int wantGarlandPhotos = std::min(wantPhotos / 4, hi ? 14 : 7);
    const int wantHangingPhotos = std::max(4, wantPhotos - wantSnowGlobes - wantGarlandPhotos);

    int placedHanging = 0, placedGlobes = 0;
    const size_t maxOrnaments = static_cast<size_t>(tips.size() * std::min(1.0f, 0.85f * dens));

    for (size_t i = 0; i < tips.size(); ++i) {
        const auto& b = tips[i];
        const vec3 outDir = glm::normalize(vec3(b.tip.x, 0.0f, b.tip.z));
        const float outYaw = std::atan2(outDir.x, outDir.z);
        const float scale = (1.0f - b.tierFrac * 0.34f);

        // 1) Mini snow globes resting atop sturdy lower/mid branches (with photo inside!)
        if (placedGlobes < wantSnowGlobes && b.tierFrac >= 0.06f && b.tierFrac <= 0.62f && (i % 3 == 0)) {
            const float gR = rf(rng, 2.8f, 3.6f) * scale;
            const vec3 gPos = glm::mix(b.mid, b.tip, 0.72f) + vec3(0, gR * 0.82f, 0);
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
            slot.pos = gPos + vec3(0, 0.05f * gR, 0);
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
            const vec3 pPos = b.tip + outDir * 0.9f + vec3(0, -fSize * 0.52f, 0);
            TreePhotoSlot slot;
            slot.kind = medallion ? TreePhotoSlot::Kind::Medallion : TreePhotoSlot::Kind::HangingFrame;
            slot.pos = pPos;
            slot.normal = outDir;
            slot.yaw = outYaw + rf(rng, -0.25f, 0.25f);
            slot.tilt = rf(rng, -0.10f, 0.10f);
            slot.maxSize = fSize;
            slot.frameColor = (placedHanging % 4 == 0) ? hexColor(0x52301a) : tree.theme.metal;
            tree.photoSlots.push_back(slot);
            ++placedHanging;
            // Also tuck a small bauble/icicle nearby on the same branch for richness
            if (hi) addIcicle(tree.glass, tree.ornaments, b.tip + vec3(0, -0.5f, 0), 1.45f * scale, tree.theme);
            continue;
        }

        if (i >= maxOrnaments) continue;

        // 3) Sculpted procedural ornaments spanning the full catalog (hung cleanly below branch tips!)
        const vec3 hangPos = b.tip + vec3(0, -2.5f * scale, 0);
        const int roll = ri(rng, 0, 17);
        if (roll <= 5) {
            // Baubles / globes (matte, glossy, metallic, glitter)
            const float br = rf(rng, 1.45f, 2.45f) * scale;
            addBauble(tree.ornaments, b.tip + vec3(0, -(br + 0.65f), 0), br, tree.theme, rng, hi);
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

    // 4) Garland-clipped Polaroid keepsake photos spiraling around the tree
    for (int i = 0; i < wantGarlandPhotos; ++i) {
        const float t = 0.08f + 0.76f * (static_cast<float>(i) + 0.5f) / std::max(1, wantGarlandPhotos);
        const vec3 p = spiralPoint(t, 1.1f, 1.03f, 2.2f);
        const vec3 outDir = glm::normalize(vec3(p.x, 0.0f, p.z));
        TreePhotoSlot slot;
        slot.kind = TreePhotoSlot::Kind::GarlandPolaroid;
        slot.pos = p + outDir * 0.75f + vec3(0, -1.8f, 0);
        slot.normal = outDir;
        slot.yaw = std::atan2(outDir.x, outDir.z) + rf(rng, -0.18f, 0.18f);
        slot.tilt = rf(rng, -0.12f, 0.12f);
        slot.maxSize = rf(rng, 4.8f, 6.4f) * (1.0f - t * 0.25f);
        slot.frameColor = hexColor(0xf6f3ec);  // crisp Polaroid mat
        tree.photoSlots.push_back(slot);
    }

    // ------------------------------------------------------------------------- 5. Tree Lights (4 Styles + UBO Clusters)
    auto pickBulbColor = [&](int idx) {
        if (tree.theme.warmWhiteOnly) return tree.theme.lightColors[0];
        return tree.theme.lightColors[idx % 4];
    };

    if (tree.lightStyle == TreeLightStyle::String) {
        const int n = hi ? 420 : 210;
        const float lTurns = 9.0f;
        for (int i = 0; i < n; ++i) {
            const float t = 0.02f + 0.95f * static_cast<float>(i) / n;
            const float a = t * lTurns * 2.0f * kPi;
            const float r = radiusAtFrac(t) * rf(rng, 0.88f, 1.04f);
            const float y = tree.baseY + 4.5f + t * (tree.height - 8.0f) - std::abs(std::sin(a * 2.5f)) * 1.4f;
            tree.bulbs.push_back({{std::cos(a) * r, y, std::sin(a) * r}, pickBulbColor(i), rf(rng, 1.05f, 1.45f),
                                  rf(rng, 0.0f, 2.0f * kPi), rf(rng, 1.4f, 3.2f), 1.0f - t, (i % 5 == 0)});
        }
    } else if (tree.lightStyle == TreeLightStyle::Fairy) {
        // Hundreds of pinpoint warm micro-wire LEDs woven deep inside and across the canopy
        const int n = hi ? 920 : 380;
        for (int i = 0; i < n; ++i) {
            const float t = std::pow(rf(rng, 0.0f, 1.0f), 0.78f);
            const float y = tree.baseY + 4.0f + t * (tree.height - 6.0f);
            const float r = radiusAtFrac(t) * rf(rng, 0.42f, 1.02f);
            const float a = rf(rng, 0.0f, 2.0f * kPi);
            const vec3 c = glm::mix(hexColor(0xffe4aa), pickBulbColor(i), 0.25f);
            tree.bulbs.push_back({{std::cos(a) * r, y, std::sin(a) * r}, c, rf(rng, 0.52f, 0.88f),
                                  rf(rng, 0.0f, 2.0f * kPi), rf(rng, 2.4f, 5.5f), 1.0f - t, (i % 6 == 0)});
        }
    } else if (tree.lightStyle == TreeLightStyle::Cluster) {
        // Dense shimmering garlands of tightly packed bulbs hugging branches
        const int n = hi ? 720 : 320;
        const float lTurns = 7.5f;
        for (int i = 0; i < n; ++i) {
            const float t = 0.03f + 0.93f * static_cast<float>(i) / n;
            const float a = t * lTurns * 2.0f * kPi;
            const float r = radiusAtFrac(t) * 0.92f;
            const float y = tree.baseY + 5.0f + t * (tree.height - 9.0f);
            const vec3 jitter(rf(rng, -1.6f, 1.6f), rf(rng, -1.4f, 1.4f), rf(rng, -1.6f, 1.6f));
            tree.bulbs.push_back({vec3(std::cos(a) * r, y, std::sin(a) * r) + jitter, pickBulbColor(i),
                                  rf(rng, 0.78f, 1.22f), rf(rng, 0.0f, 2.0f * kPi), rf(rng, 1.8f, 4.2f), 1.0f - t,
                                  (i % 4 == 0)});
        }
    } else {  // Cascade: weeping-willow & icicle strands draping vertically from the topper!
        const int strands = hi ? 22 : 13;
        const int perStrand = hi ? 34 : 20;
        for (int s = 0; s < strands; ++s) {
            const float baseA = (2.0f * kPi * s / strands) + rf(rng, -0.06f, 0.06f);
            const float twist = rf(rng, -0.25f, 0.25f);
            for (int k = 0; k < perStrand; ++k) {
                const float u = static_cast<float>(k) / static_cast<float>(perStrand - 1);  // 0 top -> 1 bottom
                const float f = 1.0f - u;
                const float y = tree.baseY + 4.5f + f * (tree.height - 6.0f);
                const float r = radiusAtFrac(f) * (1.03f + 0.05f * std::sin(u * kPi));
                const float a = baseA + twist * u;
                tree.bulbs.push_back({{std::cos(a) * r, y, std::sin(a) * r}, pickBulbColor(s + (k / 4)),
                                      rf(rng, 0.70f, 1.12f), s * 0.45f, 3.0f, u, (k % 5 == 0)});
            }
        }
    }

    // Representative dynamic UBO cluster lights so the tree's lights illuminate foliage, baubles & photos.
    tree.clusterLights.push_back(
        {tree.topperPos, srgbToLinear(glm::mix(hexColor(0xffe8a4), tree.theme.metal, 0.35f)) * 1.45f, 75.0f, 0.0f, true});
    const int nClusters = hi ? 15 : 7;
    for (int i = 0; i < nClusters; ++i) {
        const float f = (static_cast<float>(i) + 0.5f) / nClusters;
        const float y = tree.baseY + 6.0f + f * (tree.height - 12.0f);
        const float a = i * 2.39996f;
        const float r = radiusAtFrac(f) * ((i & 1) ? 0.92f : 0.52f);
        tree.clusterLights.push_back({{std::cos(a) * r, y, std::sin(a) * r},
                                      srgbToLinear(pickBulbColor(i)) * 0.95f, 52.0f, rf(rng, 0.0f, 2.0f * kPi), false});
    }

    return tree;
}

}  // namespace it
