#pragma once
// One moving light of floating / tunnel / grid mode: where it is, how it moves, and what it looks like.

#include <cstdint>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace it::fx {

enum class Path : uint8_t {
    Classic,    // straight toward the camera at the configured speed (index.html)
    Varied,     // straight, 0.3x .. 3x speed
    Angled,     // enters from the side / above at an odd angle
    Corkscrew,  // spirals around its travel axis
    Firefly,    // erratic wandering with pauses
    Dart,       // stop-and-go bursts
    Chase,      // follows another light (conga line)
    Orbit,      // circles a partner (binary star)
    Bounce,     // ricochets off pictures and the tunnel wall
    Swoop,      // dives past close to the camera
    Hover,      // comes close, hangs around, then leaves
    Count
};

const char* pathName(Path p);

struct LightActor {
    glm::vec3 pos{0.0f};
    glm::vec3 srgb{1.0f};    // orb colour
    glm::vec3 linear{1.0f};  // light colour (linear)
    float power = 1.0f;      // intensity multiplier (flashes, fade in/out)
    float age = 0.0f;        // seconds since (re)spawn

    // Motion
    Path path = Path::Classic;
    glm::vec3 vel{0.0f};     // world units / s (paths with momentum)
    glm::vec3 anchor{0.0f};  // spiral axis point / orbit centre / swoop or hover target
    float speedMul = 1.0f;
    float phase = 0.0f;
    float spin = 0.0f;       // angular speed (rad/s) for spirals and orbits
    float radius = 0.0f;     // spiral / orbit radius
    float timer = 0.0f;      // path-specific countdown
    int state = 0;           // path-specific phase
    int partner = -1;        // chase leader / orbit partner (index into the light list)
    uint32_t serial = 0;     // changes on every respawn (detects a partner that respawned)
    uint32_t partnerSerial = 0;

    // Look (filled in by later stages; orb when model < 0)
    int model = -1;
    glm::quat orient{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 angVel{0.0f};
    float scale = 1.0f;
    glm::vec3 heading{0.0f, 0.0f, 1.0f};  // smoothed direction of travel
    glm::vec3 prevPos{0.0f};
    float sweep = 0.0f;                   // spot models: beam sweep phase

    // Particle emitter (fx/Effects.cpp)
    int emitter = 0;          // fx::Emitter, 0 = none
    float emitAcc = 0.0f;     // fractional particles owed
    float emitTimer = 0.0f;   // countdown to the next burst / shot / strike
};

}  // namespace it::fx
