#include "modes/ChristmasMode.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "assets/LivingFrames.h"

namespace it {

namespace {

constexpr float kRegenFadeSec = 0.65f;

glm::mat4 lookAtRotation(const glm::vec3& eye, const glm::vec3& target) {
    glm::vec3 f = target - eye;
    const float fl = glm::length(f);
    f = fl > 1e-4f ? f / fl : glm::vec3(0, 0, -1);
    glm::vec3 up(0, 1, 0);
    if (std::abs(glm::dot(f, up)) > 0.995f) up = glm::vec3(0, 0, 1);
    const glm::vec3 r = glm::normalize(glm::cross(f, up));
    const glm::vec3 u = glm::cross(r, f);
    glm::mat4 m(1.0f);
    m[0] = glm::vec4(r, 0.0f);
    m[1] = glm::vec4(u, 0.0f);
    m[2] = glm::vec4(-f, 0.0f);
    return m;
}

void appendFrameBox(prim::Geometry& dst, const glm::mat4& xf, const glm::vec3& size, const glm::vec3& srgb,
                    float rough, float metal) {
    const prim::Geometry b = prim::box(size);
    const uint32_t base = static_cast<uint32_t>(dst.verts.size());
    const glm::mat3 nmat = glm::transpose(glm::inverse(glm::mat3(xf)));
    for (const auto& v : b.verts) {
        gl::Vertex o;
        o.pos = glm::vec3(xf * glm::vec4(v.pos, 1.0f));
        o.nrm = glm::normalize(nmat * v.nrm);
        o.uv = {rough, metal};
        o.tan = glm::vec4(srgb, 0.0f);
        dst.verts.push_back(o);
    }
    for (uint32_t i : b.idx) dst.idx.push_back(base + i);
}

}  // namespace

ChristmasMode::ChristmasMode(ModeContext& ctx) : Mode(ctx), rng_(std::random_device{}()) {}

size_t ChristmasMode::texturesNeeded() const {
    return static_cast<size_t>(std::clamp(ctx_.cfg.cur().totalImages, 8, caps::kMaxChristmasImages));
}

std::string ChristmasMode::status() const {
    char buf[180];
    static const char* kShotNames[] = {"orbit", "canopy", "interior", "ascent"};
    std::snprintf(buf, sizeof(buf), "tree: %s  theme %s  lights %s (%zu)  topper %s  photos %zu  cam %s",
                  tree_.silhouetteName.c_str(), tree_.theme.name.c_str(), lightStyleName(tree_.lightStyle),
                  tree_.bulbs.size(), topperName(tree_.topper), photos_.size(),
                  kShotNames[static_cast<size_t>(shot_) % 4]);
    return buf;
}

float ChristmasMode::frameWarp() const {
    if (regen_ == Regen::None || ctx_.cfg.globals.pi.regenTransition != "warp") return 0.0f;
    return smoothstep01(fade_);
}

void ChristmasMode::requestNewTree() {
    if (regen_ != Regen::None) return;
    if (ctx_.cfg.globals.pi.regenTransition == "cut") {
        buildTree();
        return;
    }
    regen_ = Regen::FadingOut;
}

void ChristmasMode::enter() {
    regen_ = Regen::None;
    fade_ = 0.0f;
    buildTree();
}

void ChristmasMode::exit() {
    clearTree();
    ubo_.release();
    lightParticles_.release();
    snowParticles_.release();
    built_ = false;
}

void ChristmasMode::clearTree() {
    foliageMesh_.release();
    ornamentsMesh_.release();
    glassMesh_.release();
    photoFramesMesh_.release();
    presentMeshes_.clear();
    pendingSlots_.clear();
    photos_.clear();
    globeFlakes_.clear();
    snowParticles_.clear();
    lightParticles_.clear();
    photoFramesDirty_ = false;
}

void ChristmasMode::buildTree() {
    clearTree();
    const auto& pi = ctx_.cfg.globals.pi;
    TreeGenParams p;
    p.themeName = pi.treeTheme;
    p.lightStyleName = pi.treeLightStyle;
    p.adaptiveAccentSrgb =
        glm::pow(glm::clamp(ctx_.accentColor, glm::vec3(0.08f), glm::vec3(1.0f)), glm::vec3(1.0f / 2.2f));
    p.ornamentDensity = static_cast<float>(pi.treeOrnamentDensity);
    p.targetPhotos = static_cast<int>(texturesNeeded());
    p.highDetail = caps::kDesktop;

    tree_ = generateChristmasTree(p, rng_);
    foliageMesh_.upload(tree_.foliage.verts, tree_.foliage.idx);
    ornamentsMesh_.upload(tree_.ornaments.verts, tree_.ornaments.idx);
    glassMesh_.upload(tree_.glass.verts, tree_.glass.idx);
    presentMeshes_.resize(tree_.presents.size());
    for (size_t i = 0; i < tree_.presents.size(); ++i)
        presentMeshes_[i].upload(tree_.presents[i].geo.verts, tree_.presents[i].geo.idx);

    pendingSlots_ = tree_.photoSlots;

    // Seed gentle swirling internal micro-snowflakes inside every mini snow globe.
    const int flakesPerGlobe = caps::kDesktop ? 14 : 6;
    for (size_t si = 0; si < tree_.photoSlots.size(); ++si) {
        const auto& sl = tree_.photoSlots[si];
        if (sl.kind != TreePhotoSlot::Kind::SnowGlobe || sl.globeRadius <= 0.1f) continue;
        for (int k = 0; k < flakesPerGlobe; ++k) {
            GlobeFlake gf;
            gf.slotIdx = static_cast<int>(si);
            const float a = frand() * 2.0f * kPi;
            const float r = std::sqrt(frand()) * sl.globeRadius * 0.82f;
            gf.localPos = {std::cos(a) * r, (frand() - 0.5f) * sl.globeRadius * 1.2f, std::sin(a) * r};
            gf.phase = frand() * 2.0f * kPi;
            gf.speed = 0.5f + frand() * 0.9f;
            gf.radius = r;
            gf.size = 0.08f + frand() * 0.08f;
            globeFlakes_.push_back(gf);
        }
    }

    treeAge_ = 0.0f;
    shot_ = CamShot::Orbit;
    shotTime_ = 0.0f;
    shotDuration_ = 16.0f;
    camAngle_ = frand() * 2.0f * kPi;
    camInitialized_ = false;
    built_ = true;
}

void ChristmasMode::processSpawns() {
    if (pendingSlots_.empty()) return;
    while (!pendingSlots_.empty()) {
        TexRef tex = ctx_.textures.take();
        if (!tex) break;
        const TreePhotoSlot sl = pendingSlots_.back();
        pendingSlots_.pop_back();
        const float ratio = std::clamp(tex->ratio(), 0.45f, 2.2f);
        float w = sl.maxSize, h = sl.maxSize;
        if (ratio > 1.0f) h = w / ratio;
        else w = h * ratio;
        photos_.push_back({sl, std::move(tex), w, h});
        photoFramesDirty_ = true;
    }
}

void ChristmasMode::rebuildPhotoFrames() {
    prim::Geometry g;
    for (const auto& item : photos_) {
        if (item.slot.presentIndex >= 0) continue;  // present tags float dynamically with their gift
        const glm::mat4 m = photoMatrix(item);
        const float w = item.w, h = item.h;
        const glm::vec3 fc = item.slot.frameColor;
        const bool isPolaroid = item.slot.kind == TreePhotoSlot::Kind::GarlandPolaroid;
        const bool isGlobe = item.slot.kind == TreePhotoSlot::Kind::SnowGlobe;
        const float rough = isPolaroid ? 0.82f : 0.22f;
        const float metal = isPolaroid ? 0.0f : 0.85f;
        if (isGlobe) {
            // Delicate thin brass edge bezel inside the glass dome
            appendFrameBox(g, m, {w + 0.26f, h + 0.26f, 0.14f}, fc, 0.18f, 0.92f);
        } else if (isPolaroid) {
            // Classic Polaroid white border with deeper bottom chin + brass clip
            const glm::mat4 pm = glm::translate(m, {0.0f, -h * 0.07f, 0.0f});
            appendFrameBox(g, pm, {w + 0.55f, h + 0.55f + h * 0.18f, 0.14f}, fc, 0.85f, 0.0f);
            appendFrameBox(g, glm::translate(m, {0.0f, h * 0.5f + 0.42f, 0.0f}), {0.42f, 0.55f, 0.26f},
                           tree_.theme.metal, 0.20f, 0.90f);
        } else {
            // Ornate gilded/wood hanging keepsake frame + top crown hanger
            const float pad = item.slot.kind == TreePhotoSlot::Kind::Medallion ? 0.72f : 0.52f;
            appendFrameBox(g, m, {w + pad, h + pad, 0.26f}, fc, rough, metal);
            appendFrameBox(g, glm::translate(m, {0.0f, h * 0.5f + pad * 0.5f + 0.45f, 0.0f}), {0.55f, 0.75f, 0.35f},
                           tree_.theme.metal, 0.18f, 0.92f);
        }
    }
    photoFramesMesh_.upload(g.verts, g.idx, GL_TRIANGLES, true);
    photoFramesDirty_ = false;
}

glm::mat4 ChristmasMode::presentMatrix(size_t i) const {
    const auto& p = tree_.presents[i];
    const float bob = std::sin(time_ * 1.15f + p.bobPhase) * p.bobAmp;
    const float spin = p.rotY + std::sin(time_ * 0.45f + p.bobPhase) * 0.18f;
    glm::mat4 m = glm::translate(glm::mat4(1.0f), p.basePos + glm::vec3(0.0f, bob, 0.0f));
    m = glm::rotate(m, spin, {0, 1, 0});
    return m;
}

glm::mat4 ChristmasMode::photoMatrix(const PhotoItem& item) const {
    const auto& sl = item.slot;
    if (sl.presentIndex >= 0 && static_cast<size_t>(sl.presentIndex) < tree_.presents.size()) {
        glm::mat4 m = presentMatrix(static_cast<size_t>(sl.presentIndex));
        m = glm::translate(m, sl.pos);
        m = glm::rotate(m, sl.yaw, {0, 1, 0});
        m = glm::rotate(m, sl.tilt, {1, 0, 0});
        return m;
    }
    // Subtle pendulum sway for hanging photo ornaments
    const float sway = (sl.kind == TreePhotoSlot::Kind::SnowGlobe)
                           ? 0.0f
                           : std::sin(time_ * 1.05f + sl.pos.x * 0.25f + sl.pos.y * 0.18f) * 0.05f;
    glm::mat4 m = glm::translate(glm::mat4(1.0f), sl.pos);
    m = glm::rotate(m, sl.yaw, {0, 1, 0});
    m = glm::rotate(m, sl.tilt, {1, 0, 0});
    m = glm::rotate(m, sway, {0, 0, 1});
    return m;
}

void ChristmasMode::updateCamera(float dt) {
    const float speed = static_cast<float>(ctx_.cfg.cur().cameraSpeed);
    shotTime_ += dt * speed;
    camAngle_ += dt * speed * 0.24f;

    if (shotTime_ >= shotDuration_) {
        shotTime_ = 0.0f;
        const int next = (static_cast<int>(shot_) + 1) % static_cast<int>(CamShot::Count);
        shot_ = static_cast<CamShot>(next);
        if (shot_ == CamShot::Orbit) shotDuration_ = 16.0f;
        else if (shot_ == CamShot::CanopyGlide) shotDuration_ = 15.0f;
        else if (shot_ == CamShot::InteriorFly) {
            shotDuration_ = 12.0f;
            if (!tree_.corridors.empty()) shotCorridor_ = (shotCorridor_ + 1) % static_cast<int>(tree_.corridors.size());
        } else {
            shotDuration_ = 13.0f;
        }
    }

    const float u = std::clamp(shotTime_ / std::max(shotDuration_, 1.0f), 0.0f, 1.0f);
    const float midY = tree_.baseY + tree_.height * 0.46f;
    glm::vec3 wantPos(0.0f, midY, tree_.baseRadius * 2.7f);
    glm::vec3 wantLook(0.0f, midY, 0.0f);

    if (shot_ == CamShot::Orbit) {
        const float r = tree_.baseRadius * (2.55f + 0.35f * std::sin(u * kPi * 2.0f));
        const float y = midY + std::sin(u * kPi * 2.0f - kPi * 0.3f) * (tree_.height * 0.28f);
        wantPos = {std::cos(camAngle_) * r, y, std::sin(camAngle_) * r};
        wantLook = {0.0f, midY + std::sin(u * kPi) * 6.0f, 0.0f};
    } else if (shot_ == CamShot::CanopyGlide) {
        // Skim close along the outer decorated canopy and gently glance toward nearby photo ornaments/snow globes.
        const float y = tree_.baseY + 8.0f + (0.12f + 0.72f * smoothstep01(u)) * (tree_.height - 16.0f);
        const float r = tree_.canopyRadiusAt(y) + 14.5f;
        wantPos = {std::cos(camAngle_ * 1.15f) * r, y, std::sin(camAngle_ * 1.15f) * r};
        wantLook = {std::cos(camAngle_ * 1.15f) * (tree_.canopyRadiusAt(y) * 0.45f), y - 1.5f,
                    std::sin(camAngle_ * 1.15f) * (tree_.canopyRadiusAt(y) * 0.45f)};
        // Curator-style gentle gaze toward the closest photo ornament / mini snow globe in front of the glide
        float bestD = 32.0f;
        for (const auto& item : photos_) {
            const glm::vec3 p = glm::vec3(photoMatrix(item)[3]);
            const float d = glm::distance(wantPos, p);
            if (d < bestD && d > 4.5f) {
                bestD = d;
                wantLook = glm::mix(wantLook, p, 0.65f);
            }
        }
    } else if (shot_ == CamShot::InteriorFly) {
        // Collision-safe flight inside the open radial corridor between vertical branch tiers.
        const TreeFlyCorridor cor =
            tree_.corridors.empty() ? TreeFlyCorridor{midY, tree_.trunkBaseR + 5.5f, tree_.baseRadius * 0.65f}
                                    : tree_.corridors[shotCorridor_ % tree_.corridors.size()];
        const float rSafe = std::clamp(glm::mix(cor.rInner, cor.rOuter, 0.55f + 0.25f * std::sin(u * kPi * 2.0f)),
                                       tree_.trunkBaseR + 5.0f, std::max(tree_.trunkBaseR + 6.0f, cor.rOuter));
        const float a = camAngle_ * 1.25f;
        wantPos = {std::cos(a) * rSafe, cor.y + std::sin(u * kPi * 2.0f) * 1.8f, std::sin(a) * rSafe};
        // Look ahead along the curved bough tunnel and slightly outward through lights & hanging photos
        const float aAhead = a + 0.55f;
        wantLook = {std::cos(aAhead) * (rSafe + 10.0f), cor.y + 1.5f, std::sin(aAhead) * (rSafe + 10.0f)};
    } else {  // LowAscent: rise from below the floating presents & skirt up to the glowing topper
        const float s = smoothstep01(u);
        const float y = glm::mix(tree_.baseY - 12.0f, tree_.topperPos.y + 6.0f, s);
        const float r = glm::mix(tree_.baseRadius * 1.55f, 24.0f, s);
        const float a = camAngle_ * 1.1f;
        wantPos = {std::cos(a) * r, y, std::sin(a) * r};
        wantLook = {0.0f, glm::mix(tree_.baseY + 8.0f, tree_.topperPos.y, std::pow(s, 0.7f)), 0.0f};
    }

    // Subtle mouse parallax offset
    wantPos.x += ctx_.mouse.x * 12.0f;
    wantPos.y += ctx_.mouse.y * 8.0f;

    if (!camInitialized_) {
        smoothPos_ = wantPos;
        smoothLook_ = wantLook;
        camInitialized_ = true;
    } else {
        const float kPos = 1.0f - std::exp(-dt * 2.2f);
        const float kLook = 1.0f - std::exp(-dt * 3.0f);
        smoothPos_ = glm::mix(smoothPos_, wantPos, kPos);
        smoothLook_ = glm::mix(smoothLook_, wantLook, kLook);
    }

    ctx_.cam.pos = smoothPos_;
    ctx_.cam.rot = glm::quat_cast(lookAtRotation(smoothPos_, smoothLook_));
}

void ChristmasMode::updateSnow(float dt) {
    if (!ctx_.cfg.globals.pi.dustMotes) {
        if (snowParticles_.count() > 0) snowParticles_.clear();
        return;
    }
    snowParticles_.setCapacity(caps::kDesktop ? 420 : 140);
    snowParticles_.update(dt);
    snowAcc_ += (caps::kDesktop ? 36.0f : 14.0f) * dt;
    while (snowAcc_ >= 1.0f) {
        snowAcc_ -= 1.0f;
        if (auto* q = snowParticles_.spawn()) {
            const float a = frand() * 2.0f * kPi;
            const float rad = (0.35f + std::sqrt(frand()) * 2.8f) * tree_.baseRadius;
            q->pos = {std::cos(a) * rad, tree_.topperPos.y + 18.0f + frand() * 25.0f, std::sin(a) * rad};
            q->vel = {(frand() - 0.5f) * 3.5f, -(4.5f + frand() * 5.0f), (frand() - 0.5f) * 3.5f};
            q->life = q->maxLife = 8.0f + frand() * 6.0f;
            q->fadeIn = 0.15f;
            q->hdrBoost = 0.78f;
            q->size0 = 0.28f + frand() * 0.34f;
            q->size1 = 0.16f;
            q->c0 = {0.92f, 0.96f, 1.0f, 0.40f + frand() * 0.25f};
            q->c1 = {0.88f, 0.94f, 1.0f, 0.0f};
            q->sprite = fx::Sprite::Dot;
            q->blend = fx::Blend::Add;
        }
    }
}

void ChristmasMode::uploadTreeLights() const {
    const ModeSettings& s = ctx_.cfg.cur();
    const float audioGain = 1.0f + ctx_.audioEnergy * static_cast<float>(ctx_.cfg.globals.pi.audioSensitivity) * 0.8f;
    const float intensity = static_cast<float>(s.lightIntensity) * audioGain;

    gl::LightUboData d{};
    const int n = std::min<int>(static_cast<int>(tree_.clusterLights.size()), gl::kMaxUboLights);
    for (int i = 0; i < n; ++i) {
        const auto& cl = tree_.clusterLights[i];
        const float tw = cl.isTopper ? (0.90f + 0.10f * std::sin(time_ * 2.4f))
                                     : (0.78f + 0.22f * std::sin(time_ * 2.1f + cl.phase));
        d.posRange[i] = glm::vec4(cl.pos, cl.range);
        d.colorPow[i] = glm::vec4(cl.linearColor * intensity * tw, 1.0f);
        d.dirCos[i] = glm::vec4(0.0f, 0.0f, 1.0f, -2.0f);  // omnidirectional point light
        d.penShadow[i] = glm::vec4(-2.0f, -1.0f, 0.0f, 0.0f);
    }
    d.counts = glm::ivec4(n, caps::kDesktop ? 0 : std::min(ctx_.maxLightsPerDraw, caps::kMaxLightsPerDraw), 0, 0);
    ubo_.upload(d);
}

void ChristmasMode::update(float dt, float time) {
    time_ = time;
    if (!built_) return;
    processSpawns();
    if (photoFramesDirty_) rebuildPhotoFrames();

    // Auto-regenerate a brand-new procedural tree on timer (with smooth fade/warp transition).
    if (regen_ == Regen::None) {
        treeAge_ += dt;
        if (treeAge_ >= static_cast<float>(ctx_.cfg.globals.pi.treeRegenInterval)) requestNewTree();
    } else if (regen_ == Regen::FadingOut) {
        fade_ += dt / kRegenFadeSec;
        if (fade_ >= 1.0f) {
            fade_ = 1.0f;
            buildTree();
            regen_ = Regen::FadingIn;
        }
    } else if (regen_ == Regen::FadingIn) {
        fade_ -= dt / kRegenFadeSec;
        if (fade_ <= 0.0f) {
            fade_ = 0.0f;
            regen_ = Regen::None;
        }
    }

    updateCamera(dt);
    updateSnow(dt);

    // Populate twinkling tree lights + mini snow-globe micro-snow as transient billboard particles.
    lightParticles_.update(dt);
    const float audioBoost = 1.0f + ctx_.audioEnergy * static_cast<float>(ctx_.cfg.globals.pi.audioSensitivity) * 0.7f;
    for (const auto& b : tree_.bulbs) {
        float tw = 1.0f;
        if (tree_.lightStyle == TreeLightStyle::Cascade) {
            const float w = 0.5f + 0.5f * std::sin(time_ * 3.8f - b.cascadeOrder * 9.5f + b.phase);
            tw = 0.30f + 0.70f * (w * w * w);
        } else if (tree_.lightStyle == TreeLightStyle::Fairy) {
            const float w = 0.5f + 0.5f * std::sin(time_ * b.freq + b.phase);
            tw = 0.42f + 0.58f * (w * w);
        } else {
            tw = 0.72f + 0.28f * std::sin(time_ * b.freq + b.phase);
        }
        fx::Particle p;
        p.pos = b.pos;
        p.size0 = p.size1 = b.size * (0.85f + 0.25f * tw);
        p.c0 = p.c1 = glm::vec4(b.color, std::clamp(tw * audioBoost, 0.2f, 1.0f));
        p.hdrBoost = (b.starFlare ? 3.8f : 2.6f) * audioBoost;
        p.sprite = b.starFlare ? fx::Sprite::Star : fx::Sprite::Dot;
        p.blend = fx::Blend::Add;
        lightParticles_.addTransient(p);
    }

    // Mini snow-globe trapped swirling flakes
    for (const auto& gf : globeFlakes_) {
        if (static_cast<size_t>(gf.slotIdx) >= tree_.photoSlots.size()) continue;
        const auto& sl = tree_.photoSlots[gf.slotIdx];
        const float a = time_ * gf.speed + gf.phase;
        const float y = std::fmod(gf.localPos.y - time_ * 0.55f * gf.speed + sl.globeRadius * 10.0f,
                                  sl.globeRadius * 1.4f) -
                        sl.globeRadius * 0.65f;
        const glm::vec3 off(std::cos(a) * gf.radius, y, std::sin(a) * gf.radius);
        if (glm::length(off) >= sl.globeRadius * 0.92f) continue;
        fx::Particle p;
        p.pos = sl.pos + off;
        p.size0 = p.size1 = gf.size;
        p.c0 = p.c1 = {0.94f, 0.97f, 1.0f, 0.65f};
        p.hdrBoost = 0.85f;
        p.sprite = fx::Sprite::Dot;
        p.blend = fx::Blend::Add;
        lightParticles_.addTransient(p);
    }
}

void ChristmasMode::render() {
    if (!built_) return;
    const ModeSettings& s = ctx_.cfg.cur();
    const auto& pi = ctx_.cfg.globals.pi;
    const Camera& cam = ctx_.cam;
    const float fog = static_cast<float>(s.fogDensity);
    const float opacity = static_cast<float>(ctx_.cfg.opacity);

    uploadTreeLights();

    const glm::vec3 ambBase(static_cast<float>(s.ambientIntensity));
    const glm::vec3 ambient = pi.adaptivePalette
                                  ? glm::mix(ambBase, ambBase * (ctx_.accentColor * 1.35f + 0.35f),
                                             static_cast<float>(pi.adaptiveStrength))
                                  : ambBase;
    const float audioGlow = 1.0f + ctx_.audioEnergy * static_cast<float>(pi.audioSensitivity) * 0.45f;

    // 1. Opaque foliage (gentle breeze sway) + opaque/metallic/glitter ornaments + skirt + photo frames + bobbing presents
    auto& tsh = ctx_.gfx.tree;
    tsh.use();
    tsh.set("uView", cam.view());
    tsh.set("uProj", cam.proj());
    tsh.set("uCamPos", cam.pos);
    tsh.set("uAmbient", ambient);
    tsh.set("uFogColor", ctx_.gfx.fogColor);
    tsh.set("uFogDensity", fog);
    tsh.set("uTime", time_);
    tsh.set("uEmissiveScale", audioGlow);
    tsh.set("uHdrOut", ctx_.gfx.hdrOut ? 1 : 0);

    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);

    tsh.set("uModel", glm::mat4(1.0f));
    tsh.set("uSway", 0.32f);
    foliageMesh_.draw();
    tsh.set("uSway", 0.0f);
    ornamentsMesh_.draw();
    if (!photoFramesMesh_.empty()) photoFramesMesh_.draw();
    ctx_.gfx.drawCalls += 3;

    for (size_t i = 0; i < presentMeshes_.size(); ++i) {
        tsh.set("uModel", presentMatrix(i));
        presentMeshes_[i].draw();
        ++ctx_.gfx.drawCalls;
    }

    // 2. Framed photo ornaments, snow-globe interior photos, polaroids & present photo tags (illuminated by tree lights!)
    auto& csh = ctx_.gfx.card;
    csh.use();
    csh.set("uView", cam.view());
    csh.set("uProj", cam.proj());
    csh.set("uAmbient", ambient * 1.45f);
    csh.set("uFogColor", ctx_.gfx.fogColor);
    csh.set("uFogDensity", fog);
    csh.set("uOpacity", opacity);
    csh.set("uHdrOut", ctx_.gfx.hdrOut ? 1 : 0);
    csh.set("uSoftShadows", 0);
    csh.set("uBevel", pi.cardBevel ? 1 : 0);
    csh.set("uBend", glm::vec2(0.0f));
    csh.set("uBurn", -1.0f);
    csh.set("uUvXform", glm::mat3(1.0f));
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_CULL_FACE);

    const glm::vec3 camFwd = cam.forward();
    float bestFrontScore = 1e30f;
    const GpuTexture* frontTex = nullptr;
    const int liveSlots = ctx_.living ? ctx_.living->activeClipCount() : 0;

    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 0) {
            glDisable(GL_BLEND);
            glDepthMask(GL_TRUE);
            csh.set("uAlphaCut", 0.0f);
        } else {
            glEnable(GL_BLEND);
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);
            csh.set("uAlphaCut", 0.004f);
        }
        for (size_t idx = 0; idx < photos_.size(); ++idx) {
            const auto& item = photos_[idx];
            const bool blended = item.tex->hasAlpha || opacity < 0.999f;
            if (blended != (pass == 1)) continue;
            const glm::mat4 baseM = photoMatrix(item);
            const glm::vec3 wp = glm::vec3(baseM[3]);
            const glm::vec3 to = wp - cam.pos;
            const float d = glm::length(to);
            if (d > cam.farZ) continue;
            if (d < 80.0f) {
                ctx_.sampleAccentSum += item.tex->avgColor;
                ++ctx_.sampleAccentCount;
            }
            const float align = d > 1e-3f ? glm::dot(to / d, camFwd) : 0.0f;
            if (align > 0.6f && d < bestFrontScore) {
                bestFrontScore = d;
                frontTex = item.tex.get();
            }
            GLuint texId = item.tex->id;
            if (liveSlots > 0 && pass == 0 && d < 95.0f && (idx % 6 == 0)) {
                const GLuint lt = ctx_.living->textureForSlot((idx / 6) % static_cast<size_t>(liveSlots));
                if (lt) texId = lt;
            }
            glBindTexture(GL_TEXTURE_2D, texId);
            // Draw both front and slightly recessed back faces so hanging photo ornaments look solid from inside the tree!
            const float offZ = item.slot.kind == TreePhotoSlot::Kind::SnowGlobe ? 0.09f : 0.15f;
            csh.set("uModel", glm::scale(glm::translate(baseM, {0, 0, offZ}), {item.w, item.h, 1.0f}));
            ctx_.gfx.quad.draw();
            csh.set("uModel", glm::scale(glm::rotate(glm::translate(baseM, {0, 0, -offZ}), kPi, {0, 1, 0}),
                                         {item.w, item.h, 1.0f}));
            ctx_.gfx.quad.draw();
            ctx_.gfx.drawCalls += 2;
        }
    }
    if (frontTex) {
        ctx_.frontKey = frontTex->key;
        ctx_.frontLabel = frontTex->label.empty() ? frontTex->key : frontTex->label;
    }

    // 3. Translucent blown-glass & crystal pass (mini snow globe domes, icicles, crystal snowflakes)
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    tsh.use();
    tsh.set("uModel", glm::mat4(1.0f));
    tsh.set("uSway", 0.0f);
    glassMesh_.draw();
    ++ctx_.gfx.drawCalls;

    // 4. Subtle volumetric light shaft emanating downward from the glowing tree topper
    const float volScale = static_cast<float>(pi.volumetricIntensity);
    if (pi.volumetricLights && volScale > 0.001f) {
        const GLuint depthTex = ctx_.target ? ctx_.target->snapshotDepth() : 0;
        const int tw = ctx_.target ? ctx_.target->width() : ctx_.screenW;
        const int th = ctx_.target ? ctx_.target->height() : ctx_.screenH;
        glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
        VolumetricConeParams vp;
        vp.origin = tree_.topperPos + glm::vec3(0.0f, 2.0f, 0.0f);
        vp.dir = {0.0f, -1.0f, 0.0f};
        vp.halfAngle = 0.42f;
        vp.length = tree_.height * 0.58f;
        vp.linearColor = srgbToLinear(glm::mix(hexColor(0xffe6a6), tree_.theme.metal, 0.35f));
        vp.intensity = 0.042f * volScale * audioGlow;
        vp.time = time_;
        vp.fogDensity = fog;
        vp.quality = std::min(pi.volumetricQuality, 1);  // smooth raymarched mist halo
        vp.sceneDepthTex = depthTex;
        vp.targetW = tw;
        vp.targetH = th;
        ctx_.gfx.drawVolumetricCone(vp, cam);
    }

    // 5. Twinkling string/fairy/cluster/cascade bulbs + snow-globe micro-snow + falling void snow
    lightParticles_.draw(ctx_.gfx.particle, cam.view(), cam.proj(), fog, ctx_.gfx.fogColor, ctx_.gfx.hdrOut,
                         glm::vec2(0.0f), 3.0f);
    if (pi.dustMotes && snowParticles_.count() > 0) {
        snowParticles_.draw(ctx_.gfx.particle, cam.view(), cam.proj(), fog, ctx_.gfx.fogColor, ctx_.gfx.hdrOut,
                            glm::vec2(0.0f), 8.0f);
    }

    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

void ChristmasMode::renderOverlay() {
    if (!built_) return;
    if (fade_ > 0.0f && ctx_.cfg.globals.pi.regenTransition == "fade") {
        ctx_.gfx.drawRect2D(0, 0, static_cast<float>(ctx_.screenW), static_cast<float>(ctx_.screenH),
                            {0, 0, 0, fade_}, ctx_.screenW, ctx_.screenH);
    }
}

}  // namespace it
