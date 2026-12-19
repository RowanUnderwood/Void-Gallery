#include "fx/Effects.h"

#include <cstdlib>
#include <iterator>
#include <string>

#include <algorithm>
#include <cmath>

#include "config/Config.h"
#include "fx/Models.h"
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

glm::vec3 brightHue() { return hslToRgb(frand(), 1.0f, 0.6f); }

// Where a light's particles come from, its direction and a size factor (models scale their effects).
struct EmitPoint {
    glm::vec3 pos;
    glm::vec3 dir;
    float scale;
};

EmitPoint socketOf(const LightActor& l) {
    if (l.model < 0) return {l.pos, {0, 1, 0}, 1.0f};
    const auto& def = modelLibrary()[l.model];
    const float size = def.size * l.scale * std::max(0.05f, l.power);
    if (def.socket == fx::Socket::None) return {l.pos, {0, 1, 0}, size / 5.0f};
    return {l.pos + l.orient * ((def.socketPos - def.anchor) * size), glm::normalize(l.orient * def.socketDir),
            size / 5.0f};
}

}  // namespace

int& impactCount() {
    static int n = 0;
    return n;
}

const char* emitterName(Emitter e) {
    static const char* names[] = {"none",  "fire",    "smoke",    "sparks",  "lightning", "blaster", "fireworks",
                                  "steam", "exhaust", "comet",    "sparkles", "bubbles",  "embers"};
    const auto i = static_cast<size_t>(e);
    return i < sizeof(names) / sizeof(names[0]) ? names[i] : "?";
}

void Effects::clear() {
    particles_.clear();
    shots_.clear();
    flashes_.clear();
    hits_.clear();
}

void Effects::assign(LightActor& l, const FxSettings& fx) const {
    l.emitter = 0;
    l.emitAcc = 0.0f;
    l.emitTimer = frange(0.3f, 2.0f);
    if (!fx.enabled || !fx.emitters || fx.maxParticles <= 0) return;
    // Test hook: IT_FX_EMITTER=lightning (or fire, ...) gives every light that effect.
    static const int forced = [] {
        const char* v = std::getenv("IT_FX_EMITTER");
        if (!v) return -1;
        static const char* names[] = {"none", "fire", "smoke", "sparks", "lightning", "blaster", "fireworks",
                                      "steam", "exhaust", "comet", "sparkles", "bubbles", "embers"};
        for (int i = 0; i < static_cast<int>(std::size(names)); ++i)
            if (std::string(v) == names[i]) return i;
        return -1;
    }();
    if (forced >= 0) {
        l.emitter = forced;
        return;
    }
    // Models with a natural spot for an effect usually use it.
    if (l.model >= 0) {
        const auto s = modelLibrary()[l.model].socket;
        Emitter e = Emitter::None;
        switch (s) {
        case fx::Socket::Flame: e = Emitter::Fire; break;
        case fx::Socket::Exhaust: e = Emitter::Exhaust; break;
        case fx::Socket::Barrel: e = Emitter::Blaster; break;
        case fx::Socket::Spout: e = Emitter::Steam; break;
        case fx::Socket::Top: e = Emitter::Sparkles; break;
        case fx::Socket::None: break;
        }
        if (e != Emitter::None && frand() < 0.85f) {
            l.emitter = static_cast<int>(e);
            return;
        }
    }
    if (frand() >= 0.2f + 0.6f * static_cast<float>(fx.chaos)) return;
    struct W { Emitter e; float w; };
    static const W weights[] = {
        {Emitter::Fire, 2.0f},    {Emitter::Smoke, 1.0f},     {Emitter::Sparks, 2.0f},   {Emitter::Lightning, 1.2f},
        {Emitter::Blaster, 1.2f}, {Emitter::Fireworks, 1.2f}, {Emitter::Comet, 2.0f},    {Emitter::Sparkles, 2.0f},
        {Emitter::Bubbles, 1.0f}, {Emitter::Embers, 1.5f},
    };
    float total = 0.0f;
    for (const auto& w : weights) total += w.w;
    float r = frand() * total;
    for (const auto& w : weights) {
        if (r < w.w) {
            l.emitter = static_cast<int>(w.e);
            return;
        }
        r -= w.w;
    }
}

void Effects::addFlash(const glm::vec3& p, const glm::vec3& srgb, float power, float life) {
    if (flashes_.size() >= 8) return;
    flashes_.push_back({p, srgbToLinear(srgb), power, life, life});
}

void Effects::burst(const glm::vec3& p, const glm::vec3& color, int n, float speed, float life) {
    for (int i = 0; i < n; ++i) {
        Particle* q = particles_.spawn();
        if (!q) return;
        q->pos = p;
        q->vel = randomUnit() * speed * frange(0.5f, 1.0f);
        q->life = q->maxLife = life * frange(0.6f, 1.0f);
        q->size0 = 0.9f;
        q->size1 = 0.4f;
        q->c0 = glm::vec4(glm::mix(color, glm::vec3(1.0f), 0.5f), 1.0f);
        q->c1 = glm::vec4(color, 0.0f);
        q->gravity = -30.0f;
        q->drag = 1.0f;
        q->stretch = 0.03f;
    }
}

void Effects::fireBurst(const glm::vec3& p, float radius, int n) {
    for (int i = 0; i < n; ++i) {
        Particle* q = particles_.spawn();
        if (!q) return;
        const bool smoke = frand() < 0.3f;
        q->pos = p + randomUnit() * radius * std::sqrt(frand());
        q->vel = glm::vec3(0, frange(10.0f, 25.0f), 0) + randomUnit() * 4.0f;
        q->life = q->maxLife = smoke ? frange(1.5f, 2.5f) : frange(0.4f, 0.9f);
        q->size0 = smoke ? 4.0f : 5.0f;
        q->size1 = smoke ? 12.0f : 1.0f;
        q->c0 = smoke ? glm::vec4(0.2f, 0.2f, 0.2f, 0.45f) : glm::vec4(1.0f, 0.75f, 0.3f, 0.9f);
        q->c1 = smoke ? glm::vec4(0.05f, 0.05f, 0.05f, 0.0f) : glm::vec4(0.9f, 0.15f, 0.05f, 0.0f);
        q->sprite = smoke ? Sprite::Smoke : Sprite::Dot;
        q->blend = smoke ? Blend::Alpha : Blend::Add;
        q->drag = 0.6f;
    }
}

void Effects::update(float dt, std::vector<LightActor>& lights, const Scene& sc, const FxSettings& fx) {
    particles_.setCapacity(fx.enabled && fx.emitters ? std::min(fx.maxParticles, caps::kMaxParticles) : 0);
    particles_.update(dt);
    for (int i = 0; i < static_cast<int>(lights.size()); ++i)
        if (lights[i].emitter && lights[i].power > 0.2f) emit(lights[i], dt, sc, fx, lights, i);
    stepShots(dt, sc, fx);
    for (size_t i = 0; i < flashes_.size();) {
        flashes_[i].life -= dt;
        if (flashes_[i].life <= 0.0f) {
            flashes_[i] = flashes_.back();
            flashes_.pop_back();
        } else {
            ++i;
        }
    }
    if (!fx.enabled || !fx.flashes) flashes_.clear();
}

void Effects::emit(LightActor& l, float dt, const Scene& sc, const FxSettings& fx, std::vector<LightActor>& all,
                   int self) {
    const EmitPoint s = socketOf(l);
    const float k = s.scale;
    const auto e = static_cast<Emitter>(l.emitter);
    const glm::vec3 up(0, 1, 0);

    // Continuous emitters: particles per second.
    auto stream = [&](float rate, auto&& fill) {
        l.emitAcc += rate * dt;
        while (l.emitAcc >= 1.0f) {
            l.emitAcc -= 1.0f;
            Particle* p = particles_.spawn();
            if (!p) {
                l.emitAcc = 0.0f;
                return;
            }
            fill(*p);
        }
    };
    auto smoke = [&](Particle& p, float alpha, float grow) {
        p.pos = s.pos + randomUnit() * k;
        p.vel = up * frange(4.0f, 8.0f) + randomUnit() * 2.0f;
        p.life = p.maxLife = frange(1.5f, 2.6f);
        p.size0 = 2.5f * k;
        p.size1 = grow * k;
        p.c0 = {0.28f, 0.28f, 0.3f, alpha};
        p.c1 = {0.1f, 0.1f, 0.1f, 0.0f};
        p.sprite = Sprite::Smoke;
        p.blend = Blend::Alpha;
        p.drag = 0.5f;
    };

    switch (e) {
    case Emitter::Fire: {
        stream(70.0f, [&](Particle& p) {
            p.pos = s.pos + randomUnit() * 0.8f * k;
            p.vel = up * frange(8.0f, 16.0f) * k + randomUnit() * 2.5f;
            p.life = p.maxLife = frange(0.35f, 0.7f);
            p.size0 = 3.0f * k;
            p.size1 = 0.6f * k;
            p.c0 = {1.0f, 0.8f, 0.35f, 0.9f};
            p.c1 = {0.9f, 0.15f, 0.05f, 0.0f};
            p.gravity = 6.0f;
        });
        if (frand() < 8.0f * dt)
            if (Particle* p = particles_.spawn()) smoke(*p, 0.3f, 9.0f);
        break;
    }
    case Emitter::Smoke:
        stream(18.0f, [&](Particle& p) { smoke(p, 0.4f, 12.0f); });
        break;
    case Emitter::Sparks:
        l.emitTimer -= dt;
        if (l.emitTimer <= 0.0f) {
            l.emitTimer = frange(0.25f, 0.9f);
            const int n = static_cast<int>(frange(10.0f, 20.0f));
            for (int i = 0; i < n; ++i) {
                Particle* p = particles_.spawn();
                if (!p) break;
                p->pos = s.pos;
                p->vel = randomUnit() * frange(25.0f, 55.0f) + up * 10.0f;
                p->life = p->maxLife = frange(0.5f, 0.9f);
                p->size0 = 0.9f;
                p->size1 = 0.4f;
                p->c0 = {1.0f, 0.92f, 0.55f, 1.0f};
                p->c1 = {1.0f, 0.4f, 0.1f, 0.0f};
                p->gravity = -40.0f;
                p->drag = 0.8f;
                p->stretch = 0.03f;
            }
        }
        break;
    case Emitter::Lightning:
        l.emitTimer -= dt;
        if (l.emitTimer <= 0.0f) {
            // Often, with the odd quick double strike.
            l.emitTimer = frand() < 0.25f ? frange(0.15f, 0.35f) : frange(0.5f, 1.4f);
            strike(s.pos, glm::mix(l.srgb, glm::vec3(0.6f, 0.75f, 1.0f), 0.6f), sc, all, self, fx);
        }
        break;
    case Emitter::Blaster: {
        l.emitTimer -= dt;
        if (l.emitTimer > 0.0f) break;
        // emitAcc counts the shots left in the current volley.
        if (l.emitAcc <= 0.0f) l.emitAcc = std::floor(frange(1.0f, 4.0f));
        l.emitAcc -= 1.0f;
        l.emitTimer = l.emitAcc > 0.0f ? 0.12f : frange(0.8f, 2.4f);
        glm::vec3 dir = s.dir;
        if (l.model < 0 || modelLibrary()[l.model].socket != fx::Socket::Barrel) {
            // Orbs and other models aim at a random picture ahead of them, or anywhere.
            dir = randomUnit();
            if (sc.targets && !sc.targets->empty()) {
                const Target& t = (*sc.targets)[static_cast<size_t>(frand() * sc.targets->size()) % sc.targets->size()];
                const glm::vec3 to = t.center - s.pos;
                if (glm::dot(to, to) < 500.0f * 500.0f && glm::dot(to, to) > 1.0f) dir = glm::normalize(to);
            } else if (sc.bounds.wallIsPictures) {
                dir = glm::normalize(glm::vec3(randomUnit().x, randomUnit().y, frange(-0.5f, 0.2f)));
            }
        }
        dir = glm::normalize(dir + randomUnit() * 0.06f);
        static const glm::vec3 colors[] = {{0.3f, 1.0f, 0.3f}, {1.0f, 0.25f, 0.2f}, {0.3f, 0.9f, 1.0f}, {1.0f, 0.3f, 1.0f}};
        const glm::vec3 c = l.model >= 0 && modelLibrary()[l.model].socket == fx::Socket::Barrel
                                ? l.srgb
                                : colors[static_cast<size_t>(frand() * 4) % 4];
        shots_.push_back({s.pos + dir * 1.5f, dir * 280.0f, c, 2.5f, 0.0f, Emitter::Blaster});
        for (int i = 0; i < 6; ++i)  // muzzle flash
            if (Particle* p = particles_.spawn()) {
                p->pos = s.pos;
                p->vel = (dir + randomUnit() * 0.5f) * frange(20.0f, 40.0f);
                p->life = p->maxLife = 0.12f;
                p->size0 = 1.6f;
                p->size1 = 0.3f;
                p->c0 = glm::vec4(glm::mix(c, glm::vec3(1.0f), 0.5f), 1.0f);
                p->c1 = glm::vec4(c, 0.0f);
            }
        if (fx.flashes) addFlash(s.pos, c, 2.0f, 0.08f);
        break;
    }
    case Emitter::Fireworks:
        l.emitTimer -= dt;
        if (l.emitTimer <= 0.0f) {
            l.emitTimer = frange(2.5f, 6.0f);
            const glm::vec3 v(frange(-15.0f, 15.0f), frange(50.0f, 80.0f), frange(-5.0f, 25.0f));
            shots_.push_back({s.pos, v, brightHue(), 4.0f, frange(0.9f, 1.5f), Emitter::Fireworks});
        }
        break;
    case Emitter::Steam:
        stream(25.0f, [&](Particle& p) {
            p.pos = s.pos;
            p.vel = s.dir * frange(6.0f, 11.0f) + up * 4.0f + randomUnit() * 1.5f;
            p.life = p.maxLife = frange(1.2f, 2.0f);
            p.size0 = 0.8f * k;
            p.size1 = 4.5f * k;
            p.c0 = {0.92f, 0.92f, 0.96f, 0.35f};
            p.c1 = {0.92f, 0.92f, 0.96f, 0.0f};
            p.sprite = Sprite::Smoke;
            p.blend = Blend::Alpha;
            p.drag = 0.7f;
        });
        break;
    case Emitter::Exhaust:
        stream(90.0f, [&](Particle& p) {
            p.pos = s.pos + randomUnit() * 0.3f * k;
            p.vel = s.dir * frange(25.0f, 45.0f) + randomUnit() * 4.0f;
            p.life = p.maxLife = frange(0.25f, 0.45f);
            p.size0 = 1.8f * k;
            p.size1 = 0.4f * k;
            p.c0 = {1.0f, 0.85f, 0.45f, 0.9f};
            p.c1 = {0.3f, 0.4f, 1.0f, 0.0f};
        });
        if (frand() < 10.0f * dt)
            if (Particle* p = particles_.spawn()) {
                smoke(*p, 0.25f, 7.0f);
                p->vel = s.dir * 10.0f;
            }
        break;
    case Emitter::Comet:
        stream(60.0f, [&](Particle& p) {
            p.pos = s.pos + randomUnit() * 0.5f * k;
            p.vel = randomUnit() * 1.0f;
            p.life = p.maxLife = frange(0.8f, 1.4f);
            p.size0 = 2.2f * k;
            p.size1 = 0.3f * k;
            p.c0 = glm::vec4(glm::mix(l.srgb, glm::vec3(1.0f), 0.3f), 0.8f);
            p.c1 = glm::vec4(l.srgb, 0.0f);
        });
        break;
    case Emitter::Sparkles:
        stream(25.0f, [&](Particle& p) {
            p.pos = s.pos + randomUnit() * frange(3.0f, 9.0f) * k;
            p.vel = randomUnit() * 2.0f;
            p.life = p.maxLife = frange(0.5f, 1.0f);
            p.size0 = 2.5f * k;
            p.size1 = 0.0f;
            p.c0 = glm::vec4(glm::mix(l.srgb, glm::vec3(1.0f), 0.5f), 1.0f);
            p.c1 = glm::vec4(l.srgb, 0.0f);
            p.sprite = Sprite::Star;
        });
        break;
    case Emitter::Bubbles:
        stream(8.0f, [&](Particle& p) {
            p.pos = s.pos + randomUnit() * 2.0f * k;
            p.vel = up * frange(6.0f, 10.0f) + randomUnit() * 3.0f;
            p.life = p.maxLife = frange(2.5f, 3.5f);
            p.size0 = p.size1 = frange(1.2f, 2.6f) * k;
            p.c0 = {0.75f, 0.92f, 1.0f, 0.7f};
            p.c1 = {0.75f, 0.92f, 1.0f, 0.0f};
            p.sprite = Sprite::Ring;
            p.blend = Blend::Alpha;
            p.drag = 0.3f;
        });
        break;
    case Emitter::Embers:
        stream(18.0f, [&](Particle& p) {
            p.pos = s.pos + randomUnit() * 3.0f * k;
            p.vel = randomUnit() * 4.0f + up * 5.0f;
            p.life = p.maxLife = frange(1.5f, 2.5f);
            p.size0 = 0.7f;
            p.size1 = 0.2f;
            p.c0 = {1.0f, 0.6f, 0.2f, 1.0f};
            p.c1 = {0.8f, 0.1f, 0.0f, 0.0f};
            p.gravity = 2.0f;
        });
        break;
    case Emitter::None:
    case Emitter::Count:
        break;
    }
}

// Jagged bolt from a to b (midpoint displacement). Each leaf is a line segment drawn twice: a thin white-hot
// core and a wide faint coloured glow. The whole bolt flickers: it is shown 2-3 times along the same path
// (return strokes), each time for a few frames. Branches are thinner and dimmer.
void Effects::bolt(const glm::vec3& a, const glm::vec3& b, const glm::vec3& color, int depth, float weight) {
    const glm::vec3 d = b - a;
    const float len = glm::length(d);
    if (depth == 0 || len < 6.0f) {
        for (int k = 0; k < static_cast<int>(boltStrokes_.size()); ++k) {
            const float delay = boltStrokes_[k];
            const float strength = k == 0 ? 1.0f : 0.75f;
            Particle* core = particles_.spawn();
            Particle* glow = core ? particles_.spawn() : nullptr;
            if (!glow) return;
            for (Particle* p : {core, glow}) {
                p->segment = true;
                p->pos = a;
                p->vel = d;
                p->delay = delay;
                p->life = p->maxLife = k + 1 == static_cast<int>(boltStrokes_.size()) ? 0.16f : 0.07f;
            }
            core->size0 = core->size1 = 0.55f * weight;
            core->c0 = {1.0f, 1.0f, 1.0f, strength};
            core->c1 = {0.85f, 0.9f, 1.0f, 0.5f * strength};
            glow->size0 = glow->size1 = 5.0f * weight;
            glow->c0 = glm::vec4(color, 0.55f * strength * weight);
            glow->c1 = glm::vec4(color, 0.0f);
        }
        return;
    }
    glm::vec3 side = glm::cross(d, randomUnit());
    if (glm::length(side) < 1e-4f) side = glm::vec3(1, 0, 0);
    const glm::vec3 mid = (a + b) * 0.5f + glm::normalize(side) * len * frange(-0.18f, 0.18f);
    bolt(a, mid, color, depth - 1, weight);
    bolt(mid, b, color, depth - 1, weight);
    if (depth >= 2 && frand() < 0.35f)
        bolt(mid, mid + (d * 0.45f + randomUnit() * len * 0.3f), color, depth - 2, weight * 0.6f);
}

void Effects::strike(const glm::vec3& from, const glm::vec3& color, const Scene& sc, std::vector<LightActor>& all,
                     int self, const FxSettings& fx) {
    glm::vec3 to;
    Hit hit;
    hit.cause = Emitter::Lightning;
    bool found = false;
    // A picture close by (one of the nearest few, at random).
    if (sc.targets) {
        int best[3] = {-1, -1, -1};
        float bestD[3] = {1e30f, 1e30f, 1e30f};
        for (int i = 0; i < static_cast<int>(sc.targets->size()); ++i) {
            const float d = glm::length((*sc.targets)[i].center - from);
            if (d > 220.0f) continue;
            for (int k = 0; k < 3; ++k)
                if (d < bestD[k]) {
                    for (int m = 2; m > k; --m) {
                        best[m] = best[m - 1];
                        bestD[m] = bestD[m - 1];
                    }
                    best[k] = i;
                    bestD[k] = d;
                    break;
                }
        }
        int n = 0;
        while (n < 3 && best[n] >= 0) ++n;
        if (n > 0) {
            const int i = best[static_cast<int>(frand() * n) % n];
            const Target& t = (*sc.targets)[i];
            to = t.center + t.axisU * t.halfU * frange(-0.7f, 0.7f) + t.axisV * t.halfV * frange(-0.7f, 0.7f);
            hit.target = i;
            hit.targetId = t.id;
            found = true;
        }
    }
    if (!found && sc.bounds.wallIsPictures) {  // the tunnel wall
        glm::vec2 xy = glm::vec2(from) - sc.bounds.center;
        xy = glm::length(xy) > 1.0f ? glm::normalize(xy) : glm::vec2(std::cos(frand() * 6.3f), std::sin(frand() * 6.3f));
        to = glm::vec3(sc.bounds.center + xy * sc.bounds.radius, from.z - frange(0.0f, 60.0f));
        hit.target = -1;
        found = true;
    }
    bool toLight = false;
    if (!found || frand() < 0.3f) {  // or another light
        for (int j = 0; j < static_cast<int>(all.size()); ++j) {
            if (j == self || glm::length(all[j].pos - from) > 260.0f) continue;
            to = all[j].pos;
            found = toLight = true;
            break;
        }
    }
    if (!found) to = from + randomUnit() * 50.0f;
    // Return strokes: 1-3 re-flashes along the same channel within ~0.3 s.
    boltStrokes_.assign(1, 0.0f);
    const int restrikes = static_cast<int>(frange(1.0f, 3.99f));
    for (int k = 0; k < restrikes; ++k) boltStrokes_.push_back(boltStrokes_.back() + frange(0.06f, 0.13f));
    bolt(from, to, color, 5, 1.0f);
    // One light flash covers the whole flicker (a flash takes a light slot while it lasts).
    if (fx.flashes) addFlash((from + to) * 0.5f, glm::vec3(0.7f, 0.8f, 1.0f), 4.0f, boltStrokes_.back() + 0.16f);
    if (found && !toLight) {
        hit.pos = to;
        hit.dir = glm::normalize(to - from + glm::vec3(1e-4f));
        hits_.push_back(hit);
        burst(to, color, 10, 30.0f, 0.5f);
    }
}

void Effects::fireworkBurst(const glm::vec3& p, const FxSettings& fx) {
    const glm::vec3 c1 = brightHue(), c2 = frand() < 0.5f ? brightHue() : glm::vec3(1.0f);
    const int n = std::min(140, std::max(20, (particles_.capacity() - particles_.count()) / 3));
    for (int i = 0; i < n; ++i) {
        Particle* q = particles_.spawn();
        if (!q) break;
        const glm::vec3 c = i % 3 ? c1 : c2;
        q->pos = p;
        q->vel = randomUnit() * frange(28.0f, 55.0f);
        q->life = q->maxLife = frange(1.4f, 2.2f);
        q->size0 = 1.8f;
        q->size1 = 0.5f;
        q->c0 = glm::vec4(glm::mix(c, glm::vec3(1.0f), 0.3f), 1.0f);
        q->c1 = glm::vec4(c, 0.0f);
        q->drag = 1.1f;
        q->gravity = -10.0f;
        q->stretch = 0.015f;
        if (frand() < 0.3f) q->sprite = Sprite::Star;
    }
    if (fx.flashes) addFlash(p, c1, 4.5f, 0.4f);
}

void Effects::stepShots(float dt, const Scene& sc, const FxSettings& fx) {
    const float margin = 80.0f;
    for (size_t i = 0; i < shots_.size();) {
        Shot& s = shots_[i];
        const glm::vec3 prev = s.pos;
        if (s.kind == Emitter::Fireworks) s.vel.y -= 15.0f * dt;
        s.pos += s.vel * dt;
        s.life -= dt;
        bool dead = s.life <= 0.0f;

        // Head (drawn this frame) and trail.
        Particle head;
        head.pos = s.pos;
        head.vel = s.vel;
        head.life = head.maxLife = 1.0f;
        head.size0 = head.size1 = s.kind == Emitter::Blaster ? 1.6f : 1.2f;
        head.c0 = head.c1 = glm::vec4(glm::mix(s.color, glm::vec3(1.0f), 0.4f), 1.0f);
        head.stretch = s.kind == Emitter::Blaster ? 0.025f : 0.0f;
        particles_.addTransient(head);
        if (Particle* t = particles_.spawn()) {
            t->pos = s.pos;
            t->vel = s.kind == Emitter::Fireworks ? randomUnit() * 3.0f - glm::vec3(0, 4, 0) : glm::vec3(0.0f);
            t->life = t->maxLife = s.kind == Emitter::Fireworks ? 0.5f : 0.15f;
            t->size0 = s.kind == Emitter::Fireworks ? 1.0f : 1.2f;
            t->size1 = 0.2f;
            t->c0 = glm::vec4(s.kind == Emitter::Fireworks ? glm::vec3(1.0f, 0.8f, 0.4f) : s.color, 0.8f);
            t->c1 = glm::vec4(s.color, 0.0f);
        }

        // Hits.
        if (!dead) {
            Hit hit;
            hit.cause = s.kind;
            float bestS = 2.0f;
            if (sc.targets)
                for (int k = 0; k < static_cast<int>(sc.targets->size()); ++k) {
                    const float h = segmentHit((*sc.targets)[k], prev, s.pos);
                    if (h >= 0.0f && h < bestS) {
                        bestS = h;
                        hit.target = k;
                        hit.targetId = (*sc.targets)[k].id;
                    }
                }
            if (bestS <= 1.0f) {
                hit.pos = prev + (s.pos - prev) * bestS;
            } else if (sc.bounds.wallIsPictures && sc.bounds.outside(glm::vec2(s.pos)) >= 0.0f) {
                hit.pos = s.pos;
                hit.target = -1;
                bestS = 0.0f;
            }
            if (bestS <= 1.0f) {
                hit.dir = glm::normalize(s.vel);
                hits_.push_back(hit);
                if (s.kind == Emitter::Fireworks) {
                    fireworkBurst(hit.pos, fx);
                } else {
                    burst(hit.pos, s.color, 12, 35.0f, 0.5f);
                    if (fx.flashes) addFlash(hit.pos - hit.dir * 3.0f, s.color, 1.5f, 0.1f);
                }
                dead = true;
                s.fuse = 1e9f;  // no burst below
            }
        }
        if (s.kind == Emitter::Fireworks && !dead) {
            s.fuse -= dt;
            if (s.fuse <= 0.0f) {
                fireworkBurst(s.pos, fx);
                dead = true;
            }
        }
        if (!dead && (s.pos.z > sc.bounds.zExit || sc.bounds.outside(glm::vec2(s.pos)) > margin ||
                      s.pos.z < sc.bounds.zSpawn - 600.0f))
            dead = true;
        if (dead) {
            shots_[i] = shots_.back();
            shots_.pop_back();
        } else {
            ++i;
        }
    }
    if (!fx.enabled || !fx.emitters) shots_.clear();
}

}  // namespace it::fx
