#include "fx/Paths.h"

#include <algorithm>
#include <cmath>

#include "render/MathUtil.h"

namespace it::fx {

namespace {

float frange(float a, float b) { return a + (b - a) * frand(); }

glm::vec3 randomUnit() {
    const float z = frange(-1.0f, 1.0f);
    const float a = frand() * 2.0f * kPi;
    const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
    return {r * std::cos(a), r * std::sin(a), z};
}

// Speed used by the livelier paths: the configured speed, but never so slow that they look frozen.
float liveSpeed(const PathParams& p) { return std::max(p.baseSpeed, 20.0f); }

// Inward normal of the cross-section wall nearest to `p` (xy only).
glm::vec2 wallNormal(const Bounds& b, const glm::vec2& p) {
    if (!b.box) {
        const glm::vec2 d = p - b.center;
        const float len = glm::length(d);
        return len > 1e-4f ? d / len : glm::vec2(1.0f, 0.0f);
    }
    const glm::vec2 d = p - b.center;
    const glm::vec2 q = glm::abs(d) - b.half;
    if (q.x > q.y) return {d.x >= 0 ? 1.0f : -1.0f, 0.0f};
    return {0.0f, d.y >= 0 ? 1.0f : -1.0f};
}

// Soft containment for wandering paths: steers back inside near the wall.
void contain(const Bounds& b, LightActor& l, float dt, float strength) {
    const glm::vec2 xy(l.pos);
    const float out = b.outside(xy) + 0.15f * (b.box ? std::min(b.half.x, b.half.y) : b.radius);
    if (out > 0.0f) {
        const glm::vec2 n = wallNormal(b, xy);
        l.vel.x -= n.x * strength * out * dt;
        l.vel.y -= n.y * strength * out * dt;
    }
}

void orbitBasis(const glm::vec3& n, glm::vec3& e1, glm::vec3& e2) {
    const glm::vec3 a = std::abs(n.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
    e1 = glm::normalize(glm::cross(n, a));
    e2 = glm::cross(n, e1);
}

bool partnerValid(const std::vector<LightActor>& all, const LightActor& l) {
    return l.partner >= 0 && l.partner < static_cast<int>(all.size()) && all[l.partner].serial == l.partnerSerial;
}

}  // namespace

const char* pathName(Path p) {
    static const char* names[] = {"classic", "varied", "angled", "corkscrew", "firefly", "dart",
                                  "chase",   "orbit",  "bounce", "swoop",     "hover"};
    const auto i = static_cast<size_t>(p);
    return i < sizeof(names) / sizeof(names[0]) ? names[i] : "?";
}

glm::vec2 Bounds::randomPoint(float frac, float u, float v, float w) const {
    (void)w;
    if (box) return center + glm::vec2((u * 2 - 1) * half.x, (v * 2 - 1) * half.y) * frac;
    const float a = u * 2.0f * kPi;
    const float r = std::sqrt(v) * radius * frac;
    return center + glm::vec2(std::cos(a), std::sin(a)) * r;
}

Path choosePath(const PathParams& p) {
    if (!p.enabled) return Path::Classic;
    const float special = 0.15f + 0.75f * std::clamp(p.chaos, 0.0f, 1.0f);
    if (frand() >= special) return Path::Classic;
    struct W { Path path; float w; };
    static const W weights[] = {
        {Path::Varied, 3.0f}, {Path::Angled, 2.0f}, {Path::Corkscrew, 2.0f}, {Path::Firefly, 2.0f},
        {Path::Dart, 1.5f},   {Path::Chase, 1.5f},  {Path::Orbit, 1.5f},     {Path::Bounce, 2.0f},
        {Path::Swoop, 1.0f},  {Path::Hover, 1.0f},
    };
    float total = 0.0f;
    for (const auto& w : weights) total += w.w;
    float r = frand() * total;
    for (const auto& w : weights) {
        if (r < w.w) return w.path;
        r -= w.w;
    }
    return Path::Varied;
}

void spawnLight(std::vector<LightActor>& all, int i, Path path, const Scene& sc, const PathParams& p, bool initial) {
    LightActor& l = all[i];
    const Bounds& b = sc.bounds;
    const float V = liveSpeed(p);
    const float z0 = initial ? -frand() * 1000.0f : b.zSpawn - frand() * 200.0f;

    l.path = path;
    l.vel = glm::vec3(0.0f);
    l.speedMul = 1.0f;
    l.state = 0;
    l.timer = 0.0f;
    l.partner = -1;
    l.partnerSerial = 0;
    l.age = 0.0f;
    ++l.serial;

    auto inside = [&](float frac) { return b.randomPoint(frac, frand(), frand(), frand()); };

    switch (path) {
    case Path::Classic:
    case Path::Varied:
        if (b.box) {
            l.pos = glm::vec3(inside(1.0f), z0);
        } else if (initial) {  // index.html: random angle, r < 0.8 radius
            const float angle = frand() * 2.0f * kPi;
            const float r = frand() * b.radius * 0.8f;
            l.pos = {b.center.x + std::cos(angle) * r, b.center.y + std::sin(angle) * r, z0};
        } else {  // index.html respawn: square +/- radius
            l.pos = {b.center.x + (frand() * 2 - 1) * b.radius, b.center.y + (frand() * 2 - 1) * b.radius, z0};
        }
        if (path == Path::Varied) l.speedMul = std::exp(frange(std::log(0.3f), std::log(3.0f)));
        break;
    case Path::Angled: {
        // Enter from outside the cross-section, aimed at a point inside and closer to the camera.
        const float zStart = initial ? z0 : frange(-850.0f, -400.0f);
        const float a = frand() * 2.0f * kPi;
        const glm::vec2 dir(std::cos(a), std::sin(a));
        // Distance from the centre to the wall along `dir`.
        const float edge = b.box ? std::min(b.half.x / std::max(std::abs(dir.x), 1e-3f),
                                            b.half.y / std::max(std::abs(dir.y), 1e-3f))
                                 : b.radius;
        l.pos = glm::vec3(b.center + dir * edge * 1.2f, zStart);
        const glm::vec3 target(inside(0.5f), zStart + frange(150.0f, 450.0f));
        l.vel = glm::normalize(target - l.pos) * V * frange(1.0f, 2.5f);
        break;
    }
    case Path::Corkscrew:
        l.anchor = glm::vec3(inside(0.5f), z0);
        l.radius = (b.box ? std::min(b.half.x, b.half.y) : b.radius) * frange(0.15f, 0.35f);
        l.spin = frange(1.5f, 4.0f) * (frand() < 0.5f ? -1.0f : 1.0f);
        l.phase = frand() * 2.0f * kPi;
        l.speedMul = frange(0.7f, 1.6f);
        l.pos = l.anchor + glm::vec3(std::cos(l.phase), std::sin(l.phase), 0.0f) * l.radius;
        break;
    case Path::Firefly:
        l.pos = glm::vec3(inside(0.8f), z0);
        l.timer = frange(0.5f, 2.0f);
        break;
    case Path::Dart:
        l.pos = glm::vec3(inside(0.8f), z0);
        l.timer = frange(0.3f, 1.2f);
        break;
    case Path::Chase: {
        // Follow a light that is still far away (so the chaser doesn't pop in next to the camera).
        int best = -1;
        int seen = 0;
        for (int j = 0; j < static_cast<int>(all.size()); ++j) {
            if (j == i || all[j].pos.z > -300.0f) continue;
            if (all[j].path == Path::Classic || all[j].path == Path::Varied) continue;
            if (frand() * static_cast<float>(++seen) < 1.0f) best = j;  // reservoir sample
        }
        if (best < 0) {
            spawnLight(all, i, Path::Firefly, sc, p, initial);
            return;
        }
        l.partner = best;
        l.partnerSerial = all[best].serial;
        l.pos = all[best].pos + glm::vec3(frange(-20.0f, 20.0f), frange(-20.0f, 20.0f), -frange(40.0f, 90.0f));
        l.radius = frange(18.0f, 35.0f);  // following distance
        break;
    }
    case Path::Orbit: {
        // Pair up with a lonely orbiter if there is one, else start a new pair.
        for (int j = 0; j < static_cast<int>(all.size()); ++j) {
            LightActor& o = all[j];
            if (j == i || o.path != Path::Orbit || o.state != 0 || o.partner >= 0) continue;
            o.partner = i;  // primary remembers its satellite so no third light joins
            o.partnerSerial = l.serial;
            l.partner = j;
            l.partnerSerial = o.serial;
            l.state = 1;  // secondary: mirrors the primary
            l.pos = o.pos;
            return;
        }
        l.anchor = glm::vec3(inside(0.6f), z0);
        l.radius = frange(8.0f, 28.0f);
        l.spin = frange(1.2f, 3.0f) * (frand() < 0.5f ? -1.0f : 1.0f);
        l.phase = frand() * 2.0f * kPi;
        l.vel = randomUnit();  // orbit plane normal
        l.speedMul = frange(0.6f, 1.3f);
        l.pos = l.anchor;
        break;
    }
    case Path::Bounce: {
        l.pos = glm::vec3(inside(0.7f), z0);
        glm::vec3 d = randomUnit();
        d.z = std::abs(d.z) * 0.8f + 0.2f;
        l.vel = glm::normalize(d) * V * frange(1.2f, 2.5f);
        break;
    }
    case Path::Swoop: {
        l.pos = glm::vec3(inside(0.9f), initial ? z0 : b.zSpawn);
        const float a = frand() * 2.0f * kPi;
        l.anchor = sc.camPos + glm::vec3(std::cos(a), std::sin(a), 0.0f) * frange(12.0f, 40.0f) +
                   glm::vec3(0.0f, 0.0f, -frange(40.0f, 90.0f));
        l.vel = glm::normalize(l.anchor - l.pos) * V * frange(2.0f, 3.5f);
        break;
    }
    case Path::Hover:
        l.pos = glm::vec3(inside(0.8f), initial ? z0 : b.zSpawn);
        l.anchor = glm::vec3(sc.camPos.x, sc.camPos.y, 0.0f) +
                   glm::vec3(inside(0.4f) - b.center, -frange(120.0f, 280.0f));
        l.timer = frange(4.0f, 9.0f);
        break;
    case Path::Count:
        break;
    }
}

bool stepLight(std::vector<LightActor>& all, int i, float dt, const Scene& sc, const PathParams& p) {
    LightActor& l = all[i];
    const Bounds& b = sc.bounds;
    const float V = liveSpeed(p);
    const glm::vec3 prev = l.pos;
    l.age += dt;

    switch (l.path) {
    case Path::Classic:
    case Path::Varied:
        l.pos.z += p.baseSpeed * l.speedMul * dt;
        break;
    case Path::Angled:
        l.pos += l.vel * dt;
        break;
    case Path::Corkscrew:
        l.anchor.z += V * l.speedMul * dt;
        l.phase += l.spin * dt;
        l.pos = l.anchor + glm::vec3(std::cos(l.phase), std::sin(l.phase), 0.0f) * l.radius;
        break;
    case Path::Firefly: {
        l.timer -= dt;
        if (l.timer <= 0.0f) {
            l.state ^= 1;  // 0: wander, 1: pause
            l.timer = l.state ? frange(0.3f, 1.0f) : frange(0.8f, 2.5f);
        }
        if (l.state == 0) l.vel += randomUnit() * 260.0f * dt;
        l.vel *= std::exp(-(l.state ? 6.0f : 1.5f) * dt);
        contain(b, l, dt, 8.0f);
        l.pos += l.vel * dt;
        l.pos.z += V * 0.6f * dt;
        break;
    }
    case Path::Dart: {
        l.timer -= dt;
        if (l.timer <= 0.0f) {
            if (l.state == 0) {  // start a dash toward a random spot ahead
                const glm::vec3 to(b.randomPoint(0.8f, frand(), frand(), 0.0f), l.pos.z + frange(60.0f, 160.0f));
                l.vel = glm::normalize(to - l.pos) * V * frange(4.0f, 7.0f);
                l.timer = frange(0.2f, 0.45f);
                l.state = 1;
            } else {
                l.timer = frange(0.5f, 1.6f);
                l.state = 0;
            }
        }
        if (l.state == 0) l.vel *= std::exp(-10.0f * dt);
        l.pos += l.vel * dt;
        l.pos.z += V * 0.2f * dt;
        break;
    }
    case Path::Chase: {
        if (!partnerValid(all, l) || glm::length(all[l.partner].pos - l.pos) > 600.0f) {
            l.path = Path::Firefly;  // lost the leader: wander off on its own
            l.partner = -1;
            l.timer = 1.0f;
            break;
        }
        const glm::vec3 lead = all[l.partner].pos;
        glm::vec3 off = l.pos - lead;
        const float d = glm::length(off);
        const glm::vec3 target = d > 1e-3f ? lead + off / d * l.radius : lead;
        l.vel += ((target - l.pos) * 6.0f - l.vel * 3.0f) * dt;
        const float sp = glm::length(l.vel);
        const float maxSp = V * 5.0f;
        if (sp > maxSp) l.vel *= maxSp / sp;
        l.pos += l.vel * dt;
        break;
    }
    case Path::Orbit: {
        if (l.state == 1) {  // secondary
            if (!partnerValid(all, l) || all[l.partner].path != Path::Orbit) {
                l.state = 0;  // partner gone: become a primary around the current position
                l.partner = -1;
                l.anchor = l.pos;
                if (l.radius <= 0.0f) l.radius = 15.0f;
                if (l.spin == 0.0f) l.spin = 2.0f;
                if (glm::length(l.vel) < 0.5f) l.vel = glm::vec3(0, 0, 1);
                break;
            }
            const LightActor& o = all[l.partner];
            l.anchor = o.anchor;
            l.radius = o.radius;
            l.spin = o.spin;
            l.vel = o.vel;
            l.speedMul = o.speedMul;
            l.phase = o.phase + kPi;
        } else {
            l.anchor.z += V * l.speedMul * dt;
            l.phase += l.spin * dt;
            if (l.partner >= 0 && !partnerValid(all, l)) l.partner = -1;  // satellite left: accept a new one
        }
        glm::vec3 e1, e2;
        orbitBasis(glm::length(l.vel) > 0.5f ? glm::normalize(l.vel) : glm::vec3(0, 0, 1), e1, e2);
        l.pos = l.anchor + (e1 * std::cos(l.phase) + e2 * std::sin(l.phase)) * l.radius;
        break;
    }
    case Path::Bounce: {
        glm::vec3 next = l.pos + l.vel * dt;
        // Pictures first (exact segment test), then the cross-section wall.
        // At most a few picture bounces per light: a wall of pictures (grid layer) would trap it.
        if (sc.targets && l.state < 5) {
            float bestS = 2.0f;
            const Target* hit = nullptr;
            for (const auto& t : *sc.targets) {
                const float s = segmentHit(t, l.pos, next);
                if (s >= 0.0f && s < bestS) {
                    bestS = s;
                    hit = &t;
                }
            }
            if (hit) {
                l.vel = glm::reflect(l.vel, hit->normal);
                ++l.state;
                next = l.pos + (next - l.pos) * std::max(0.0f, bestS - 0.01f);
            }
        }
        const glm::vec2 xy(next);
        if (b.outside(xy) > -2.0f) {
            const glm::vec2 n = wallNormal(b, xy);
            const float vn = glm::dot(glm::vec2(l.vel), n);
            if (vn > 0.0f) {
                l.vel.x -= 2.0f * vn * n.x;
                l.vel.y -= 2.0f * vn * n.y;
            }
        }
        l.pos = next;
        // Keep a net drift toward the camera so a bouncer never gets stuck far away.
        l.vel.z += V * 0.3f * dt;
        break;
    }
    case Path::Swoop: {
        if (l.state == 0 && l.pos.z >= l.anchor.z) l.state = 1;  // passed the camera's side: carry on
        if (l.state == 0) {
            const glm::vec3 want = glm::normalize(l.anchor - l.pos) * glm::length(l.vel);
            l.vel += (want - l.vel) * std::min(1.0f, 3.0f * dt);
        }
        l.pos += l.vel * dt;
        break;
    }
    case Path::Hover: {
        if (l.state == 0) {  // fly to the hover spot, easing in
            const glm::vec3 to = l.anchor - l.pos;
            const float d = glm::length(to);
            const float sp = std::min(V * 3.0f, d * 1.5f + 5.0f);
            l.pos += (d > 1e-3f ? to / d : glm::vec3(0.0f)) * std::min(d, sp * dt);
            if (d < 3.0f) l.state = 1;
        } else if (l.state == 1) {  // bob
            l.timer -= dt;
            l.phase += dt;
            l.pos = l.anchor + glm::vec3(std::sin(l.phase * 1.3f) * 6.0f, std::sin(l.phase * 2.1f) * 4.0f,
                                         std::sin(l.phase * 0.7f) * 8.0f);
            if (l.timer <= 0.0f) {
                l.state = 2;
                const glm::vec2 out = wallNormal(b, glm::vec2(l.pos));
                l.vel = glm::vec3(out * V * 0.8f, V * 0.6f);
            }
        } else {
            l.vel *= 1.0f + 1.2f * dt;
            l.pos += l.vel * dt;
        }
        break;
    }
    case Path::Count:
        break;
    }
    (void)prev;

    // Left the scene?
    const float margin = std::max(60.0f, 0.5f * (b.box ? glm::length(b.half) : b.radius));
    if (l.pos.z > b.zExit) return false;
    if (l.pos.z < b.zSpawn - 800.0f) return false;
    if (b.outside(glm::vec2(l.pos)) > margin) return false;
    return true;
}

}  // namespace it::fx
