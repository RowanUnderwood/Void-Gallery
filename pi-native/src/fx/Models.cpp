#include "fx/Models.h"

#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

#include "render/MathUtil.h"

namespace it::fx {

namespace {

using prim::Geometry;
using glm::mat4;
using glm::vec2;
using glm::vec3;

// ----------------------------------------------------------------------------- shapes
// Surface of revolution around +Y. `profile` = (radius, y) from bottom to top. Closed with flat caps
// where the end radius is > 0.
Geometry lathe(const std::vector<vec2>& profile, int seg) {
    Geometry g;
    const int n = static_cast<int>(profile.size());
    for (int i = 0; i < n; ++i) {
        const vec2 a = profile[std::max(0, i - 1)], b = profile[std::min(n - 1, i + 1)];
        const vec2 t = b - a;
        vec2 nn = glm::length(t) > 1e-6f ? glm::normalize(vec2(t.y, -t.x)) : vec2(1, 0);
        for (int s = 0; s <= seg; ++s) {
            const float th = 2.0f * kPi * s / seg;
            const float c = std::cos(th), sn = std::sin(th);
            gl::Vertex v;
            v.pos = {profile[i].x * c, profile[i].y, profile[i].x * sn};
            v.nrm = glm::normalize(vec3(nn.x * c, nn.y, nn.x * sn));
            g.verts.push_back(v);
        }
    }
    const uint32_t row = static_cast<uint32_t>(seg + 1);
    for (uint32_t i = 0; i + 1 < static_cast<uint32_t>(n); ++i)
        for (uint32_t s = 0; s < static_cast<uint32_t>(seg); ++s) {
            const uint32_t a = i * row + s, b = a + 1, c = a + row, d = c + 1;
            g.idx.insert(g.idx.end(), {a, c, b, b, c, d});
        }
    for (int end = 0; end < 2; ++end) {
        const vec2 p = end ? profile.back() : profile.front();
        if (p.x <= 1e-4f) continue;
        const vec3 nrm(0, end ? 1.0f : -1.0f, 0);
        const uint32_t center = static_cast<uint32_t>(g.verts.size());
        gl::Vertex cv;
        cv.pos = {0, p.y, 0};
        cv.nrm = nrm;
        g.verts.push_back(cv);
        for (int s = 0; s <= seg; ++s) {
            const float th = 2.0f * kPi * s / seg;
            gl::Vertex v;
            v.pos = {p.x * std::cos(th), p.y, p.x * std::sin(th)};
            v.nrm = nrm;
            g.verts.push_back(v);
        }
        for (uint32_t s = 0; s < static_cast<uint32_t>(seg); ++s) {
            if (end) g.idx.insert(g.idx.end(), {center, center + 2 + s, center + 1 + s});
            else g.idx.insert(g.idx.end(), {center, center + 1 + s, center + 2 + s});
        }
    }
    return g;
}

Geometry frustum(float rBottom, float rTop, float h, int seg) {
    return lathe({{rBottom, -h * 0.5f}, {rTop, h * 0.5f}}, seg);
}

// Ring around +Y in the XZ plane.
Geometry torus(float R, float r, int segR, int segr) {
    Geometry g;
    for (int i = 0; i <= segR; ++i) {
        const float u = 2.0f * kPi * i / segR;
        const vec3 c(std::cos(u) * R, 0, std::sin(u) * R);
        for (int j = 0; j <= segr; ++j) {
            const float v = 2.0f * kPi * j / segr;
            const vec3 n(std::cos(u) * std::cos(v), std::sin(v), std::sin(u) * std::cos(v));
            gl::Vertex vert;
            vert.pos = c + n * r;
            vert.nrm = n;
            g.verts.push_back(vert);
        }
    }
    const uint32_t row = static_cast<uint32_t>(segr + 1);
    for (uint32_t i = 0; i < static_cast<uint32_t>(segR); ++i)
        for (uint32_t j = 0; j < static_cast<uint32_t>(segr); ++j) {
            const uint32_t a = i * row + j, b = a + 1, c = a + row, d = c + 1;
            g.idx.insert(g.idx.end(), {a, b, c, b, d, c});
        }
    return g;
}

Geometry ball(float r, int ws = 12, int hs = 8) { return prim::sphere(r, ws, hs); }
Geometry cube(float x, float y, float z) { return prim::box({x, y, z}); }

// ----------------------------------------------------------------------------- builder
mat4 T(float x, float y, float z) { return glm::translate(mat4(1.0f), vec3(x, y, z)); }
mat4 S(float x, float y, float z) { return glm::scale(mat4(1.0f), vec3(x, y, z)); }
mat4 RX(float a) { return glm::rotate(mat4(1.0f), a, vec3(1, 0, 0)); }
mat4 RY(float a) { return glm::rotate(mat4(1.0f), a, vec3(0, 1, 0)); }
mat4 RZ(float a) { return glm::rotate(mat4(1.0f), a, vec3(0, 0, 1)); }

vec3 rgb(unsigned hex) { return hexColor(hex); }
const vec3 kWhite(1.0f);

struct Builder {
    Geometry g;
    // Adds `part` transformed by `xf`, coloured `col` (sRGB) and glowing `glow` (0..1). Flat-shaded
    // parts are unwelded so every triangle gets its face normal (the low-poly look).
    Builder& add(const Geometry& part, const mat4& xf, const vec3& col, float glow = 0.0f, bool flat = true) {
        const glm::mat3 nm = glm::transpose(glm::inverse(glm::mat3(xf)));
        const bool mirrored = glm::determinant(glm::mat3(xf)) < 0.0f;
        auto xv = [&](const gl::Vertex& v) {
            gl::Vertex o = v;
            o.pos = vec3(xf * glm::vec4(v.pos, 1.0f));
            o.nrm = glm::normalize(nm * v.nrm);
            o.tan = glm::vec4(col, glow);
            return o;
        };
        if (!flat) {
            const uint32_t base = static_cast<uint32_t>(g.verts.size());
            for (const auto& v : part.verts) g.verts.push_back(xv(v));
            for (size_t i = 0; i + 2 < part.idx.size(); i += 3) {
                const uint32_t a = part.idx[i], b = part.idx[i + 1], c = part.idx[i + 2];
                if (mirrored) g.idx.insert(g.idx.end(), {base + a, base + c, base + b});
                else g.idx.insert(g.idx.end(), {base + a, base + b, base + c});
            }
            return *this;
        }
        for (size_t i = 0; i + 2 < part.idx.size(); i += 3) {
            gl::Vertex a = xv(part.verts[part.idx[i]]), b = xv(part.verts[part.idx[i + 1]]),
                       c = xv(part.verts[part.idx[i + 2]]);
            if (mirrored) std::swap(b, c);
            vec3 n = glm::cross(b.pos - a.pos, c.pos - a.pos);
            if (glm::length(n) < 1e-10f) continue;
            n = glm::normalize(n);
            // Keep the original winding's outward side (normals of the source mesh vote).
            if (glm::dot(n, a.nrm + b.nrm + c.nrm) < 0.0f) n = -n;
            a.nrm = b.nrm = c.nrm = n;
            const uint32_t base = static_cast<uint32_t>(g.verts.size());
            g.verts.push_back(a);
            g.verts.push_back(b);
            g.verts.push_back(c);
            g.idx.insert(g.idx.end(), {base, base + 1, base + 2});
        }
        return *this;
    }
};

ModelDef make(const char* name, Builder&& b, vec3 anchor, unsigned light, float size = 5.0f) {
    ModelDef d;
    d.name = name;
    d.geo = std::move(b.g);
    d.anchor = anchor;
    d.lightColor = rgb(light);
    d.size = size;
    return d;
}

// ----------------------------------------------------------------------------- the models
// Unit size: roughly -1..1 in every direction, +Y up.
std::vector<ModelDef> build() {
    std::vector<ModelDef> m;
    const float P = kPi;

    {  // lantern: glass box in a dark frame, pyramid roof and ring handle
        Builder b;
        const vec3 frame = rgb(0x2b2b30);
        b.add(cube(0.9f, 1.0f, 0.9f), T(0, 0, 0), kWhite, 1.0f);
        for (int i = 0; i < 4; ++i)
            b.add(cube(0.12f, 1.1f, 0.12f), T(i & 1 ? 0.48f : -0.48f, 0, i & 2 ? 0.48f : -0.48f), frame);
        b.add(cube(1.15f, 0.15f, 1.15f), T(0, -0.6f, 0), frame);
        b.add(frustum(0.85f, 0.15f, 0.45f, 4), T(0, 0.75f, 0) * RY(P / 4), frame);
        b.add(torus(0.3f, 0.05f, 12, 5), T(0, 1.15f, 0) * RX(P / 2), frame);
        m.push_back(make("lantern", std::move(b), {0, 0, 0}, 0xffb347));
    }
    {  // camping lantern: cylinder glass, green caps, wire handle
        Builder b;
        const vec3 green = rgb(0x2e7d32), metal = rgb(0x9e9e9e);
        b.add(frustum(0.55f, 0.55f, 0.3f, 14), T(0, -0.8f, 0), green);
        b.add(frustum(0.45f, 0.45f, 1.0f, 14), T(0, -0.15f, 0), kWhite, 0.9f);
        b.add(frustum(0.55f, 0.2f, 0.35f, 14), T(0, 0.5f, 0), green);
        b.add(torus(0.45f, 0.04f, 16, 4), T(0, 0.7f, 0) * RX(P / 2), metal);
        m.push_back(make("camping lantern", std::move(b), {0, -0.15f, 0}, 0xfff1c1));
    }
    {  // candle: wax, wick, teardrop flame
        Builder b;
        b.add(frustum(0.35f, 0.33f, 1.4f, 12), T(0, -0.3f, 0), rgb(0xf3e5c6), 0.0f, false);
        b.add(frustum(0.03f, 0.03f, 0.15f, 4), T(0, 0.45f, 0), rgb(0x222222));
        b.add(ball(0.16f, 10, 8), T(0, 0.68f, 0) * S(1, 1.9f, 1), kWhite, 1.0f, false);
        auto d = make("candle", std::move(b), {0, 0.7f, 0}, 0xff9a3c);
        d.socket = Socket::Flame;
        d.socketPos = {0, 0.85f, 0};
        m.push_back(std::move(d));
    }
    {  // lava lamp
        Builder b;
        const vec3 chrome = rgb(0xb0b0b8);
        b.add(lathe({{0.45f, -1.0f}, {0.3f, -0.55f}, {0.25f, -0.45f}}, 16), mat4(1), chrome, 0.0f, false);
        b.add(lathe({{0.25f, -0.45f}, {0.36f, 0.1f}, {0.2f, 0.75f}}, 16), mat4(1), rgb(0xff5e3a), 0.35f, false);
        b.add(ball(0.14f), T(0.05f, -0.2f, 0.03f) * S(1, 1.3f, 1), kWhite, 1.0f, false);
        b.add(ball(0.1f), T(-0.06f, 0.25f, 0), kWhite, 1.0f, false);
        b.add(ball(0.08f), T(0.02f, 0.5f, -0.03f), kWhite, 1.0f, false);
        b.add(lathe({{0.2f, 0.75f}, {0.12f, 0.95f}}, 16), mat4(1), chrome, 0.0f, false);
        m.push_back(make("lava lamp", std::move(b), {0, 0.1f, 0}, 0xff3d7f));
    }
    {  // ringed planet
        Builder b;
        b.add(ball(0.7f, 16, 12), mat4(1), rgb(0xd9a066), 0.25f, false);
        b.add(ball(0.705f, 16, 12), S(1, 0.25f, 1), rgb(0xb5651d), 0.15f, false);  // band
        b.add(torus(1.15f, 0.18f, 32, 3), RZ(0.35f) * S(1, 0.12f, 1), rgb(0xe8d5a9), 0.2f);
        auto d = make("ringed planet", std::move(b), {0, 0, 0}, 0xffd28a, 6.0f);
        d.facing = Facing::Tumble;
        m.push_back(std::move(d));
    }
    {  // little sun with spikes
        Builder b;
        b.add(ball(0.6f, 14, 10), mat4(1), kWhite, 1.0f, false);
        for (int i = 0; i < 12; ++i) {
            const float a = 2.0f * P * i / 12;
            b.add(frustum(0.14f, 0.0f, 0.45f, 6), RZ(a) * T(0, 0.8f, 0), rgb(0xffc400), 1.0f);
        }
        auto d = make("sun", std::move(b), {0, 0, 0}, 0xffe08a, 5.5f);
        d.facing = Facing::Tumble;
        m.push_back(std::move(d));
    }
    {  // cratered moon
        Builder b;
        b.add(ball(0.8f, 14, 10), mat4(1), rgb(0xc9c9c9), 0.2f);
        const vec3 craters[] = {{0.5f, 0.4f, 0.4f}, {-0.4f, 0.2f, 0.6f}, {0.1f, -0.5f, 0.6f}, {-0.6f, -0.3f, -0.3f}, {0.3f, 0.6f, -0.4f}};
        for (const auto& c : craters) b.add(ball(0.18f, 8, 6), T(c.x, c.y, c.z) * S(1, 1, 1), rgb(0x8a8a8a), 0.1f);
        auto d = make("moon", std::move(b), {0, 0, 0}, 0xcfe3ff, 5.5f);
        d.facing = Facing::Tumble;
        m.push_back(std::move(d));
    }
    {  // UFO: saucer, glowing dome and a ring of lights underneath
        Builder b;
        b.add(lathe({{0.0f, -0.25f}, {0.7f, -0.15f}, {1.2f, 0.0f}, {0.7f, 0.15f}, {0.0f, 0.2f}}, 20), mat4(1), rgb(0x9aa4b0));
        b.add(ball(0.45f, 12, 8), T(0, 0.2f, 0) * S(1, 0.8f, 1), rgb(0x80ffea), 0.8f, false);
        for (int i = 0; i < 8; ++i) {
            const float a = 2.0f * P * i / 8;
            b.add(ball(0.08f, 6, 4), T(std::cos(a) * 0.85f, -0.12f, std::sin(a) * 0.85f), kWhite, 1.0f);
        }
        m.push_back(make("ufo", std::move(b), {0, -0.3f, 0}, 0x7dffd6, 6.0f));
    }
    {  // lighthouse: striped tower, lamp room (rotating beam)
        Builder b;
        for (int i = 0; i < 4; ++i) {
            const float y0 = -1.0f + i * 0.35f;
            b.add(frustum(0.45f - i * 0.05f, 0.4f - i * 0.05f, 0.35f, 12), T(0, y0 + 0.175f, 0),
                  i % 2 ? rgb(0xf5f5f5) : rgb(0xc62828));
        }
        b.add(frustum(0.3f, 0.3f, 0.35f, 12), T(0, 0.58f, 0), kWhite, 1.0f);
        b.add(frustum(0.36f, 0.0f, 0.35f, 12), T(0, 0.93f, 0), rgb(0x333333));
        auto d = make("lighthouse", std::move(b), {0, 0.58f, 0}, 0xfff4c2, 6.0f);
        d.spot = true;
        d.spotDir = {1, 0, 0};
        d.spotAngle = 0.28f;
        m.push_back(std::move(d));
    }
    {  // light bulb
        Builder b;
        b.add(lathe({{0.22f, -0.3f}, {0.25f, 0.0f}, {0.55f, 0.45f}, {0.55f, 0.75f}, {0.3f, 0.98f}, {0.0f, 1.02f}}, 16),
              T(0, -0.2f, 0), kWhite, 0.95f, false);
        for (int i = 0; i < 3; ++i) b.add(torus(0.22f, 0.04f, 14, 4), T(0, -0.55f + i * 0.09f, 0), rgb(0xb8b8b8));
        b.add(frustum(0.2f, 0.08f, 0.15f, 10), T(0, -0.8f, 0), rgb(0x333333));
        m.push_back(make("light bulb", std::move(b), {0, 0.35f, 0}, 0xfff3b0));
    }
    {  // crystal cluster
        Builder b;
        b.add(prim::octahedron(0.5f), S(0.8f, 2.0f, 0.8f), rgb(0xb388ff), 0.7f);
        b.add(prim::octahedron(0.3f), T(0.35f, -0.35f, 0.1f) * RZ(-0.5f) * S(0.8f, 2.0f, 0.8f), rgb(0x8c9eff), 0.6f);
        b.add(prim::octahedron(0.25f), T(-0.3f, -0.4f, -0.1f) * RZ(0.6f) * S(0.8f, 2.0f, 0.8f), rgb(0xea80fc), 0.6f);
        auto d = make("crystal", std::move(b), {0, 0, 0}, 0xc6a4ff);
        d.facing = Facing::Tumble;
        m.push_back(std::move(d));
    }
    {  // jack-o'-lantern: glowing face on the front (+Z)
        Builder b;
        const vec3 orange = rgb(0xef6c00);
        // Ribbed pumpkin: six squashed balls all the way round the Y axis, with one lobe facing +Z so the
        // face sits on it (that lobe's surface: z = 0.25 + 0.41 * sqrt(1 - (x/0.55)^2 - (y/0.47)^2)).
        for (int i = 0; i < 6; ++i)
            b.add(ball(0.55f, 12, 8), RY(2.0f * P * i / 6 - P / 2) * T(0.25f, 0, 0) * S(0.75f, 0.85f, 1.0f), orange);
        b.add(frustum(0.08f, 0.06f, 0.35f, 6), T(0, 0.6f, 0) * RZ(0.2f), rgb(0x4e7d1e));
        const vec3 glow = rgb(0xffd54f);
        // Triangle eyes, turned to follow the curve; half buried so they read as cut-outs.
        b.add(prim::octahedron(0.12f), T(-0.22f, 0.12f, 0.6f) * RY(-0.45f) * S(1, 0.8f, 0.4f), glow, 1.0f);
        b.add(prim::octahedron(0.12f), T(0.22f, 0.12f, 0.6f) * RY(0.45f) * S(1, 0.8f, 0.4f), glow, 1.0f);
        b.add(prim::octahedron(0.07f), T(0, -0.02f, 0.65f) * S(1, 0.8f, 0.4f), glow, 1.0f);  // nose
        // Grin in three pieces round the curve, the outer ones tipped up at the corners.
        b.add(cube(0.2f, 0.09f, 0.1f), T(0, -0.2f, 0.61f), glow, 1.0f);
        b.add(cube(0.16f, 0.08f, 0.1f), T(-0.17f, -0.16f, 0.585f) * RY(-0.5f) * RZ(-0.35f), glow, 1.0f);
        b.add(cube(0.16f, 0.08f, 0.1f), T(0.17f, -0.16f, 0.585f) * RY(0.5f) * RZ(0.35f), glow, 1.0f);
        m.push_back(make("jack-o-lantern", std::move(b), {0, 0, 0}, 0xffa000));
    }
    {  // firefly jar
        Builder b;
        b.add(frustum(0.5f, 0.5f, 1.3f, 14), mat4(1), rgb(0x9fd8e8), 0.15f, false);
        b.add(frustum(0.42f, 0.42f, 0.15f, 14), T(0, 0.72f, 0), rgb(0x8d6e63));
        const vec3 flies[] = {{0.2f, 0.3f, 0.1f}, {-0.2f, -0.1f, 0.2f}, {0.1f, -0.4f, -0.2f}, {-0.15f, 0.4f, -0.15f}};
        for (const auto& f : flies) b.add(ball(0.08f, 6, 4), T(f.x, f.y, f.z + 0.35f), rgb(0xd4ff5c), 1.0f);
        auto d = make("firefly jar", std::move(b), {0, 0, 0}, 0xd4ff5c);
        d.socket = Socket::Top;
        d.socketPos = {0, 0.8f, 0};
        m.push_back(std::move(d));
    }
    {  // die with glowing pips
        Builder b;
        b.add(cube(1.2f, 1.2f, 1.2f), mat4(1), rgb(0xf5f5f5));
        auto pip = [&](const mat4& face, float x, float y) {
            b.add(ball(0.11f, 6, 4), face * T(x, y, 0.6f) * S(1, 1, 0.35f), kWhite, 1.0f);
        };
        const mat4 faces[] = {mat4(1), RY(P), RY(P / 2), RY(-P / 2), RX(P / 2), RX(-P / 2)};
        const int counts[] = {1, 6, 2, 5, 3, 4};
        for (int f = 0; f < 6; ++f) {
            const int c = counts[f];
            const float o = 0.3f;
            if (c % 2) pip(faces[f], 0, 0);
            if (c >= 2) { pip(faces[f], -o, -o); pip(faces[f], o, o); }
            if (c >= 4) { pip(faces[f], -o, o); pip(faces[f], o, -o); }
            if (c == 6) { pip(faces[f], -o, 0); pip(faces[f], o, 0); }
        }
        auto d = make("die", std::move(b), {0, 0, 0}, 0xff1744, 4.5f);
        d.facing = Facing::Tumble;
        m.push_back(std::move(d));
    }
    {  // disco ball
        Builder b;
        b.add(ball(0.75f, 14, 10), mat4(1), rgb(0xd0d6e0), 0.25f);
        b.add(frustum(0.03f, 0.03f, 0.5f, 4), T(0, 1.0f, 0), rgb(0x555555));
        m.push_back(make("disco ball", std::move(b), {0, 0, 0}, 0xff80ff));
    }
    {  // teapot: lathe body + lid + knob, spout and handle
        Builder b;
        const vec3 china = rgb(0xf0f4ff), blue = rgb(0x3f6fd8);
        b.add(lathe({{0.4f, -0.6f}, {0.75f, -0.35f}, {0.8f, 0.0f}, {0.6f, 0.35f}, {0.45f, 0.45f}}, 18), mat4(1), china, 0.0f, false);
        b.add(lathe({{0.45f, 0.45f}, {0.35f, 0.6f}, {0.0f, 0.65f}}, 18), mat4(1), blue, 0.0f, false);
        b.add(ball(0.1f, 8, 6), T(0, 0.72f, 0), blue, 0.0f, false);
        b.add(frustum(0.16f, 0.07f, 0.8f, 10), T(0.95f, 0.1f, 0) * RZ(-0.85f), china, 0.0f, false);
        b.add(torus(0.3f, 0.06f, 14, 6), T(-0.85f, 0.05f, 0) * RX(P / 2), china, 0.0f, false);
        b.add(ball(0.05f), T(1.24f, 0.4f, 0), kWhite, 1.0f);
        auto d = make("teapot", std::move(b), {0, 0, 0}, 0xffe0b2);
        d.socket = Socket::Spout;
        d.socketPos = {1.27f, 0.42f, 0};
        d.socketDir = glm::normalize(vec3(0.6f, 1, 0));
        m.push_back(std::move(d));
    }
    {  // rocket: nose up (+Y)
        Builder b;
        b.add(lathe({{0.0f, -0.9f}, {0.3f, -0.85f}, {0.35f, -0.3f}, {0.33f, 0.3f}, {0.0f, 1.0f}}, 14), mat4(1), rgb(0xeceff1), 0.0f, false);
        b.add(lathe({{0.27f, 0.45f}, {0.0f, 1.0f}}, 14), T(0, 0.001f, 0), rgb(0xd32f2f), 0.0f, false);
        for (int i = 0; i < 3; ++i)
            b.add(cube(0.05f, 0.45f, 0.35f), RY(2 * P * i / 3) * T(0, -0.7f, 0.38f), rgb(0xd32f2f));
        b.add(ball(0.12f, 8, 6), T(0, 0.15f, 0.32f) * S(1, 1, 0.4f), rgb(0x81d4fa), 0.9f);
        b.add(frustum(0.18f, 0.25f, 0.2f, 10), T(0, -0.98f, 0), rgb(0x424242));
        auto d = make("rocket", std::move(b), {0, -1.1f, 0}, 0xff8a3d, 6.0f);
        d.facing = Facing::Velocity;
        d.socket = Socket::Exhaust;
        d.socketPos = {0, -1.1f, 0};
        d.socketDir = {0, -1, 0};
        m.push_back(std::move(d));
    }
    {  // spaceship: nose up (+Y)
        Builder b;
        const vec3 hull = rgb(0x90a4ae);
        b.add(ball(0.35f, 12, 8), S(1, 2.6f, 0.7f), hull);
        b.add(cube(1.8f, 0.5f, 0.08f), T(0, -0.35f, 0), rgb(0x546e7a));
        b.add(cube(0.08f, 0.5f, 0.6f), T(0, -0.55f, -0.3f), rgb(0x546e7a));
        b.add(ball(0.16f, 8, 6), T(0, 0.35f, 0.18f) * S(1, 1.6f, 0.8f), rgb(0x4fc3f7), 0.9f);
        for (int s = -1; s <= 1; s += 2) {
            b.add(frustum(0.13f, 0.13f, 0.6f, 10), T(0.75f * s, -0.45f, 0), hull);
            b.add(ball(0.11f, 8, 4), T(0.75f * s, -0.76f, 0) * S(1, 0.4f, 1), rgb(0x40c4ff), 1.0f);
        }
        auto d = make("spaceship", std::move(b), {0, -0.85f, 0}, 0x40c4ff, 6.5f);
        d.facing = Facing::Velocity;
        d.socket = Socket::Exhaust;
        d.socketPos = {0, -0.95f, 0};
        d.socketDir = {0, -1, 0};
        m.push_back(std::move(d));
    }
    {  // flashlight: beam along +Z
        Builder b;
        b.add(frustum(0.18f, 0.18f, 1.2f, 12), RX(P / 2) * T(0, -0.2f, 0), rgb(0xffca28), 0.0f, false);
        b.add(frustum(0.18f, 0.32f, 0.35f, 12), RX(P / 2) * T(0, 0.55f, 0), rgb(0x37474f), 0.0f, false);
        b.add(frustum(0.3f, 0.3f, 0.02f, 12), RX(P / 2) * T(0, 0.73f, 0), kWhite, 1.0f, false);
        b.add(cube(0.08f, 0.06f, 0.2f), T(0, 0.19f, 0.0f), rgb(0xd32f2f));
        auto d = make("flashlight", std::move(b), {0, 0, 0.8f}, 0xfff8e1, 5.0f);
        d.spot = true;
        d.spotDir = {0, 0, 1};
        d.facing = Facing::Sweep;
        m.push_back(std::move(d));
    }
    {  // desk lamp: shade points along +Z
        Builder b;
        const vec3 metal = rgb(0x1e88e5);
        b.add(frustum(0.55f, 0.5f, 0.1f, 14), T(0, -0.95f, 0), metal, 0.0f, false);
        b.add(cube(0.08f, 1.0f, 0.08f), T(0, -0.45f, -0.1f) * RX(-0.2f), metal);
        b.add(cube(0.08f, 0.9f, 0.08f), T(0, 0.25f, 0.15f) * RX(0.9f), metal);
        b.add(frustum(0.1f, 0.45f, 0.55f, 14), T(0, 0.45f, 0.65f) * RX(P / 2), metal, 0.0f, false);
        b.add(ball(0.15f, 8, 6), T(0, 0.45f, 0.75f), kWhite, 1.0f);
        auto d = make("desk lamp", std::move(b), {0, 0.45f, 0.85f}, 0xffecb3, 5.5f);
        d.spot = true;
        d.spotAngle = 0.55f;
        d.spotDir = {0, 0, 1};
        d.facing = Facing::Sweep;
        m.push_back(std::move(d));
    }
    {  // ray gun: barrel along +Z
        Builder b;
        const vec3 red = rgb(0xe53935), chrome = rgb(0xcfd8dc);
        b.add(lathe({{0.0f, -0.6f}, {0.35f, -0.4f}, {0.38f, 0.0f}, {0.15f, 0.4f}, {0.1f, 0.9f}}, 14), RX(P / 2), red, 0.0f, false);
        for (int i = 0; i < 3; ++i) b.add(torus(0.17f - i * 0.02f, 0.04f, 14, 4), T(0, 0, 0.45f + i * 0.15f) * RX(P / 2), chrome);
        b.add(cube(0.16f, 0.7f, 0.25f), T(0, -0.45f, -0.25f) * RX(0.3f), rgb(0x424242));
        b.add(cube(0.04f, 0.5f, 0.35f), T(0, 0.35f, -0.2f), chrome);
        b.add(ball(0.09f, 8, 6), T(0, 0, 0.95f), kWhite, 1.0f);
        auto d = make("ray gun", std::move(b), {0, 0, 1.0f}, 0x76ff03, 5.0f);
        d.facing = Facing::Sweep;
        d.socket = Socket::Barrel;
        d.socketPos = {0, 0, 1.0f};
        d.socketDir = {0, 0, 1};
        m.push_back(std::move(d));
    }
    {  // rubber duck
        Builder b;
        const vec3 yellow = rgb(0xffeb3b);
        b.add(ball(0.6f, 14, 10), T(0, -0.3f, 0) * S(1, 0.75f, 1.25f), yellow, 0.15f, false);
        b.add(ball(0.38f, 12, 8), T(0, 0.35f, 0.35f), yellow, 0.15f, false);
        b.add(frustum(0.14f, 0.05f, 0.3f, 8), T(0, 0.3f, 0.78f) * RX(P / 2) * S(1.4f, 1, 0.6f), rgb(0xff7043));
        for (int s = -1; s <= 1; s += 2) b.add(ball(0.06f, 6, 4), T(0.17f * s, 0.45f, 0.65f), rgb(0x111111));
        m.push_back(make("rubber duck", std::move(b), {0, 0, 0}, 0xfff59d));
    }
    {  // robot head: glowing eyes and antenna
        Builder b;
        const vec3 steel = rgb(0x78909c);
        b.add(cube(1.2f, 1.0f, 1.0f), mat4(1), steel);
        for (int s = -1; s <= 1; s += 2) {
            b.add(frustum(0.18f, 0.18f, 0.08f, 12), T(0.27f * s, 0.12f, 0.52f) * RX(P / 2), kWhite, 1.0f);
            b.add(frustum(0.15f, 0.15f, 0.2f, 10), T(0.68f * s, 0, 0) * RZ(P / 2), rgb(0x455a64));
        }
        b.add(cube(0.6f, 0.08f, 0.05f), T(0, -0.25f, 0.52f), rgb(0x263238));
        b.add(frustum(0.03f, 0.03f, 0.4f, 6), T(0, 0.7f, 0), rgb(0x455a64));
        b.add(ball(0.1f, 8, 6), T(0, 0.95f, 0), kWhite, 1.0f);
        m.push_back(make("robot head", std::move(b), {0, 0.1f, 0.6f}, 0x18ffff));
    }
    {  // satellite: gold body, blue panels, dish, blinking light
        Builder b;
        b.add(cube(0.5f, 0.6f, 0.5f), mat4(1), rgb(0xffb300), 0.05f);
        for (int s = -1; s <= 1; s += 2) {
            b.add(cube(0.6f, 0.04f, 0.04f), T(0.55f * s, 0, 0), rgb(0x9e9e9e));
            b.add(cube(0.7f, 0.02f, 0.45f), T(1.15f * s, 0, 0), rgb(0x1565c0), 0.2f);
        }
        b.add(lathe({{0.0f, 0.0f}, {0.3f, 0.12f}, {0.38f, 0.22f}}, 14), T(0, 0.3f, 0), rgb(0xeeeeee), 0.0f, false);
        b.add(ball(0.06f, 6, 4), T(0, -0.36f, 0), kWhite, 1.0f);
        auto d = make("satellite", std::move(b), {0, -0.4f, 0}, 0xff5252, 6.0f);
        d.facing = Facing::Tumble;
        m.push_back(std::move(d));
    }
    {  // skull with glowing eye sockets
        Builder b;
        const vec3 bone = rgb(0xece3cf);
        b.add(ball(0.6f, 14, 10), T(0, 0.15f, 0) * S(0.9f, 0.85f, 1.0f), bone);
        b.add(cube(0.6f, 0.35f, 0.5f), T(0, -0.35f, 0.18f), bone);
        b.add(cube(0.5f, 0.12f, 0.35f), T(0, -0.6f, 0.22f), bone);
        for (int s = -1; s <= 1; s += 2) b.add(ball(0.14f, 8, 6), T(0.2f * s, 0.0f, 0.5f) * S(1, 1, 0.5f), kWhite, 1.0f);
        b.add(prim::octahedron(0.08f), T(0, -0.2f, 0.47f) * S(1, 1, 0.4f), rgb(0x3e2723));
        for (int i = -2; i <= 2; ++i) b.add(cube(0.07f, 0.1f, 0.04f), T(i * 0.09f, -0.5f, 0.45f), rgb(0xfffde7));
        m.push_back(make("skull", std::move(b), {0, 0, 0.45f}, 0x69f0ae));
    }
    {  // garden gnome holding a lantern
        Builder b;
        b.add(frustum(0.5f, 0.35f, 0.7f, 12), T(0, -0.6f, 0), rgb(0x1e88e5), 0.0f, false);
        b.add(ball(0.32f, 12, 8), T(0, 0.0f, 0), rgb(0xffccbc), 0.0f, false);
        b.add(frustum(0.35f, 0.0f, 0.6f, 12), T(0, -0.2f, 0.18f) * RX(0.35f), rgb(0xfafafa));
        b.add(frustum(0.36f, 0.0f, 0.9f, 12), T(0, 0.55f, -0.05f) * RX(-0.25f), rgb(0xd32f2f));
        b.add(ball(0.08f, 6, 4), T(0, 0.05f, 0.32f), rgb(0xff8a80));
        b.add(cube(0.08f, 0.5f, 0.08f), T(0.45f, -0.45f, 0.2f) * RZ(0.5f), rgb(0x1e88e5));
        b.add(cube(0.18f, 0.22f, 0.18f), T(0.62f, -0.78f, 0.25f), kWhite, 1.0f);
        auto d = make("garden gnome", std::move(b), {0.62f, -0.78f, 0.25f}, 0xffd180);
        m.push_back(std::move(d));
    }
    {  // lucky cat waving a paw, holding a glowing coin
        Builder b;
        const vec3 white = rgb(0xfafafa), red = rgb(0xe53935), gold = rgb(0xffd54f);
        b.add(ball(0.5f, 14, 10), T(0, -0.45f, 0) * S(1, 1.1f, 0.9f), white, 0.0f, false);
        b.add(ball(0.42f, 14, 10), T(0, 0.35f, 0) * S(1.1f, 0.95f, 0.95f), white, 0.0f, false);
        for (int s = -1; s <= 1; s += 2) {
            b.add(frustum(0.14f, 0.0f, 0.25f, 6), T(0.28f * s, 0.75f, 0) * RZ(-0.3f * s), white);
            b.add(ball(0.05f, 6, 4), T(0.15f * s, 0.4f, 0.37f), rgb(0x212121));
        }
        b.add(torus(0.36f, 0.05f, 16, 5), T(0, 0.02f, 0) * S(1, 1, 0.9f), red);
        b.add(ball(0.08f, 8, 6), T(0, -0.05f, 0.35f), gold, 0.6f);
        b.add(frustum(0.1f, 0.1f, 0.5f, 8), T(0.45f, 0.35f, 0.1f), white, 0.0f, false);  // raised paw
        b.add(ball(0.12f, 8, 6), T(0.45f, 0.62f, 0.1f), white, 0.0f, false);
        b.add(frustum(0.28f, 0.28f, 0.06f, 16), T(-0.2f, -0.45f, 0.45f) * RX(P / 2), gold, 1.0f, false);
        m.push_back(make("lucky cat", std::move(b), {-0.2f, -0.45f, 0.55f}, 0xffd54f));
    }
    return m;
}

}  // namespace

const std::vector<ModelDef>& modelLibrary() {
    static const std::vector<ModelDef> lib = build();
    return lib;
}

int modelIndex(const std::string& name) {
    const auto& lib = modelLibrary();
    for (size_t i = 0; i < lib.size(); ++i)
        if (lib[i].name == name) return static_cast<int>(i);
    return -1;
}

}  // namespace it::fx
