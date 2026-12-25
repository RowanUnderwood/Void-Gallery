#pragma once
// Procedural decorated Christmas tree mode floating in the void with twinkling lights,
// sculpted ornaments, floating wrapped presents, mini snow globes, framed photo keepsakes,
// and an orbit / canopy-glide / interior-fly-through camera director.

#include <random>
#include <string>
#include <vector>

#include "fx/Particles.h"
#include "modes/ChristmasTreeGen.h"
#include "modes/Mode.h"

namespace it {

class ChristmasMode final : public Mode {
public:
    explicit ChristmasMode(ModeContext& ctx);
    ~ChristmasMode() override = default;

    const char* name() const override { return "Christmas"; }
    void enter() override;
    void exit() override;
    void update(float dt, float time) override;
    void render() override;
    void renderOverlay() override;

    size_t texturesNeeded() const override;
    int preferredTextureEdge() const override { return 1024; }
    bool busy() const override { return !built_; }
    std::string status() const override;
    bool usesMovingLights() const override { return false; }
    float frameWarp() const override;

    void requestNewTree();  // triggers smooth fade/warp into a freshly generated procedural tree

    // Single-run hero showcase reel controls (--christmas-reel)
    struct ReelCue {
        std::string theme;
        std::string lightStyle;
        std::string bulbStyle;
        std::string blinkPattern;
        int startShot = 0;     // 0=Orbit, 1=CanopyGlide, 2=InteriorFly, 3=LowAscent
        float startAngle = 0.0f;
        uint32_t seed = 0;
    };
    void startReelTree(const ReelCue& cue);
    void resetReelCamera();
    void setReelShot(int shotIdx, float durationSec);
    void setReelBlink(const std::string& pattern);
    bool allPhotosReady() const { return built_ && pendingSlots_.empty(); }
    size_t photoCount() const { return photos_.size(); }

private:
    struct PhotoItem {
        TreePhotoSlot slot;
        TexRef tex;
        float w = 5.0f;
        float h = 5.0f;
    };
    struct GlobeFlake {
        int slotIdx = 0;
        glm::vec3 localPos{0.0f};
        float phase = 0.0f;
        float speed = 1.0f;
        float radius = 1.0f;
        float size = 0.14f;
    };
    enum class CamShot : uint8_t { Orbit, CanopyGlide, InteriorFly, LowAscent, Count };
    enum class Regen : uint8_t { None, FadingOut, FadingIn };

    void buildTree();
    void clearTree();
    void uploadNeedles();
    void releaseNeedles();
    void uploadBulbs();
    void releaseBulbs();
    void processSpawns();
    void rebuildPhotoFrames();
    void updateCamera(float dt);
    void updateSnow(float dt);
    void uploadTreeLights() const;
    TreeBlinkPattern activeBlinkPattern() const;
    glm::mat4 presentMatrix(size_t i) const;
    glm::mat4 photoMatrix(const PhotoItem& item) const;

    std::mt19937 rng_;
    GeneratedTree tree_;
    bool built_ = false;

    gl::Mesh foliageMesh_;
    gl::Mesh ornamentsMesh_;
    gl::Mesh glassMesh_;
    gl::Mesh photoFramesMesh_;
    gl::Mesh unitFrameBox_;
    std::vector<gl::Mesh> presentMeshes_;

    // Instanced 3D pine-needle shoot mesh (desktop)
    GLuint needleVao_ = 0;
    GLuint needleVbo_ = 0;
    GLuint needleIbo_ = 0;
    GLuint needleInstVbo_ = 0;
    GLsizei needleIdxCount_ = 0;
    GLsizei needleInstCount_ = 0;

    // Instanced 3D physical light bulbs (desktop)
    GLuint bulbVao_ = 0;
    GLuint bulbVbo_ = 0;
    GLuint bulbIbo_ = 0;
    GLuint bulbInstVbo_ = 0;
    GLsizei bulbIdxCount_ = 0;
    GLsizei bulbInstCount_ = 0;

    std::vector<TreePhotoSlot> pendingSlots_;
    std::vector<PhotoItem> photos_;
    bool photoFramesDirty_ = false;

    mutable gl::LightUbo ubo_;
    fx::ParticleSystem lightParticles_;
    fx::ParticleSystem snowParticles_;
    std::vector<GlobeFlake> globeFlakes_;
    float snowAcc_ = 0.0f;

    // Camera director (critically damped Steadicam spring + smooth hero-photo dwell)
    CamShot shot_ = CamShot::Orbit;
    float shotTime_ = 0.0f;
    float shotDuration_ = 16.0f;
    float camAngle_ = 0.0f;
    int shotCorridor_ = 0;
    int focusPhotoIdx_ = -1;
    float focusTimer_ = 0.0f;
    float focusDur_ = 5.5f;
    glm::vec3 smoothPos_{0.0f, 0.0f, 110.0f};
    glm::vec3 smoothLook_{0.0f, 4.0f, 0.0f};
    glm::vec3 velPos_{0.0f};
    glm::vec3 velLook_{0.0f};
    bool camInitialized_ = false;
    bool reelControlled_ = false;
    ReelCue reelCue_{};

    // Auto-regeneration timer
    float time_ = 0.0f;
    float treeAge_ = 0.0f;
    Regen regen_ = Regen::None;
    float fade_ = 0.0f;
};

}  // namespace it
