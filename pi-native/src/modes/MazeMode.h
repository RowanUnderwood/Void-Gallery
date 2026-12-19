#pragma once

#include <array>
#include <random>
#include <string>
#include <vector>

#include "fx/Particles.h"
#include "modes/MazeGen.h"
#include "modes/Mode.h"

namespace it {

class MazeMode final : public Mode {
public:
    explicit MazeMode(ModeContext& ctx);
    ~MazeMode() override;

    const char* name() const override { return "maze"; }
    void enter() override;
    void exit() override;
    void update(float dt, float time) override;
    void render() override;
    void renderOverlay() override;
    size_t texturesNeeded() const override;
    int preferredTextureEdge() const override { return 1024; }
    bool busy() const override;
    std::string status() const override;
    bool usesMovingLights() const override { return false; }
    float frameSquish() const override;
    float frameWarp() const override;

    void syncMaterials();               // (re)load wall/floor/ceiling textures if the config changed
    void reloadMaterials();             // force reload (e.g. image source changed)
    void setAnisotropy(int level);
    void resetSpotColors();             // light colour mode changed
    GLuint materialColorTex(int surface) const {
        return (surface >= 0 && surface < kSurfaceCount) ? mats_[surface].color : 0;
    }

private:
    enum Surface { kWall = 0, kFloor, kCeiling, kSurfaceCount };
    struct Material {
        std::string name;
        GLuint color = 0;
        GLuint normal = 0;
        GLuint rough = 0;   // desktop only (roughness maps)
        GLuint ao = 0;      // optional AmbientOcclusion map
        int pending = 0;
        uint64_t token = 0;
    };
    struct Painting {
        TexRef tex;
        glm::vec3 pos;      // on the wall surface, painting centre height
        glm::vec3 normal;
        float rotY;
        float w, h;
    };
    struct Task {
        WallFace face;
        glm::vec3 worldPos;
    };
    struct Spot {
        int painting = -1;
        float level = 0.0f;  // smooth fade-in / fade-out 0..1
        bool wanted = false;
        glm::vec3 srgb{1.0f};
    };
    struct Nav {
        int row = 1, col = 1, trow = 1, tcol = 1;
        char facing = 'S';
        enum Phase { Idle, Moving, Turning } phase = Idle;
        float progress = 1.0f;
        float headBob = 0.0f;
        float glanceYaw = 0.0f;   // curator nav style: subtle look toward nearby painting
        float glancePitch = 0.0f;
        glm::vec3 startPos{0.0f}, endPos{0.0f};
        glm::quat startQ{1, 0, 0, 0}, endQ{1, 0, 0, 0};
    };
    enum class Regen { None, FadingOut, FadingIn };

    void requestMaterial(int surface, const std::string& name);
    void buildMaze();
    void clearMaze();
    void processSpawns();
    void rebuildFrames();
    void advanceNav();
    void startMoving();
    void updateNav(float dt);
    void updateSpots(float dt);
    void updateDust(float dt);
    void startRegen();
    void ensureShadowTarget(int size, int layers);
    void invalidateShadowCache();
    glm::mat4 renderShadow(int layer, const glm::vec3& lightPos, const glm::vec3& target, const glm::vec3& up);
    glm::vec3 spotPosition(const Painting& p) const;
    glm::vec3 exitPosition() const;

    std::mt19937 rng_;
    MazeGrid grid_;
    bool built_ = false;
    Material mats_[kSurfaceCount];
    uint64_t matToken_ = 0;

    gl::Mesh walls_, floor_, ceiling_, frames_, fixtures_, mapWalls_, arrow_;
    std::vector<Painting> paintings_;
    std::vector<Task> tasks_;
    bool framesDirty_ = false;
    float fixturesSpotHeight_ = -1.0f;
    std::array<Spot, caps::kMaxSpots> spots_;
    fx::ParticleSystem dust_;
    float dustAcc_ = 0.0f;

    int exitRow_ = 1, exitCol_ = 1;
    bool exitVisible_ = false;
    float exitSpinY_ = 0.0f, exitSpinZ_ = 0.0f, time_ = 0.0f;

    Nav nav_;
    Regen regen_ = Regen::None;
    float fade_ = 0.0f;

    // Static shadow map cache: each layer caches one painting's spotlight until reassigned or settings change.
    GLuint shadowFbo_ = 0, shadowTex_ = 0;
    int shadowSize_ = 0, shadowLayers_ = 0;
    uint64_t shadowFrame_ = ~0ull;
    uint64_t mazeGen_ = 0;
    int spotShadow_[caps::kShaderSpots] = {};
    glm::mat4 shadowMats_[caps::kShaderSpots];
    int cachedLayerPainting_[caps::kShaderSpots] = {-1, -1, -1, -1, -1, -1};
    glm::mat4 cachedLayerMat_[caps::kShaderSpots];
    uint64_t cachedMazeGen_ = 0;
    float cachedSpotAngle_ = -1.0f;
    float cachedSpotHeight_ = -1.0f;
    int cachedShadowRes_ = 0;
};

}  // namespace it
