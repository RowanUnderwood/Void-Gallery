#pragma once
// OpenGL ES 3.1 / Desktop OpenGL 4.3+ helpers: shaders, uniform/UBO helpers, meshes, PBO-backed
// textures, and the HDR/MSAA/scaled scene target.

#include "render/GlApi.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

namespace it {

struct DecodedImage;

namespace gl {

// Desktop GL: resolve function pointers once the context is current. No-op on GLES.
bool loadFunctions(void* (*getProc)(const char*));
bool hasExtension(const char* name);
float maxAnisotropy();  // 1 if unsupported
bool supportsHdrRenderTarget();
void shutdownHelpers();  // frees shared PBO ring before GL context destruction

// Shared lighting UBO (binding point 0) uploaded once per frame by MovingLights.
constexpr int kMaxUboLights = 28;  // 20 moving lights + up to 8 flashes
struct alignas(16) LightUboData {
    glm::vec4 posRange[kMaxUboLights];   // xyz = pos, w = range
    glm::vec4 colorPow[kMaxUboLights];   // rgb = linear color * intensity, w = priority
    glm::vec4 dirCos[kMaxUboLights];     // xyz = spot dir, w = cosOuter (< -1.5 = point)
    glm::vec4 penShadow[kMaxUboLights];  // x = cosPen, y = shadowLayer (-1 = none)
    glm::ivec4 counts{0, 0, 0, 0};       // x = active count, y = 0 (all) or max eval
};

class LightUbo {
public:
    ~LightUbo();
    void ensure();
    void upload(const LightUboData& data);
    void release();

private:
    GLuint id_ = 0;
};

class Shader {
public:
    Shader() = default;
    ~Shader();
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    bool build(const char* name, const char* vs, const char* fs);
    void use() const { glUseProgram(prog_); }
    GLuint id() const { return prog_; }
    GLint loc(const char* name);
    void bindBlock(const char* name, GLuint binding) const;

    void set(const char* n, int v) { glUniform1i(loc(n), v); }
    void set(const char* n, float v) { glUniform1f(loc(n), v); }
    void set(const char* n, const glm::vec2& v) { glUniform2fv(loc(n), 1, &v[0]); }
    void set(const char* n, const glm::vec3& v) { glUniform3fv(loc(n), 1, &v[0]); }
    void set(const char* n, const glm::vec4& v) { glUniform4fv(loc(n), 1, &v[0]); }
    void set(const char* n, const glm::ivec4& v) { glUniform4iv(loc(n), 1, &v[0]); }
    void set(const char* n, const glm::mat3& v) { glUniformMatrix3fv(loc(n), 1, GL_FALSE, &v[0][0]); }
    void set(const char* n, const glm::mat4& v) { glUniformMatrix4fv(loc(n), 1, GL_FALSE, &v[0][0]); }
    void setArray(const char* n, const glm::vec3* v, int count) { glUniform3fv(loc(n), count, &v[0][0]); }
    void setArray(const char* n, const glm::ivec4* v, int count) { glUniform4iv(loc(n), count, &v[0][0]); }
    void setArray(const char* n, const float* v, int count) { glUniform1fv(loc(n), count, v); }
    void setArray(const char* n, const int* v, int count) { glUniform1iv(loc(n), count, v); }
    void setArray(const char* n, const glm::mat4* v, int count) { glUniformMatrix4fv(loc(n), count, GL_FALSE, &v[0][0][0]); }

private:
    struct Entry {
        const char* literal;  // fast pointer-equality hit for string literals
        std::string key;
        GLint loc;
    };
    GLuint prog_ = 0;
    std::vector<Entry> locs_;
};

// Interleaved vertex layout shared by every mesh. Attribute locations: 0 pos, 1 normal, 2 uv, 3 tangent.
struct Vertex {
    glm::vec3 pos{0.0f};
    glm::vec3 nrm{0.0f, 0.0f, 1.0f};
    glm::vec2 uv{0.0f};
    glm::vec4 tan{1.0f, 0.0f, 0.0f, 1.0f};  // xyz tangent, w bitangent sign
};

class Mesh {
public:
    Mesh() = default;
    ~Mesh();
    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;
    Mesh(Mesh&& o) noexcept { *this = std::move(o); }
    Mesh& operator=(Mesh&& o) noexcept;

    void upload(const std::vector<Vertex>& verts, const std::vector<uint32_t>& idx,
                GLenum prim = GL_TRIANGLES, bool dynamic = false);
    void draw() const;
    void release();
    bool empty() const { return count_ == 0; }

private:
    GLuint vao_ = 0, vbo_ = 0, ibo_ = 0;
    GLsizei count_ = 0;
    GLenum prim_ = GL_TRIANGLES;
};

struct TextureOptions {
    bool srgb = true;
    bool mipmaps = true;
    bool repeat = false;
    int anisotropy = 1;
};

GLuint createTexture(const DecodedImage& img, const TextureOptions& opt);
GLuint createSolidTexture(uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void setAnisotropy(GLuint tex, int level);

// Frame composition:
//   3D scene -> [HDR / scaled / MSAA buffer] -> resolved scene texture (for Bloom / DoF / Post)
//   -> overlay surface (logical-size LDR target, or window FBO 0) -> window.
// When hdr == false, scale == 1, msaa == 0, and rotated == false, renders straight into FBO 0.
class SceneTarget {
public:
    ~SceneTarget();
    void begin(int logicalW, int logicalH, float scale, int msaa, bool rotated, bool wantHdr, bool wantDepthTex = false);
    // Resolves MSAA (if any) into sceneTexture() without yet copying to the overlay surface.
    // Returns true if the scene lives in an offscreen sceneTexture() ready for post-processing.
    bool resolveScene();
    // Legacy direct-blit path when no post-process shader is used; binds the overlay surface.
    void endScene();
    // Binds the logical-size overlay surface (presentFbo_ if rotated/composed, else FBO 0).
    void bindOverlaySurface();
    // Captures the current resolved frame into a persistent texture for crossfade transitions.
    void captureSnapshot(int w, int h, GLuint srcFbo);
    // Copies the active scene FBO's depth attachment into a separate readable texture so mid-scene
    // passes (volumetric cones) can sample scene depth without a feedback loop. Returns 0 in direct mode.
    GLuint snapshotDepth();

    GLuint sceneTexture() const { return colorTex_; }
    GLuint sceneDepthTexture() const { return depthTex_; }
    GLuint sceneFbo() const { return fbo_; }
    GLuint presentTexture() const { return presentTex_; }
    GLuint snapshotTexture() const { return snapTex_; }
    bool hasSnapshot() const { return snapTex_ != 0; }
    void clearSnapshot();

    bool isDirect() const { return direct_; }
    bool isHdr() const { return hdr_; }
    bool isSupersampled() const { return w_ > lw_ || h_ > lh_; }
    int width() const { return direct_ ? lw_ : w_; }
    int height() const { return direct_ ? lh_ : h_; }

private:
    void destroyScene();
    void destroyPresent();
    bool direct_ = true;
    bool rotated_ = false;
    bool hdr_ = false;
    bool hasDepthTex_ = false;
    int lw_ = 0, lh_ = 0;
    int w_ = 0, h_ = 0, samples_ = 0;
    GLuint msFbo_ = 0, msColor_ = 0, msDepth_ = 0;
    GLuint fbo_ = 0, colorTex_ = 0, depthRb_ = 0, depthTex_ = 0;
    GLuint depthCopyFbo_ = 0, depthCopyTex_ = 0;
    GLuint presentFbo_ = 0, presentTex_ = 0, presentDepth_ = 0;
    int pw_ = 0, ph_ = 0;
    GLuint snapFbo_ = 0, snapTex_ = 0;
    int snapW_ = 0, snapH_ = 0;
};

}  // namespace gl
}  // namespace it
