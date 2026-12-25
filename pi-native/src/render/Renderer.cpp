#include "render/Renderer.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "render/Primitives.h"
#include "render/ShaderSources.h"

namespace it {

namespace {
void uploadGeometry(gl::Mesh& m, const prim::Geometry& g, GLenum prim = GL_TRIANGLES) { m.upload(g.verts, g.idx, prim); }

glm::mat4 basisAlong(const glm::vec3& origin, const glm::vec3& dir, float radius, float length) {
    const glm::vec3 z = glm::normalize(dir);
    glm::vec3 up(0, 1, 0);
    if (std::abs(glm::dot(z, up)) > 0.99f) up = glm::vec3(1, 0, 0);
    const glm::vec3 x = glm::normalize(glm::cross(up, z));
    const glm::vec3 y = glm::cross(z, x);
    glm::mat4 m(1.0f);
    m[0] = glm::vec4(x * radius, 0.0f);
    m[1] = glm::vec4(y * radius, 0.0f);
    m[2] = glm::vec4(z * length, 0.0f);
    m[3] = glm::vec4(origin, 1.0f);
    return m;
}
}  // namespace

bool Renderer::init() {
    bool ok = card.build("card", shaders::kCardVS, shaders::kCardFS);
    {
        std::string fs = shaders::kCardFS;
        fs.insert(fs.find('\n') + 1, "#define FX_SPOTS 1\n");
        ok &= cardFx.build("cardFx", shaders::kCardVS, fs.c_str());
    }
    ok &= maze.build("maze", shaders::kMazeVS, shaders::kMazeFS);
    ok &= unlit.build("unlit", shaders::kUnlitVS, shaders::kUnlitFS);
    ok &= prop.build("prop", shaders::kPropVS, shaders::kPropFS);
    ok &= tree.build("tree", shaders::kTreeVS, shaders::kTreeFS);
    ok &= treeNeedle.build("treeNeedle", shaders::kTreeNeedleVS, shaders::kTreeNeedleFS);
    ok &= treeBulb.build("treeBulb", shaders::kTreeBulbVS, shaders::kTreeBulbFS);
    ok &= particle.build("particle", shaders::kParticleVS, shaders::kParticleFS);
    ok &= volumetric.build("volumetric", shaders::kVolumetricVS, shaders::kVolumetricFS);
    ok &= post.build("post", shaders::kPostVS, shaders::kPostFS);
    ok &= depth.build("depth", shaders::kDepthVS, shaders::kDepthFS);
    ok &= mazeDepth.build("mazeDepth", shaders::kMazeDepthVS, shaders::kDepthFS);
    ok &= treeDepth.build("treeDepth", shaders::kTreeDepthVS, shaders::kDepthFS);
    ok &= treeNeedleDepth.build("treeNeedleDepth", shaders::kTreeNeedleDepthVS, shaders::kDepthFS);
    ok &= present.build("present", shaders::kPresentVS, shaders::kPresentFS);
    if (!ok) return false;

    card.bindBlock("LightBlock", 0);
    cardFx.bindBlock("LightBlock", 0);
    prop.bindBlock("LightBlock", 0);
    tree.bindBlock("LightBlock", 0);
    treeNeedle.bindBlock("LightBlock", 0);
    treeBulb.bindBlock("LightBlock", 0);

    present.use();
    present.set("uTex", 0);
    post.use();
    post.set("uScene", 0);
    post.set("uBloom", 1);
    post.set("uDepth", 2);
    post.set("uPrev", 3);

    card.use();
    card.set("uTex", 0);
    cardFx.use();
    cardFx.set("uTex", 0);
    cardFx.set("uShadowMaps", 2);
    maze.use();
    maze.set("uAlbedo", 0);
    maze.set("uNormalMap", 1);
    maze.set("uShadowMaps", 2);
    maze.set("uRoughMap", 3);
    maze.set("uAoMap", 4);
    volumetric.use();
    volumetric.set("uSceneDepth", 0);
    volumetric.set("uShadowMaps", 2);

    uploadGeometry(quad, prim::plane());
    uploadGeometry(cardSlab, prim::cardSlab(0.028f));
    uploadGeometry(cone, prim::volumetricCone(32));
    uploadGeometry(sphere, prim::sphere(1.0f, 8, 8));
    uploadGeometry(housing, prim::cylinder(0.8f, 2.0f, 16));
    uploadGeometry(lens, prim::cylinder(0.7f, 0.2f, 16));
    uploadGeometry(octa, prim::octahedron(1.5f));
    uploadGeometry(octaWire, prim::octahedronEdges(3.0f), GL_LINES);
    {
        prim::Geometry g;
        prim::appendQuad(g, {0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 0, 1});
        uploadGeometry(screenQuad, g);
    }

    white = gl::createSolidTexture(255, 255, 255, 255);
    flatNormal = gl::createSolidTexture(128, 128, 255, 255);

    glGenTextures(1, &dummyShadow);
    glBindTexture(GL_TEXTURE_2D_ARRAY, dummyShadow);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_DEPTH_COMPONENT16, 1, 1, 1);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return true;
}

void Renderer::shutdown() {
    GLuint texs[] = {white, flatNormal, dummyShadow};
    glDeleteTextures(3, texs);
    white = flatNormal = dummyShadow = 0;
    gl::shutdownHelpers();
}

void Renderer::drawUnlit(const gl::Mesh& mesh, const glm::mat4& model, const Camera& cam, const glm::vec4& srgba,
                         float fogDensity, float emissiveBoost) {
    const glm::mat4 mv = cam.view() * model;
    unlit.use();
    unlit.set("uMVP", cam.proj() * mv);
    unlit.set("uModelView", mv);
    unlit.set("uColor", srgba);
    unlit.set("uFogColor", fogColor);
    unlit.set("uFogDensity", fogDensity);
    unlit.set("uEmissiveBoost", emissiveBoost);
    unlit.set("uHdrOut", hdrOut ? 1 : 0);
    mesh.draw();
    ++drawCalls;
}

void Renderer::drawVolumetricCone(const VolumetricConeParams& p, const Camera& cam) {
    if (p.intensity <= 1e-4f || p.length <= 1e-3f) return;
    const glm::vec3 dir = glm::normalize(p.dir);
    const float radius = std::tan(std::clamp(p.halfAngle, 0.04f, 1.32f)) * p.length;
    const glm::mat4 model = basisAlong(p.origin, dir, radius, p.length);
    const glm::mat4 invModel = glm::inverse(model);

    const bool hasDepth = p.sceneDepthTex != 0;
    const bool hasShadow = p.quality >= 2 && p.shadowTex != 0 && p.shadowLayer >= 0;

    glEnable(GL_CULL_FACE);
    if (hasDepth) {
        // Back-face rendering + shader depth-buffer clipping handles outside, intersecting, and inside-cone views seamlessly.
        glCullFace(GL_FRONT);
        glDisable(GL_DEPTH_TEST);
    } else {
        const glm::vec3 o = glm::vec3(invModel * glm::vec4(cam.pos, 1.0f));
        const float rPad = std::max(o.z, 0.0f) + 0.06f;
        const bool inside = o.z >= -0.06f && o.z <= 1.03f && (o.x * o.x + o.y * o.y) <= rPad * rPad;
        glCullFace(inside ? GL_FRONT : GL_BACK);
        glEnable(GL_DEPTH_TEST);
    }

    volumetric.use();
    volumetric.set("uModel", model);
    volumetric.set("uInvModel", invModel);
    volumetric.set("uView", cam.view());
    volumetric.set("uProj", cam.proj());
    volumetric.set("uCamPos", cam.pos);
    volumetric.set("uCamFwd", cam.forward());
    volumetric.set("uConeDir", dir);
    volumetric.set("uConeLen", p.length);
    volumetric.set("uNearZ", cam.nearZ);
    volumetric.set("uFarZ", cam.farZ);
    volumetric.set("uTargetSize", glm::vec2(static_cast<float>(std::max(1, p.targetW)),
                                            static_cast<float>(std::max(1, p.targetH))));
    volumetric.set("uColor", p.linearColor);
    volumetric.set("uIntensity", p.intensity);
    volumetric.set("uTime", p.time);
    volumetric.set("uFogDensity", p.fogDensity);
    volumetric.set("uHdrOut", hdrOut ? 1 : 0);
    volumetric.set("uQuality", p.quality);
    volumetric.set("uHasDepth", hasDepth ? 1 : 0);
    volumetric.set("uShadowLayer", hasShadow ? p.shadowLayer : -1);
    if (hasShadow) volumetric.set("uShadowMat", p.shadowMat);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, hasDepth ? p.sceneDepthTex : white);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D_ARRAY, hasShadow ? p.shadowTex : dummyShadow);

    cone.draw();
    ++drawCalls;

    glEnable(GL_DEPTH_TEST);
    glCullFace(GL_BACK);
    glDisable(GL_CULL_FACE);
}

void Renderer::drawMesh2D(const gl::Mesh& mesh, const glm::mat4& model, const glm::vec4& srgba, int sw, int sh) {
    const glm::mat4 ortho =
        overlayRotation * glm::ortho(0.0f, static_cast<float>(sw), static_cast<float>(sh), 0.0f, -1.0f, 1.0f);
    unlit.use();
    unlit.set("uMVP", ortho * model);
    unlit.set("uModelView", glm::mat4(1.0f));
    unlit.set("uColor", srgba);
    unlit.set("uFogColor", glm::vec3(0.0f));
    unlit.set("uFogDensity", 0.0f);
    unlit.set("uEmissiveBoost", 1.0f);
    unlit.set("uHdrOut", 0);  // 2D overlays always draw on the LDR overlay surface
    mesh.draw();
    ++drawCalls;
}

void Renderer::drawRotated(GLuint texture, int rotation, const glm::vec2& scale) {
    present.use();
    present.set("uRotation", rotation);
    present.set("uScale", scale);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    screenQuad.draw();
    ++drawCalls;
}

void Renderer::drawRect2D(float x, float y, float w, float h, const glm::vec4& srgba, int sw, int sh) {
    const glm::mat4 model = glm::scale(glm::translate(glm::mat4(1.0f), {x, y, 0.0f}), {w, h, 1.0f});
    drawMesh2D(screenQuad, model, srgba, sw, sh);
}

void Renderer::drawPost(const PostParams& p) {
    post.use();
    post.set("uRotation", p.rotation);
    post.set("uScale", p.scale);
    post.set("uSceneTexel", glm::vec2(1.0f / std::max(1, p.sceneW), 1.0f / std::max(1, p.sceneH)));
    post.set("uHdrIn", p.hdrIn ? 1 : 0);
    post.set("uHasBloom", p.bloomTex ? 1 : 0);
    post.set("uBloomStrength", p.bloomStrength);
    post.set("uToneMap", p.toneMap);
    post.set("uExposure", p.exposure);
    post.set("uSupersampled", p.supersampled ? 1 : 0);
    post.set("uDofStrength", p.depthTex ? p.dofStrength : 0.0f);
    post.set("uDofFocus", p.dofFocus);
    post.set("uNearZ", p.nearZ);
    post.set("uFarZ", p.farZ);
    post.set("uCrossfade", p.prevTex ? p.crossfade : 0.0f);
    post.set("uWarp", p.warp);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, p.sceneTex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, p.bloomTex ? p.bloomTex : white);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, p.depthTex ? p.depthTex : white);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, p.prevTex ? p.prevTex : white);

    screenQuad.draw();
    ++drawCalls;
}

}  // namespace it
