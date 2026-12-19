#include "modes/MazeMode.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "assets/LivingFrames.h"
#include "render/Primitives.h"

namespace it {

namespace {

constexpr float kWallHeight = kMazeCell * 1.5f;
constexpr float kEyeHeight = kMazeCell * 0.6f;
constexpr float kPaintingY = kMazeCell * 1.5f * 0.5f;
constexpr float kSpotRange = 70.0f;
constexpr float kSpotPenumbra = 0.4f;
constexpr float kLightOnRadius = 115.0f;   // horizontal XZ distance to activate a spotlight
constexpr float kLightOffRadius = 135.0f;  // hysteresis radius before deactivating an active spotlight
constexpr float kExitRadius = 200.0f;
constexpr float kExitIntensity = 2000.0f;
constexpr float kExitRange = 150.0f;
constexpr float kFadeTime = 0.45f;
constexpr float kSpotFadeIn = 0.55f;       // gallery dimmer fade-in seconds
constexpr float kSpotFadeOut = 0.65f;      // gallery dimmer fade-out seconds

void dirDelta(char d, int& dr, int& dc) {
    switch (d) {
        case 'N': dr = -1; dc = 0; break;
        case 'S': dr = 1; dc = 0; break;
        case 'W': dr = 0; dc = -1; break;
        default: dr = 0; dc = 1; break;  // 'E'
    }
}
float faceRotY(char d) {
    switch (d) {
        case 'N': return 0.0f;
        case 'S': return kPi;
        case 'W': return kPi / 2;
        default: return -kPi / 2;
    }
}
float paintingRotY(char d) {
    switch (d) {
        case 'N': return kPi;
        case 'S': return 0.0f;
        case 'W': return -kPi / 2;
        default: return kPi / 2;
    }
}
struct Turns { char straight, right, left, back; };
Turns turnMap(char facing) {
    switch (facing) {
        case 'N': return {'N', 'E', 'W', 'S'};
        case 'S': return {'S', 'W', 'E', 'N'};
        case 'E': return {'E', 'S', 'N', 'W'};
        default: return {'W', 'N', 'S', 'E'};
    }
}
glm::vec3 cellToWorld(int row, int col) { return {col * kMazeCell, kEyeHeight, row * kMazeCell}; }

glm::mat4 lookAtBasis(const glm::vec3& from, const glm::vec3& to) {
    const glm::vec3 z = glm::normalize(to - from);
    glm::vec3 up(0, 1, 0);
    if (std::abs(glm::dot(z, up)) > 0.999f) up = glm::vec3(0, 0, 1);
    const glm::vec3 x = glm::normalize(glm::cross(up, z));
    const glm::vec3 y = glm::cross(z, x);
    glm::mat4 m(1.0f);
    m[0] = glm::vec4(x, 0);
    m[1] = glm::vec4(y, 0);
    m[2] = glm::vec4(z, 0);
    m[3] = glm::vec4(from, 1);
    return m;
}

}  // namespace

MazeMode::MazeMode(ModeContext& ctx) : Mode(ctx), rng_(std::random_device{}()) {}

MazeMode::~MazeMode() {
    for (auto& m : mats_) {
        if (m.color) glDeleteTextures(1, &m.color);
        if (m.normal) glDeleteTextures(1, &m.normal);
        if (m.rough) glDeleteTextures(1, &m.rough);
        if (m.ao) glDeleteTextures(1, &m.ao);
    }
    if (shadowFbo_) glDeleteFramebuffers(1, &shadowFbo_);
    if (shadowTex_) glDeleteTextures(1, &shadowTex_);
}

size_t MazeMode::texturesNeeded() const { return static_cast<size_t>(ctx_.cfg.cur().mazeImageCount) + 5; }

bool MazeMode::busy() const {
    if (!built_) return true;
    for (const auto& m : mats_)
        if (m.pending > 0 && !m.color) return true;
    return false;
}

std::string MazeMode::status() const {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "maze %dx%d  paintings %zu/%zu  exit (%d,%d)%s", grid_.size(), grid_.size(),
                  paintings_.size(), paintings_.size() + tasks_.size(), exitRow_, exitCol_,
                  exitVisible_ ? " visible" : "");
    return buf;
}

// ----------------------------------------------------------------------------- materials
void MazeMode::requestMaterial(int surface, const std::string& name) {
    Material& m = mats_[surface];
    m.name = name;
    m.token = ++matToken_;
    m.pending = caps::kDesktop ? 3 : 2;
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    const std::string ext = (lower.size() >= 4 && lower.compare(lower.size() - 4, 4, "-jpg") == 0) ? "jpg" : "png";
    const std::string base = "textures/" + name + "/" + name;
    const uint64_t token = m.token;
    const int aniso = std::min(ctx_.cfg.cur().anisotropyLevel, caps::kMaxAnisotropy);

    // kind: 0 colour (sRGB), 1 normal, 2 roughness, 3 optional AO (all non-colour are linear)
    auto finish = [this, surface, token, aniso](int kind, bool ok, DecodedImage&& img, const std::string& err) {
        Material& mat = mats_[surface];
        if (mat.token != token) return;
        if (kind < 3) --mat.pending;
        if (!ok) {
            if (kind < 3) std::fprintf(stderr, "[maze] texture load failed: %s\n", err.c_str());
            return;
        }
        GLuint& slot = kind == 0 ? mat.color : kind == 1 ? mat.normal : kind == 2 ? mat.rough : mat.ao;
        if (slot) glDeleteTextures(1, &slot);
        slot = gl::createTexture(img, gl::TextureOptions{kind == 0, true, true, aniso});
    };
    const char* suffixes[4] = {"_Color.", "_NormalGL.", "_Roughness.", "_AmbientOcclusion."};
    const int kinds = caps::kDesktop ? 4 : 2;
    const int edge = caps::kDesktop ? 2048 : 1024;
    for (int kind = 0; kind < kinds; ++kind) {
        ctx_.loader.load(ctx_.source, base + suffixes[kind] + ext, edge,
                         [finish, kind](bool ok, DecodedImage&& img, const std::string& err) mutable {
                             finish(kind, ok, std::move(img), err);
                         });
    }
}

void MazeMode::syncMaterials() {
    const ModeSettings& m = ctx_.cfg.cur();
    const std::string* names[kSurfaceCount] = {&m.mazeWallTexture, &m.mazeFloorTexture, &m.mazeCeilingTexture};
    for (int i = 0; i < kSurfaceCount; ++i)
        if (mats_[i].name != *names[i]) requestMaterial(i, *names[i]);
}

void MazeMode::reloadMaterials() {
    for (auto& m : mats_) m.name.clear();
    syncMaterials();
}

void MazeMode::setAnisotropy(int level) {
    for (auto& m : mats_) {
        if (m.color) gl::setAnisotropy(m.color, level);
        if (m.normal) gl::setAnisotropy(m.normal, level);
        if (m.rough) gl::setAnisotropy(m.rough, level);
        if (m.ao) gl::setAnisotropy(m.ao, level);
    }
}

float MazeMode::frameSquish() const {
    if (regen_ == Regen::None || ctx_.cfg.globals.pi.regenTransition != "flip") return 1.0f;
    return std::cos(smoothstep01(fade_) * kPi * 0.5f);
}

float MazeMode::frameWarp() const {
    if (regen_ == Regen::None || ctx_.cfg.globals.pi.regenTransition != "warp") return 0.0f;
    return smoothstep01(fade_);
}

void MazeMode::resetSpotColors() {
    const std::string& mode = ctx_.cfg.cur().lightColorMode;
    const glm::vec3 accentSrgb =
        glm::pow(glm::clamp(ctx_.accentColor, glm::vec3(0.05f), glm::vec3(1.0f)), glm::vec3(1.0f / 2.2f));
    for (auto& sp : spots_) {
        if (mode == "random") sp.srgb = hslToRgb(frand(), 1.0f, 0.5f);
        else if (mode == "adaptive") sp.srgb = glm::mix(hexColor(0xfff5e0), accentSrgb, 0.55f);
        else sp.srgb = hexColor(0xfff5e0);
    }
}

void MazeMode::invalidateShadowCache() {
    for (int& p : cachedLayerPainting_) p = -1;
}

// ----------------------------------------------------------------------------- build
void MazeMode::enter() {
    syncMaterials();
    resetSpotColors();
    buildMaze();
    regen_ = Regen::None;
    fade_ = 0.0f;
}

void MazeMode::exit() {
    clearMaze();
    dust_.clear();
    built_ = false;
}

void MazeMode::clearMaze() {
    walls_.release();
    floor_.release();
    ceiling_.release();
    frames_.release();
    fixtures_.release();
    mapWalls_.release();
    paintings_.clear();
    tasks_.clear();
    fixturesSpotHeight_ = -1.0f;
    for (auto& sp : spots_) {
        sp.painting = -1;
        sp.level = 0.0f;
        sp.wanted = false;
    }
    exitVisible_ = false;
    invalidateShadowCache();
}

void MazeMode::buildMaze() {
    clearMaze();
    ++mazeGen_;
    const ModeSettings& m = ctx_.cfg.cur();
    grid_.generate(std::clamp(m.mazeComplexity, 5, caps::kMaxMazeComplexity), rng_);
    const int n = grid_.size();

    // Walls + architectural baseboard & crown molding baked into one static mesh (zero extra draw calls).
    const auto faces = grid_.wallFaces();
    {
        prim::Geometry g;
        g.verts.reserve(faces.size() * 12);
        g.idx.reserve(faces.size() * 18);
        const float hw = kMazeCell * 0.5f;
        for (const auto& f : faces) {
            const glm::vec3 nrm(static_cast<float>(f.dc), 0.0f, static_cast<float>(f.dr));
            const glm::vec3 t(static_cast<float>(f.dr), 0.0f, static_cast<float>(-f.dc));
            const glm::vec3 c(f.col * kMazeCell + f.dc * kMazeCell * 0.5f, 0.0f,
                              f.row * kMazeCell + f.dr * kMazeCell * 0.5f);
            const glm::vec3 lo(0, -4.0f, 0), hi(0, kWallHeight, 0);
            prim::appendQuad(g, c - t * hw + lo, c + t * hw + lo, c + t * hw + hi, c - t * hw + hi, nrm,
                             glm::vec4(t, 1.0f));
            // Subtle architectural baseboard (bottom trim) and crown molding (ceiling cornice).
            const glm::vec3 baseOut = nrm * 0.42f;
            prim::appendQuad(g, c - t * hw + baseOut, c + t * hw + baseOut,
                             c + t * hw + baseOut + glm::vec3(0, 1.4f, 0),
                             c - t * hw + baseOut + glm::vec3(0, 1.4f, 0), nrm, glm::vec4(t, 1.0f), {1.0f, 0.12f});
            prim::appendQuad(g, c - t * hw + baseOut + glm::vec3(0, 1.4f, 0),
                             c + t * hw + baseOut + glm::vec3(0, 1.4f, 0),
                             c + t * hw + glm::vec3(0, 1.55f, 0), c - t * hw + glm::vec3(0, 1.55f, 0),
                             glm::vec3(0, 1, 0), glm::vec4(t, 1.0f), {1.0f, 0.04f});
            const glm::vec3 crownOut = nrm * 0.5f;
            prim::appendQuad(g, c - t * hw + crownOut + glm::vec3(0, kWallHeight - 1.3f, 0),
                             c + t * hw + crownOut + glm::vec3(0, kWallHeight - 1.3f, 0),
                             c + t * hw + crownOut + glm::vec3(0, kWallHeight, 0),
                             c - t * hw + crownOut + glm::vec3(0, kWallHeight, 0), nrm, glm::vec4(t, 1.0f),
                             {1.0f, 0.1f});
        }
        walls_.upload(g.verts, g.idx);
    }
    // Floor / ceiling sized to the maze (UVs come from world XZ in the shader).
    {
        const float x0 = -kMazeCell, x1 = n * kMazeCell;
        prim::Geometry f, c;
        prim::appendQuad(f, {x0, 0, x1}, {x1, 0, x1}, {x1, 0, x0}, {x0, 0, x0}, {0, 1, 0}, {1, 0, 0, -1});
        prim::appendQuad(c, {x0, kWallHeight, x0}, {x1, kWallHeight, x0}, {x1, kWallHeight, x1}, {x0, kWallHeight, x1},
                         {0, -1, 0}, {1, 0, 0, 1});
        floor_.upload(f.verts, f.idx);
        ceiling_.upload(c.verts, c.idx);
    }
    // Minimap wall quads in unit map space.
    {
        prim::Geometry g;
        const float cs = 1.0f / n;
        for (int r = 0; r < n; ++r)
            for (int col = 0; col < n; ++col)
                if (grid_.wall(r, col))
                    prim::appendQuad(g, {col * cs, r * cs, 0}, {(col + 1) * cs, r * cs, 0},
                                     {(col + 1) * cs, (r + 1) * cs, 0}, {col * cs, (r + 1) * cs, 0}, {0, 0, 1},
                                     {1, 0, 0, 1});
        mapWalls_.upload(g.verts, g.idx);
    }
    if (arrow_.empty()) {
        prim::Geometry g;
        g.verts = {{{0, -0.8f, 0}}, {{-0.5f, 0.6f, 0}}, {{0, 0.3f, 0}}, {{0.5f, 0.6f, 0}}};
        g.idx = {0, 1, 2, 0, 2, 3};
        arrow_.upload(g.verts, g.idx);
    }

    // Paintings are queued and spawn nearest-first as textures arrive.
    std::vector<WallFace> shuffled = faces;
    std::shuffle(shuffled.begin(), shuffled.end(), rng_);
    shuffled.resize(std::min<size_t>(shuffled.size(), static_cast<size_t>(std::max(0, m.mazeImageCount))));
    for (const auto& f : shuffled) {
        tasks_.push_back({f, {f.col * kMazeCell + f.dc * kMazeCell * 0.5f, kPaintingY,
                              f.row * kMazeCell + f.dr * kMazeCell * 0.5f}});
    }
    framesDirty_ = true;

    int startIdx = 1;
    grid_.startAndExit(startIdx, exitRow_, exitCol_);
    const glm::vec3 start = cellToWorld(startIdx, startIdx);
    ctx_.cam.pos = start;
    ctx_.cam.rot = quatYXZ(0, kPi, 0);
    nav_ = Nav{};
    nav_.row = nav_.trow = startIdx;
    nav_.col = nav_.tcol = startIdx;
    nav_.facing = 'S';
    nav_.startPos = nav_.endPos = start;
    nav_.phase = Nav::Moving;
    nav_.progress = 1.0f;
    built_ = true;
}

void MazeMode::processSpawns() {
    if (tasks_.empty()) return;
    const glm::vec3 cam = ctx_.cam.pos;
    std::sort(tasks_.begin(), tasks_.end(), [&](const Task& a, const Task& b) {
        const glm::vec3 da = a.worldPos - cam, db = b.worldPos - cam;
        return glm::dot(da, da) > glm::dot(db, db);
    });
    while (!tasks_.empty()) {
        TexRef tex = ctx_.textures.take();
        if (!tex) break;
        const Task t = tasks_.back();
        tasks_.pop_back();
        float pW = kMazeCell * 0.58f;
        float pH = pW / tex->ratio();
        const float maxH = kMazeCell * 1.2f;
        if (pH > maxH) {
            pW *= maxH / pH;
            pH = maxH;
        }
        Painting p;
        p.tex = std::move(tex);
        p.pos = t.worldPos;
        p.normal = glm::vec3(static_cast<float>(t.face.dc), 0.0f, static_cast<float>(t.face.dr));
        p.rotY = paintingRotY(t.face.face);
        p.w = pW;
        p.h = pH;
        paintings_.push_back(std::move(p));
        framesDirty_ = true;
    }
}

void MazeMode::rebuildFrames() {
    // Two-tier stepped museum molding + ceiling-mounted track spotlight fixtures baked into
    // static meshes (1 draw call each) so every fixture is physically present before its light turns on.
    prim::Geometry g;
    prim::Geometry fix;
    const glm::mat4 cylToZ = glm::rotate(glm::mat4(1.0f), kPi / 2, {1, 0, 0});
    const prim::Geometry canGeo = prim::cylinder(0.8f, 2.0f, 14);
    const prim::Geometry canopyGeo = prim::cylinder(0.95f, 0.22f, 12);
    for (const auto& p : paintings_) {
        const glm::mat4 xf = glm::rotate(glm::translate(glm::mat4(1.0f), p.pos), p.rotY, {0, 1, 0});
        // Outer dark wood surround
        g.append(prim::box({p.w + 1.4f, p.h + 1.4f, 0.72f}, true), xf);
        // Slightly raised inner beveled lip
        g.append(prim::box({p.w + 0.65f, p.h + 0.65f, 0.86f}, true), xf);

        // Ceiling-mounted spotlight fixture: canopy plate, vertical mounting stem, and aimed housing can.
        const glm::vec3 sPos = spotPosition(p);
        const glm::mat4 basis = lookAtBasis(sPos, p.pos);
        fix.append(canGeo, basis * cylToZ);
        fix.append(canopyGeo, glm::translate(glm::mat4(1.0f), {sPos.x, kWallHeight - 0.11f, sPos.z}));
        const float stemBot = sPos.y + 0.35f;
        const float stemH = std::max(0.25f, kWallHeight - stemBot);
        fix.append(prim::cylinder(0.15f, stemH, 8),
                   glm::translate(glm::mat4(1.0f), {sPos.x, stemBot + stemH * 0.5f, sPos.z}));
    }
    frames_.upload(g.verts, g.idx, GL_TRIANGLES, true);
    fixtures_.upload(fix.verts, fix.idx, GL_TRIANGLES, true);
    fixturesSpotHeight_ = static_cast<float>(ctx_.cfg.cur().mazeSpotlightHeight);
    framesDirty_ = false;
    invalidateShadowCache();
}

// ----------------------------------------------------------------------------- navigation
void MazeMode::startRegen() {
    if (regen_ != Regen::None) return;
    if (ctx_.cfg.globals.pi.regenTransition == "cut") {
        buildMaze();
        return;
    }
    regen_ = Regen::FadingOut;
}

void MazeMode::advanceNav() {
    nav_.row = nav_.trow;
    nav_.col = nav_.tcol;
    if (nav_.row == exitRow_ && nav_.col == exitCol_) {
        startRegen();
        return;
    }
    const Turns t = turnMap(nav_.facing);
    char options[4] = {t.straight, t.right, t.left, t.back};
    std::shuffle(options, options + 3, rng_);
    char chosen = 0;
    for (char d : options) {
        int dr, dc;
        dirDelta(d, dr, dc);
        if (grid_.canMove(nav_.row, nav_.col, dr, dc)) {
            chosen = d;
            break;
        }
    }
    if (!chosen) {
        startRegen();
        return;
    }
    if (chosen != nav_.facing) {
        nav_.startQ = ctx_.cam.rot;
        nav_.endQ = quatYXZ(0, faceRotY(chosen), 0);
        nav_.facing = chosen;
        nav_.phase = Nav::Turning;
        nav_.progress = 0.0f;
    } else {
        startMoving();
    }
}

void MazeMode::startMoving() {
    int dr, dc;
    dirDelta(nav_.facing, dr, dc);
    nav_.trow = nav_.row + dr * 2;
    nav_.tcol = nav_.col + dc * 2;
    nav_.startPos = ctx_.cam.pos;
    nav_.startPos.y = kEyeHeight;
    nav_.endPos = cellToWorld(nav_.trow, nav_.tcol);
    nav_.phase = Nav::Moving;
    nav_.progress = 0.0f;
    nav_.headBob = 0.0f;
}

void MazeMode::updateNav(float dt) {
    const ModeSettings& m = ctx_.cfg.cur();
    const float walk = static_cast<float>(m.mazeWalkingSpeed);
    const bool modern = m.navStyle == "modern";
    const bool curator = m.navStyle == "curator";

    // Curator style: slow gently when passing closely beside a visible painting, and glance toward it.
    float curatorSlow = 1.0f;
    float targetYaw = 0.0f, targetPitch = 0.0f;
    if (curator) {
        const glm::vec3 baseFwd = quatYXZ(0, faceRotY(nav_.facing), 0) * glm::vec3(0, 0, -1);
        const glm::vec3 baseRight = quatYXZ(0, faceRotY(nav_.facing), 0) * glm::vec3(1, 0, 0);
        float bestD = 34.0f;
        for (const auto& p : paintings_) {
            const glm::vec3 to = p.pos - ctx_.cam.pos;
            const float d = glm::length(to);
            if (d < 4.0f || d > bestD) continue;
            const glm::vec3 dir = to / d;
            if (glm::dot(dir, baseFwd) < 0.25f) continue;            // ahead of us
            if (glm::dot(p.normal, -dir) < 0.25f) continue;          // facing us
            if (!grid_.lineOfSight(ctx_.cam.pos.x, ctx_.cam.pos.z, p.pos.x + p.normal.x * 0.5f,
                                   p.pos.z + p.normal.z * 0.5f))
                continue;
            bestD = d;
            targetYaw = std::clamp(-glm::dot(dir, baseRight) * 0.55f, -0.45f, 0.45f);
            targetPitch = std::clamp(dir.y * 0.35f, -0.15f, 0.2f);
            curatorSlow = 0.62f + 0.38f * ((d - 4.0f) / 30.0f);
        }
    }

    const float stepDur = 1.2f / std::max(0.1f, walk * curatorSlow);
    const float turnDur = (modern || curator) ? stepDur * 0.85f : 0.25f;
    auto& cam = ctx_.cam;

    if (nav_.phase == Nav::Turning) {
        nav_.progress = std::min(nav_.progress + dt / turnDur, 1.0f);
        cam.rot = glm::slerp(nav_.startQ, nav_.endQ, smoothstep01(nav_.progress));
        if ((modern || curator) && nav_.progress > 0.3f) cam.translateZ(-walk * curatorSlow * dt * 8.0f);
        if (nav_.progress >= 1.0f) startMoving();
    }
    if (nav_.phase == Nav::Moving) {
        nav_.progress = std::min(nav_.progress + dt / stepDur, 1.0f);
        nav_.headBob += dt * kPi * 2.0f;
        cam.pos = glm::mix(nav_.startPos, nav_.endPos, smoothstep01(nav_.progress));
        if (nav_.progress >= 1.0f) advanceNav();
    }
    const float bobAmp = m.navStyle == "win95" ? 0.35f : (curator ? 0.14f : 0.0f);
    cam.pos.y = kEyeHeight + std::sin(nav_.headBob) * bobAmp;

    if ((modern || curator) && nav_.phase == Nav::Moving) {
        const float k = std::min(1.0f, dt * 3.0f);
        nav_.glanceYaw += (targetYaw - nav_.glanceYaw) * k;
        nav_.glancePitch += (targetPitch - nav_.glancePitch) * k;
        const glm::quat base = quatYXZ(0, faceRotY(nav_.facing), 0);
        const float yaw = -ctx_.mouse.x * 0.4f + (curator ? nav_.glanceYaw : 0.0f);
        const float pitch = ctx_.mouse.y * 0.2f + (curator ? nav_.glancePitch : 0.0f);
        cam.rot = base * axisAngle({0, 1, 0}, yaw) * axisAngle({1, 0, 0}, pitch);
    }
}

// ----------------------------------------------------------------------------- lighting & dust
glm::vec3 MazeMode::spotPosition(const Painting& p) const {
    constexpr float kFrameOut = 0.43f;
    constexpr float kFrameBorder = 0.7f;
    constexpr float kShadowFraction = 0.25f;
    const float height = static_cast<float>(ctx_.cfg.cur().mazeSpotlightHeight);
    const float above = height + p.h * 0.5f + kFrameBorder;
    const float out = std::clamp(kFrameOut + kFrameOut * above / (kShadowFraction * p.h), 2.0f, 4.0f);
    return p.pos + p.normal * out + glm::vec3(0, height, 0);
}

glm::vec3 MazeMode::exitPosition() const { return cellToWorld(exitRow_, exitCol_); }

void MazeMode::updateSpots(float dt) {
    const glm::vec3 cam = ctx_.cam.pos;
    const glm::vec3 fwd3 = ctx_.cam.forward();
    glm::vec2 fwdXZ(fwd3.x, fwd3.z);
    const float fwdLen = glm::length(fwdXZ);
    if (fwdLen > 1e-4f) fwdXZ /= fwdLen;
    else fwdXZ = glm::vec2(0.0f, -1.0f);

    auto activeIndex = [&](int pi) -> int {
        for (int i = 0; i < static_cast<int>(spots_.size()); ++i)
            if (spots_[i].painting == pi) return i;
        return -1;
    };

    struct Cand { float score; int i; };
    std::vector<Cand> cands;
    cands.reserve(32);
    for (int i = 0; i < static_cast<int>(paintings_.size()); ++i) {
        const Painting& p = paintings_[i];
        const int slot = activeIndex(i);
        const bool wasActive = slot >= 0 && spots_[slot].wanted;
        // Use horizontal XZ distance (immune to head-bob Y oscillation) with on/off hysteresis.
        const glm::vec2 toXZ(p.pos.x - cam.x, p.pos.z - cam.z);
        const float dXZ = glm::length(toXZ);
        const float maxR = wasActive ? kLightOffRadius : kLightOnRadius;
        if (dXZ > maxR) continue;
        // Robust LOS: probe comfortably inside the open corridor OR at the overhead fixture position.
        const glm::vec3 probe = p.pos + p.normal * 2.5f;
        const glm::vec3 fixture = spotPosition(p);
        if (!grid_.lineOfSight(cam.x, cam.z, probe.x, probe.z) &&
            !grid_.lineOfSight(cam.x, cam.z, fixture.x, fixture.z))
            continue;
        // Prioritize paintings ahead of the camera and give active spots stickiness to prevent slot thrashing.
        const float ahead = dXZ > 1e-3f ? glm::dot(toXZ / dXZ, fwdXZ) : 1.0f;
        float score = dXZ;
        if (ahead < -0.15f) score += 35.0f;
        if (wasActive) score -= 20.0f;
        cands.push_back({score, i});
    }
    const size_t keep = std::min(cands.size(), spots_.size());
    std::partial_sort(cands.begin(), cands.begin() + keep, cands.end(),
                      [](const Cand& a, const Cand& b) { return a.score < b.score; });

    for (auto& sp : spots_) sp.wanted = false;
    for (size_t k = 0; k < keep; ++k) {
        const int idx = activeIndex(cands[k].i);
        if (idx >= 0) spots_[idx].wanted = true;
    }
    for (size_t k = 0; k < keep; ++k) {
        const int pi = cands[k].i;
        if (activeIndex(pi) >= 0) continue;
        // Prefer an empty slot; otherwise reuse the dimmest fading-out slot.
        int target = -1;
        float lowest = 2.0f;
        for (int i = 0; i < static_cast<int>(spots_.size()); ++i) {
            if (spots_[i].painting < 0) {
                target = i;
                break;
            }
            if (!spots_[i].wanted && spots_[i].level < lowest) {
                lowest = spots_[i].level;
                target = i;
            }
        }
        if (target >= 0) {
            auto& sp = spots_[target];
            sp.painting = pi;
            sp.wanted = true;
            sp.level = 0.0f;
            if (ctx_.cfg.cur().lightColorMode == "adaptive") {
                const glm::vec3 ac = glm::pow(glm::clamp(paintings_[pi].tex->avgColor, glm::vec3(0.05f), glm::vec3(1.0f)),
                                              glm::vec3(1.0f / 2.2f));
                sp.srgb = glm::mix(hexColor(0xfff5e0), ac, 0.5f);
            }
        }
    }
    for (auto& sp : spots_) {
        if (sp.painting < 0) continue;
        if (sp.wanted) {
            sp.level = std::min(1.0f, sp.level + dt / kSpotFadeIn);
        } else {
            sp.level = std::max(0.0f, sp.level - dt / kSpotFadeOut);
            if (sp.level <= 0.0f) sp.painting = -1;
        }
    }

    glm::vec3 ep = exitPosition();
    const float de = glm::length(glm::vec2(ep.x - cam.x, ep.z - cam.z));
    exitVisible_ = de <= kExitRadius && grid_.lineOfSight(cam.x, cam.z, ep.x, ep.z);
}

void MazeMode::updateDust(float dt) {
    if (!ctx_.cfg.globals.pi.dustMotes) {
        if (dust_.count() > 0) dust_.clear();
        return;
    }
    dust_.setCapacity(caps::kDesktop ? 280 : 90);
    dust_.update(dt);
    dustAcc_ += (caps::kDesktop ? 32.0f : 12.0f) * dt;
    const float spotAngle = static_cast<float>(ctx_.cfg.cur().mazeSpotlightAngle);
    const float maxBeamLen =
        std::min(kSpotRange * 0.55f, static_cast<float>(ctx_.cfg.cur().mazeSpotlightHeight) * 2.4f + 8.0f);
    while (dustAcc_ >= 1.0f) {
        dustAcc_ -= 1.0f;
        // Spawn fine dust motes strictly inside the active spotlight cones.
        int active[caps::kMaxSpots];
        int na = 0;
        for (int i = 0; i < static_cast<int>(spots_.size()); ++i)
            if (spots_[i].painting >= 0 && spots_[i].level > 0.25f) active[na++] = i;
        if (na == 0) break;
        const Spot& sp = spots_[active[static_cast<int>(frand() * na) % na]];
        const Painting& p = paintings_[sp.painting];
        if (auto* q = dust_.spawn()) {
            const glm::vec3 sPos = spotPosition(p);
            const glm::vec3 sDir = glm::normalize(p.pos - sPos);
            const glm::vec3 apex = sPos + sDir * 1.15f;
            glm::vec3 upRef(0, 1, 0);
            if (std::abs(glm::dot(sDir, upRef)) > 0.98f) upRef = glm::vec3(1, 0, 0);
            const glm::vec3 uAxis = glm::normalize(glm::cross(upRef, sDir));
            const glm::vec3 vAxis = glm::cross(sDir, uAxis);
            // Distance from lens apex to the wall plane along the beam axis.
            const float denom = std::max(glm::dot(sDir, -p.normal), 0.25f);
            const float toWall = glm::dot(p.pos - apex, -p.normal) / denom;
            const float span = std::clamp(toWall - 1.2f, 2.5f, maxBeamLen);
            const float dist = 1.0f + std::sqrt(frand()) * std::max(0.5f, span - 1.0f);
            const float rMax = dist * std::tan(std::clamp(spotAngle * 0.66f, 0.06f, 1.1f));
            const float rad = std::sqrt(frand()) * rMax;
            const float th = frand() * 2.0f * kPi;
            glm::vec3 pos = apex + sDir * dist + (uAxis * std::cos(th) + vAxis * std::sin(th)) * rad;
            // Ensure the mote stays strictly in front of the wall surface.
            const float wallDist = glm::dot(pos - p.pos, p.normal);
            if (wallDist < 0.7f) pos += p.normal * (0.7f - wallDist);
            q->pos = pos;
            q->vel = glm::vec3((frand() - 0.5f) * 0.32f, 0.06f + frand() * 0.16f, (frand() - 0.5f) * 0.32f);
            q->life = q->maxLife = 2.6f + frand() * 2.4f;
            q->fadeIn = 0.25f;
            q->hdrBoost = 0.72f;  // keep fine specks sharp without HDR bloom blow-out
            q->size0 = 0.048f + frand() * 0.052f;
            q->size1 = 0.025f;
            const float alpha = (0.30f + frand() * 0.22f) * smoothstep01(sp.level);
            q->c0 = glm::vec4(sp.srgb, alpha);
            q->c1 = glm::vec4(sp.srgb, 0.0f);
            q->sprite = fx::Sprite::Dot;
            q->blend = fx::Blend::Add;
        }
    }
}

void MazeMode::ensureShadowTarget(int size, int layers) {
    if (shadowTex_ && shadowSize_ == size && shadowLayers_ >= layers) return;
    if (shadowFbo_) glDeleteFramebuffers(1, &shadowFbo_);
    if (shadowTex_) glDeleteTextures(1, &shadowTex_);
    shadowSize_ = size;
    shadowLayers_ = layers;
    invalidateShadowCache();
    glGenTextures(1, &shadowTex_);
    glBindTexture(GL_TEXTURE_2D_ARRAY, shadowTex_);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_DEPTH_COMPONENT24, size, size, layers);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glGenFramebuffers(1, &shadowFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, shadowTex_, 0, 0);
    const GLenum none = GL_NONE;
    glDrawBuffers(1, &none);
    glReadBuffer(GL_NONE);
}

glm::mat4 MazeMode::renderShadow(int layer, const glm::vec3& lightPos, const glm::vec3& target, const glm::vec3& up) {
    GLint prevFbo = 0, vp[4];
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_VIEWPORT, vp);

    const int size = shadowSize_;
    const float angle = static_cast<float>(ctx_.cfg.cur().mazeSpotlightAngle);
    const glm::mat4 proj = glm::perspective(std::min(2.0f * angle + 0.1f, kPi * 0.95f), 1.0f, 1.0f, kSpotRange);
    const glm::mat4 view = glm::lookAt(lightPos, target, up);
    const glm::mat4 vp4 = proj * view;
    const glm::mat4 bias = glm::translate(glm::mat4(1.0f), glm::vec3(0.5f)) * glm::scale(glm::mat4(1.0f), glm::vec3(0.5f));

    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, shadowTex_, 0, layer);
    glViewport(0, 0, size, size);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 4.0f);
    glDisable(GL_CULL_FACE);
    auto& sh = ctx_.gfx.depth;
    sh.use();
    sh.set("uMVP", vp4);
    walls_.draw();
    frames_.draw();
    ctx_.gfx.drawCalls += 2;
    glDisable(GL_POLYGON_OFFSET_FILL);

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    return bias * vp4;
}

// ----------------------------------------------------------------------------- frame
void MazeMode::update(float dt, float time) {
    time_ = time;
    if (!built_) return;
    processSpawns();
    if (framesDirty_ || std::abs(fixturesSpotHeight_ - static_cast<float>(ctx_.cfg.cur().mazeSpotlightHeight)) > 1e-3f)
        rebuildFrames();

    if (regen_ == Regen::FadingOut) {
        fade_ += dt / kFadeTime;
        if (fade_ >= 1.0f) {
            fade_ = 1.0f;
            buildMaze();
            regen_ = Regen::FadingIn;
        }
    } else if (regen_ == Regen::FadingIn) {
        fade_ -= dt / kFadeTime;
        if (fade_ <= 0.0f) {
            fade_ = 0.0f;
            regen_ = Regen::None;
        }
    }
    if (regen_ == Regen::None && nav_.phase != Nav::Idle) updateNav(dt);

    updateSpots(dt);
    updateDust(dt);
    exitSpinY_ += dt;
    exitSpinZ_ += dt * 0.5f;
}

void MazeMode::render() {
    if (!built_) return;
    const ModeSettings& m = ctx_.cfg.cur();
    const auto& pi = ctx_.cfg.globals.pi;
    const Camera& cam = ctx_.cam;
    const float fog = static_cast<float>(m.fogDensity);
    const float audioGain = 1.0f + ctx_.audioEnergy * static_cast<float>(pi.audioSensitivity) * 0.55f;
    const float intensity = static_cast<float>(m.lightIntensity) * audioGain;
    const float angle = static_cast<float>(m.mazeSpotlightAngle);
    const float spotH = static_cast<float>(m.mazeSpotlightHeight);

    // Gather active spotlights along with their owning spot slot and painting index.
    constexpr int N = caps::kShaderSpots;
    glm::vec3 sPos[N], sDir[N], sCol[N], sLinearBase[N];
    float sCos[N], sPen[N], sRange[N], sDist[N];
    int sPainting[N], sSlot[N];
    int nSpots = 0;
    const int maxSpots = std::min<int>(spots_.size(), std::max(1, ctx_.maxLightsPerDraw));
    for (int si = 0; si < static_cast<int>(spots_.size()); ++si) {
        const auto& sp = spots_[si];
        if (sp.painting < 0 || sp.level <= 0.001f || nSpots >= maxSpots) continue;
        const Painting& p = paintings_[sp.painting];
        const float eased = smoothstep01(sp.level);
        sPos[nSpots] = spotPosition(p);
        sDir[nSpots] = glm::normalize(p.pos - sPos[nSpots]);
        sLinearBase[nSpots] = srgbToLinear(sp.srgb);
        sCol[nSpots] = sLinearBase[nSpots] * intensity * eased;
        sCos[nSpots] = std::cos(angle);
        sPen[nSpots] = std::cos(angle * (1.0f - kSpotPenumbra));
        sRange[nSpots] = kSpotRange;
        sDist[nSpots] = glm::distance(cam.pos, p.pos);
        sPainting[nSpots] = sp.painting;
        sSlot[nSpots] = si;
        ++nSpots;
    }

    // Static shadow map caching: walls, frames, and spotlight positions never move, so each shadow
    // layer is rendered ONCE when its painting is assigned and reused across frames (~0 ms steady-state).
    if (shadowFrame_ != ctx_.frameIndex) {
        shadowFrame_ = ctx_.frameIndex;
        for (int i = 0; i < N; ++i) spotShadow_[i] = -1;
        int wanted = 0;
        if (pi.mazeShadows == "all") wanted = nSpots;
        else if (pi.mazeShadows == "nearest" && nSpots > 0) wanted = 1;
        if (wanted > 0) {
            int res = 256;
            while (res < m.mazeShadowRes && res < caps::kMaxShadowRes) res *= 2;
            const int layers = pi.mazeShadows == "all" ? caps::kMaxSpots : 1;
            ensureShadowTarget(res, layers);
            if (cachedMazeGen_ != mazeGen_ || std::abs(cachedSpotAngle_ - angle) > 1e-4f ||
                std::abs(cachedSpotHeight_ - spotH) > 1e-4f || cachedShadowRes_ != res) {
                invalidateShadowCache();
                cachedMazeGen_ = mazeGen_;
                cachedSpotAngle_ = angle;
                cachedSpotHeight_ = spotH;
                cachedShadowRes_ = res;
            }
            if (pi.mazeShadows == "all") {
                for (int i = 0; i < nSpots; ++i) {
                    const int layer = sSlot[i];  // stable layer per spotlight slot preserves cache hits!
                    if (cachedLayerPainting_[layer] != sPainting[i]) {
                        const glm::vec3 d = sDir[i];
                        cachedLayerMat_[layer] =
                            renderShadow(layer, sPos[i], sPos[i] + d, glm::normalize(glm::vec3(d.x, 0.0f, d.z)));
                        cachedLayerPainting_[layer] = sPainting[i];
                    }
                    shadowMats_[i] = cachedLayerMat_[layer];
                    spotShadow_[i] = layer;
                }
            } else {
                // "nearest": single layer 0, cached until the nearest painting changes.
                int best = 0;
                for (int i = 1; i < nSpots; ++i)
                    if (sDist[i] < sDist[best]) best = i;
                if (cachedLayerPainting_[0] != sPainting[best]) {
                    const glm::vec3 d = sDir[best];
                    cachedLayerMat_[0] =
                        renderShadow(0, sPos[best], sPos[best] + d, glm::normalize(glm::vec3(d.x, 0.0f, d.z)));
                    cachedLayerPainting_[0] = sPainting[best];
                }
                shadowMats_[best] = cachedLayerMat_[0];
                spotShadow_[best] = 0;
            }
        }
    }
    bool anyShadow = false;
    for (int i = 0; i < nSpots; ++i) anyShadow |= spotShadow_[i] >= 0;

    // Depth pre-pass over the opaque maze geometry.
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glDisable(GL_BLEND);
    {
        auto& dp = ctx_.gfx.mazeDepth;
        dp.use();
        dp.set("uModel", glm::mat4(1.0f));
        dp.set("uView", cam.view());
        dp.set("uProj", cam.proj());
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        walls_.draw();
        floor_.draw();
        ceiling_.draw();
        frames_.draw();
        fixtures_.draw();
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        ctx_.gfx.drawCalls += 5;
    }
    glDepthMask(GL_FALSE);

    const glm::vec3 ambBase(static_cast<float>(m.ambientIntensity));
    const glm::vec3 ambient = pi.adaptivePalette
                                  ? glm::mix(ambBase, ambBase * (ctx_.accentColor * 1.4f + 0.35f),
                                             static_cast<float>(pi.adaptiveStrength))
                                  : ambBase;

    auto& sh = ctx_.gfx.maze;
    sh.use();
    sh.set("uView", cam.view());
    sh.set("uProj", cam.proj());
    sh.set("uCamPos", cam.pos);
    sh.set("uAmbient", ambient);
    sh.set("uFogColor", ctx_.gfx.fogColor);
    sh.set("uFogDensity", fog);
    sh.set("uOpacity", 1.0f);
    sh.set("uHdrOut", ctx_.gfx.hdrOut ? 1 : 0);
    sh.set("uSoftShadows", pi.softShadows ? 1 : 0);
    sh.set("uNumSpots", nSpots);
    if (nSpots > 0) {
        sh.setArray("uSpotPos", sPos, nSpots);
        sh.setArray("uSpotDir", sDir, nSpots);
        sh.setArray("uSpotColor", sCol, nSpots);
        sh.setArray("uSpotCos", sCos, nSpots);
        sh.setArray("uSpotPenCos", sPen, nSpots);
        sh.setArray("uSpotRange", sRange, nSpots);
    }
    sh.setArray("uSpotShadow", spotShadow_, N);
    sh.setArray("uShadowMats", shadowMats_, N);
    sh.set("uHasPoint", exitVisible_ ? 1 : 0);
    sh.set("uPointPos", exitPosition());
    sh.set("uPointColor", glm::vec3(0, 1, 1) * kExitIntensity * audioGain);
    sh.set("uPointRange", kExitRange);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D_ARRAY, anyShadow ? shadowTex_ : ctx_.gfx.dummyShadow);

    const bool useNormals = pi.normalMaps && ctx_.normalMaps;
    const bool useRough = caps::kDesktop && pi.roughnessMaps;
    auto bindSurface = [&](const Material& mat) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, mat.color ? mat.color : ctx_.gfx.white);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, mat.normal ? mat.normal : ctx_.gfx.flatNormal);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, mat.rough ? mat.rough : ctx_.gfx.white);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, mat.ao ? mat.ao : ctx_.gfx.white);
        sh.set("uUseNormal", useNormals && mat.normal ? 1 : 0);
        sh.set("uUseRough", useRough && mat.rough ? 1 : 0);
        sh.set("uUseAo", mat.ao ? 1 : 0);
    };

    sh.set("uModel", glm::mat4(1.0f));
    sh.set("uTint", glm::vec3(1.0f));
    sh.set("uSpecular", 0.14f);
    sh.set("uMetallic", 0.0f);

    const float tiling = static_cast<float>(m.mazeTextureTiling);
    bindSurface(mats_[kWall]);
    sh.set("uWorldUv", 0);
    sh.set("uUvScale", glm::vec2(tiling, tiling * 1.5f));
    walls_.draw();

    sh.set("uWorldUv", 1);
    sh.set("uUvScale", glm::vec2(tiling / kMazeCell));
    bindSurface(mats_[kFloor]);
    floor_.draw();
    bindSurface(mats_[kCeiling]);
    ceiling_.draw();

    // Molded frames: dark satin walnut/bronze sheen.
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, ctx_.gfx.white);
    sh.set("uUseNormal", 0);
    sh.set("uUseRough", 0);
    sh.set("uUseAo", 0);
    sh.set("uWorldUv", 0);
    sh.set("uUvScale", glm::vec2(1.0f));
    sh.set("uTint", srgbToLinear(hexColor(0x21150c)));
    sh.set("uSpecular", 0.34f);
    sh.set("uMetallic", 0.22f);
    frames_.draw();
    // Ceiling-mounted track spotlight fixtures (always present for every painting, brushed satin pewter
    // so fixtures remain visibly silhouetted against the ceiling before their spotlight fades on).
    sh.set("uTint", srgbToLinear(hexColor(0x525866)));
    sh.set("uSpecular", 0.55f);
    sh.set("uMetallic", 0.42f);
    fixtures_.draw();
    ctx_.gfx.drawCalls += 5;
    glDepthMask(GL_TRUE);

    // Paintings: frustum + backface culled, subtle satin gallery canvas sheen.
    sh.set("uTint", glm::vec3(1.0f));
    sh.set("uSpecular", 0.08f);
    sh.set("uMetallic", 0.0f);
    const float far = cam.farZ;
    const glm::vec3 fwd = cam.forward();
    float bestFrontD = 1e30f;
    const GpuTexture* frontTex = nullptr;
    const int liveSlots = ctx_.living ? ctx_.living->activeClipCount() : 0;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) {
            glEnable(GL_BLEND);
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);
        }
        for (size_t idx = 0; idx < paintings_.size(); ++idx) {
            const auto& p = paintings_[idx];
            if (p.tex->hasAlpha != (pass == 1)) continue;
            const glm::vec3 to = p.pos - cam.pos;
            const float d = glm::length(to);
            if (d > far) continue;
            // Backface & behind-camera cull (paintings only face into their open corridor).
            if (glm::dot(p.normal, -to) < -1.0f) continue;
            if (d > kMazeCell * 0.8f && glm::dot(to, fwd) < -kMazeCell * 0.6f) continue;
            if (d < bestFrontD && glm::dot(to, fwd) > 0.0f) {
                bestFrontD = d;
                frontTex = p.tex.get();
            }
            if (d < 85.0f) {
                ctx_.sampleAccentSum += p.tex->avgColor;
                ++ctx_.sampleAccentCount;
            }
            glm::mat4 model = glm::rotate(glm::translate(glm::mat4(1.0f), p.pos), p.rotY, {0, 1, 0});
            model = glm::scale(glm::translate(model, {0, 0, 0.44f}), {p.w, p.h, 1.0f});
            sh.set("uModel", model);
            GLuint texId = p.tex->id;
            if (liveSlots > 0 && pass == 0 && d < 95.0f && (idx % 5 == 0)) {
                const GLuint lt = ctx_.living->textureForSlot((idx / 5) % static_cast<size_t>(liveSlots));
                if (lt) texId = lt;
            }
            glBindTexture(GL_TEXTURE_2D, texId);
            ctx_.gfx.quad.draw();
            ++ctx_.gfx.drawCalls;
        }
    }
    if (frontTex) {
        ctx_.frontKey = frontTex->key;
        ctx_.frontLabel = frontTex->label.empty() ? frontTex->key : frontTex->label;
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);

    // Lit spotlight lenses (smoothly ramping from dark glass to HDR emissive glow).
    glDisable(GL_CULL_FACE);
    const glm::mat4 cylToZ = glm::rotate(glm::mat4(1.0f), kPi / 2, {1, 0, 0});
    for (int i = 0; i < nSpots; ++i) {
        const float eased = smoothstep01(spots_[sSlot[i]].level);
        if (eased <= 0.005f) continue;
        const glm::mat4 basis = lookAtBasis(sPos[i], sPos[i] + sDir[i]);
        const glm::vec3 lensSrgb = glm::mix(hexColor(0x16181e), spots_[sSlot[i]].srgb, eased);
        ctx_.gfx.drawUnlit(ctx_.gfx.lens, glm::translate(basis, {0, 0, 1.03f}) * cylToZ, cam,
                           glm::vec4(lensSrgb, 1.0f), fog, 1.0f + 2.4f * eased);
    }

    // Shadowed raymarched volumetric spotlight shafts + cone-aligned drifting dust motes.
    const float volScale = static_cast<float>(pi.volumetricIntensity);
    if (pi.volumetricLights && volScale > 0.001f && nSpots > 0) {
        const GLuint depthTex = ctx_.target ? ctx_.target->snapshotDepth() : 0;
        const int tw = ctx_.target ? ctx_.target->width() : ctx_.screenW;
        const int th = ctx_.target ? ctx_.target->height() : ctx_.screenH;
        const int qual = pi.volumetricQuality;
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
        glDepthMask(GL_FALSE);
        for (int i = 0; i < nSpots; ++i) {
            const float eased = smoothstep01(spots_[sSlot[i]].level);
            if (eased <= 0.005f) continue;
            const float beamLen = std::min(kSpotRange * 0.55f, static_cast<float>(m.mazeSpotlightHeight) * 2.4f + 8.0f);
            VolumetricConeParams vp;
            vp.origin = sPos[i] + sDir[i] * 0.95f;
            vp.dir = sDir[i];
            vp.halfAngle = angle * 0.80f;
            vp.length = beamLen;
            vp.linearColor = sLinearBase[i];
            vp.intensity = 0.068f * volScale * eased * audioGain;
            vp.time = time_;
            vp.fogDensity = fog;
            vp.quality = qual;
            vp.sceneDepthTex = depthTex;
            vp.targetW = tw;
            vp.targetH = th;
            if (spotShadow_[i] >= 0 && anyShadow) {
                vp.shadowTex = shadowTex_;
                vp.shadowLayer = spotShadow_[i];
                vp.shadowMat = shadowMats_[i];
            }
            ctx_.gfx.drawVolumetricCone(vp, cam);
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
    if (pi.dustMotes && dust_.count() > 0) {
        dust_.draw(ctx_.gfx.particle, cam.view(), cam.proj(), fog, ctx_.gfx.fogColor, ctx_.gfx.hdrOut,
                   glm::vec2(0.0f), 2.5f);
    }

    // Exit crystal (bright HDR cyan beacon).
    if (exitVisible_) {
        const glm::vec3 ep = exitPosition();
        glm::mat4 model = glm::translate(glm::mat4(1.0f), {ep.x, kEyeHeight + std::sin(time_ * 2.0f) * 1.5f, ep.z});
        model *= glm::mat4_cast(quatXYZ(0, exitSpinY_, exitSpinZ_));
        ctx_.gfx.drawUnlit(ctx_.gfx.octaWire, model, cam, glm::vec4(0.3f, 1.0f, 1.0f, 1.0f), fog, 3.5f);
        ctx_.gfx.drawUnlit(ctx_.gfx.octa, model, cam, glm::vec4(1.0f), fog, 2.8f);
    }
}

void MazeMode::renderOverlay() {
    if (!built_) return;
    const int W = ctx_.screenW, H = ctx_.screenH;
    auto& gfx = ctx_.gfx;
    if (ctx_.cfg.cur().showMazeMap) {
        const float k = H / 1080.0f;
        const float size = 200.0f * k, x0 = W - 20.0f * k - size, y0 = 20.0f * k, b = 2.0f * k;
        const glm::vec4 border(1, 1, 1, 0.2f);
        gfx.drawRect2D(x0 - b, y0 - b, size + 2 * b, b, border, W, H);
        gfx.drawRect2D(x0 - b, y0 + size, size + 2 * b, b, border, W, H);
        gfx.drawRect2D(x0 - b, y0, b, size, border, W, H);
        gfx.drawRect2D(x0 + size, y0, b, size, border, W, H);
        gfx.drawRect2D(x0, y0, size, size, {0, 0, 0, 0.4f}, W, H);
        const glm::mat4 mapXf = glm::scale(glm::translate(glm::mat4(1.0f), {x0, y0, 0}), {size, size, 1});
        gfx.drawMesh2D(mapWalls_, mapXf, {120 / 255.0f, 120 / 255.0f, 120 / 255.0f, 0.8f}, W, H);
        const float cell = size / grid_.size();
        gfx.drawRect2D(x0 + exitCol_ * cell, y0 + exitRow_ * cell, cell, cell, {0, 1, 1, 0.8f}, W, H);

        const glm::vec3 fwd = ctx_.cam.forward();
        const float theta = std::atan2(fwd.x, -fwd.z);
        const float mx = x0 + (ctx_.cam.pos.x / kMazeCell + 0.5f) * cell;
        const float my = y0 + (ctx_.cam.pos.z / kMazeCell + 0.5f) * cell;
        glm::mat4 a = glm::translate(glm::mat4(1.0f), {mx, my, 0});
        a = glm::rotate(a, theta, {0, 0, 1});
        a = glm::scale(a, {cell, cell, 1});
        gfx.drawMesh2D(arrow_, a, {1.0f, 0x44 / 255.0f, 0x44 / 255.0f, 1.0f}, W, H);
    }
    if (fade_ > 0.0f && ctx_.cfg.globals.pi.regenTransition == "fade")
        gfx.drawRect2D(0, 0, static_cast<float>(W), static_cast<float>(H), {0, 0, 0, fade_}, W, H);
}

}  // namespace it
