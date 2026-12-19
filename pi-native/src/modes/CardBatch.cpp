#include "modes/CardBatch.h"

#include <algorithm>
#include <cmath>

#include "modes/Mode.h"
#include "modes/MovingLights.h"

namespace it {

namespace {
// Conservative sphere-vs-clip frustum test for shadow casters and cards.
bool inFrustum(const glm::mat4& vp, const glm::vec3& center, float radius) {
    const glm::vec4 c = vp * glm::vec4(center, 1.0f);
    const float w = c.w + radius * 1.6f;
    return c.z >= -w && c.z <= w && std::abs(c.x) <= w && std::abs(c.y) <= w;
}
}  // namespace

void CardBatch::add(const gl::Mesh* mesh, const glm::mat4& model, const glm::mat3& uvXform, const GpuTexture* tex,
                    const glm::mat4& view, float opacity, float burn, GLuint texOverride) {
    const float depth = -(view * model[3]).z;
    if (depth < -100.0f) return;  // well behind the camera
    const GLuint id = texOverride ? texOverride : tex->id;
    Item it{mesh, model, uvXform, tex, id, depth, burn};
    if (tex->hasAlpha || opacity < 0.999f || burn >= 0.0f) blended_.push_back(it);
    else opaque_.push_back(it);
}

void CardBatch::draw(ModeContext& ctx) {
    const ModeSettings& s = ctx.cfg.cur();
    const auto& pi = ctx.cfg.globals.pi;
    const float audioGain = 1.0f + ctx.audioEnergy * static_cast<float>(pi.audioSensitivity) * 0.8f;

    // Light FX spotlights: shadow maps first (with frustum culling per spot), then cardFx shader.
    const bool spots = ctx.lights.hasSpots();
    const glm::vec2 bend = ctx.gfx.tunnelBend;
    const bool hasBend = std::abs(bend.x) + std::abs(bend.y) > 1e-6f;
    if (spots) {
        const float casterR = static_cast<float>(s.imageSize) * 1.15f;
        ctx.lights.prepareShadows(ctx, [&](const glm::mat4& vp) {
            auto& d = ctx.gfx.depth;
            for (const auto* list : {&opaque_, &blended_})
                for (const auto& it : *list) {
                    glm::vec3 c = glm::vec3(it.model[3]);
                    glm::vec3 off(0.0f);
                    if (hasBend) {
                        const float dz = std::max(0.0f, -c.z);
                        const float f = dz * dz * 0.00018f;
                        off = {bend.x * f, bend.y * f, 0.0f};
                        c += off;
                    }
                    if (!inFrustum(vp, c, casterR)) continue;
                    d.set("uMVP", hasBend ? vp * glm::translate(glm::mat4(1.0f), off) * it.model : vp * it.model);
                    it.mesh->draw();
                    ++ctx.gfx.drawCalls;
                }
        });
    }
    ctx.lights.uploadUbo(static_cast<float>(s.lightIntensity) * audioGain, ctx.frameIndex,
                         caps::kDesktop ? 0 : std::min(ctx.maxLightsPerDraw, caps::kMaxLightsPerDraw), bend);

    auto& sh = spots ? ctx.gfx.cardFx : ctx.gfx.card;
    const float opacity = static_cast<float>(ctx.cfg.opacity);
    const float fog = static_cast<float>(s.fogDensity);
    const glm::vec3 ambBase(static_cast<float>(s.ambientIntensity));
    const glm::vec3 ambient = pi.adaptivePalette
                                  ? glm::mix(ambBase, ambBase * (ctx.accentColor * 1.4f + 0.35f),
                                             static_cast<float>(pi.adaptiveStrength))
                                  : ambBase;

    sh.use();
    sh.set("uView", ctx.cam.view());
    sh.set("uProj", ctx.cam.proj());
    sh.set("uAmbient", ambient);
    sh.set("uFogColor", ctx.gfx.fogColor);
    sh.set("uFogDensity", fog);
    sh.set("uOpacity", opacity);
    sh.set("uHdrOut", ctx.gfx.hdrOut ? 1 : 0);
    sh.set("uSoftShadows", pi.softShadows ? 1 : 0);
    sh.set("uBevel", pi.cardBevel ? 1 : 0);
    sh.set("uBend", ctx.gfx.tunnelBend);
    if (spots) {
        sh.setArray("uShadowMats", ctx.lights.shadowMats(), 4);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D_ARRAY, ctx.lights.shadowCount() > 0 ? ctx.lights.shadowTexture() : ctx.gfx.dummyShadow);
    }
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_CULL_FACE);  // cards are double-sided

    // Desktop and Pi both read directly from LightBlock UBO (zero per-card light uniform uploads!).
    float curBurn = -1.0f;
    sh.set("uBurn", curBurn);

    // Track front-most visible card for Now Playing HUD and accumulate visible accent colours.
    float bestFrontDepth = 1e30f;
    const GpuTexture* frontTex = nullptr;
    const glm::mat4 camVp = ctx.cam.proj() * ctx.cam.view();
    const float cullR = static_cast<float>(s.imageSize) * (ctx.gfx.tunnelBend != glm::vec2(0.0f) ? 3.5f : 1.4f);

    auto drawItem = [&](const Item& it) {
        if (it.depth > 20.0f && !inFrustum(camVp, glm::vec3(it.model[3]), cullR)) return;
        if (it.depth > 15.0f && it.depth < bestFrontDepth) {
            bestFrontDepth = it.depth;
            frontTex = it.tex;
        }
        if (it.depth > 0.0f && it.depth < 700.0f) {
            ctx.sampleAccentSum += it.tex->avgColor;
            ++ctx.sampleAccentCount;
        }
        if (it.burn != curBurn) {
            curBurn = it.burn;
            sh.set("uBurn", curBurn);
        }
        sh.set("uModel", it.model);
        sh.set("uUvXform", it.uv);
        glBindTexture(GL_TEXTURE_2D, it.texId);
        it.mesh->draw();
        ++ctx.gfx.drawCalls;
    };

    std::sort(opaque_.begin(), opaque_.end(), [](const Item& a, const Item& b) { return a.depth < b.depth; });
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    sh.set("uAlphaCut", 0.0f);
    for (const auto& it : opaque_) drawItem(it);

    if (!blended_.empty()) {
        std::sort(blended_.begin(), blended_.end(), [](const Item& a, const Item& b) { return a.depth > b.depth; });
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        sh.set("uAlphaCut", 0.004f);
        for (const auto& it : blended_) drawItem(it);
        glDisable(GL_BLEND);
        // Stamp opaque cores of alpha-cutout / burning cards into the depth buffer so foreground
        // dust, sparks, and volumetric cones behind them are cleanly occluded.
        if (opacity >= 0.95f) {
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glDepthMask(GL_TRUE);
            sh.set("uAlphaCut", 0.65f);
            for (const auto& it : blended_) drawItem(it);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        }
        glDepthMask(GL_TRUE);
    }

    if (frontTex) {
        ctx.frontKey = frontTex->key;
        ctx.frontLabel = frontTex->label.empty() ? frontTex->key : frontTex->label;
    }
}

}  // namespace it
