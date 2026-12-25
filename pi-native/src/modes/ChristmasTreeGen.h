#pragma once
// Procedural Christmas tree generator: builds varied tree silhouettes, multi-tier drooping foliage,
// decorative floating skirt, wrapped presents, sculpted ornaments (baubles, finials, icicles,
// snowflakes, candy canes, bells, jingle bells, origami, honeycomb puffs, pinecones, dried
// botanicals, mini snow globes), garlands (tinsel, beads, popcorn, ribbon), toppers, twinkling
// light strands, and photo-ornament anchor slots.

#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "render/Primitives.h"

namespace it {

enum class TreeTopper : uint8_t { Star, Snowflake, SpireFinial, RibbonStar, Count };
enum class TreeLightStyle : uint8_t { String, Fairy, Cluster, Cascade, Count };
enum class TreeBulbMesh : uint8_t { ClassicMini, FloralCrown, ClusterLed, MicroDrop };
enum class TreeBlinkPattern : uint8_t {
    Combination,      // 0: cycles through all modern & retro patterns automatically
    InWaves,          // 1: staggered rolling wave along channels & wire
    Sequential,       // 2: channels build up 1->4 then step off cleanly
    SloGlo,           // 3: alternating channels smoothly cross-fade
    ChasingFlash,     // 4: rapid 4-channel marching chase + alternating flash bursts
    SlowFade,         // 5: entire strand dims to darkness and swells in unison
    TwinkleFlash,     // 6: sparkling alternating bursts & individual star shimmer
    SteadyOn,         // 7: constant warm illumination
    RedTipSeries,     // 8: retro red-tipped bimetallic flasher blinking 4 series sections
    RedTipParallel,   // 9: retro parallel-wired red-tip flasher bulbs blinking organically out of sync
    ThermalFlasher,   // 10: retro inline wall-plug thermal switch blinking entire tree in unison
    MarqueeChaser,    // 11: retro 3-circuit motorized rotary marquee chaser with filament persistence
    Count
};

struct TreeTheme {
    std::string name;
    glm::vec3 primary{0.82f, 0.10f, 0.14f};
    glm::vec3 secondary{0.92f, 0.74f, 0.24f};
    glm::vec3 accent{0.12f, 0.52f, 0.28f};
    glm::vec3 metal{0.94f, 0.78f, 0.34f};
    glm::vec3 skirt{0.62f, 0.08f, 0.12f};
    glm::vec3 skirtTrim{0.92f, 0.78f, 0.36f};
    glm::vec3 lightColors[4] = {
        {1.00f, 0.84f, 0.56f},
        {1.00f, 0.32f, 0.24f},
        {0.30f, 0.92f, 0.42f},
        {1.00f, 0.76f, 0.24f},
    };
    bool warmWhiteOnly = false;
    float snowFlock = 0.15f;
};

struct TreePhotoSlot {
    enum class Kind : uint8_t { HangingFrame, Medallion, SnowGlobe, GarlandPolaroid, PresentTag };
    Kind kind = Kind::HangingFrame;
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0, 0, 1};  // outward facing direction
    float yaw = 0.0f;
    float tilt = 0.0f;
    float maxSize = 6.5f;
    int presentIndex = -1;      // >= 0 when attached to a floating present
    float globeRadius = 0.0f;   // > 0 for SnowGlobe (drives internal micro-snow)
    glm::vec3 frameColor{0.88f, 0.72f, 0.30f};
};

struct TreePresent {
    glm::vec3 basePos{0.0f};
    glm::vec3 size{6.0f, 5.0f, 6.0f};
    float rotY = 0.0f;
    float bobPhase = 0.0f;
    float bobAmp = 0.7f;
    prim::Geometry geo;         // baked box + ribbon + bow in local space centered at origin
};

struct TreeLightBulb {
    glm::vec3 pos{0.0f};
    glm::vec3 color{1.0f, 0.85f, 0.55f};
    float size = 0.9f;
    float phase = 0.0f;
    float freq = 2.0f;
    float cascadeOrder = 0.0f;  // 0..1 top-to-bottom / along wire
    bool starFlare = false;
    uint8_t channel = 0;        // 0..3 controller / marquee circuit
    uint8_t section = 0;        // 0..3 series-wired bimetallic section
    bool parallelFlasher = false;  // true for red-tipped bulbs in parallel-flasher mode
};

struct TreeClusterLight {
    glm::vec3 pos{0.0f};
    glm::vec3 linearColor{1.0f, 0.75f, 0.4f};
    float range = 48.0f;
    float phase = 0.0f;
    bool isTopper = false;
};

struct TreeFlyCorridor {
    float y = 0.0f;
    float rInner = 8.0f;
    float rOuter = 20.0f;
};

// One hardware-instanced 3D pine-needle shoot (64 bytes, divisor 1).
struct NeedleShootInstance {
    glm::vec4 row0{1, 0, 0, 0};   // affine 3x4 world transform rows (uniform scale * rot + pos)
    glm::vec4 row1{0, 1, 0, 0};
    glm::vec4 row2{0, 0, 1, 0};
    glm::vec4 style{0.5f, 0.0f, 0.5f, 0.5f};  // x: branchFrac, y: snowFlock, z: shootSeed, w: tierFrac
};

// One hardware-instanced 3D physical light bulb on a wire (80 bytes, divisor 1, desktop only).
struct BulbInstance {
    glm::vec4 row0{1, 0, 0, 0};        // affine 3x4 world transform rows (uniform scale * rot + socket-collar origin)
    glm::vec4 row1{0, 1, 0, 0};
    glm::vec4 row2{0, 0, 1, 0};
    glm::vec4 colorPhase{1, 0.85f, 0.55f, 0};  // rgb: sRGB bulb tint, w: twinkle phase
    glm::vec4 anim{2.0f, 0.0f, 0.0f, 1.0f};    // x: twinkle freq, y: cascadeOrder, z: styleCode (0..3), w: glowGain
};

struct TreeGenParams {
    std::string themeName = "random";
    std::string lightStyleName = "random";
    std::string bulbStyleName = "random";  // "floral" | "mini" | "random" (for TreeLightStyle::String)
    std::string blinkPatternName = "random";
    glm::vec3 adaptiveAccentSrgb{0.85f, 0.65f, 0.35f};
    float ornamentDensity = 1.0f;
    int targetPhotos = 56;
    bool highDetail = true;     // true on desktop, lighter geometry/counts on Pi 5
    int needleDetail = 0;       // 0 = off (Pi/cones), 1 = medium (~110k needles), 2 = high (~250k), 3 = ultra (~520k)
};

struct GeneratedTree {
    uint32_t seed = 0;
    TreeTheme theme;
    TreeTopper topper = TreeTopper::Star;
    TreeLightStyle lightStyle = TreeLightStyle::String;
    TreeBlinkPattern blinkPattern = TreeBlinkPattern::Combination;
    std::string silhouetteName;

    float baseY = -42.0f;
    float baseMinY = -50.0f;    // lowest world Y of trunk, skirt, boughs, and needle shoots (clearance ceiling for presents)
    float height = 92.0f;
    float baseRadius = 34.0f;
    float trunkBaseR = 4.2f;
    glm::vec3 topperPos{0.0f, 52.0f, 0.0f};

    prim::Geometry foliage;     // trunk, branches, layered needle fronds (gentle breeze sway)
    prim::Geometry ornaments;   // opaque/metallic/glitter baubles, finials, bells, garlands, topper, skirt
    prim::Geometry glass;       // translucent crystal icicles, glass snowflakes, mini snow globe domes

    prim::Geometry needleProto;                 // single 3D pine shoot mesh (woody twig + N tapered 3D needles)
    std::vector<NeedleShootInstance> needleShoots;
    size_t needlesPerShoot = 0;

    TreeBulbMesh bulbMeshKind = TreeBulbMesh::ClassicMini;
    prim::Geometry bulbProto;                   // physical 3D socket + glass bulb (+ floral reflector cup)
    std::vector<BulbInstance> bulbInstances;    // desktop-only hardware-instanced bulbs (empty on Pi 5)

    std::vector<TreePresent> presents;
    std::vector<TreePhotoSlot> photoSlots;
    std::vector<TreeLightBulb> bulbs;
    std::vector<TreeClusterLight> clusterLights;
    std::vector<TreeFlyCorridor> corridors;

    // Approximate canopy outer radius at world height y.
    float canopyRadiusAt(float y) const;
};

GeneratedTree generateChristmasTree(const TreeGenParams& params, std::mt19937& rng);

const char* topperName(TreeTopper t);
const char* lightStyleName(TreeLightStyle s);
const char* blinkPatternName(TreeBlinkPattern p);
bool parseBlinkPattern(const std::string& id, TreeBlinkPattern& out);

// Evaluates modern & retro light blink brightness (0..1) and retro incandescent cool-down warmth (0..1).
// Matches the GLSL implementation in kTreeBulbFS so 3D bulbs, halos, Pi billboards, and cluster lights stay in sync.
float evalTreeBlink(TreeBlinkPattern pat, float time, int channel, int section, float strandU, float phase, float freq,
                    bool parallelFlasher, float* outWarmth = nullptr);

}  // namespace it
