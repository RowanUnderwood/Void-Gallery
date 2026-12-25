#include "modes/ChristmasMode.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>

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

// Critically damped spring damper: C1-continuous position and velocity (Steadicam feel, zero whip/overshoot).
glm::vec3 smoothDamp(const glm::vec3& cur, const glm::vec3& target, glm::vec3& vel, float smoothTime, float dt) {
    if (dt <= 1e-5f) return cur;
    const float omega = 2.0f / std::max(smoothTime, 0.05f);
    const float x = omega * dt;
    const float expF = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
    const glm::vec3 diff = cur - target;
    const glm::vec3 temp = (vel + diff * omega) * dt;
    vel = (vel - temp * omega) * expF;
    return target + (diff + temp) * expF;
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

TreeBlinkPattern ChristmasMode::activeBlinkPattern() const {
    if (reelControlled_) return tree_.blinkPattern;
    if (const char* envB = std::getenv("IT_TREE_BLINK"); envB && *envB) {
        TreeBlinkPattern p;
        if (parseBlinkPattern(envB, p)) return p;
    }
    TreeBlinkPattern p;
    if (parseBlinkPattern(ctx_.cfg.globals.pi.treeBlinkPattern, p)) return p;
    return tree_.blinkPattern;
}

std::string ChristmasMode::status() const {
    char buf[260];
    static const char* kShotNames[] = {"orbit", "canopy", "interior", "ascent"};
    const char* patName = blinkPatternName(activeBlinkPattern());
    const size_t totalNeedles = static_cast<size_t>(needleInstCount_) * tree_.needlesPerShoot;
    if (totalNeedles > 0) {
        const size_t tris = (static_cast<size_t>(needleIdxCount_) / 3) * static_cast<size_t>(needleInstCount_);
        std::snprintf(buf, sizeof(buf),
                      "tree: %s  theme %s  needles %zuk (%.2fM tris)  lights %s/%s (%zu)  cam %s",
                      tree_.silhouetteName.c_str(), tree_.theme.name.c_str(), totalNeedles / 1000,
                      static_cast<double>(tris) / 1e6, lightStyleName(tree_.lightStyle), patName, tree_.bulbs.size(),
                      kShotNames[static_cast<size_t>(shot_) % 4]);
    } else {
        std::snprintf(buf, sizeof(buf), "tree: %s  theme %s  lights %s/%s (%zu)  topper %s  photos %zu  cam %s",
                      tree_.silhouetteName.c_str(), tree_.theme.name.c_str(), lightStyleName(tree_.lightStyle), patName,
                      tree_.bulbs.size(), topperName(tree_.topper), photos_.size(),
                      kShotNames[static_cast<size_t>(shot_) % 4]);
    }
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

void ChristmasMode::startReelTree(const ReelCue& cue) {
    reelControlled_ = true;
    reelCue_ = cue;
    regen_ = Regen::None;
    fade_ = 0.0f;
    buildTree();
}

void ChristmasMode::resetReelCamera() {
    if (!reelControlled_) return;
    shot_ = static_cast<CamShot>(std::clamp(reelCue_.startShot, 0, static_cast<int>(CamShot::Count) - 1));
    shotTime_ = 0.0f;
    shotDuration_ = 12.0f;
    camAngle_ = reelCue_.startAngle;
    focusPhotoIdx_ = -1;
    focusTimer_ = 0.0f;
    velPos_ = glm::vec3(0.0f);
    velLook_ = glm::vec3(0.0f);
    camInitialized_ = false;
}

void ChristmasMode::setReelShot(int shotIdx, float durationSec) {
    if (!reelControlled_) return;
    shot_ = static_cast<CamShot>(std::clamp(shotIdx, 0, static_cast<int>(CamShot::Count) - 1));
    shotTime_ = 0.0f;
    shotDuration_ = std::max(1.0f, durationSec);
    focusPhotoIdx_ = -1;
    focusTimer_ = 0.0f;
    if (shot_ == CamShot::InteriorFly && !tree_.corridors.empty())
        shotCorridor_ = (shotCorridor_ + 1) % static_cast<int>(tree_.corridors.size());
}

void ChristmasMode::setReelBlink(const std::string& pattern) {
    reelCue_.blinkPattern = pattern;
    TreeBlinkPattern p;
    if (parseBlinkPattern(pattern, p)) tree_.blinkPattern = p;
}

void ChristmasMode::enter() {
    regen_ = Regen::None;
    fade_ = 0.0f;
    buildTree();
}

void ChristmasMode::exit() {
    clearTree();
    unitFrameBox_.release();
    ubo_.release();
    lightParticles_.release();
    snowParticles_.release();
    built_ = false;
}

void ChristmasMode::releaseNeedles() {
    if (needleVao_) glDeleteVertexArrays(1, &needleVao_);
    if (needleVbo_) glDeleteBuffers(1, &needleVbo_);
    if (needleIbo_) glDeleteBuffers(1, &needleIbo_);
    if (needleInstVbo_) glDeleteBuffers(1, &needleInstVbo_);
    needleVao_ = needleVbo_ = needleIbo_ = needleInstVbo_ = 0;
    needleIdxCount_ = needleInstCount_ = 0;
}

void ChristmasMode::uploadNeedles() {
    releaseNeedles();
    if (tree_.needleProto.verts.empty() || tree_.needleProto.idx.empty() || tree_.needleShoots.empty()) return;

    glGenVertexArrays(1, &needleVao_);
    glGenBuffers(1, &needleVbo_);
    glGenBuffers(1, &needleIbo_);
    glGenBuffers(1, &needleInstVbo_);

    glBindVertexArray(needleVao_);
    glBindBuffer(GL_ARRAY_BUFFER, needleVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(tree_.needleProto.verts.size() * sizeof(gl::Vertex)),
                 tree_.needleProto.verts.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, needleIbo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(tree_.needleProto.idx.size() * sizeof(uint32_t)),
                 tree_.needleProto.idx.data(), GL_STATIC_DRAW);

    const GLsizei vStride = sizeof(gl::Vertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, vStride, reinterpret_cast<void*>(offsetof(gl::Vertex, pos)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, vStride, reinterpret_cast<void*>(offsetof(gl::Vertex, nrm)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, vStride, reinterpret_cast<void*>(offsetof(gl::Vertex, uv)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, vStride, reinterpret_cast<void*>(offsetof(gl::Vertex, tan)));

    glBindBuffer(GL_ARRAY_BUFFER, needleInstVbo_);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(tree_.needleShoots.size() * sizeof(NeedleShootInstance)),
                 tree_.needleShoots.data(), GL_STATIC_DRAW);
    const GLsizei iStride = sizeof(NeedleShootInstance);
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, iStride,
                          reinterpret_cast<void*>(offsetof(NeedleShootInstance, row0)));
    glVertexAttribDivisor(4, 1);
    glEnableVertexAttribArray(5);
    glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, iStride,
                          reinterpret_cast<void*>(offsetof(NeedleShootInstance, row1)));
    glVertexAttribDivisor(5, 1);
    glEnableVertexAttribArray(6);
    glVertexAttribPointer(6, 4, GL_FLOAT, GL_FALSE, iStride,
                          reinterpret_cast<void*>(offsetof(NeedleShootInstance, row2)));
    glVertexAttribDivisor(6, 1);
    glEnableVertexAttribArray(7);
    glVertexAttribPointer(7, 4, GL_FLOAT, GL_FALSE, iStride,
                          reinterpret_cast<void*>(offsetof(NeedleShootInstance, style)));
    glVertexAttribDivisor(7, 1);

    glBindVertexArray(0);
    needleIdxCount_ = static_cast<GLsizei>(tree_.needleProto.idx.size());
    needleInstCount_ = static_cast<GLsizei>(tree_.needleShoots.size());
}

void ChristmasMode::releaseBulbs() {
    if (bulbVao_) glDeleteVertexArrays(1, &bulbVao_);
    if (bulbVbo_) glDeleteBuffers(1, &bulbVbo_);
    if (bulbIbo_) glDeleteBuffers(1, &bulbIbo_);
    if (bulbInstVbo_) glDeleteBuffers(1, &bulbInstVbo_);
    bulbVao_ = bulbVbo_ = bulbIbo_ = bulbInstVbo_ = 0;
    bulbIdxCount_ = bulbInstCount_ = 0;
}

void ChristmasMode::uploadBulbs() {
    releaseBulbs();
    if (tree_.bulbProto.verts.empty() || tree_.bulbProto.idx.empty() || tree_.bulbInstances.empty()) return;

    glGenVertexArrays(1, &bulbVao_);
    glGenBuffers(1, &bulbVbo_);
    glGenBuffers(1, &bulbIbo_);
    glGenBuffers(1, &bulbInstVbo_);

    glBindVertexArray(bulbVao_);
    glBindBuffer(GL_ARRAY_BUFFER, bulbVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(tree_.bulbProto.verts.size() * sizeof(gl::Vertex)),
                 tree_.bulbProto.verts.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, bulbIbo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(tree_.bulbProto.idx.size() * sizeof(uint32_t)),
                 tree_.bulbProto.idx.data(), GL_STATIC_DRAW);

    const GLsizei vStride = sizeof(gl::Vertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, vStride, reinterpret_cast<void*>(offsetof(gl::Vertex, pos)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, vStride, reinterpret_cast<void*>(offsetof(gl::Vertex, nrm)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, vStride, reinterpret_cast<void*>(offsetof(gl::Vertex, uv)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, vStride, reinterpret_cast<void*>(offsetof(gl::Vertex, tan)));

    glBindBuffer(GL_ARRAY_BUFFER, bulbInstVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(tree_.bulbInstances.size() * sizeof(BulbInstance)),
                 tree_.bulbInstances.data(), GL_STATIC_DRAW);
    const GLsizei iStride = sizeof(BulbInstance);
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, iStride, reinterpret_cast<void*>(offsetof(BulbInstance, row0)));
    glVertexAttribDivisor(4, 1);
    glEnableVertexAttribArray(5);
    glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, iStride, reinterpret_cast<void*>(offsetof(BulbInstance, row1)));
    glVertexAttribDivisor(5, 1);
    glEnableVertexAttribArray(6);
    glVertexAttribPointer(6, 4, GL_FLOAT, GL_FALSE, iStride, reinterpret_cast<void*>(offsetof(BulbInstance, row2)));
    glVertexAttribDivisor(6, 1);
    glEnableVertexAttribArray(7);
    glVertexAttribPointer(7, 4, GL_FLOAT, GL_FALSE, iStride,
                          reinterpret_cast<void*>(offsetof(BulbInstance, colorPhase)));
    glVertexAttribDivisor(7, 1);
    glEnableVertexAttribArray(8);
    glVertexAttribPointer(8, 4, GL_FLOAT, GL_FALSE, iStride, reinterpret_cast<void*>(offsetof(BulbInstance, anim)));
    glVertexAttribDivisor(8, 1);

    glBindVertexArray(0);
    bulbIdxCount_ = static_cast<GLsizei>(tree_.bulbProto.idx.size());
    bulbInstCount_ = static_cast<GLsizei>(tree_.bulbInstances.size());
}

void ChristmasMode::clearTree() {
    releaseNeedles();
    releaseBulbs();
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
    p.themeName = reelControlled_ && !reelCue_.theme.empty() ? reelCue_.theme : pi.treeTheme;
    p.lightStyleName = reelControlled_ && !reelCue_.lightStyle.empty() ? reelCue_.lightStyle : pi.treeLightStyle;
    if (!reelControlled_) {
        if (const char* envL = std::getenv("IT_TREE_LIGHTS"); envL && *envL) p.lightStyleName = envL;
    }
    p.bulbStyleName = reelControlled_ && !reelCue_.bulbStyle.empty() ? reelCue_.bulbStyle : std::string("random");
    p.blinkPatternName = reelControlled_ && !reelCue_.blinkPattern.empty() ? reelCue_.blinkPattern : pi.treeBlinkPattern;
    if (!reelControlled_) {
        if (const char* envB = std::getenv("IT_TREE_BLINK"); envB && *envB) p.blinkPatternName = envB;
    }
    if (reelControlled_ && reelCue_.seed != 0) rng_.seed(reelCue_.seed);
    p.adaptiveAccentSrgb =
        glm::pow(glm::clamp(ctx_.accentColor, glm::vec3(0.08f), glm::vec3(1.0f)), glm::vec3(1.0f / 2.2f));
    p.ornamentDensity = static_cast<float>(pi.treeOrnamentDensity);
    p.targetPhotos = static_cast<int>(texturesNeeded());
    p.highDetail = caps::kDesktop;
    std::string needleMode = pi.treeNeedles;
    if (const char* envN = std::getenv("IT_TREE_NEEDLES"); envN && *envN) needleMode = envN;
    if (caps::kDesktop) {
        if (needleMode == "medium") p.needleDetail = 1;
        else if (needleMode == "high") p.needleDetail = 2;
        else if (needleMode == "ultra") p.needleDetail = 3;
        else p.needleDetail = 0;
    }

    tree_ = generateChristmasTree(p, rng_);
    foliageMesh_.upload(tree_.foliage.verts, tree_.foliage.idx);
    uploadNeedles();
    uploadBulbs();
    ornamentsMesh_.upload(tree_.ornaments.verts, tree_.ornaments.idx);
    glassMesh_.upload(tree_.glass.verts, tree_.glass.idx);
    presentMeshes_.resize(tree_.presents.size());
    for (size_t i = 0; i < tree_.presents.size(); ++i)
        presentMeshes_[i].upload(tree_.presents[i].geo.verts, tree_.presents[i].geo.idx);
    {
        prim::Geometry fg;
        appendFrameBox(fg, glm::mat4(1.0f), {1.0f, 1.0f, 1.0f}, tree_.theme.metal, 0.22f, 0.88f);
        unitFrameBox_.upload(fg.verts, fg.idx);
    }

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
    shot_ = reelControlled_
                ? static_cast<CamShot>(std::clamp(reelCue_.startShot, 0, static_cast<int>(CamShot::Count) - 1))
                : CamShot::Orbit;
    shotTime_ = 0.0f;
    shotDuration_ = reelControlled_ ? 12.0f : 16.0f;
    camAngle_ = reelControlled_ ? reelCue_.startAngle : frand() * 2.0f * kPi;
    focusPhotoIdx_ = -1;
    focusTimer_ = 0.0f;
    velPos_ = glm::vec3(0.0f);
    velLook_ = glm::vec3(0.0f);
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

    // Integrate azimuth smoothly at a per-shot angular rate (NEVER multiply accumulated camAngle_ by
    // different per-shot factors, which would teleport the target across the tree on shot transitions!).
    const float angRate = shot_ == CamShot::Orbit        ? 0.20f
                          : shot_ == CamShot::CanopyGlide ? 0.22f
                          : shot_ == CamShot::InteriorFly ? 0.26f
                                                          : 0.21f;
    camAngle_ += dt * speed * angRate;

    if (!reelControlled_ && shotTime_ >= shotDuration_) {
        shotTime_ = 0.0f;
        focusPhotoIdx_ = -1;
        focusTimer_ = 0.0f;
        const int next = (static_cast<int>(shot_) + 1) % static_cast<int>(CamShot::Count);
        shot_ = static_cast<CamShot>(next);
        if (shot_ == CamShot::Orbit) shotDuration_ = 16.0f;
        else if (shot_ == CamShot::CanopyGlide) shotDuration_ = 16.0f;
        else if (shot_ == CamShot::InteriorFly) {
            shotDuration_ = 13.0f;
            if (!tree_.corridors.empty()) shotCorridor_ = (shotCorridor_ + 1) % static_cast<int>(tree_.corridors.size());
        } else {
            shotDuration_ = 14.0f;
        }
    }

    const float u = std::clamp(shotTime_ / std::max(shotDuration_, 1.0f), 0.0f, 1.0f);
    const float midY = tree_.baseY + tree_.height * 0.45f;
    glm::vec3 wantPos(0.0f, midY, tree_.baseRadius * 2.7f);
    glm::vec3 wantLook(0.0f, midY, 0.0f);

    if (shot_ == CamShot::Orbit) {
        const float r = tree_.baseRadius * (2.55f + 0.30f * std::sin(u * kPi * 2.0f));
        const float y = midY + std::sin(u * kPi * 2.0f - kPi * 0.3f) * (tree_.height * 0.26f);
        wantPos = {std::cos(camAngle_) * r, y, std::sin(camAngle_) * r};
        wantLook = {0.0f, midY + std::sin(u * kPi) * 5.0f, 0.0f};
    } else if (shot_ == CamShot::CanopyGlide) {
        // Gentle spiral close-up along the outer canopy with smooth single-hero-photo dwell (zero snapping!).
        const float y = tree_.baseY + 8.0f + (0.14f + 0.68f * smoothstep01(u)) * (tree_.height - 16.0f);
        const float r = tree_.canopyRadiusAt(y) + 16.5f;
        wantPos = {std::cos(camAngle_) * r, y, std::sin(camAngle_) * r};
        wantLook = {std::cos(camAngle_) * (tree_.canopyRadiusAt(y) * 0.42f), y - 1.2f,
                    std::sin(camAngle_) * (tree_.canopyRadiusAt(y) * 0.42f)};

        focusTimer_ += dt * speed;
        if (focusPhotoIdx_ < 0 || focusPhotoIdx_ >= static_cast<int>(photos_.size()) || focusTimer_ >= focusDur_) {
            focusPhotoIdx_ = -1;
            focusTimer_ = 0.0f;
            // Pick one well-positioned hero photo slightly ahead along our glide arc and dwell softly on it.
            const glm::vec3 glideAhead(std::cos(camAngle_ + 0.22f) * r, y, std::sin(camAngle_ + 0.22f) * r);
            float bestD = 30.0f;
            for (int i = 0; i < static_cast<int>(photos_.size()); ++i) {
                const glm::vec3 p = glm::vec3(photoMatrix(photos_[i])[3]);
                const float d = glm::distance(glideAhead, p);
                if (d < bestD && d > 8.0f) {
                    bestD = d;
                    focusPhotoIdx_ = i;
                }
            }
        }
        if (focusPhotoIdx_ >= 0 && focusPhotoIdx_ < static_cast<int>(photos_.size())) {
            const float fu = std::clamp(focusTimer_ / focusDur_, 0.0f, 1.0f);
            // Smooth bell-curve weight: glides gently into focus, lingers, glides smoothly back out.
            const float w = std::sin(kPi * fu) * std::sin(kPi * fu) * 0.55f;
            const glm::vec3 p = glm::vec3(photoMatrix(photos_[focusPhotoIdx_])[3]);
            wantLook = glm::mix(wantLook, p, w);
        }
    } else if (shot_ == CamShot::InteriorFly) {
        // Collision-safe flight inside the open radial corridor between vertical branch tiers.
        const TreeFlyCorridor cor =
            tree_.corridors.empty() ? TreeFlyCorridor{midY, tree_.trunkBaseR + 5.8f, tree_.baseRadius * 0.65f}
                                    : tree_.corridors[shotCorridor_ % tree_.corridors.size()];
        const float rSafe = std::clamp(glm::mix(cor.rInner, cor.rOuter, 0.58f + 0.20f * std::sin(u * kPi * 2.0f)),
                                       tree_.trunkBaseR + 5.5f, std::max(tree_.trunkBaseR + 6.5f, cor.rOuter));
        wantPos = {std::cos(camAngle_) * rSafe, cor.y + std::sin(u * kPi * 2.0f) * 1.4f, std::sin(camAngle_) * rSafe};
        const float aAhead = camAngle_ + 0.55f;
        wantLook = {std::cos(aAhead) * (rSafe + 11.0f), cor.y + 1.2f, std::sin(aAhead) * (rSafe + 11.0f)};
    } else {  // LowAscent: rise gracefully from below the floating presents & skirt up to the glowing topper
        const float s = smoothstep01(u);
        const float y = glm::mix(tree_.baseMinY - 12.0f, tree_.topperPos.y + 6.0f, s);
        const float r = glm::mix(tree_.baseRadius * 1.65f, 25.0f, s);
        wantPos = {std::cos(camAngle_) * r, y, std::sin(camAngle_) * r};
        wantLook = {0.0f, glm::mix(tree_.baseMinY - 4.0f, tree_.topperPos.y, std::pow(s, 0.72f)), 0.0f};
    }

    // Subtle mouse parallax offset
    wantPos.x += ctx_.mouse.x * 10.0f;
    wantPos.y += ctx_.mouse.y * 7.0f;

    if (!camInitialized_) {
        smoothPos_ = wantPos;
        smoothLook_ = wantLook;
        velPos_ = glm::vec3(0.0f);
        velLook_ = glm::vec3(0.0f);
        camInitialized_ = true;
    } else {
        // Critically damped Steadicam smoothing: zero sudden jerks or shot-boundary whips.
        smoothPos_ = smoothDamp(smoothPos_, wantPos, velPos_, 1.55f, dt);
        smoothLook_ = smoothDamp(smoothLook_, wantLook, velLook_, 1.75f, dt);
        // Never allow any transition arc to clip through the solid trunk.
        if (smoothPos_.y >= tree_.baseY - 6.0f && smoothPos_.y <= tree_.topperPos.y) {
            const float minR = tree_.trunkBaseR + 5.2f;
            const float rXZ = std::sqrt(smoothPos_.x * smoothPos_.x + smoothPos_.z * smoothPos_.z);
            if (rXZ < minR) {
                const float ang = rXZ > 1e-4f ? std::atan2(smoothPos_.z, smoothPos_.x) : camAngle_;
                smoothPos_.x = std::cos(ang) * minR;
                smoothPos_.z = std::sin(ang) * minR;
            }
        }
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
    const TreeBlinkPattern pat = activeBlinkPattern();

    gl::LightUboData d{};
    const int n = std::min<int>(static_cast<int>(tree_.clusterLights.size()), gl::kMaxUboLights);
    for (int i = 0; i < n; ++i) {
        const auto& cl = tree_.clusterLights[i];
        float tw = 1.0f;
        float warmth = 0.0f;
        if (cl.isTopper) {
            tw = 0.90f + 0.10f * std::sin(time_ * 2.4f);
            // Keep topper softly illuminated even during full-tree dark pulses so the tree silhouette reads cleanly.
            if (pat == TreeBlinkPattern::ThermalFlasher || pat == TreeBlinkPattern::SlowFade) {
                const float globalPulse = evalTreeBlink(pat, time_, 0, 0, 0.0f, 0.0f, 2.0f, false, &warmth);
                tw *= (0.42f + 0.58f * globalPulse);
            }
        } else {
            const float f = std::clamp((cl.pos.y - tree_.baseY) / std::max(tree_.height, 1.0f), 0.0f, 0.999f);
            const int sec = std::clamp(static_cast<int>(f * 4.0f), 0, 3);
            const float b = evalTreeBlink(pat, time_, i & 3, sec, 1.0f - f, cl.phase, 2.2f, true, &warmth);
            // Blend gently with a subtle ambient floor so foliage never snaps into sterile pitch-black.
            const float floorLevel = (pat == TreeBlinkPattern::ThermalFlasher || pat == TreeBlinkPattern::RedTipSeries)
                                         ? 0.14f
                                         : 0.30f;
            tw = floorLevel + (1.0f - floorLevel) * b;
        }
        const glm::vec3 tint = glm::mix(cl.linearColor, glm::vec3(1.0f, 0.30f, 0.04f) * glm::length(cl.linearColor),
                                        warmth * 0.45f);
        d.posRange[i] = glm::vec4(cl.pos, cl.range);
        d.colorPow[i] = glm::vec4(tint * intensity * tw, 1.0f);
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
    if (!reelControlled_) {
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
    }

    updateCamera(dt);
    updateSnow(dt);

    // Populate twinkling tree lights + mini snow-globe micro-snow as transient billboard particles.
    lightParticles_.update(dt);
    const float audioBoost = 1.0f + ctx_.audioEnergy * static_cast<float>(ctx_.cfg.globals.pi.audioSensitivity) * 0.7f;
    const glm::vec3 camPos = ctx_.cam.pos;
    const glm::vec3 camFwd = ctx_.cam.forward();
    const TreeBlinkPattern pat = activeBlinkPattern();
    for (const auto& b : tree_.bulbs) {
        const glm::vec3 toB = b.pos - camPos;
        if (glm::dot(toB, camFwd) < -1.5f) continue;  // behind camera
        float warmth = 0.0f;
        const float tw = evalTreeBlink(pat, time_, b.channel, b.section, b.cascadeOrder, b.phase, b.freq,
                                       b.parallelFlasher, &warmth);
        if (tw < 0.035f) continue;  // bulb is unlit glass (3D mesh remains visible on its wire)
        // Limit close-up angular inflation so nearby bulbs stay crisp fairy points instead of huge overlapping quads.
        // When physical 3D bulbs are rendered on desktop, keep halos delicate so glass bulbs & floral cups read clearly.
        const float dCam = glm::length(toB);
        const bool has3DBulbs = bulbInstCount_ > 0;
        const float nearCap = has3DBulbs       ? std::clamp(dCam / 30.0f, 0.14f, 0.72f)
                              : caps::kDesktop ? std::clamp(dCam / 14.0f, 0.42f, 1.0f)
                                               : std::clamp(dCam / 24.0f, 0.28f, 1.0f);
        const glm::vec3 pCol = glm::mix(b.color, glm::vec3(1.0f, 0.52f, 0.16f), warmth * 0.65f);
        fx::Particle p;
        p.pos = b.pos;
        p.size0 = p.size1 = b.size * (0.72f + 0.38f * tw) * nearCap * (has3DBulbs ? (b.starFlare ? 0.92f : 0.60f) : 1.0f);
        p.c0 = p.c1 = glm::vec4(pCol, std::clamp(tw * audioBoost * (has3DBulbs ? 0.55f : 1.0f), 0.02f, 1.0f));
        p.hdrBoost = (b.starFlare ? (has3DBulbs ? 2.8f : 3.8f) : (has3DBulbs ? 1.55f : 2.6f)) * audioBoost;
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

    // Precompute dynamic transforms for presents and PresentTag backing frames once per frame.
    std::vector<glm::mat4> presentMats(presentMeshes_.size());
    for (size_t i = 0; i < presentMeshes_.size(); ++i) presentMats[i] = presentMatrix(i);
    std::vector<glm::mat4> tagFrameMats;
    if (!unitFrameBox_.empty()) {
        for (const auto& item : photos_) {
            if (item.slot.presentIndex < 0) continue;
            tagFrameMats.push_back(glm::scale(photoMatrix(item), {item.w + 0.44f, item.h + 0.44f, 0.18f}));
        }
    }

    // 0. Opaque depth pre-pass with back-face culling: eliminates 6-10x fragment overdraw on close-ups!
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glDepthMask(GL_TRUE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    {
        auto& dp = ctx_.gfx.treeDepth;
        dp.use();
        dp.set("uView", cam.view());
        dp.set("uProj", cam.proj());
        dp.set("uTime", time_);
        dp.set("uModel", glm::mat4(1.0f));
        dp.set("uSway", 0.32f);
        foliageMesh_.draw();
        dp.set("uSway", 0.0f);
        ornamentsMesh_.draw();
        if (!photoFramesMesh_.empty()) photoFramesMesh_.draw();
        ctx_.gfx.drawCalls += 3;
        for (size_t i = 0; i < presentMeshes_.size(); ++i) {
            dp.set("uModel", presentMats[i]);
            presentMeshes_[i].draw();
            ++ctx_.gfx.drawCalls;
        }
        for (const auto& fm : tagFrameMats) {
            dp.set("uModel", fm);
            unitFrameBox_.draw();
            ++ctx_.gfx.drawCalls;
        }
        if (needleInstCount_ > 0) {
            auto& ndp = ctx_.gfx.treeNeedleDepth;
            ndp.use();
            ndp.set("uView", cam.view());
            ndp.set("uProj", cam.proj());
            ndp.set("uCamPos", cam.pos);
            ndp.set("uTime", time_);
            ndp.set("uSway", 0.32f);
            glBindVertexArray(needleVao_);
            glDrawElementsInstanced(GL_TRIANGLES, needleIdxCount_, GL_UNSIGNED_INT, nullptr, needleInstCount_);
            glBindVertexArray(0);
            ++ctx_.gfx.drawCalls;
        }
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    // 1. Opaque foliage (gentle breeze sway) + ornaments + skirt + photo frames + bobbing presents (Early-Z 1x fill!)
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

    glDepthMask(GL_FALSE);

    tsh.set("uModel", glm::mat4(1.0f));
    tsh.set("uSway", 0.32f);
    foliageMesh_.draw();
    tsh.set("uSway", 0.0f);
    ornamentsMesh_.draw();
    if (!photoFramesMesh_.empty()) photoFramesMesh_.draw();
    ctx_.gfx.drawCalls += 3;

    for (size_t i = 0; i < presentMeshes_.size(); ++i) {
        tsh.set("uModel", presentMats[i]);
        presentMeshes_[i].draw();
        ++ctx_.gfx.drawCalls;
    }
    for (const auto& fm : tagFrameMats) {
        tsh.set("uModel", fm);
        unitFrameBox_.draw();
        ++ctx_.gfx.drawCalls;
    }
    if (needleInstCount_ > 0) {
        auto& nsh = ctx_.gfx.treeNeedle;
        nsh.use();
        nsh.set("uView", cam.view());
        nsh.set("uProj", cam.proj());
        nsh.set("uCamPos", cam.pos);
        nsh.set("uAmbient", ambient);
        nsh.set("uFogColor", ctx_.gfx.fogColor);
        nsh.set("uFogDensity", fog);
        nsh.set("uTime", time_);
        nsh.set("uSway", 0.32f);
        nsh.set("uHdrOut", ctx_.gfx.hdrOut ? 1 : 0);
        glBindVertexArray(needleVao_);
        glDrawElementsInstanced(GL_TRIANGLES, needleIdxCount_, GL_UNSIGNED_INT, nullptr, needleInstCount_);
        glBindVertexArray(0);
        ++ctx_.gfx.drawCalls;
    }
    glDepthMask(GL_TRUE);

    // 1b. Hardware-instanced 3D physical Christmas bulbs, sockets & floral reflector cups (desktop)
    if (bulbInstCount_ > 0) {
        const float audioBoost = 1.0f + ctx_.audioEnergy * static_cast<float>(pi.audioSensitivity) * 0.7f;
        auto& bsh = ctx_.gfx.treeBulb;
        bsh.use();
        bsh.set("uView", cam.view());
        bsh.set("uProj", cam.proj());
        bsh.set("uCamPos", cam.pos);
        bsh.set("uAmbient", ambient);
        bsh.set("uFogColor", ctx_.gfx.fogColor);
        bsh.set("uFogDensity", fog);
        bsh.set("uTime", time_);
        bsh.set("uAudioBoost", audioBoost);
        bsh.set("uBlinkPattern", static_cast<int>(activeBlinkPattern()));
        bsh.set("uHdrOut", ctx_.gfx.hdrOut ? 1 : 0);
        glBindVertexArray(bulbVao_);
        glDrawElementsInstanced(GL_TRIANGLES, bulbIdxCount_, GL_UNSIGNED_INT, nullptr, bulbInstCount_);
        glBindVertexArray(0);
        ++ctx_.gfx.drawCalls;
    }

    // 2. Framed photo ornaments, snow-globe interior photos, polaroids & present photo tags (illuminated by tree lights!)
    auto& csh = ctx_.gfx.card;
    csh.use();
    csh.set("uView", cam.view());
    csh.set("uProj", cam.proj());
    // Gentle balanced fill keeps both front and back photo/video faces clearly legible even during dark blink beats.
    csh.set("uAmbient", ambient * 2.0f + glm::vec3(0.55f));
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
            if (glm::dot(to, camFwd) < -std::max(item.w, item.h)) continue;  // behind camera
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
            // Draw only the camera-facing side of the double-sided keepsake photo (halves photo draw calls & fill).
            const float offZ = item.slot.kind == TreePhotoSlot::Kind::SnowGlobe ? 0.09f : 0.15f;
            const glm::vec3 faceZ = glm::vec3(baseM[2]);
            if (glm::dot(faceZ, cam.pos - wp) >= 0.0f) {
                csh.set("uModel", glm::scale(glm::translate(baseM, {0, 0, offZ}), {item.w, item.h, 1.0f}));
            } else {
                csh.set("uModel", glm::scale(glm::rotate(glm::translate(baseM, {0, 0, -offZ}), kPi, {0, 1, 0}),
                                             {item.w, item.h, 1.0f}));
            }
            ctx_.gfx.quad.draw();
            ++ctx_.gfx.drawCalls;
        }
    }
    if (frontTex) {
        ctx_.frontKey = frontTex->key;
        ctx_.frontLabel = frontTex->label.empty() ? frontTex->key : frontTex->label;
    }

    // 3. Translucent blown-glass & crystal pass (front-face shell only for clean crystal look & 2x less overdraw)
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    tsh.use();
    tsh.set("uModel", glm::mat4(1.0f));
    tsh.set("uSway", 0.0f);
    glassMesh_.draw();
    ++ctx_.gfx.drawCalls;
    glDisable(GL_CULL_FACE);

    // 4. Subtle volumetric light shaft emanating downward from the glowing tree topper
    const float volScale = static_cast<float>(pi.volumetricIntensity);
    if (pi.volumetricLights && volScale > 0.001f) {
        // On Pi, smoothly fade the topper beam out if the camera dives right into/through the crown
        // so full-screen cone overdraw never spikes frame time during the CanopyGlide -> InteriorFly dive.
        const float crownDist = glm::length(cam.pos - (tree_.topperPos + glm::vec3(0.0f, -tree_.height * 0.14f, 0.0f)));
        const float proxFade = caps::kDesktop ? 1.0f : std::clamp((crownDist - 26.0f) / 16.0f, 0.0f, 1.0f);
        if (proxFade > 0.005f) {
            const GLuint depthTex = ctx_.target ? ctx_.target->snapshotDepth() : 0;
            const int tw = ctx_.target ? ctx_.target->width() : ctx_.screenW;
            const int th = ctx_.target ? ctx_.target->height() : ctx_.screenH;
            glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
            VolumetricConeParams vp;
            vp.origin = tree_.topperPos + glm::vec3(0.0f, 2.0f, 0.0f);
            vp.dir = {0.0f, -1.0f, 0.0f};
            vp.halfAngle = caps::kDesktop ? 0.42f : 0.28f;
            vp.length = tree_.height * (caps::kDesktop ? 0.58f : 0.34f);
            vp.linearColor = srgbToLinear(glm::mix(hexColor(0xffe6a6), tree_.theme.metal, 0.35f));
            vp.intensity = 0.042f * volScale * audioGlow * proxFade;
            vp.time = time_;
            vp.fogDensity = fog;
            vp.quality = caps::kDesktop ? std::min(pi.volumetricQuality, 1) : 0;
            vp.sceneDepthTex = depthTex;
            vp.targetW = tw;
            vp.targetH = th;
            ctx_.gfx.drawVolumetricCone(vp, cam);
        }
    }

    // 5. Twinkling string/fairy/cluster/cascade bulbs + snow-globe micro-snow + falling void snow
    lightParticles_.draw(ctx_.gfx.particle, cam.view(), cam.proj(), fog, ctx_.gfx.fogColor, ctx_.gfx.hdrOut,
                         glm::vec2(0.0f), caps::kDesktop ? 3.0f : 5.5f);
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
