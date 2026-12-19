#include "render/Gl.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>

#include "assets/Decoder.h"

namespace it::gl {

namespace {
constexpr int kPboCount = 4;
GLuint gPbos[kPboCount] = {};
size_t gPboSizes[kPboCount] = {};
int gPboNext = 0;
}  // namespace

bool loadFunctions(void* (*getProc)(const char*)) {
#if defined(IT_DESKTOP_GL)
    return gladLoadGL(reinterpret_cast<GLADloadfunc>(getProc)) != 0;
#else
    (void)getProc;
    return true;
#endif
}

bool hasExtension(const char* name) {
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; ++i) {
        const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (e && std::strcmp(e, name) == 0) return true;
    }
    return false;
}

float maxAnisotropy() {
    static float cached = -1.0f;
    if (cached < 0.0f) {
        cached = 1.0f;
        if (hasExtension("GL_EXT_texture_filter_anisotropic") || hasExtension("GL_ARB_texture_filter_anisotropic"))
            glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &cached);
    }
    return cached;
}

bool supportsHdrRenderTarget() {
    static int cached = -1;
    if (cached < 0) {
#if defined(IT_DESKTOP_GL)
        cached = 1;
#else
        cached = (hasExtension("GL_EXT_color_buffer_float") || hasExtension("GL_EXT_color_buffer_half_float")) ? 1 : 0;
#endif
    }
    return cached != 0;
}

void shutdownHelpers() {
    for (int i = 0; i < kPboCount; ++i) {
        if (gPbos[i]) glDeleteBuffers(1, &gPbos[i]);
        gPbos[i] = 0;
        gPboSizes[i] = 0;
    }
    gPboNext = 0;
}

// ---------------------------------------------------------------- LightUbo
LightUbo::~LightUbo() { release(); }

void LightUbo::ensure() {
    if (id_) return;
    glGenBuffers(1, &id_);
    glBindBuffer(GL_UNIFORM_BUFFER, id_);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(LightUboData), nullptr, GL_STREAM_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, id_);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
}

void LightUbo::upload(const LightUboData& data) {
    ensure();
    glBindBuffer(GL_UNIFORM_BUFFER, id_);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(LightUboData), &data, GL_STREAM_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, id_);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
}

void LightUbo::release() {
    if (id_) glDeleteBuffers(1, &id_);
    id_ = 0;
}

// ---------------------------------------------------------------- Shader
Shader::~Shader() {
    if (prog_) glDeleteProgram(prog_);
}

static GLuint compileStage(GLenum type, const char* src, const char* name) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[shader] %s %s compile error:\n%s\n", name,
                     type == GL_VERTEX_SHADER ? "VS" : "FS", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

// Sources are GLSL ES 3.00; desktop GL 3.3+ accepts the same code (precision qualifiers are
// allowed and ignored) once the version line is swapped.
static std::string forThisGl(const char* src) {
    std::string s(src);
#if defined(IT_DESKTOP_GL)
    const std::string es = "#version 300 es";
    if (s.compare(0, es.size(), es) == 0) s.replace(0, es.size(), "#version 330 core\n#define IT_DESKTOP_GL 1");
#endif
    return s;
}

bool Shader::build(const char* name, const char* vsSrc, const char* fsSrc) {
    locs_.clear();
    const std::string vs = forThisGl(vsSrc), fs = forThisGl(fsSrc);
    GLuint v = compileStage(GL_VERTEX_SHADER, vs.c_str(), name);
    GLuint f = compileStage(GL_FRAGMENT_SHADER, fs.c_str(), name);
    if (!v || !f) {
        if (v) glDeleteShader(v);
        if (f) glDeleteShader(f);
        return false;
    }
    prog_ = glCreateProgram();
    glAttachShader(prog_, v);
    glAttachShader(prog_, f);
    glLinkProgram(prog_);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetProgramInfoLog(prog_, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[shader] %s link error:\n%s\n", name, log);
        glDeleteProgram(prog_);
        prog_ = 0;
        return false;
    }
    return true;
}

GLint Shader::loc(const char* name) {
    // Fast pointer-equality scan (every call site passes a string literal, ~15 uniforms per shader).
    for (const auto& e : locs_)
        if (e.literal == name) return e.loc;
    for (auto& e : locs_)
        if (e.key == name) return e.loc;
    const GLint l = glGetUniformLocation(prog_, name);
    locs_.push_back(Entry{name, std::string(name), l});
    return l;
}

void Shader::bindBlock(const char* name, GLuint binding) const {
    if (!prog_) return;
    const GLuint idx = glGetUniformBlockIndex(prog_, name);
    if (idx != GL_INVALID_INDEX) glUniformBlockBinding(prog_, idx, binding);
}

// ---------------------------------------------------------------- Mesh
Mesh::~Mesh() { release(); }

Mesh& Mesh::operator=(Mesh&& o) noexcept {
    if (this != &o) {
        release();
        vao_ = o.vao_;
        vbo_ = o.vbo_;
        ibo_ = o.ibo_;
        count_ = o.count_;
        prim_ = o.prim_;
        o.vao_ = o.vbo_ = o.ibo_ = 0;
        o.count_ = 0;
    }
    return *this;
}

void Mesh::release() {
    if (vao_) glDeleteVertexArrays(1, &vao_);
    if (vbo_) glDeleteBuffers(1, &vbo_);
    if (ibo_) glDeleteBuffers(1, &ibo_);
    vao_ = vbo_ = ibo_ = 0;
    count_ = 0;
}

void Mesh::upload(const std::vector<Vertex>& verts, const std::vector<uint32_t>& idx, GLenum prim, bool dynamic) {
    prim_ = prim;
    const GLenum usage = dynamic ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW;
    if (!vao_) {
        glGenVertexArrays(1, &vao_);
        glGenBuffers(1, &vbo_);
        glGenBuffers(1, &ibo_);
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
        const GLsizei stride = sizeof(Vertex);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, pos)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, nrm)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, uv)));
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex, tan)));
    } else {
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    }
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(Vertex)), verts.data(), usage);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * sizeof(uint32_t)), idx.data(), usage);
    glBindVertexArray(0);
    count_ = static_cast<GLsizei>(idx.size());
}

void Mesh::draw() const {
    if (!count_) return;
    glBindVertexArray(vao_);
    glDrawElements(prim_, count_, GL_UNSIGNED_INT, nullptr);
}

// ---------------------------------------------------------------- Textures
void setAnisotropy(GLuint tex, int level) {
    const float maxA = maxAnisotropy();
    if (maxA <= 1.0f) return;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::clamp(static_cast<float>(level), 1.0f, maxA));
}

GLuint createTexture(const DecodedImage& img, const TextureOptions& opt) {
    if (img.width <= 0 || img.height <= 0) return 0;
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    const int levels = opt.mipmaps
                           ? 1 + static_cast<int>(std::floor(std::log2(std::max(img.width, img.height))))
                           : 1;
    glTexStorage2D(GL_TEXTURE_2D, levels, opt.srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8, img.width, img.height);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

    // Stage medium/large images through a ring of PBOs so GPU DMA doesn't stall the render thread.
    const size_t bytes = img.rgba.size();
    if (bytes >= 64 * 1024) {
        const int slot = gPboNext;
        gPboNext = (gPboNext + 1) % kPboCount;
        if (!gPbos[slot]) glGenBuffers(1, &gPbos[slot]);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, gPbos[slot]);
        const size_t alloc = std::max(bytes, gPboSizes[slot]);
        gPboSizes[slot] = alloc;
        glBufferData(GL_PIXEL_UNPACK_BUFFER, static_cast<GLsizeiptr>(alloc), nullptr, GL_STREAM_DRAW);
        glBufferSubData(GL_PIXEL_UNPACK_BUFFER, 0, static_cast<GLsizeiptr>(bytes), img.rgba.data());
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, img.width, img.height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, img.width, img.height, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());
    }

    if (opt.mipmaps) glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, opt.mipmaps ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    const GLint wrap = opt.repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    if (opt.anisotropy > 1) setAnisotropy(tex, opt.anisotropy);
    return tex;
}

GLuint createSolidTexture(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    DecodedImage img;
    img.width = img.height = 1;
    img.rgba = {r, g, b, a};
    return createTexture(img, TextureOptions{false, false, true, 1});
}

// ---------------------------------------------------------------- SceneTarget
SceneTarget::~SceneTarget() {
    destroyScene();
    destroyPresent();
    clearSnapshot();
}

void SceneTarget::destroyScene() {
    if (msFbo_) glDeleteFramebuffers(1, &msFbo_);
    if (fbo_) glDeleteFramebuffers(1, &fbo_);
    if (msColor_) glDeleteRenderbuffers(1, &msColor_);
    if (msDepth_) glDeleteRenderbuffers(1, &msDepth_);
    if (colorTex_) glDeleteTextures(1, &colorTex_);
    if (depthRb_) glDeleteRenderbuffers(1, &depthRb_);
    if (depthTex_) glDeleteTextures(1, &depthTex_);
    if (depthCopyFbo_) glDeleteFramebuffers(1, &depthCopyFbo_);
    if (depthCopyTex_) glDeleteTextures(1, &depthCopyTex_);
    msFbo_ = msColor_ = msDepth_ = fbo_ = colorTex_ = depthRb_ = depthTex_ = depthCopyFbo_ = depthCopyTex_ = 0;
    w_ = h_ = samples_ = 0;
    hdr_ = false;
    hasDepthTex_ = false;
}

void SceneTarget::destroyPresent() {
    if (presentFbo_) glDeleteFramebuffers(1, &presentFbo_);
    if (presentTex_) glDeleteTextures(1, &presentTex_);
    if (presentDepth_) glDeleteRenderbuffers(1, &presentDepth_);
    presentFbo_ = presentTex_ = presentDepth_ = 0;
    pw_ = ph_ = 0;
}

void SceneTarget::clearSnapshot() {
    if (snapFbo_) glDeleteFramebuffers(1, &snapFbo_);
    if (snapTex_) glDeleteTextures(1, &snapTex_);
    snapFbo_ = snapTex_ = 0;
    snapW_ = snapH_ = 0;
}

static GLuint makeRenderbuffer(GLenum fmt, int samples, int w, int h) {
    GLuint rb = 0;
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    if (samples > 0) glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, fmt, w, h);
    else glRenderbufferStorage(GL_RENDERBUFFER, fmt, w, h);
    return rb;
}

static GLuint makeColorTexture(GLenum fmt, int w, int h) {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexStorage2D(GL_TEXTURE_2D, 1, fmt, w, h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

static GLuint makeDepthTexture(int w, int h) {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, w, h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

void SceneTarget::bindOverlaySurface() {
    glBindFramebuffer(GL_FRAMEBUFFER, rotated_ ? presentFbo_ : 0);
    glViewport(0, 0, lw_, lh_);
}

void SceneTarget::begin(int lw, int lh, float scale, int msaa, bool rotated, bool wantHdr, bool wantDepthTex) {
    lw_ = lw;
    lh_ = lh;
    rotated_ = rotated;

    // Logical-size LDR texture the whole frame is composed into when the monitor is rotated/squeezed.
    if (rotated && (pw_ != lw || ph_ != lh || !presentFbo_)) {
        destroyPresent();
        pw_ = lw;
        ph_ = lh;
        presentTex_ = makeColorTexture(GL_RGBA8, lw, lh);
        glBindTexture(GL_TEXTURE_2D, presentTex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glGenFramebuffers(1, &presentFbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, presentFbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, presentTex_, 0);
        presentDepth_ = makeRenderbuffer(GL_DEPTH_COMPONENT24, 0, lw, lh);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, presentDepth_);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            std::fprintf(stderr, "[gl] rotation framebuffer incomplete (%dx%d)\n", lw, lh);
    } else if (!rotated && presentFbo_) {
        destroyPresent();
    }

    const bool useHdr = wantHdr && supportsHdrRenderTarget();
    const bool useDepthTex = wantDepthTex && useHdr;
    const bool scaled = std::abs(scale - 1.0f) > 0.001f;
    direct_ = !scaled && msaa <= 0 && !useHdr;
    if (direct_) {
        hdr_ = false;
        bindOverlaySurface();
        return;
    }

    const int w = std::max(1, static_cast<int>(std::lround(lw * (scaled ? scale : 1.0f))));
    const int h = std::max(1, static_cast<int>(std::lround(lh * (scaled ? scale : 1.0f))));
    const int samples = msaa > 0 ? msaa : 0;
    if (w != w_ || h != h_ || samples != samples_ || useHdr != hdr_ || useDepthTex != hasDepthTex_ || !fbo_) {
        destroyScene();
        w_ = w;
        h_ = h;
        samples_ = samples;
        hdr_ = useHdr;
        hasDepthTex_ = useDepthTex;

        auto buildTargets = [&](GLenum colorFmt) -> bool {
            if (samples > 0) {
                glGenFramebuffers(1, &msFbo_);
                glBindFramebuffer(GL_FRAMEBUFFER, msFbo_);
                msColor_ = makeRenderbuffer(colorFmt, samples, w, h);
                msDepth_ = makeRenderbuffer(GL_DEPTH_COMPONENT24, samples, w, h);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, msColor_);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, msDepth_);
                if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
            }
            glGenFramebuffers(1, &fbo_);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
            colorTex_ = makeColorTexture(colorFmt, w, h);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex_, 0);
            if (useDepthTex) {
                depthTex_ = makeDepthTexture(w, h);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthTex_, 0);
            } else if (samples == 0) {
                depthRb_ = makeRenderbuffer(GL_DEPTH_COMPONENT24, 0, w, h);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthRb_);
            }
            return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        };

#if defined(IT_DESKTOP_GL)
        const GLenum hdrFmt = GL_RGBA16F;
#else
        const GLenum hdrFmt = GL_R11F_G11F_B10F;  // half bandwidth on Pi 5 VideoCore VII
#endif
        if (hdr_) {
            if (!buildTargets(hdrFmt)) {
                destroyScene();
                w_ = w;
                h_ = h;
                samples_ = samples;
                hdr_ = false;
                hasDepthTex_ = false;
                if (!buildTargets(GL_RGBA8))
                    std::fprintf(stderr, "[gl] scene framebuffer incomplete (%dx%d, %d samples)\n", w, h, samples);
            }
        } else {
            if (!buildTargets(GL_RGBA8))
                std::fprintf(stderr, "[gl] scene framebuffer incomplete (%dx%d, %d samples)\n", w, h, samples);
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, samples_ > 0 ? msFbo_ : fbo_);
    glViewport(0, 0, w_, h_);
}

GLuint SceneTarget::snapshotDepth() {
    if (direct_ || w_ <= 0 || h_ <= 0) return 0;
    if (!depthCopyFbo_) {
        depthCopyTex_ = makeDepthTexture(w_, h_);
        glGenFramebuffers(1, &depthCopyFbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, depthCopyFbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthCopyTex_, 0);
        const GLenum none = GL_NONE;
        glDrawBuffers(1, &none);
        glReadBuffer(GL_NONE);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glDeleteFramebuffers(1, &depthCopyFbo_);
            glDeleteTextures(1, &depthCopyTex_);
            depthCopyFbo_ = depthCopyTex_ = 0;
            glBindFramebuffer(GL_FRAMEBUFFER, samples_ > 0 ? msFbo_ : fbo_);
            return 0;
        }
    }
    const GLuint activeFbo = samples_ > 0 ? msFbo_ : fbo_;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, activeFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, depthCopyFbo_);
    glBlitFramebuffer(0, 0, w_, h_, 0, 0, w_, h_, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, activeFbo);
    return depthCopyTex_;
}

bool SceneTarget::resolveScene() {
    if (direct_) return false;
    if (samples_ > 0) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, msFbo_);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo_);
        glBlitFramebuffer(0, 0, w_, h_, 0, 0, w_, h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        if (hasDepthTex_) glBlitFramebuffer(0, 0, w_, h_, 0, 0, w_, h_, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        const GLenum inv[2] = {GL_COLOR_ATTACHMENT0, GL_DEPTH_ATTACHMENT};
        glInvalidateFramebuffer(GL_READ_FRAMEBUFFER, 2, inv);
    } else if (!hasDepthTex_ && depthRb_) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
        const GLenum inv = GL_DEPTH_ATTACHMENT;
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &inv);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glViewport(0, 0, w_, h_);
    return true;
}

void SceneTarget::endScene() {
    if (!direct_) {
        resolveScene();
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, rotated_ ? presentFbo_ : 0);
        glBlitFramebuffer(0, 0, w_, h_, 0, 0, lw_, lh_, GL_COLOR_BUFFER_BIT,
                          (w_ == lw_ && h_ == lh_) ? GL_NEAREST : GL_LINEAR);
    }
    bindOverlaySurface();
}

void SceneTarget::captureSnapshot(int w, int h, GLuint srcFbo) {
    if (w < 8 || h < 8) return;
    if (!snapTex_ || snapW_ != w || snapH_ != h) {
        clearSnapshot();
        snapW_ = w;
        snapH_ = h;
        snapTex_ = makeColorTexture(GL_RGBA8, w, h);
        glGenFramebuffers(1, &snapFbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, snapFbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, snapTex_, 0);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, srcFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, snapFbo_);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, srcFbo);
}

}  // namespace it::gl
