#pragma once
// Shared types for the Light FX system (floating / tunnel / grid; never maze).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

namespace it::fx {

// The volume a mode's lights fly through. Lights spawn far away (zSpawn) and travel toward the camera
// (+Z) until they pass zExit. Cross-section: a circle (floating / tunnel) or a rectangle (grid).
struct Bounds {
    glm::vec2 center{0.0f};
    float radius = 85.0f;        // circle radius, or half-extent fallback
    bool box = false;
    glm::vec2 half{85.0f};       // box half-extents
    bool wallIsPictures = false; // tunnel: the cylinder wall is made of pictures (bounce / hit target)
    float zSpawn = -1000.0f;
    float zExit = 100.0f;

    // Signed distance outside the cross-section (negative = inside).
    float outside(const glm::vec2& p) const {
        if (!box) return glm::length(p - center) - radius;
        const glm::vec2 d = glm::abs(p - center) - half;
        return std::max(d.x, d.y);
    }
    glm::vec2 randomPoint(float frac, float u, float v, float w) const;  // u,v,w in [0,1)
};

// A picture a light can bounce off or a projectile can hit (an oriented rectangle).
struct Target {
    glm::vec3 center;
    glm::vec3 normal;
    glm::vec3 axisU;   // unit vectors in the picture plane
    glm::vec3 axisV;
    float halfU;
    float halfV;
    uint32_t id;       // mode-specific handle passed back in Mode::onFxHit
};

struct Scene {
    Bounds bounds;
    const std::vector<Target>* targets = nullptr;
    glm::vec3 camPos{0.0f};
};

// Ray / segment against a target rectangle (double-sided). Returns the hit fraction in [0,1] or -1.
inline float segmentHit(const Target& t, const glm::vec3& a, const glm::vec3& b) {
    const glm::vec3 d = b - a;
    const float denom = glm::dot(d, t.normal);
    if (std::abs(denom) < 1e-6f) return -1.0f;
    const float s = glm::dot(t.center - a, t.normal) / denom;
    if (s < 0.0f || s > 1.0f) return -1.0f;
    const glm::vec3 p = a + d * s - t.center;
    if (std::abs(glm::dot(p, t.axisU)) > t.halfU || std::abs(glm::dot(p, t.axisV)) > t.halfV) return -1.0f;
    return s;
}

}  // namespace it::fx
