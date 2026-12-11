#pragma once
// Flight paths for the moving lights. Pure CPU code (unit-tested without GL).

#include <vector>

#include "fx/FxTypes.h"
#include "fx/LightActor.h"

namespace it::fx {

struct PathParams {
    float baseSpeed = 15.0f;  // classic travel speed toward the camera (index.html: lightSpeed * 15)
    float chaos = 0.5f;       // 0..1, scales how often a non-classic path is chosen
    bool enabled = true;      // false: every light uses the classic path
};

// Picks a path for a (re)spawning light.
Path choosePath(const PathParams& p);

// (Re)spawns light `i` of `all` with path `path`. `initial`: scene start (lights spread over the whole
// depth instead of entering at the far end).
void spawnLight(std::vector<LightActor>& all, int i, Path path, const Scene& sc, const PathParams& p, bool initial);

// Advances light `i`; returns false when it has left the scene and should respawn.
bool stepLight(std::vector<LightActor>& all, int i, float dt, const Scene& sc, const PathParams& p);

}  // namespace it::fx
