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
    ok &= particle.build("particle", shaders::kParticleVS, shaders::kParticleFS);
    ok &= volumetric.build("volumetric", shaders::kVolumetricVS, shaders::kVolumetricFS);
    ok &= post.build("post", shaders::kPostVS, shaders::kPostFS);
    ok &= depth.build("depth", shaders::kDepthVS, shaders::kDepthFS);
    ok &= mazeDepth.build("mazeDepth", shaders::kMazeDepthVS, shaders::kDepthFS);
    ok &= present.build("present", shaders::kPresentVS, shaders::kPresentFS);
    if (!ok) return false;

    card.bindBlock("LightBlock", 0);
    cardFx.bindBlock("LightBlock", 0);
    prop.bindBlock("LightBlock", 0);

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

    uploadGeometry(quad, prim::plane());
    uploadGeometry(cardSlab, prim::cardSlab(0.028f));
    uploadGeometry(cone, prim::volumetricCone(24));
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

void Renderer::drawVolumetricCone(const glm::vec3& origin, const glm::vec3& dir, float halfAngle, float length,
                                  const glm::vec3& linearColor, float intensity, float time, const Camera& cam,
                                  float fogDensity) {
    const float radius = std::tan(std::clamp(halfAngle, 0.05f, 1.35f)) * length;
    const glm::mat4 model = basisAlong(origin, dir, radius, length);
    volumetric.use();
    volumetric.set("uModel", model);
    volumetric.set("uView", cam.view());
    volumetric.set("uProj", cam.proj());
    volumetric.set("uCamPos", cam.pos);
    volumetric.set("uColor", linearColor);
    volumetric.set("uIntensity", intensity);
    volumetric.set("uTime", time);
    volumetric.set("uFogDensity", fogDensity);
    volumetric.set("uHdrOut", hdrOut ? 1 : 0);
    cone.draw();
    ++drawCalls;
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
