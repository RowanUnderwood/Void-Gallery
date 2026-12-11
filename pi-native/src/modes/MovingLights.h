#pragma once
// The moving lights of floating / tunnel / grid mode (createMovingLight() in index.html), extended by
// the Light FX system: varied flight paths, models, particle emitters. With FX off every light is the
// classic drifting orb.

#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "fx/FxTypes.h"
#include "fx/LightActor.h"
#include "render/MathUtil.h"

namespace it {

struct Renderer;
struct ModeSettings;
struct FxSettings;

class MovingLights {
public:
    using Light = fx::LightActor;

    // Sets the light count; the lights themselves spawn on the next update(), once the mode has
    // set up its scene (the spawn volume depends on it).
    void setup(const ModeSettings& s);
    void clear() {
        lights_.clear();
        pending_ = 0;
    }
    void update(float dt, const ModeSettings& s, const FxSettings& fx, const fx::Scene& scene);
    void drawOrbs(Renderer& gfx, const Camera& cam, float fogDensity) const;

    // Indices of up to `maxN` lights nearest to `p` (within range); returns the count.
    int nearest(const glm::vec3& p, int maxN, int* out) const;

    const std::vector<Light>& lights() const { return lights_; }
    static constexpr float kRange = 600.0f;  // PointLight distance in index.html

    // Count of lights per path (status line).
    std::string pathSummary() const;

private:
    void spawn(int i, const ModeSettings& s, const FxSettings& fx, const fx::Scene& scene, bool initial);

    std::vector<Light> lights_;
    int pending_ = 0;  // lights still to spawn (setup() before the scene exists)
    bool randomColor_ = false;
};

}  // namespace it
