#pragma once
// Light FX bloom: glow around bright pixels (fire, glowing models, fireworks, flashes). Applied to the
// resolved frame on the currently bound surface, before the 2D overlays.

#include "render/Gl.h"

namespace it {

struct Renderer;

class Bloom {
public:
    ~Bloom();
    bool init();
    // Reads the bound framebuffer (current viewport), adds the glow back onto it.
    void apply(Renderer& gfx, float threshold = 0.8f, float strength = 0.7f);
    void release();

private:
    struct Target {
        GLuint fbo = 0, tex = 0;
        int w = 0, h = 0;
    };
    void ensure(int w, int h);
    static void make(Target& t, int w, int h);
    static void destroy(Target& t);

    gl::Shader bright_, blur_, composite_;
    Target half0_, halfA_, halfB_, quarterA_, quarterB_;
    int srcW_ = 0, srcH_ = 0;
};

}  // namespace it
