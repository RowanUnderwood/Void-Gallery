#pragma once
// The moving lights of floating / tunnel / grid mode (createMovingLight() in index.html), extended by
// the Light FX system: varied flight paths, models, particle emitters. With FX off every light is the
// classic drifting orb.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "fx/Effects.h"
#include "fx/FxTypes.h"
#include "fx/LightActor.h"
#include "fx/SpotShadows.h"
#include "render/Gl.h"
#include "render/MathUtil.h"

namespace it {

struct Renderer;
struct ModeSettings;
struct FxSettings;
struct ModeContext;

class MovingLights {
public:
    using Light = fx::LightActor;

    // Sets the light count; the lights themselves spawn on the next update(), once the mode has
    // set up its scene (the spawn volume depends on it).
    void setup(const ModeSettings& s);
    void clear() {
        lights_.clear();
        shade_.clear();
        effects_.clear();
        dust_.clear();
        pending_ = 0;
    }
    void update(float dt, const ModeSettings& s, const FxSettings& fx, const fx::Scene& scene,
                const glm::vec3& accentLinear = glm::vec3(0.6f, 0.7f, 0.9f), bool dustMotes = false,
                float audioBeat = 0.0f, float forwardSpeed = 0.0f);
    // Uploads active lights (with intensity) into the shared LightBlock UBO once per frame.
    void uploadUbo(float intensity, uint64_t frameIndex, int maxEval = 0,
                   const glm::vec2& bend = glm::vec2(0.0f)) const;
    // Draws the orbs, light models, volumetric cones, and particles.
    void draw(ModeContext& ctx) const;

    // What lights the scene: every moving light, then the active flashes. `color` is linear and
    // excludes the mode's light intensity.
    struct ShadeLight {
        glm::vec3 pos;
        glm::vec3 color;
        float priority;  // flashes win the nearest-N selection over steady lights at the same distance
        glm::vec3 dir{0, 0, 1};  // spotlights only
        float cosOuter = -2.0f;  // < -1.5: point light
        float cosPen = -2.0f;
        float angle = 0.0f;      // cone half-angle
        int shadow = -1;         // layer in shadowTexture()
    };
    static constexpr float kSpotRange = 900.0f;
    static constexpr float kSpotBoost = 16.0f;  // a cone concentrates the light (a beam should read on a wall)
    bool hasSpots() const { return hasSpots_; }
    // Renders the shadow maps of the shadowed spotlights (once per frame). `drawCasters(viewProj)` draws
    // the mode's pictures with the depth program bound; the light models are added here.
    void prepareShadows(ModeContext& ctx, const std::function<void(const glm::mat4&)>& drawCasters);
    const glm::mat4* shadowMats() const { return shadowMats_; }
    GLuint shadowTexture() const { return shadows_.texture(); }
    int shadowCount() const { return shadowCount_; }
    const std::vector<ShadeLight>& shade() const { return shade_; }
    // Indices into shade() of up to `maxN` lights nearest to `p` (within range); returns the count.
    int nearest(const glm::vec3& p, int maxN, int* out) const;

    const std::vector<Light>& lights() const { return lights_; }
    fx::Effects& effects() { return effects_; }

    // Picture hits are rate-limited (FxSettings::impactsPerMinute): a token refills over time.
    bool impactReady() const { return impactTokens_ >= 1.0f; }
    void consumeImpact() { impactTokens_ = 0.0f; }
    static constexpr float kRange = 600.0f;  // PointLight distance in index.html

    // Count of lights per path (status line).
    std::string pathSummary() const;

private:
    void spawn(int i, const ModeSettings& s, const FxSettings& fx, const fx::Scene& scene, bool initial);

    void pickModel(Light& l, const FxSettings& fx);
    void orient(Light& l, float dt, const fx::Scene& scene);

    std::vector<Light> lights_;
    std::vector<ShadeLight> shade_;
    bool hasSpots_ = false;
    fx::SpotShadows shadows_;
    glm::mat4 shadowMats_[4];
    int shadowCount_ = 0;
    uint64_t shadowFrame_ = UINT64_MAX;
    glm::mat4 modelMatrix(const Light& l) const;
    fx::Effects effects_;
    fx::ParticleSystem dust_;
    mutable std::vector<gl::Mesh> meshes_;  // model meshes, uploaded on first draw
    int pending_ = 0;
    float impactTokens_ = 0.0f;  // lights still to spawn (setup() before the scene exists)
    std::string colorMode_ = "white";
    glm::vec3 accentSrgb_{0.8f, 0.85f, 1.0f};
    float dustAcc_ = 0.0f;
    float beatCooldown_ = 0.0f;
    mutable gl::LightUbo ubo_;
    mutable uint64_t uboFrame_ = UINT64_MAX;
    mutable float uboIntensity_ = -1.0f;
};

}  // namespace it
