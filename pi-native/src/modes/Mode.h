#pragma once

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "assets/AsyncLoader.h"
#include "assets/TextureStreamer.h"
#include "config/Config.h"
#include "fx/FxTypes.h"
#include "render/MathUtil.h"
#include "modes/MovingLights.h"
#include "render/Renderer.h"

namespace it {

class LivingFrames;

// Everything a mode needs from the app. Owned by App; modes keep a reference.
struct ModeContext {
    Config& cfg;
    TextureStreamer& textures;
    AsyncLoader& loader;
    std::shared_ptr<ImageSource>& source;
    Renderer& gfx;
    Camera& cam;
    MovingLights& lights;
    LivingFrames* living = nullptr;  // optional animated video clips (desktop + IT_VIDEO)
    gl::SceneTarget* target = nullptr;  // scene FBO for mid-scene depth snapshot (volumetrics)
    glm::vec2 mouse{0.0f};      // NDC
    int screenW = 1920;
    int screenH = 1080;
    int maxLightsPerDraw = 4;   // after auto-quality
    bool normalMaps = true;     // after auto-quality
    uint64_t frameIndex = 0;    // increments once per frame (render() may run twice in 3D SBS)
    float time = 0.0f;          // elapsed seconds (paused when user pauses)
    glm::vec3 accentColor{0.6f, 0.7f, 0.9f};  // smoothed linear image-driven accent colour
    float audioEnergy = 0.0f;   // 0..1 smoothed bass/energy when audioReactive is on
    float audioBeat = 0.0f;     // transient beat impulse 0..1
    std::string frontLabel{};   // front-most visible card/painting label (for Now Playing / Favorite)
    std::string frontKey{};     // front-most visible card/painting key
    glm::vec3 sampleAccentSum{0.0f};  // accumulated by modes per frame for AdaptivePalette
    int sampleAccentCount = 0;
};

class Mode {
public:
    explicit Mode(ModeContext& ctx) : ctx_(ctx) {}
    virtual ~Mode() = default;

    virtual const char* name() const = 0;
    virtual void enter() = 0;               // (re)build the scene; called on mode switch and rebuilds
    virtual void exit() {}                  // release scene objects
    virtual void update(float dt, float time) = 0;
    virtual void render() = 0;              // into the bound scene target
    virtual void renderOverlay() {}         // 2D, at native resolution

    virtual size_t texturesNeeded() const = 0;  // drives buffer size (preloadAndStart in index.html)
    virtual int preferredTextureEdge() const { return 1024; }
    virtual bool busy() const { return false; }      // shows the loading overlay
    virtual std::string status() const { return {}; }
    virtual bool usesMovingLights() const { return true; }
    // Horizontal squeeze of the whole frame, 1 = none (maze "flip" regeneration transition).
    virtual float frameSquish() const { return 1.0f; }
    // Warp intensity 0..1 for portal/warp regeneration transitions.
    virtual float frameWarp() const { return 0.0f; }

    // Light FX: the volume the moving lights fly through (default: the floating / tunnel cylinder).
    virtual fx::Bounds fxBounds() const {
        fx::Bounds b;
        b.radius = static_cast<float>(ctx_.cfg.cur().tunnelRadius);
        return b;
    }

protected:
    ModeSettings& s() { return ctx_.cfg.cur(); }
    // Pictures the lights can bounce off / hit, refreshed once per update.
    virtual void collectFxTargets(std::vector<fx::Target>& out) const { out.clear(); }
    // Advances the moving lights (call at the end of update()).
    void updateLights(float dt, float forwardSpeed = 0.0f) {
        collectFxTargets(fxTargets_);
        fx::Scene sc;
        sc.bounds = fxBounds();
        sc.targets = &fxTargets_;
        sc.camPos = ctx_.cam.pos;
        ctx_.lights.update(dt, s(), ctx_.cfg.globals.fx, sc, ctx_.accentColor, ctx_.cfg.globals.pi.dustMotes,
                           ctx_.audioBeat, forwardSpeed);
        // Rare picture hits: knock the picture spinning out of the scene, or burn it up.
        const auto& fx = ctx_.cfg.globals.fx;
        auto hits = ctx_.lights.effects().takeHits();
        testHit(dt, hits);
        for (const auto& h : hits) {
            if (!fx.enabled || !fx.impacts || !ctx_.lights.impactReady() || frand() > 0.6f) continue;
            const float pBurn = h.cause == fx::Emitter::Lightning ? 0.6f : h.cause == fx::Emitter::Fireworks ? 0.5f : 0.3f;
            const bool burn = frand() < pBurn;
            if (!fxHit(h, burn)) continue;
            ctx_.lights.consumeImpact();
            ++fx::impactCount();
            std::printf("[fx] %s: %s by %s\n", name(), burn ? "burn" : "knocked out", fx::emitterName(h.cause));
            if (burn) {
                ctx_.lights.effects().fireBurst(h.pos, 8.0f, 40);
                if (fx.flashes) ctx_.lights.effects().addFlash(h.pos, glm::vec3(1.0f, 0.55f, 0.15f), 3.0f, 0.6f);
            } else {
                ctx_.lights.effects().burst(h.pos, glm::vec3(1.0f, 0.8f, 0.4f), 30, 50.0f, 0.8f);
                if (fx.flashes) ctx_.lights.effects().addFlash(h.pos, glm::vec3(1.0f, 0.9f, 0.7f), 3.0f, 0.15f);
            }
        }
    }
    // Test hook (IT_FX_TEST=burn|knock): every 4 s, hit the picture nearest a point ahead of the camera
    // so the effects can be checked in screenshots. Bypasses chance, not the impact settings.
    void testHit(float dt, std::vector<fx::Hit>& hits) {
        static const char* mode = std::getenv("IT_FX_TEST");
        if (!mode) return;
        testTimer_ += dt;
        if (testTimer_ < 4.0f) return;
        testTimer_ = 0.0f;
        const glm::vec3 at = ctx_.cam.pos + glm::vec3(0.0f, 0.0f, -140.0f);
        fx::Hit h;
        h.cause = std::string(mode) == "burn" ? fx::Emitter::Lightning : fx::Emitter::Blaster;
        h.dir = {0, 0, -1};
        float best = 1e30f;
        for (int i = 0; i < static_cast<int>(fxTargets_.size()); ++i) {
            const float d = glm::length(fxTargets_[i].center - at);
            if (d < best) {
                best = d;
                h.target = i;
                h.targetId = fxTargets_[i].id;
                h.pos = fxTargets_[i].center;
            }
        }
        if (h.target < 0) {  // tunnel: a point on the wall
            const fx::Bounds b = fxBounds();
            h.pos = glm::vec3(b.center + glm::vec2(0.0f, b.radius), at.z);
        }
        const bool burn = h.cause == fx::Emitter::Lightning;
        if (fxHit(h, burn)) {
            ++fx::impactCount();
            std::printf("[fx] test %s\n", burn ? "burn" : "knock");
            if (burn) ctx_.lights.effects().fireBurst(h.pos, 8.0f, 40);
        }
        (void)hits;
    }
    float testTimer_ = 0.0f;

    // A projectile hit a picture and the rate limiter allows an effect: knock it out of the scene
    // (burn = false) or set it on fire in place (burn = true). Returns false if nothing was hit.
    virtual bool fxHit(const fx::Hit& h, bool burn) { return false; }
    // Flames on a burning picture (call each update while it burns).
    void burnFlames(const glm::vec3& center, float radius, float dt) {
        const int n = static_cast<int>(35.0f * dt + frand());
        if (n > 0) ctx_.lights.effects().fireBurst(center, radius, n);
    }
    static constexpr float kBurnSeconds = 2.2f;
    std::vector<fx::Target> fxTargets_;
    ModeContext& ctx_;
};

}  // namespace it
