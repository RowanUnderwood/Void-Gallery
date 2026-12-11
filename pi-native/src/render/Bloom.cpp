#include "render/Bloom.h"

#include <algorithm>

#include "render/Renderer.h"
#include "render/ShaderSources.h"

namespace it {

Bloom::~Bloom() { release(); }

bool Bloom::init() {
    bool ok = bright_.build("bloomBright", shaders::kFullscreenVS, shaders::kBloomBrightFS);
    ok &= blur_.build("bloomBlur", shaders::kFullscreenVS, shaders::kBloomBlurFS);
    ok &= composite_.build("bloomComposite", shaders::kFullscreenVS, shaders::kBloomCompositeFS);
    if (!ok) return false;
    bright_.use();
    bright_.set("uSrc", 0);
    blur_.use();
    blur_.set("uSrc", 0);
    composite_.use();
    composite_.set("uHalf", 0);
    composite_.set("uQuarter", 1);
    return true;
}

void Bloom::make(Target& t, int w, int h) {
    t.w = w;
    t.h = h;
    glGenTextures(1, &t.tex);
    glBindTexture(GL_TEXTURE_2D, t.tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
}

void Bloom::destroy(Target& t) {
    if (t.fbo) glDeleteFramebuffers(1, &t.fbo);
    if (t.tex) glDeleteTextures(1, &t.tex);
    t = Target{};
}

void Bloom::release() {
    for (Target* t : {&half0_, &halfA_, &halfB_, &quarterA_, &quarterB_}) destroy(*t);
    srcW_ = srcH_ = 0;
}

void Bloom::ensure(int w, int h) {
    if (w == srcW_ && h == srcH_ && half0_.fbo) return;
    for (Target* t : {&half0_, &halfA_, &halfB_, &quarterA_, &quarterB_}) destroy(*t);
    srcW_ = w;
    srcH_ = h;
    const int hw = std::max(1, w / 2), hh = std::max(1, h / 2), qw = std::max(1, w / 4), qh = std::max(1, h / 4);
    make(half0_, hw, hh);
    make(halfA_, hw, hh);
    make(halfB_, hw, hh);
    make(quarterA_, qw, qh);
    make(quarterB_, qw, qh);
}

void Bloom::apply(Renderer& gfx, float threshold, float strength) {
    GLint prevFbo = 0, vp[4];
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_VIEWPORT, vp);
    if (vp[2] < 8 || vp[3] < 8) return;
    ensure(vp[2], vp[3]);

    const GLboolean blend = glIsEnabled(GL_BLEND), depth = glIsEnabled(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    // Downsample the frame into half0 (bilinear blit).
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, half0_.fbo);
    glBlitFramebuffer(vp[0], vp[1], vp[0] + vp[2], vp[1] + vp[3], 0, 0, half0_.w, half0_.h, GL_COLOR_BUFFER_BIT, GL_LINEAR);

    auto pass = [&](gl::Shader& sh, const Target& src, const Target& dst) {
        glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo);
        glViewport(0, 0, dst.w, dst.h);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, src.tex);
        gfx.screenQuad.draw();
        ++gfx.drawCalls;
        (void)sh;
    };
    bright_.use();
    bright_.set("uThreshold", threshold);
    pass(bright_, half0_, halfA_);
    blur_.use();
    blur_.set("uStep", glm::vec2(1.0f / halfA_.w, 0.0f));
    pass(blur_, halfA_, halfB_);
    blur_.set("uStep", glm::vec2(0.0f, 1.0f / halfA_.h));
    pass(blur_, halfB_, halfA_);
    // Wider, softer layer at quarter resolution.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, halfA_.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, quarterA_.fbo);
    glBlitFramebuffer(0, 0, halfA_.w, halfA_.h, 0, 0, quarterA_.w, quarterA_.h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    blur_.set("uStep", glm::vec2(1.0f / quarterA_.w, 0.0f));
    pass(blur_, quarterA_, quarterB_);
    blur_.set("uStep", glm::vec2(0.0f, 1.0f / quarterA_.h));
    pass(blur_, quarterB_, quarterA_);

    // Add onto the frame.
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    composite_.use();
    composite_.set("uStrength", strength);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, quarterA_.tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, halfA_.tex);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    gfx.screenQuad.draw();
    ++gfx.drawCalls;

    if (!blend) glDisable(GL_BLEND);
    if (depth) glEnable(GL_DEPTH_TEST);
}

}  // namespace it
