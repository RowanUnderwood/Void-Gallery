#pragma once
// Particle emitters attached to the moving lights, the projectiles some of them fire (blasters,
// fireworks, lightning), and the short light flashes those make.

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "fx/FxTypes.h"
#include "fx/LightActor.h"
#include "fx/Particles.h"

namespace it {
struct FxSettings;
namespace fx {

enum class Emitter : uint8_t {
    None, Fire, Smoke, Sparks, Lightning, Blaster, Fireworks, Steam, Exhaust, Comet, Sparkles, Bubbles, Embers, Count
};
const char* emitterName(Emitter e);

// Picture hits that took effect (spin-outs + burns) since startup; for logs and the --shot test hook.
int& impactCount();

// A brief extra point light (muzzle flash, lightning strike, firework burst).
struct Flash {
    glm::vec3 pos;
    glm::vec3 linear;   // linear colour
    float power;        // relative to the mode's light intensity
    float life;
    float maxLife;
};

// A projectile reached a picture (or the tunnel wall).
struct Hit {
    glm::vec3 pos;
    glm::vec3 dir;       // travel direction
    int target = -1;     // index into Scene::targets, -1 = tunnel wall
    uint32_t targetId = 0;
    Emitter cause = Emitter::None;
};

class Effects {
public:
    // Picks an emitter for a (re)spawned light.
    void assign(LightActor& l, const FxSettings& fx) const;
    void update(float dt, std::vector<LightActor>& lights, const Scene& sc, const FxSettings& fx);
    void draw(gl::Shader& sh, const glm::mat4& view, const glm::mat4& proj, float fogDensity,
              const glm::vec3& fogColor = glm::vec3(0.0f), bool hdrOut = false,
              const glm::vec2& bend = glm::vec2(0.0f)) {
        particles_.draw(sh, view, proj, fogDensity, fogColor, hdrOut, bend, 0.0f);
    }
    void clear();

    const std::vector<Flash>& flashes() const { return flashes_; }
    // Hits since the last call (consumed by the impact system).
    std::vector<Hit> takeHits() {
        std::vector<Hit> h;
        h.swap(hits_);
        return h;
    }
    int particleCount() const { return particles_.count(); }
    int projectileCount() const { return static_cast<int>(shots_.size()); }
    ParticleSystem& particles() { return particles_; }

    // Bursts usable from outside (impacts).
    void burst(const glm::vec3& p, const glm::vec3& color, int n, float speed, float life);
    void fireBurst(const glm::vec3& p, float radius, int n);
    void addFlash(const glm::vec3& p, const glm::vec3& srgb, float power, float life);

private:
    struct Shot {
        glm::vec3 pos, vel;
        glm::vec3 color;  // sRGB
        float life;
        float fuse;       // fireworks: time to burst
        Emitter kind;
    };
    void emit(LightActor& l, float dt, const Scene& sc, const FxSettings& fx, std::vector<LightActor>& all, int self);
    void strike(const glm::vec3& from, const glm::vec3& color, const Scene& sc, std::vector<LightActor>& all, int self,
                const FxSettings& fx);
    void fireworkBurst(const glm::vec3& p, const FxSettings& fx);
    void stepShots(float dt, const Scene& sc, const FxSettings& fx);
    void bolt(const glm::vec3& a, const glm::vec3& b, const glm::vec3& color, int depth, float weight);
    std::vector<float> boltStrokes_;  // start delays of the current strike's return strokes

    ParticleSystem particles_;
    std::vector<Shot> shots_;
    std::vector<Flash> flashes_;
    std::vector<Hit> hits_;
};

}  // namespace fx
}  // namespace it
