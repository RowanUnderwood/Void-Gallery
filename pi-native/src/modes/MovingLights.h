#pragma once
// The moving lights of floating / tunnel / grid mode (createMovingLight() in index.html), extended by
// the Light FX system: varied flight paths, models, particle emitters. With FX off every light is the
// classic drifting orb.

#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "fx/Effects.h"
#include "fx/FxTypes.h"
#include "fx/LightActor.h"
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
        pending_ = 0;
    }
    void update(float dt, const ModeSettings& s, const FxSettings& fx, const fx::Scene& scene);
    // Draws the orbs and light models.
    void draw(ModeContext& ctx) const;

    // What lights the scene: every moving light, then the active flashes. `color` is linear and
    // excludes the mode's light intensity.
    struct ShadeLight {
        glm::vec3 pos;
        glm::vec3 color;
        float priority;  // flashes win the nearest-N selection over steady lights at the same distance
    };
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
    fx::Effects effects_;
    mutable std::vector<gl::Mesh> meshes_;  // model meshes, uploaded on first draw
    int pending_ = 0;
    float impactTokens_ = 0.0f;  // lights still to spawn (setup() before the scene exists)
    bool randomColor_ = false;
};

}  // namespace it
