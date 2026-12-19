#pragma once
// Dual Kawase HDR bloom pyramid: Karis-averaged bright-pass downsample chain (1/2..1/16 on desktop,
// 1/4..1/32 on Pi 5) followed by an additive tent upsample chain. Returns a bloom texture that
// kPostFS composites in linear HDR space before tone mapping (or can composite directly in SDR).

#include "render/Gl.h"

namespace it {

struct Renderer;

class Bloom {
public:
    static constexpr int kLevels = 4;

    ~Bloom();
    bool init();
    // Builds the bloom pyramid from `srcTex` (size srcW x srcH). Returns the final bloom texture.
    GLuint build(Renderer& gfx, GLuint srcTex, int srcW, int srcH, bool hdrInput, float threshold = 1.0f);
    // SDR direct-framebuffer fallback when rendering without a post-process composite pass.
    void applyDirect(Renderer& gfx, float threshold = 0.8f, float strength = 0.65f);
    void release();

private:
    struct Level {
        GLuint fbo = 0, tex = 0;
        int w = 0, h = 0;
    };
    void ensure(int w, int h, bool hdr);
    static void make(Level& t, int w, int h, GLenum fmt);
    static void destroy(Level& t);

    gl::Shader down_, up_;
    Level levels_[kLevels];
    Level sdrCopy_;  // only used by applyDirect() when reading from FBO 0
    int srcW_ = 0, srcH_ = 0;
    bool hdr_ = false;
};

}  // namespace it
