#pragma once
// Shadow maps for Light FX spotlights: one layer of a depth-texture array per shadowed spot (the same
// scheme as the maze spotlights).

#include <functional>

#include <glm/glm.hpp>

#include "render/GlApi.h"

namespace it::fx {

class SpotShadows {
public:
    ~SpotShadows();
    void ensure(int size, int layers);
    // Renders layer `layer` from a spot at `pos` looking along `dir` (cone half-angle `angle`).
    // `drawCasters(viewProj)` draws the occluders with the bound depth program. Restores the previous
    // framebuffer and viewport. Returns the world -> [0,1]^3 shadow-map matrix.
    glm::mat4 render(int layer, const glm::vec3& pos, const glm::vec3& dir, float angle, float range,
                     const std::function<void(const glm::mat4&)>& drawCasters);
    GLuint texture() const { return tex_; }
    void release();

private:
    GLuint fbo_ = 0, tex_ = 0;
    int size_ = 0, layers_ = 0;
};

}  // namespace it::fx
