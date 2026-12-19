#include "modes/MovingLights.h"

#include <algorithm>
#include <cstdlib>
#include <string>

#include <glm/gtx/quaternion.hpp>

#include "config/Config.h"
#include "fx/Models.h"
#include "fx/Paths.h"
#include "modes/Mode.h"
#include "render/Renderer.h"

namespace it {

namespace {
constexpr float kFadeIn = 0.6f;  // seconds: lights that appear mid-scene fade in instead of popping

glm::vec3 bendOffset(float z, const glm::vec2& bend) {
    if (std::abs(bend.x) + std::abs(bend.y) <= 1e-6f) return glm::vec3(0.0f);
    const float dz = std::max(0.0f, -z);
    const float f = dz * dz * 0.00018f;
    return {bend.x * f, bend.y * f, 0.0f};
}

glm::vec3 bendPos(const glm::vec3& p, const glm::vec2& bend) { return p + bendOffset(p.z, bend); }

glm::vec3 bendDir(const glm::vec3& origin, const glm::vec3& dir, const glm::vec2& bend) {
    if (std::abs(bend.x) + std::abs(bend.y) <= 1e-6f) return dir;
    return glm::normalize(bendPos(origin + dir * 60.0f, bend) - bendPos(origin, bend));
}

fx::PathParams pathParams(const ModeSettings& s, const FxSettings& fx) {
    fx::PathParams p;
    p.baseSpeed = static_cast<float>(s.lightSpeed) * 15.0f;  // index.html: lightSpeed * 1.5 * dt * 10
    p.chaos = static_cast<float>(fx.chaos);
    p.enabled = fx.enabled && fx.paths;
    return p;
}
}  // namespace

void MovingLights::setup(const ModeSettings& s) {
    lights_.clear();
    pending_ = std::clamp(s.lightCount, 0, caps::kMaxLightCount);
    colorMode_ = s.lightColorMode;
}

void MovingLights::spawn(int i, const ModeSettings& s, const FxSettings& fx, const fx::Scene& scene, bool initial) {
    const fx::PathParams p = pathParams(s, fx);
    fx::spawnLight(lights_, i, fx::choosePath(p), scene, p, initial);
    Light& l = lights_[i];
    if (colorMode_ == "random") {
        l.srgb = hslToRgb(frand(), 1.0f, 0.5f);
    } else if (colorMode_ == "adaptive") {
        const glm::vec3 jitter(0.82f + 0.36f * frand(), 0.82f + 0.36f * frand(), 0.82f + 0.36f * frand());
        l.srgb = glm::clamp(glm::mix(glm::vec3(1.0f), accentSrgb_, 0.72f) * jitter, glm::vec3(0.25f), glm::vec3(1.0f));
    } else {
        l.srgb = glm::vec3(1.0f);
    }
    pickModel(l, fx);
    effects_.assign(l, fx);
    l.linear = srgbToLinear(l.srgb);
    l.prevPos = l.pos;
    l.heading = glm::vec3(0, 0, 1);
    // Initial lights are already in place; classic lights enter at the far end, deep in the fog.
    if (initial || l.path == fx::Path::Classic || l.path == fx::Path::Varied) l.age = kFadeIn;
}

void MovingLights::update(float dt, const ModeSettings& s, const FxSettings& fx, const fx::Scene& scene,
                          const glm::vec3& accentLinear, bool dustMotes, float audioBeat, float forwardSpeed) {
    accentSrgb_ = glm::pow(glm::clamp(accentLinear, glm::vec3(0.02f), glm::vec3(1.0f)), glm::vec3(1.0f / 2.2f));
    if (pending_ > 0) {
        lights_.assign(pending_, Light{});
        for (int i = 0; i < pending_; ++i) spawn(i, s, fx, scene, true);
        pending_ = 0;
    }
    const fx::PathParams p = pathParams(s, fx);
    for (int i = 0; i < static_cast<int>(lights_.size()); ++i) {
        if (!fx::stepLight(lights_, i, dt, scene, p)) spawn(i, s, fx, scene, false);
        Light& l = lights_[i];
        l.power = std::min(1.0f, l.age / kFadeIn);
        if (l.model >= 0) orient(l, dt, scene);
        l.prevPos = l.pos;
    }
    // Test hook: IT_FX_PREVIEW_MODEL=<name> parks light 0 as that model just in front of the camera,
    // slowly turning, so a screenshot shows it close up.
    static const char* preview = std::getenv("IT_FX_PREVIEW_MODEL");
    if (preview && !lights_.empty()) {
        const auto& lib = fx::modelLibrary();
        for (int m = 0; m < static_cast<int>(lib.size()); ++m)
            if (lib[m].name == preview) {
                Light& l = lights_[0];
                l.model = m;
                l.scale = 1.0f;
                l.srgb = lib[m].lightColor;
                l.pos = l.prevPos = scene.camPos + glm::vec3(0.0f, 0.0f, -16.0f);
                l.orient = glm::angleAxis(std::sin(l.age * 0.7f) * 0.6f, glm::vec3(0, 1, 0));
                l.emitter = 0;
            }
    }
    effects_.update(dt, lights_, scene, fx);

    // Foreground atmospheric dust motes drifting with the camera's forward motion so parallax
    // matches their true 3D depth inside the gallery/tunnel volume.
    if (dustMotes) {
        dust_.setCapacity(caps::kDesktop ? 360 : 120);
        dust_.update(dt);
        dustAcc_ += (caps::kDesktop ? 42.0f : 16.0f) * dt;
        const float spawnZSpan = std::clamp(forwardSpeed * 5.0f, 180.0f, 460.0f);
        while (dustAcc_ >= 1.0f) {
            dustAcc_ -= 1.0f;
            if (auto* q = dust_.spawn()) {
                const float r = std::max(36.0f, scene.bounds.radius);
                const float ang = frand() * 2.0f * kPi;
                const float rad = std::sqrt(frand()) * r * 0.90f;
                const float zOff = 35.0f + frand() * spawnZSpan;
                q->pos = glm::vec3(scene.bounds.center.x + std::cos(ang) * rad,
                                   scene.bounds.center.y + std::sin(ang) * rad, scene.camPos.z - zOff);
                const float vz = forwardSpeed * (0.85f + 0.30f * frand()) + (frand() - 0.5f) * 3.0f;
                q->vel = glm::vec3((frand() - 0.5f) * 2.2f, 0.5f + frand() * 1.6f, vz);
                q->life = q->maxLife = 3.5f + frand() * 3.0f;
                q->fadeIn = 0.22f;
                q->hdrBoost = 0.72f;  // crisp dust specks without oversized HDR bloom halos
                q->size0 = 0.24f + frand() * 0.22f;
                q->size1 = 0.12f;
                const glm::vec3 tint = glm::mix(glm::vec3(0.95f, 0.92f, 0.86f), accentSrgb_, 0.35f);
                q->c0 = glm::vec4(tint, 0.26f);
                q->c1 = glm::vec4(tint, 0.0f);
                q->sprite = fx::Sprite::Dot;
                q->blend = fx::Blend::Add;
            }
        }
    } else if (dust_.count() > 0) {
        dust_.clear();
    }
    // Optional audio beat burst: subtle sparkle pulse on a random light.
    beatCooldown_ = std::max(0.0f, beatCooldown_ - dt);
    if (audioBeat > 0.55f && beatCooldown_ <= 0.0f && !lights_.empty()) {
        beatCooldown_ = 0.28f;
        const Light& l = lights_[static_cast<size_t>(frand() * lights_.size()) % lights_.size()];
        effects_.burst(l.pos, l.srgb, caps::kDesktop ? 16 : 6, 36.0f, 0.65f);
    }

    impactTokens_ = std::min(1.0f, impactTokens_ + dt * static_cast<float>(fx.impactsPerMinute) / 60.0f);

    shade_.clear();
    hasSpots_ = false;
    const bool spots = fx.enabled && fx.spotlights;
    for (const auto& l : lights_) {
        ShadeLight sl{l.pos, l.linear * l.power, 1.0f};
        if (spots && l.model >= 0) {
            const auto& def = fx::modelLibrary()[l.model];
            if (def.spot) {
                sl.dir = glm::normalize(l.orient * def.spotDir);
                sl.angle = def.spotAngle;
                sl.cosOuter = std::cos(def.spotAngle);
                sl.cosPen = std::cos(def.spotAngle * 0.6f);
                sl.color *= kSpotBoost;
                hasSpots_ = true;
            }
        }
        shade_.push_back(sl);
    }
    for (const auto& f : effects_.flashes()) {
        const float t = f.life / f.maxLife;  // bright at once, then fades
        shade_.push_back({f.pos, f.linear * (f.power * t), 4.0f});
    }
}

void MovingLights::uploadUbo(float intensity, uint64_t frameIndex, int maxEval, const glm::vec2& bend) const {
    if (uboFrame_ == frameIndex && std::abs(uboIntensity_ - intensity) < 1e-3f) return;
    uboFrame_ = frameIndex;
    uboIntensity_ = intensity;
    gl::LightUboData d{};
    const int n = std::min<int>(static_cast<int>(shade_.size()), gl::kMaxUboLights);
    for (int i = 0; i < n; ++i) {
        const auto& l = shade_[i];
        const float range = l.cosOuter > -1.5f ? kSpotRange : kRange;
        d.posRange[i] = glm::vec4(bendPos(l.pos, bend), range);
        d.colorPow[i] = glm::vec4(l.color * intensity, l.priority);
        const glm::vec3 dir = l.cosOuter > -1.5f ? bendDir(l.pos, l.dir, bend) : l.dir;
        d.dirCos[i] = glm::vec4(dir, l.cosOuter);
        d.penShadow[i] = glm::vec4(l.cosPen, static_cast<float>(l.shadow), 0.0f, 0.0f);
    }
    d.counts = glm::ivec4(n, maxEval, 0, 0);
    ubo_.upload(d);
}

void MovingLights::pickModel(Light& l, const FxSettings& fx) {
    l.model = -1;
    l.scale = 1.0f;
    if (!fx.enabled || !fx.models) return;
    if (frand() >= 0.35f + 0.6f * static_cast<float>(fx.chaos)) return;
    const auto& lib = fx::modelLibrary();
    std::vector<int> allowed;
    for (int i = 0; i < static_cast<int>(lib.size()); ++i) {
        if (std::find(fx.disabledModels.begin(), fx.disabledModels.end(), lib[i].name) != fx.disabledModels.end()) continue;
        allowed.push_back(i);
    }
    if (allowed.empty()) return;
    l.model = allowed[static_cast<size_t>(frand() * allowed.size()) % allowed.size()];
    const auto& def = lib[l.model];
    l.scale = 0.8f + 0.45f * frand();
    // The model's own colour, nudged a little so two of the same don't look identical.
    const glm::vec3 jitter(0.9f + 0.2f * frand(), 0.9f + 0.2f * frand(), 0.9f + 0.2f * frand());
    l.srgb = glm::clamp(def.lightColor * jitter, glm::vec3(0.0f), glm::vec3(1.0f));
    l.orient = glm::angleAxis(frand() * 2.0f * kPi, glm::vec3(0, 1, 0));
    l.angVel = glm::normalize(glm::vec3(frand() - 0.5f, frand() - 0.5f, frand() - 0.5f) + glm::vec3(1e-3f)) *
               (0.4f + frand() * 1.2f);
    l.sweep = frand() * 2.0f * kPi;
}

void MovingLights::orient(Light& l, float dt, const fx::Scene& scene) {
    const auto& def = fx::modelLibrary()[l.model];
    if (dt > 0.0f) {
        const glm::vec3 v = (l.pos - l.prevPos) / dt;
        if (glm::dot(v, v) > 1e-4f) l.heading = glm::normalize(glm::mix(l.heading, glm::normalize(v), std::min(1.0f, 4.0f * dt)));
    }
    switch (def.facing) {
    case fx::Facing::Spin:
        l.orient = glm::normalize(glm::angleAxis(l.angVel.y * dt, glm::vec3(0, 1, 0)) * l.orient);
        break;
    case fx::Facing::Tumble:
        if (glm::dot(l.angVel, l.angVel) > 0.0f)
            l.orient = glm::normalize(glm::angleAxis(glm::length(l.angVel) * dt, glm::normalize(l.angVel)) * l.orient);
        break;
    case fx::Facing::Velocity: {
        const glm::quat want = glm::rotation(glm::vec3(0, 1, 0), l.heading);
        l.orient = glm::slerp(l.orient, want, std::min(1.0f, 5.0f * dt));
        break;
    }
    case fx::Facing::Sweep: {
        // Point outward at the pictures around (tunnel wall / floating cards), or ahead into the grid,
        // and sweep the beam around that direction.
        l.sweep += dt * 0.8f;
        glm::vec2 out = glm::vec2(l.pos) - scene.bounds.center;
        out = glm::length(out) > 1e-3f ? glm::normalize(out) : glm::vec2(1, 0);
        glm::vec3 aim = scene.bounds.box ? glm::vec3(0, 0, -1) : glm::normalize(glm::vec3(out * 0.8f, -0.6f));
        const glm::vec3 side = glm::normalize(glm::cross(aim, glm::vec3(0.3f, 1.0f, 0.1f)));
        const glm::vec3 up = glm::cross(side, aim);
        aim = glm::normalize(aim + side * 0.6f * std::sin(l.sweep) + up * 0.35f * std::sin(l.sweep * 1.7f));
        const glm::quat want = glm::rotation(def.spotDir, aim);
        l.orient = glm::slerp(l.orient, want, std::min(1.0f, 3.0f * dt));
        break;
    }
    }
}

glm::mat4 MovingLights::modelMatrix(const Light& l) const {
    const auto& def = fx::modelLibrary()[l.model];
    const float size = def.size * l.scale * std::max(0.05f, l.power);
    return glm::translate(glm::mat4(1.0f), l.pos) * glm::mat4_cast(l.orient) * glm::scale(glm::mat4(1.0f), glm::vec3(size)) *
           glm::translate(glm::mat4(1.0f), -def.anchor);
}

void MovingLights::prepareShadows(ModeContext& ctx, const std::function<void(const glm::mat4&)>& drawCasters) {
    if (shadowFrame_ == ctx.frameIndex) return;  // 3D SBS renders twice per frame
    shadowFrame_ = ctx.frameIndex;
    shadowCount_ = 0;
    for (auto& s : shade_) s.shadow = -1;
    const auto& fx = ctx.cfg.globals.fx;
    const int want = fx.enabled && fx.spotlights && fx.shadows ? std::min(fx.maxShadowedSpots, caps::kMaxShadowedSpots) : 0;
    if (want <= 0) return;
    // The spots nearest the camera get the shadows.
    std::vector<std::pair<float, int>> cand;
    for (int i = 0; i < static_cast<int>(lights_.size()) && i < static_cast<int>(shade_.size()); ++i)
        if (shade_[i].cosOuter > -1.5f && lights_[i].power > 0.5f)
            cand.push_back({glm::length(shade_[i].pos - ctx.cam.pos), i});
    if (cand.empty()) return;
    std::sort(cand.begin(), cand.end());
    const int n = std::min<int>(want, static_cast<int>(cand.size()));
    shadows_.ensure(std::min(fx.shadowRes, caps::kMaxFxShadowRes), caps::kMaxShadowedSpots);
    auto& depth = ctx.gfx.depth;
    const glm::vec2 bend = ctx.gfx.tunnelBend;
    for (int k = 0; k < n; ++k) {
        const int li = cand[k].second;
        ShadeLight& s = shade_[li];
        const glm::vec3 spos = bendPos(s.pos, bend);
        const glm::vec3 sdir = bendDir(s.pos, s.dir, bend);
        shadowMats_[k] = shadows_.render(k, spos, sdir, s.angle, kSpotRange, [&](const glm::mat4& vp) {
            depth.use();
            drawCasters(vp);
            if (meshes_.size() != fx::modelLibrary().size()) return;
            for (int j = 0; j < static_cast<int>(lights_.size()); ++j) {
                if (j == li || lights_[j].model < 0 || lights_[j].power <= 0.01f) continue;
                const glm::vec3 off = bendOffset(lights_[j].pos.z, bend);
                depth.set("uMVP", vp * glm::translate(glm::mat4(1.0f), off) * modelMatrix(lights_[j]));
                meshes_[lights_[j].model].draw();
                ++ctx.gfx.drawCalls;
            }
        });
        s.shadow = k;
        ++shadowCount_;
    }
}

void MovingLights::draw(ModeContext& ctx) const {
    Renderer& gfx = ctx.gfx;
    const Camera& cam = ctx.cam;
    const ModeSettings& s = ctx.cfg.cur();
    const float fogDensity = static_cast<float>(s.fogDensity);
    const float audioGain = 1.0f + ctx.audioEnergy * static_cast<float>(ctx.cfg.globals.pi.audioSensitivity) * 0.8f;
    const glm::vec2 bend = gfx.tunnelBend;
    uploadUbo(static_cast<float>(s.lightIntensity) * audioGain, ctx.frameIndex, 0, bend);

    bool anyModel = false;
    for (const auto& l : lights_) anyModel |= l.model >= 0;
    if (anyModel) {
        const auto& lib = fx::modelLibrary();
        if (meshes_.size() != lib.size()) {
            meshes_.clear();
            meshes_.resize(lib.size());
            for (size_t i = 0; i < lib.size(); ++i) meshes_[i].upload(lib[i].geo.verts, lib[i].geo.idx);
        }
        auto& sh = gfx.prop;
        sh.use();
        sh.set("uView", cam.view());
        sh.set("uProj", cam.proj());
        sh.set("uCamPos", cam.pos);
        sh.set("uAmbient", glm::vec3(static_cast<float>(s.ambientIntensity)));
        sh.set("uFogColor", gfx.fogColor);
        sh.set("uFogDensity", fogDensity);
        sh.set("uHdrOut", gfx.hdrOut ? 1 : 0);
        sh.set("uBend", bend);
        glDisable(GL_CULL_FACE);
        for (size_t li = 0; li < lights_.size(); ++li) {
            const Light& l = lights_[li];
            if (l.model < 0 || l.power <= 0.01f) continue;
            sh.set("uSelfIndex", static_cast<int>(li));
            sh.set("uModel", modelMatrix(l));
            sh.set("uGlowColor", l.srgb);
            sh.set("uGlow", l.power);
            meshes_[l.model].draw();
            ++gfx.drawCalls;
        }
    }
    for (const auto& l : lights_) {
        if (l.power <= 0.01f || l.model >= 0) continue;
        glm::mat4 m = glm::translate(glm::mat4(1.0f), bendPos(l.pos, bend));
        if (l.power < 1.0f) m = glm::scale(m, glm::vec3(l.power));
        gfx.drawUnlit(gfx.sphere, m, cam, glm::vec4(l.srgb, 1.0f), fogDensity, 2.8f);
    }

    // Volumetric raymarched / shadowed spotlight cones for FX spotlights (flashlight, desk lamp, lighthouse).
    const auto& pi = ctx.cfg.globals.pi;
    const float volScale = static_cast<float>(pi.volumetricIntensity);
    if (hasSpots_ && pi.volumetricLights && volScale > 0.001f) {
        const GLuint depthTex = ctx.target ? ctx.target->snapshotDepth() : 0;
        const int tw = ctx.target ? ctx.target->width() : ctx.screenW;
        const int th = ctx.target ? ctx.target->height() : ctx.screenH;
        const int qual = pi.volumetricQuality;
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
        glDepthMask(GL_FALSE);
        for (size_t i = 0; i < lights_.size() && i < shade_.size(); ++i) {
            const auto& sl = shade_[i];
            if (sl.cosOuter <= -1.5f || lights_[i].power <= 0.05f) continue;
            VolumetricConeParams vp;
            vp.origin = bendPos(sl.pos, bend);
            vp.dir = bendDir(sl.pos, sl.dir, bend);
            // Sleeker, well-proportioned cone so shafts frame the scene instead of filling the viewport.
            vp.halfAngle = sl.angle * 0.72f;
            vp.length = 115.0f;
            vp.linearColor = sl.color / kSpotBoost;
            vp.intensity = 0.095f * volScale * lights_[i].power * audioGain;
            vp.time = ctx.time;
            vp.fogDensity = fogDensity;
            vp.quality = qual;
            vp.sceneDepthTex = depthTex;
            vp.targetW = tw;
            vp.targetH = th;
            if (sl.shadow >= 0 && shadowCount_ > 0) {
                vp.shadowTex = shadows_.texture();
                vp.shadowLayer = sl.shadow;
                vp.shadowMat = shadowMats_[sl.shadow];
            }
            gfx.drawVolumetricCone(vp, cam);
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    const_cast<fx::Effects&>(effects_).draw(gfx.particle, cam.view(), cam.proj(), fogDensity, gfx.fogColor, gfx.hdrOut,
                                            gfx.tunnelBend);
    if (ctx.cfg.globals.pi.dustMotes && dust_.count() > 0) {
        const_cast<fx::ParticleSystem&>(dust_).draw(gfx.particle, cam.view(), cam.proj(), fogDensity, gfx.fogColor,
                                                    gfx.hdrOut, gfx.tunnelBend, 18.0f);
    }
}

int MovingLights::nearest(const glm::vec3& p, int maxN, int* out) const {
    struct Cand { float key; int i; };
    constexpr int kMax = caps::kMaxLightCount + 8;  // lights + flashes
    Cand c[kMax];
    int n = 0;
    for (int i = 0; i < static_cast<int>(shade_.size()) && n < kMax; ++i) {
        const auto& l = shade_[i];
        if (l.color.x + l.color.y + l.color.z <= 0.0f) continue;
        const glm::vec3 d = l.pos - p;
        const float d2 = glm::dot(d, d);
        if (d2 < kRange * kRange) c[n++] = {d2 / l.priority, i};
    }
    const int k = std::min(n, maxN);
    std::partial_sort(c, c + k, c + n, [](const Cand& a, const Cand& b) { return a.key < b.key; });
    for (int i = 0; i < k; ++i) out[i] = c[i].i;
    return k;
}

std::string MovingLights::pathSummary() const {
    int counts[static_cast<int>(fx::Path::Count)] = {};
    for (const auto& l : lights_) ++counts[static_cast<int>(l.path)];
    std::string out;
    for (int i = 0; i < static_cast<int>(fx::Path::Count); ++i) {
        if (!counts[i]) continue;
        if (!out.empty()) out += ' ';
        out += fx::pathName(static_cast<fx::Path>(i));
        out += ':';
        out += std::to_string(counts[i]);
    }
    int models = 0, emitters = 0;
    for (const auto& l : lights_) {
        models += l.model >= 0;
        emitters += l.emitter != 0;
    }
    out += "  models " + std::to_string(models) + "  emitters " + std::to_string(emitters) + "  particles " +
           std::to_string(effects_.particleCount()) + "  shots " + std::to_string(effects_.projectileCount()) +
           "  flashes " + std::to_string(effects_.flashes().size()) + "  shadows " + std::to_string(shadowCount_);
    return out;
}

}  // namespace it
