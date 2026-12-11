#include "modes/MovingLights.h"

#include <algorithm>
#include <string>

#include "config/Config.h"
#include "fx/Paths.h"
#include "render/Renderer.h"

namespace it {

namespace {
constexpr float kFadeIn = 0.6f;  // seconds: lights that appear mid-scene fade in instead of popping

fx::PathParams pathParams(const ModeSettings& s, const FxSettings& fx) {
    fx::PathParams p;
    p.baseSpeed = static_cast<float>(s.lightSpeed) * 15.0f;  // index.html: lightSpeed * 1.5 * dt * 10
    p.chaos = static_cast<float>(fx.chaos);
    p.enabled = fx.enabled && fx.paths;
    return p;
}
}  // namespace

void MovingLights::setup(const ModeSettings& s) {
    lights_.clear();
    pending_ = std::clamp(s.lightCount, 0, caps::kMaxLightCount);
    randomColor_ = s.lightColorMode == "random";
}

void MovingLights::spawn(int i, const ModeSettings& s, const FxSettings& fx, const fx::Scene& scene, bool initial) {
    const fx::PathParams p = pathParams(s, fx);
    fx::spawnLight(lights_, i, fx::choosePath(p), scene, p, initial);
    Light& l = lights_[i];
    l.srgb = randomColor_ ? hslToRgb(frand(), 1.0f, 0.5f) : glm::vec3(1.0f);
    l.linear = srgbToLinear(l.srgb);
    // Initial lights are already in place; classic lights enter at the far end, deep in the fog.
    if (initial || l.path == fx::Path::Classic || l.path == fx::Path::Varied) l.age = kFadeIn;
}

void MovingLights::update(float dt, const ModeSettings& s, const FxSettings& fx, const fx::Scene& scene) {
    if (pending_ > 0) {
        lights_.assign(pending_, Light{});
        for (int i = 0; i < pending_; ++i) spawn(i, s, fx, scene, true);
        pending_ = 0;
    }
    const fx::PathParams p = pathParams(s, fx);
    for (int i = 0; i < static_cast<int>(lights_.size()); ++i) {
        if (!fx::stepLight(lights_, i, dt, scene, p)) spawn(i, s, fx, scene, false);
        Light& l = lights_[i];
        l.power = std::min(1.0f, l.age / kFadeIn);
    }
}

void MovingLights::drawOrbs(Renderer& gfx, const Camera& cam, float fogDensity) const {
    for (const auto& l : lights_) {
        if (l.power <= 0.01f) continue;
        glm::mat4 m = glm::translate(glm::mat4(1.0f), l.pos);
        if (l.power < 1.0f) m = glm::scale(m, glm::vec3(l.power));
        gfx.drawUnlit(gfx.sphere, m, cam, glm::vec4(l.srgb, 1.0f), fogDensity);
    }
}

int MovingLights::nearest(const glm::vec3& p, int maxN, int* out) const {
    struct Cand { float d2; int i; };
    Cand c[caps::kMaxLightCount];
    int n = 0;
    for (int i = 0; i < static_cast<int>(lights_.size()) && n < caps::kMaxLightCount; ++i) {
        if (lights_[i].power <= 0.0f) continue;
        const glm::vec3 d = lights_[i].pos - p;
        const float d2 = glm::dot(d, d);
        if (d2 < kRange * kRange) c[n++] = {d2, i};
    }
    const int k = std::min(n, maxN);
    std::partial_sort(c, c + k, c + n, [](const Cand& a, const Cand& b) { return a.d2 < b.d2; });
    for (int i = 0; i < k; ++i) out[i] = c[i].i;
    return k;
}

std::string MovingLights::pathSummary() const {
    int counts[static_cast<int>(fx::Path::Count)] = {};
    for (const auto& l : lights_) ++counts[static_cast<int>(l.path)];
    std::string out;
    for (int i = 0; i < static_cast<int>(fx::Path::Count); ++i) {
        if (!counts[i]) continue;
        if (!out.empty()) out += ' ';
        out += fx::pathName(static_cast<fx::Path>(i));
        out += ':';
        out += std::to_string(counts[i]);
    }
    return out;
}

}  // namespace it
