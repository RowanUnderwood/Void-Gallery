#include "fx/Particles.h"

#include <algorithm>
#include <cmath>

#include "render/Gl.h"

namespace it::fx {

namespace {
constexpr int kSprite = 64;     // atlas cell size
constexpr int kSprites = 4;     // Dot, Smoke, Star, Ring
constexpr int kFloats = 16;     // per instance: posSize, color, velStretch, extra

float hash(int x, int y) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>(h & 0xffff) / 65535.0f;
}
float valueNoise(float x, float y) {
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    const float fx = x - ix, fy = y - iy;
    const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const float a = hash(ix, iy), b = hash(ix + 1, iy), c = hash(ix, iy + 1), d = hash(ix + 1, iy + 1);
    return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
}

// White RGBA atlas, coverage in alpha.
std::vector<uint8_t> makeAtlas() {
    const int W = kSprite * kSprites, H = kSprite;
    std::vector<uint8_t> px(static_cast<size_t>(W) * H * 4, 255);
    for (int s = 0; s < kSprites; ++s)
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < kSprite; ++x) {
                const float u = (x + 0.5f) / kSprite * 2 - 1, v = (y + 0.5f) / kSprite * 2 - 1;
                const float r = std::sqrt(u * u + v * v);
                float a = 0.0f;
                switch (s) {
                case 0:  // soft dot
                    a = std::exp(-r * r * 6.0f);
                    break;
                case 1: {  // smoke puff
                    const float n = 0.55f * valueNoise(u * 3 + 7, v * 3 + 3) + 0.3f * valueNoise(u * 7, v * 7) +
                                    0.15f * valueNoise(u * 14 + 2, v * 14);
                    a = std::clamp((1.0f - r) * 1.6f, 0.0f, 1.0f) * (0.35f + 0.65f * n);
                    break;
                }
                case 2: {  // star / flare
                    const float core = std::exp(-r * r * 18.0f);
                    const float rays = std::exp(-std::abs(u) * 22.0f) * std::exp(-std::abs(v) * 2.5f) +
                                       std::exp(-std::abs(v) * 22.0f) * std::exp(-std::abs(u) * 2.5f);
                    a = std::min(1.0f, core + rays * 0.8f) * std::clamp(1.0f - r, 0.0f, 1.0f);
                    break;
                }
                case 3:  // ring (bubble)
                    a = std::exp(-std::pow((r - 0.75f) / 0.09f, 2.0f)) * 0.9f + std::exp(-r * r * 4.0f) * 0.08f;
                    if (r > 1.0f) a = 0.0f;
                    break;
                }
                px[(static_cast<size_t>(y) * W + s * kSprite + x) * 4 + 3] = static_cast<uint8_t>(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
    return px;
}
}  // namespace

ParticleSystem::~ParticleSystem() { release(); }

void ParticleSystem::release() {
    if (vao_) glDeleteVertexArrays(1, &vao_);
    if (quadVbo_) glDeleteBuffers(1, &quadVbo_);
    if (instVbo_) glDeleteBuffers(1, &instVbo_);
    if (atlas_) glDeleteTextures(1, &atlas_);
    vao_ = quadVbo_ = instVbo_ = atlas_ = 0;
    instBytes_ = 0;
}

void ParticleSystem::setCapacity(int n) {
    cap_ = std::max(0, n);
    if (static_cast<int>(ps_.size()) > cap_) ps_.resize(cap_);
    ps_.reserve(cap_);
}

Particle* ParticleSystem::spawn() {
    if (full()) return nullptr;
    ps_.emplace_back();
    return &ps_.back();
}

void ParticleSystem::addTransient(const Particle& p) { transient_.push_back(p); }

void ParticleSystem::update(float dt) {
    transient_.clear();
    for (size_t i = 0; i < ps_.size();) {
        Particle& p = ps_[i];
        if (p.delay > 0.0f) {
            p.delay -= dt;
            ++i;
            continue;
        }
        p.life -= dt;
        if (p.life <= 0.0f) {
            p = ps_.back();
            ps_.pop_back();
            continue;
        }
        if (p.segment) {
            ++i;
            continue;
        }
        p.vel.y += p.gravity * dt;
        if (p.drag > 0.0f) p.vel *= std::exp(-p.drag * dt);
        p.pos += p.vel * dt;
        ++i;
    }
}

void ParticleSystem::ensureGl() {
    if (vao_) return;
    const float quad[] = {-0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f};
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &quadVbo_);
    glGenBuffers(1, &instVbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindBuffer(GL_ARRAY_BUFFER, instVbo_);
    for (int a = 1; a <= 4; ++a) {
        glEnableVertexAttribArray(a);
        glVertexAttribDivisor(a, 1);
    }
    glBindVertexArray(0);

    const auto px = makeAtlas();
    glGenTextures(1, &atlas_);
    glBindTexture(GL_TEXTURE_2D, atlas_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSprite * kSprites, kSprite, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void ParticleSystem::draw(gl::Shader& sh, const glm::mat4& view, const glm::mat4& proj, float fogDensity,
                          const glm::vec3& fogColor, bool hdrOut, const glm::vec2& bend, float nearFade) {
    if (ps_.empty() && transient_.empty()) return;
    ensureGl();
    alpha_.clear();
    add_.clear();
    auto emit = [&](const Particle& p) {
        if (p.delay > 0.0f) return;
        const float t = p.maxLife > 0.0f ? std::clamp(1.0f - p.life / p.maxLife, 0.0f, 1.0f) : 0.0f;
        glm::vec4 c = glm::mix(p.c0, p.c1, t);
        if (p.fadeIn > 1e-4f && t < p.fadeIn) {
            const float f = t / p.fadeIn;
            c.a *= f * f * (3.0f - 2.0f * f);
        }
        if (c.a <= 0.003f) return;
        auto& out = p.blend == Blend::Alpha ? alpha_ : add_;
        const float size = (p.size0 + (p.size1 - p.size0) * t) * (p.segment ? 1.0f : 1.4f);  // tuned on screen
        const float boost = p.hdrBoost >= 0.0f ? p.hdrBoost : (p.segment ? 4.5f : 2.4f);
        const float v[kFloats] = {p.pos.x, p.pos.y, p.pos.z, size, c.r, c.g, c.b, c.a,
                                  p.vel.x, p.vel.y, p.vel.z, p.stretch, static_cast<float>(p.sprite),
                                  p.segment ? 1.0f : 0.0f, boost, 0};
        out.insert(out.end(), v, v + kFloats);
    };
    for (const auto& p : ps_) emit(p);
    for (const auto& p : transient_) emit(p);
    const size_t nAlpha = alpha_.size() / kFloats, nAdd = add_.size() / kFloats;
    if (nAlpha + nAdd == 0) return;

    // One buffer: alpha section first, then additive.
    const size_t bytes = (alpha_.size() + add_.size()) * sizeof(float);
    glBindBuffer(GL_ARRAY_BUFFER, instVbo_);
    if (bytes > instBytes_) {
        instBytes_ = std::max(bytes, instBytes_ * 2);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(instBytes_), nullptr, GL_STREAM_DRAW);
    } else {
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(instBytes_), nullptr, GL_STREAM_DRAW);  // orphan
    }
    if (!alpha_.empty()) glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(alpha_.size() * sizeof(float)), alpha_.data());
    if (!add_.empty())
        glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(alpha_.size() * sizeof(float)),
                        static_cast<GLsizeiptr>(add_.size() * sizeof(float)), add_.data());

    sh.use();
    sh.set("uView", view);
    sh.set("uProj", proj);
    sh.set("uFogDensity", fogDensity);
    sh.set("uFogColor", fogColor);
    sh.set("uHdrOut", hdrOut ? 1 : 0);
    sh.set("uBend", bend);
    sh.set("uNearFade", nearFade);
    sh.set("uSprites", static_cast<float>(kSprites));
    sh.set("uTex", 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, atlas_);
    glBindVertexArray(vao_);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    auto pass = [&](size_t firstInstance, size_t count) {
        const GLsizei stride = kFloats * sizeof(float);
        const size_t base = firstInstance * stride;
        for (int a = 0; a < 4; ++a)
            glVertexAttribPointer(1 + a, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(base + a * 4 * sizeof(float)));
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(count));
    };
    if (nAlpha) {
        sh.set("uAdditive", 0);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        pass(0, nAlpha);
    }
    if (nAdd) {
        sh.set("uAdditive", 1);
        glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
        pass(nAlpha, nAdd);
    }
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

}  // namespace it::fx
