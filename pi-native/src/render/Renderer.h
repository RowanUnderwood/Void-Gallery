#pragma once
// Shared GPU resources: shader programs, shared meshes, and post-process / overlay helpers.

#include "render/Gl.h"
#include "render/MathUtil.h"

namespace it {

struct PostParams {
    GLuint sceneTex = 0;
    GLuint bloomTex = 0;
    GLuint depthTex = 0;
    GLuint prevTex = 0;
    int sceneW = 1, sceneH = 1;
    bool hdrIn = false;
    bool supersampled = false;
    float bloomStrength = 0.55f;
    int toneMap = 1;       // 0 none, 1 AgX, 2 PBR Neutral, 3 ACES
    float exposure = 1.0f;
    float dofStrength = 0.0f;
    float dofFocus = 240.0f;
    float nearZ = 0.1f;
    float farZ = 2000.0f;
    float crossfade = 0.0f;
    float warp = 0.0f;
    int rotation = 0;
    glm::vec2 scale{1.0f};
};

struct VolumetricConeParams {
    glm::vec3 origin{0.0f};
    glm::vec3 dir{0, 0, 1};
    float halfAngle = 0.4f;
    float length = 100.0f;
    glm::vec3 linearColor{1.0f};
    float intensity = 0.08f;
    float time = 0.0f;
    float fogDensity = 0.0f;
    int quality = 0;              // 0 = analytic, 1 = raymarched, 2 = raymarched + shadowed god-rays
    GLuint sceneDepthTex = 0;     // optional non-attached depth snapshot for soft intersection
    int targetW = 1, targetH = 1;
    GLuint shadowTex = 0;         // optional sampler2DArrayShadow for god-rays
    int shadowLayer = -1;
    glm::mat4 shadowMat{1.0f};
};

struct Renderer {
    gl::Shader card;
    gl::Shader cardFx;     // card + Light FX spotlights / shadows (FX_SPOTS)
    gl::Shader maze;
    gl::Shader unlit;
    gl::Shader prop;       // light models (fx)
    gl::Shader tree;       // Christmas tree foliage, metallic/glitter/glass ornaments, topper
    gl::Shader treeNeedle; // instanced 3D pine needle shoots (desktop)
    gl::Shader treeBulb;   // instanced 3D physical Christmas light bulbs & sockets (desktop)
    gl::Shader particle;   // fx particles
    gl::Shader volumetric; // Fresnel-faded spotlight cones
    gl::Shader post;       // HDR resolve + bloom + DoF + tone map + dither + crossfade/warp
    gl::Shader depth;
    gl::Shader mazeDepth;
    gl::Shader treeDepth;
    gl::Shader treeNeedleDepth;
    gl::Shader present;

    gl::Mesh quad;         // unit plane, normal +Z
    gl::Mesh cardSlab;     // thin 3D beveled card slab (floating mode)
    gl::Mesh cone;         // volumetric spotlight cone along +Z
    gl::Mesh sphere;       // light orbs
    gl::Mesh housing;      // spotlight housing
    gl::Mesh lens;         // spotlight lens
    gl::Mesh octa;         // exit crystal inner
    gl::Mesh octaWire;     // exit crystal outer wireframe
    gl::Mesh screenQuad;   // [0,1]^2 quad for 2D overlays & post-processing

    GLuint white = 0;        // 1x1 white texture
    GLuint flatNormal = 0;   // 1x1 (0.5, 0.5, 1) normal
    GLuint dummyShadow = 0;  // 1x1x1 depth array so the shadow sampler is always complete

    int drawCalls = 0;
    bool hdrOut = false;            // true while rendering into a linear HDR target
    glm::vec3 fogColor{0.0f};       // linear fog colour (adaptive palette subtly tints this)
    glm::vec2 tunnelBend{0.0f};     // procedural wormhole curvature for TunnelMode
    glm::mat4 overlayRotation{1.0f};

    bool init();
    void shutdown();

    // Draws `mesh` unlit with an sRGB colour (+fog). `emissiveBoost` amplifies HDR glow.
    void drawUnlit(const gl::Mesh& mesh, const glm::mat4& model, const Camera& cam, const glm::vec4& srgba,
                   float fogDensity, float emissiveBoost = 1.0f);
    // Draws a raymarched / analytical translucent volumetric spotlight cone.
    void drawVolumetricCone(const VolumetricConeParams& p, const Camera& cam);
    // 2D overlay in pixels (origin top-left).
    void drawRect2D(float x, float y, float w, float h, const glm::vec4& srgba, int screenW, int screenH);
    void drawMesh2D(const gl::Mesh& mesh, const glm::mat4& model, const glm::vec4& srgba, int screenW, int screenH);
    // Copies the composed logical frame onto the (bound) window framebuffer, rotated.
    void drawRotated(GLuint texture, int rotation, const glm::vec2& scale = glm::vec2(1.0f));
    // Runs the unified HDR/tone-map/bloom/DoF/dither/crossfade composite pass.
    void drawPost(const PostParams& p);
};

}  // namespace it
