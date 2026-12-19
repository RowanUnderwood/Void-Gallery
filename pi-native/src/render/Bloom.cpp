#include "render/Bloom.h"

#include <algorithm>

#include "config/Config.h"
#include "render/Renderer.h"
#include "render/ShaderSources.h"

namespace it {

Bloom::~Bloom() { release(); }

bool Bloom::init() {
    bool ok = down_.build("bloomDown", shaders::kFullscreenVS, shaders::kBloomDownFS);
    ok &= up_.build("bloomUp", shaders::kFullscreenVS, shaders::kBloomUpFS);
    if (!ok) return false;
    down_.use();
    down_.set("uSrc", 0);
    up_.use();
    up_.set("uSrc", 0);
    return true;
}

void Bloom::make(Level& t, int w, int h, GLenum fmt) {
    t.w = w;
    t.h = h;
    glGenTextures(1, &t.tex);
    glBindTexture(GL_TEXTURE_2D, t.tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, fmt, w, h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
}

void Bloom::destroy(Level& t) {
    if (t.fbo) glDeleteFramebuffers(1, &t.fbo);
    if (t.tex) glDeleteTextures(1, &t.tex);
    t = Level{};
}

void Bloom::release() {
    for (auto& l : levels_) destroy(l);
    destroy(sdrCopy_);
    srcW_ = srcH_ = 0;
}

void Bloom::ensure(int w, int h, bool hdr) {
    if (w == srcW_ && h == srcH_ && hdr == hdr_ && levels_[0].fbo) return;
    release();
    srcW_ = w;
    srcH_ = h;
    hdr_ = hdr;
    const GLenum fmt = hdr && gl::supportsHdrRenderTarget() ? GL_R11F_G11F_B10F : GL_RGBA8;
    // Desktop starts at 1/2 res; Pi 5 starts at 1/4 res (huge bandwidth win on VideoCore VII).
    int lw = std::max(2, w / (caps::kDesktop ? 2 : 4));
    int lh = std::max(2, h / (caps::kDesktop ? 2 : 4));
    for (int i = 0; i < kLevels; ++i) {
        make(levels_[i], lw, lh, fmt);
        lw = std::max(2, lw / 2);
        lh = std::max(2, lh / 2);
    }
}

GLuint Bloom::build(Renderer& gfx, GLuint srcTex, int srcW, int srcH, bool hdrInput, float threshold) {
    if (srcW < 8 || srcH < 8 || !srcTex) return 0;
    ensure(srcW, srcH, hdrInput);

    const GLboolean blend = glIsEnabled(GL_BLEND), depth = glIsEnabled(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    // Downsample chain: pass 0 extracts bright HDR pixels with Karis average; passes 1..3 pyramid-blur.
    down_.use();
    glActiveTexture(GL_TEXTURE0);
    GLuint curTex = srcTex;
    int curW = srcW, curH = srcH;
    for (int i = 0; i < kLevels; ++i) {
        const Level& dst = levels_[i];
        glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo);
        glViewport(0, 0, dst.w, dst.h);
        glBindTexture(GL_TEXTURE_2D, curTex);
        down_.set("uHalfPixel", glm::vec2(0.5f / curW, 0.5f / curH));
        down_.set("uThreshold", i == 0 ? threshold : 0.0f);
        down_.set("uKnee", i == 0 ? (hdrInput ? 0.45f : 0.2f) : 0.0f);
        gfx.screenQuad.draw();
        ++gfx.drawCalls;
        curTex = dst.tex;
        curW = dst.w;
        curH = dst.h;
    }

    // Upsample chain: add each coarser blurred mip back into the finer level above it.
    up_.use();
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    for (int i = kLevels - 1; i > 0; --i) {
        const Level& src = levels_[i];
        const Level& dst = levels_[i - 1];
        glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo);
        glViewport(0, 0, dst.w, dst.h);
        glBindTexture(GL_TEXTURE_2D, src.tex);
        up_.set("uHalfPixel", glm::vec2(0.5f / src.w, 0.5f / src.h));
        up_.set("uWeight", 0.72f);
        gfx.screenQuad.draw();
        ++gfx.drawCalls;
    }

    if (!blend) glDisable(GL_BLEND);
    if (depth) glEnable(GL_DEPTH_TEST);
    return levels_[0].tex;
}

void Bloom::applyDirect(Renderer& gfx, float threshold, float strength) {
    GLint prevFbo = 0, vp[4];
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_VIEWPORT, vp);
    if (vp[2] < 8 || vp[3] < 8) return;
    const int cw = std::max(2, vp[2] / 2), ch = std::max(2, vp[3] / 2);
    if (sdrCopy_.w != cw || sdrCopy_.h != ch) {
        destroy(sdrCopy_);
        make(sdrCopy_, cw, ch, GL_RGBA8);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sdrCopy_.fbo);
    glBlitFramebuffer(vp[0], vp[1], vp[0] + vp[2], vp[1] + vp[3], 0, 0, cw, ch, GL_COLOR_BUFFER_BIT, GL_LINEAR);

    const GLuint bloomTex = build(gfx, sdrCopy_.tex, cw, ch, false, threshold);
    if (!bloomTex) return;
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    up_.use();
    up_.set("uHalfPixel", glm::vec2(0.5f / levels_[0].w, 0.5f / levels_[0].h));
    up_.set("uWeight", strength);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, bloomTex);
    glEnable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    gfx.screenQuad.draw();
    ++gfx.drawCalls;
    glDisable(GL_BLEND);
}

}  // namespace it
