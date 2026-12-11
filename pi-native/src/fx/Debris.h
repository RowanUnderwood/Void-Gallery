#pragma once
// Pictures knocked out of the scene by a Light FX hit: they keep their texture and tumble away for a
// few seconds while the mode refills their slot with a fresh image.

#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "assets/TextureStreamer.h"
#include "modes/CardBatch.h"
#include "render/MathUtil.h"

namespace it::fx {

struct Debris {
    TexRef tex;
    const gl::Mesh* mesh = nullptr;
    glm::mat3 uv{1.0f};
    glm::vec3 pos{0.0f};     // world position of the pivot
    glm::vec3 pivot{0.0f};   // mesh-space point it spins around (tunnel tiles: the tile centre)
    glm::vec3 scale{1.0f};
    glm::quat orient{1, 0, 0, 0};
    glm::vec3 vel{0.0f};
    glm::vec3 angVel{0.0f};
    float life = 3.5f;
};

class DebrisField {
public:
    // `sceneVel`: how the picture was moving with the scene; `dir`: the hit direction.
    void launch(Debris d, const glm::vec3& sceneVel, const glm::vec3& dir) {
        const glm::vec3 r(frand() - 0.5f, frand() - 0.5f, frand() - 0.5f);
        d.vel = sceneVel + dir * (60.0f + 60.0f * frand()) + r * 40.0f;
        glm::vec3 axis = r + glm::vec3(1e-3f);
        d.angVel = glm::normalize(axis) * (5.0f + 6.0f * frand());
        items_.push_back(std::move(d));
    }
    void update(float dt) {
        for (size_t i = 0; i < items_.size();) {
            Debris& d = items_[i];
            d.life -= dt;
            if (d.life <= 0.0f) {
                items_[i] = std::move(items_.back());
                items_.pop_back();
                continue;
            }
            d.vel.y -= 25.0f * dt;  // a little gravity so it falls away
            d.pos += d.vel * dt;
            const float w = glm::length(d.angVel);
            if (w > 0.0f) d.orient = glm::normalize(glm::angleAxis(w * dt, d.angVel / w) * d.orient);
            ++i;
        }
    }
    void addTo(CardBatch& batch, const glm::mat4& view, float opacity) const {
        for (const auto& d : items_) {
            const glm::mat4 m = glm::translate(glm::mat4(1.0f), d.pos) * glm::mat4_cast(d.orient) *
                                glm::scale(glm::mat4(1.0f), d.scale) * glm::translate(glm::mat4(1.0f), -d.pivot);
            batch.add(d.mesh, m, d.uv, d.tex.get(), view, opacity);
        }
    }
    void clear() { items_.clear(); }
    size_t size() const { return items_.size(); }

private:
    std::vector<Debris> items_;
};

}  // namespace it::fx
