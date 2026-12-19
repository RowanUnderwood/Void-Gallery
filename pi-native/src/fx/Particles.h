#pragma once
// CPU-simulated particles drawn as instanced camera-facing billboards (two passes: alpha-blended
// smoke, then additive glow). Sprites are generated at startup, so there are no texture files.

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "render/GlApi.h"
#include "render/MathUtil.h"

namespace it {
namespace gl {
class Shader;
}
namespace fx {

enum class Sprite : uint8_t { Dot, Smoke, Star, Ring };
enum class Blend : uint8_t { Add, Alpha };

struct Particle {
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    float life = 1.0f;     // seconds left
    float maxLife = 1.0f;
    float size0 = 1.0f;    // world size at birth / death
    float size1 = 1.0f;
    glm::vec4 c0{1.0f};    // sRGB colour + alpha at birth / death
    glm::vec4 c1{1.0f, 1.0f, 1.0f, 0.0f};
    float drag = 0.0f;     // velocity damping per second
    float gravity = 0.0f;  // world units / s^2 along +Y (negative falls)
    float stretch = 0.0f;  // stretch along the screen-space velocity (sparks, tracers)
    float delay = 0.0f;    // seconds before it appears (lightning re-strikes)
    bool segment = false;  // a line from pos to pos + vel with a sharp core, width size (lightning); does not move
    Sprite sprite = Sprite::Dot;
    Blend blend = Blend::Add;
};

class ParticleSystem {
public:
    ~ParticleSystem();
    void setCapacity(int n);
    int capacity() const { return cap_; }
    int count() const { return static_cast<int>(ps_.size()); }
    bool full() const { return static_cast<int>(ps_.size()) >= cap_; }
    // Returns a particle to fill in, or nullptr when the budget is used up.
    Particle* spawn();
    // Drawn this frame only (projectile heads); cleared by update().
    void addTransient(const Particle& p);
    void update(float dt);
    void draw(gl::Shader& sh, const glm::mat4& view, const glm::mat4& proj, float fogDensity,
              const glm::vec3& fogColor = glm::vec3(0.0f), bool hdrOut = false);
    void clear() {
        ps_.clear();
        transient_.clear();
    }
    void release();

private:
    void ensureGl();
    std::vector<Particle> ps_;
    std::vector<Particle> transient_;
    std::vector<float> alpha_, add_;  // instance data, 16 floats each
    int cap_ = 0;
    GLuint vao_ = 0, quadVbo_ = 0, instVbo_ = 0, atlas_ = 0;
    size_t instBytes_ = 0;
};

}  // namespace fx
}  // namespace it
