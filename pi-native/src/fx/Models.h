#pragma once
// Light models: small stylised low-poly objects built in code (no asset files, so the screensaver
// stays a single file and there are no licences to track). Each model carries its light at `anchor`.
// Vertex attribute 3 (the tangent slot) holds the colour (rgb, sRGB) and the glow amount (a); glowing
// parts with a white colour take the light's colour.

#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "render/Primitives.h"

namespace it::fx {

enum class Facing : unsigned char {
    Spin,      // upright, turning slowly around its own vertical axis
    Velocity,  // nose (+Y) points along the direction of travel (rockets, ships)
    Tumble,    // rolls about a random axis
    Sweep,     // spot models: faces forward-ish and sweeps its beam around
};

enum class Socket : unsigned char { None, Flame, Exhaust, Barrel, Spout, Top };

struct ModelDef {
    std::string name;
    prim::Geometry geo;
    glm::vec3 anchor{0.0f};      // light position (model space)
    glm::vec3 lightColor{1.0f};  // sRGB; jittered a little per spawn
    float size = 8.0f;           // world units for the model's unit size
    Facing facing = Facing::Spin;
    bool spot = false;           // casts a cone along spotDir instead of a point light
    glm::vec3 spotDir{0, 0, 1};  // model space
    float spotAngle = 0.4f;      // cone half-angle (radians)
    Socket socket = Socket::None;
    glm::vec3 socketPos{0.0f};   // model space (particles)
    glm::vec3 socketDir{0, 1, 0};
};

// All models, built once (CPU only; meshes are uploaded by the caller).
const std::vector<ModelDef>& modelLibrary();
int modelIndex(const std::string& name);  // -1 if unknown

}  // namespace it::fx
