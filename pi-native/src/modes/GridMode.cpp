#include "modes/GridMode.h"

#include <algorithm>
#include <cstdio>

#include "modes/MovingLights.h"

namespace it {

namespace {
constexpr int kLayers = 5;
}

size_t GridMode::texturesNeeded() const {
    const auto& m = ctx_.cfg.cur();
    return static_cast<size_t>(m.gridCols * m.gridRows * 2);
}

glm::vec2 GridMode::targetPosition(int c, int r) const {
    const float size = static_cast<float>(ctx_.cfg.cur().imageSize);
    const float offX = (ctx_.cfg.cur().gridCols * size) / 2 - size / 2;
    const float offY = (ctx_.cfg.cur().gridRows * size) / 2 - size / 2;
    return {c * size - offX, r * size - offY};
}

void GridMode::enter() {
    layers_.assign(kLayers, Layer{});
    tasks_.clear();
    ctx_.cam.rot = glm::quat(1, 0, 0, 0);
    targetC_ = s().gridCols / 2;
    targetR_ = s().gridRows / 2;
    target_ = targetPosition(targetC_, targetR_);
    ctx_.cam.pos = glm::vec3(target_, 0.0f);
    const float spacing = static_cast<float>(s().gridSpacing);
    for (int i = 0; i < kLayers; ++i) {
        layers_[i].z = i * -spacing - 400.0f;
        createTasks(i);
    }
}

void GridMode::exit() {
    debris_.clear();
    layers_.clear();
    tasks_.clear();
}

void GridMode::createTasks(int layer) {
    for (int r = 0; r < s().gridRows; ++r)
        for (int c = 0; c < s().gridCols; ++c) tasks_.push_back({layer, targetPosition(c, r)});
}

void GridMode::pickNextTarget() {
    const int cols = s().gridCols, rows = s().gridRows, margin = s().gridEdgeBuffer;
    const int maxDevC = std::max(1, static_cast<int>(std::lround(cols * s().pathRandomness)));
    const int maxDevR = std::max(1, static_cast<int>(std::lround(rows * s().pathRandomness)));
    int c = targetC_ + static_cast<int>(frand() * (maxDevC * 2 + 1)) - maxDevC;
    int r = targetR_ + static_cast<int>(frand() * (maxDevR * 2 + 1)) - maxDevR;
    c = cols > margin * 2 ? std::clamp(c, margin, cols - 1 - margin) : std::clamp(c, 0, cols - 1);
    r = rows > margin * 2 ? std::clamp(r, margin, rows - 1 - margin) : std::clamp(r, 0, rows - 1);
    targetC_ = c;
    targetR_ = r;
    target_ = targetPosition(c, r);
}

void GridMode::recycle(int layer) {
    float minZ = 0.0f;
    for (const auto& l : layers_) minZ = std::min(minZ, l.z);
    layers_[layer].z = minZ - static_cast<float>(s().gridSpacing);
    layers_[layer].tiles.clear();
    tasks_.erase(std::remove_if(tasks_.begin(), tasks_.end(), [layer](const Task& t) { return t.layer == layer; }),
                 tasks_.end());
    createTasks(layer);
    pickNextTarget();
}

void GridMode::processSpawns() {
    if (tasks_.empty()) return;
    std::sort(tasks_.begin(), tasks_.end(),
              [this](const Task& a, const Task& b) { return layers_[a.layer].z < layers_[b.layer].z; });
    const float size = static_cast<float>(s().imageSize);
    while (!tasks_.empty()) {
        TexRef tex = ctx_.textures.take();
        if (!tex) break;
        const Task t = tasks_.back();
        tasks_.pop_back();
        float w = size, h = size;
        const float ratio = tex->ratio();
        if (ratio > 1.0f) h = w / ratio;
        else w = h * ratio;
        layers_[t.layer].tiles.push_back({std::move(tex), t.xy, {w, h}});
    }
}

void GridMode::update(float dt, float time) {
    time_ = time;
    processSpawns();
    const float speed = static_cast<float>(s().cameraSpeed);
    const float move = speed * dt * 100.0f;
    auto& cam = ctx_.cam;
    const glm::vec2 look = target_ + ctx_.mouse * 50.0f;
    const float vx = (look.x - cam.pos.x) * (speed * 0.5f);
    cam.pos.x += vx * dt;
    cam.pos.y += (look.y - cam.pos.y) * dt * (speed * 0.5f);
    // Smooth banking roll into lateral camera turns when gridWave is enabled.
    const float wantRoll = ctx_.cfg.globals.pi.gridWave ? std::clamp(-vx * 0.0022f, -0.14f, 0.14f) : 0.0f;
    roll_ += (wantRoll - roll_) * std::min(1.0f, dt * 4.0f);
    cam.rot = quatXYZ(0.0f, 0.0f, roll_);
    for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
        layers_[i].z += move;
        auto& tiles = layers_[i].tiles;
        for (size_t k = 0; k < tiles.size();) {
            Tile& t = tiles[k];
            if (t.burn >= 0.0f) {
                t.burn += dt / kBurnSeconds;
                burnFlames(glm::vec3(t.xy, layers_[i].z), std::min(t.size.x, t.size.y) * 0.35f, dt);
                if (t.burn >= 1.0f) {  // burnt away: a fresh image takes the slot
                    tasks_.push_back({i, t.xy});
                    tiles[k] = std::move(tiles.back());
                    tiles.pop_back();
                    continue;
                }
            }
            ++k;
        }
        if (layers_[i].z > 150.0f) recycle(i);
    }
    debris_.update(dt);
    updateLights(dt, static_cast<float>(s().cameraSpeed) * 100.0f);
}

// Lights fly through a box around the camera's current position (index.html used the tunnel radius
// around the origin, so they stayed behind while the camera wandered across the grid).
fx::Bounds GridMode::fxBounds() const {
    const auto& m = ctx_.cfg.cur();
    const float size = static_cast<float>(m.imageSize);
    fx::Bounds b;
    b.box = true;
    b.center = glm::vec2(ctx_.cam.pos);
    b.half = {std::min(m.gridCols * size * 0.5f, size * 6.0f), std::min(m.gridRows * size * 0.5f, size * 6.0f)};
    b.radius = std::min(b.half.x, b.half.y);
    return b;
}

void GridMode::collectFxTargets(std::vector<fx::Target>& out) const {
    out.clear();
    for (size_t li = 0; li < layers_.size(); ++li) {
        const auto& l = layers_[li];
        for (size_t ti = 0; ti < l.tiles.size(); ++ti) {
            const auto& t = l.tiles[ti];
            if (t.burn >= 0.0f) continue;
            out.push_back({glm::vec3(t.xy, l.z), {0, 0, 1}, {1, 0, 0}, {0, 1, 0}, t.size.x * 0.5f, t.size.y * 0.5f,
                           static_cast<uint32_t>(li << 16 | ti)});
        }
    }
}

bool GridMode::fxHit(const fx::Hit& h, bool burn) {
    if (h.target < 0) return false;
    const size_t li = h.targetId >> 16, ti = h.targetId & 0xffff;
    if (li >= layers_.size() || ti >= layers_[li].tiles.size()) return false;
    Layer& layer = layers_[li];
    Tile& t = layer.tiles[ti];
    if (t.burn >= 0.0f) return false;
    if (burn) {
        t.burn = 0.0f;
        return true;
    }
    fx::Debris d;
    d.mesh = &ctx_.gfx.quad;
    d.pos = glm::vec3(t.xy, layer.z);
    d.scale = glm::vec3(t.size, 1.0f);
    d.tex = t.tex;
    debris_.launch(std::move(d), glm::vec3(0.0f, 0.0f, static_cast<float>(s().cameraSpeed) * 100.0f), h.dir);
    tasks_.push_back({static_cast<int>(li), t.xy});
    layer.tiles[ti] = std::move(layer.tiles.back());
    layer.tiles.pop_back();
    return true;
}

std::string GridMode::status() const {
    size_t tiles = 0;
    for (const auto& l : layers_) tiles += l.tiles.size();
    char buf[160];
    std::snprintf(buf, sizeof(buf), "grid tiles %zu  pending %zu  camera %.0f, %.0f -> target %.0f, %.0f", tiles,
                  tasks_.size(), ctx_.cam.pos.x, ctx_.cam.pos.y, target_.x, target_.y);
    return std::string(buf) + "  lights " + ctx_.lights.pathSummary();
}

void GridMode::render() {
    const glm::mat4 view = ctx_.cam.view();
    const float opacity = static_cast<float>(ctx_.cfg.opacity);
    const bool wave = ctx_.cfg.globals.pi.gridWave;
    ctx_.gfx.tunnelBend = glm::vec2(0.0f);
    // Frustum-ish cull: skip tiles far outside the view cone (cheap, saves draw calls at 12x12).
    const float tanHalf = std::tan(glm::radians(ctx_.cam.fovDeg * 0.5f));
    batch_.clear();
    for (const auto& l : layers_) {
        const float depth = ctx_.cam.pos.z - l.z;
        if (depth <= 0.0f) continue;
        const float halfH = depth * tanHalf + s().imageSize;
        const float halfW = halfH * ctx_.cam.aspect + s().imageSize;
        for (const auto& t : l.tiles) {
            if (std::abs(t.xy.x - ctx_.cam.pos.x) > halfW || std::abs(t.xy.y - ctx_.cam.pos.y) > halfH) continue;
            const float zOff = wave ? std::sin(t.xy.x * 0.014f + time_ * 1.1f) *
                                          std::cos(t.xy.y * 0.014f + time_ * 0.85f) * 18.0f
                                    : 0.0f;
            glm::mat4 m = glm::translate(glm::mat4(1.0f), {t.xy, l.z + zOff});
            m = glm::scale(m, glm::vec3(t.size, 1.0f));
            batch_.add(&ctx_.gfx.quad, m, glm::mat3(1.0f), t.tex.get(), view, opacity, t.burn);
        }
    }
    debris_.addTo(batch_, view, opacity);
    batch_.draw(ctx_);
    ctx_.lights.draw(ctx_);
}

}  // namespace it
