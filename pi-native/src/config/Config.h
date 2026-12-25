#pragma once
// Settings model mirroring the web viewer's v2.2 JSON (tunnel_config.json / tunnel_config_potato.json).
// Unknown keys (e.g. the stereo settings the Pi build drops) are preserved in `raw` so a saved file
// stays usable by index.html and the Gradio settings tab.

#include <map>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace it {

using json = nlohmann::json;

constexpr double kConfigVersion = 2.2;

// X(type, name) list of the per-mode "stateKeys" from index.html, minus the stereo keys.
#define IT_MODE_FIELDS(X)                                                                         \
    X(double, cameraSpeed) X(double, fogDensity) X(double, tunnelRadius) X(double, imageSize)     \
    X(int, tunnelRows) X(int, totalImages) X(double, rotationSpeed) X(bool, noRotation)           \
    X(int, tunnelRotation) X(int, lightCount) X(double, ambientIntensity)                         \
    X(int, gridCols) X(int, gridRows) X(double, gridSpacing) X(double, pathRandomness)            \
    X(int, gridEdgeBuffer) X(double, lightSpeed) X(double, lightIntensity)                        \
    X(std::string, lightColorMode) X(int, maxUploadsPerFrame) X(int, anisotropyLevel)             \
    X(bool, showMazeMap) X(int, mazeComplexity) X(double, mazeWalkingSpeed)                       \
    X(double, mazeTextureTiling) X(int, mazeImageCount) X(double, mazeSpotlightAngle)             \
    X(double, mazeSpotlightHeight) X(int, mazeShadowRes) X(std::string, navStyle)                 \
    X(std::string, mazeWallTexture) X(std::string, mazeFloorTexture) X(std::string, mazeCeilingTexture)     X(double, stereoEyeSep) X(double, stereoFOVBoost) X(std::string, floatingCollisions)

struct ModeSettings {
    // Defaults match the `config` object in index.html.
    double cameraSpeed = 1.0;
    double fogDensity = 0.0035;
    double tunnelRadius = 85.0;
    double imageSize = 60.0;
    int tunnelRows = 5;
    int totalImages = 20;
    double rotationSpeed = 0.1;
    bool noRotation = true;
    int tunnelRotation = 0;
    int lightCount = 15;
    double ambientIntensity = 0.5;
    int gridCols = 6;
    int gridRows = 4;
    double gridSpacing = 400.0;
    double pathRandomness = 0.3;
    int gridEdgeBuffer = 2;
    double lightSpeed = 1.0;
    double lightIntensity = 1500.0;
    std::string lightColorMode = "white";
    int maxUploadsPerFrame = 2;
    int anisotropyLevel = 1;
    bool showMazeMap = true;
    int mazeComplexity = 21;
    double mazeWalkingSpeed = 1.0;
    double mazeTextureTiling = 2.0;
    int mazeImageCount = 55;
    double mazeSpotlightAngle = 3.14159265358979 / 5.0;
    double mazeSpotlightHeight = 6.0;
    int mazeShadowRes = 1024;
    std::string navStyle = "win95";
    std::string mazeWallTexture = "Bricks003_1K-JPG";
    std::string mazeFloorTexture = "WoodFloor071_1K-PNG";
    std::string mazeCeilingTexture = "OfficeCeiling001_1K-PNG";
    double stereoEyeSep = 0.064;       // 3D SBS (desktop builds only)
    double stereoFOVBoost = 30.0;
    // Floating mode: "off" (cards pass through each other, as index.html did), "makeway" (they slide
    // apart / bump gently and never pass through) or "physics" (native: Jolt rigid bodies).
    std::string floatingCollisions = "makeway";
};

// Native-app settings (Pi and Windows), stored under globals.pi (ignored by the web viewer).
struct PiSettings {
    int frameCap = 60;                 // Pi: 30 | 60. Desktop: 30 | 60 | 120 | 0 (= unlocked, for VRR)
    int rotation = 0;                  // monitor rotation, degrees clockwise: 0 | 90 | 180 | 270
    bool randomMode = false;           // "random" display mode: cycle through the four modes
    double randomInterval = 60.0;      // seconds per mode in random mode (counted once it has loaded)
    double renderScale = 1.0;          // 3D scene resolution scale (UI stays native)
    int msaa = 0;                      // Pi: 0 | 4. Desktop: 0 | 2 | 4 | 8
    int maxTextureEdge = 1024;         // decode-time downscale limit
    int uploadBytesPerFrame = 6 * 1024 * 1024;
    std::string mazeShadows = "off";   // "off" | "nearest" | "all" (all = desktop only)
    int maxLights = 4;                 // point/spot lights evaluated per draw (caps::kMaxLightsPerDraw)
    bool normalMaps = true;
    bool roughnessMaps = false;        // maze: per-texel specular from the _Roughness map
    std::string qualityPreset = "custom";  // last preset applied from the settings panel
    std::string source;                // image source (URL or folder); the CLI --source overrides it
    std::string regenTransition = "fade";
    bool autoQuality = false;
    int textureMemoryMB = 600;         // budget used to pick per-mode texture size
    std::string localFolder;           // replaces browser upload: images loaded from this directory
    bool useLocalFolder = false;
    // Video source (IT_VIDEO builds with ffmpeg): random stills grabbed from either a folder
    // (searched recursively) or a single chosen video file as the images are needed.
    bool useVideoFolder = false;
    std::string videoFolder;
    bool useVideoFile = false;
    std::string videoFile;
    bool videoSkipEnds = true;         // avoid intros and credits
    std::string videoSkipMode = "auto";  // "auto" (tiers by length) | "custom" (minutes below)
    double videoSkipStartMin = 2.0;
    double videoSkipEndMin = 4.0;
    double videoMinLengthSec = 60.0;   // skip shorter videos (samples, trailers)
    bool videoRejectBlack = true;      // retry dark / flat frames (fades, scene cuts)
    bool videoCropLetterbox = true;    // cut off black bars
    bool videoHwAccel = true;          // NVDEC / D3D11VA / VA-API hardware decode when available
    bool videoHdrToneMap = true;       // PQ / HLG BT.2020 -> SDR BT.709 tone mapping
    bool videoKeyframeOnly = true;     // fast keyframe-only random still grab
    bool livingFrames = false;         // desktop/video: short looping video clips on hero frames
    int livingFramesCount = 3;         // number of concurrent living clips (1..6)

    // HDR rendering, post-processing & quality
    bool hdrPipeline = false;          // set true on desktop presets; optional on Pi 5
    std::string toneMap = "agx";       // "agx" | "pbr_neutral" | "aces" | "none"
    double exposure = 1.0;             // post-process exposure multiplier
    bool softShadows = false;          // rotated Poisson-disk PCF shadows (on by default on desktop)
    bool dofEnabled = false;           // desktop Floating mode depth-of-field bokeh
    double dofStrength = 0.35;

    // Artistic vision & atmosphere
    std::string moodPreset = "custom"; // "museum" | "neon" | "cinema" | "chaos" | "classic" | "custom"
    bool adaptivePalette = true;       // image-driven ambient/fog/light accent tinting
    double adaptiveStrength = 0.35;    // 0..1
    bool volumetricLights = true;      // volumetric raymarched / analytic spotlight cones
    double volumetricIntensity = 1.0;  // 0..2 volumetric shaft brightness multiplier
    int volumetricQuality = 2;         // 0 = fast analytic, 1 = raymarched, 2 = raymarched + shadowed god-rays
    bool dustMotes = true;             // atmospheric drifting dust specks catching light
    bool tunnelCurve = false;          // procedural wormhole spline bend in tunnel mode
    double tunnelCurveStrength = 0.5;  // 0..1
    bool cardBevel = false;            // subtle dark bevel rim / thin 3D slab edge (on by default on desktop)
    bool gridWave = true;              // gentle Z-wave undulation + camera turn banking
    std::string randomTransition = "fade";       // "fade" | "crossfade" | "warp" (crossfade default on desktop)
    bool audioReactive = false;        // optional system audio loopback pulse
    double audioSensitivity = 0.6;     // 0..2

    // Christmas tree mode settings
    bool includeChristmasInRandom = false;  // seasonal mode: excluded from Random mode unless opted in
    double treeRegenInterval = 90.0;        // seconds before auto-generating a brand-new procedural tree
    std::string treeTheme = "random";         // "random"|"classic"|"winter"|"jewel"|"peppermint"|"woodland"|"adaptive"
    std::string treeLightStyle = "random";    // "random"|"string"|"fairy"|"cluster"|"cascade"
    std::string treeBlinkPattern = "random";  // "random"|"combination"|"waves"|"sequential"|"slo_glo"|"chasing"|"slow_fade"|"twinkle"|"steady"|"red_tip"|"red_tip_parallel"|"thermal_flasher"|"marquee"
    double treeOrnamentDensity = 1.0;         // 0.4..1.6 ornament/garland density multiplier
    std::string treeNeedles = "off";        // "off"|"medium"|"high"|"ultra" (instanced 3D pine needles; desktop default "high")

    // UX, kiosk & screensaver
    bool showNowPlaying = false;       // subtle corner caption of the front-most image/video
    double uiScale = 1.0;              // 0.75..1.50 user UI scale multiplier
    bool multiMonitorAll = false;      // Windows /s: render across secondary monitors too
    bool webRemote = false;            // embedded LAN HTTP remote control server
    int webRemotePort = 8080;
};

// "Light FX" for floating / tunnel / grid (native builds only; stored under globals.fx, which the web
// viewer ignores). Every feature is rolled at random per light, scaled by `chaos`; `enabled = false`
// gives the classic drifting orbs. Maze mode never uses any of it.
struct FxSettings {
    bool enabled = true;            // master switch (off = classic orbs, as index.html)
    double chaos = 0.5;             // 0..1: how often lights get a model / path / emitter
    bool models = true;             // lights carry a model (teapot, lantern, ...) instead of an orb
    bool paths = true;              // varied flight paths (spirals, chases, bounces, ...)
    bool emitters = true;           // particle effects attached to lights (fire, smoke, ...)
    bool impacts = true;            // rare: projectiles knock pictures spinning or burn them
    bool spotlights = true;         // flashlight / lamp models cast a cone instead of a point
    bool shadows = true;            // spotlights cast shadows (up to maxShadowedSpots)
    bool flashes = true;            // muzzle flashes, lightning and fireworks light up pictures
    bool bloom = true;              // glow around bright pixels
    int maxParticles = 4000;
    int maxShadowedSpots = 2;
    int shadowRes = 1024;
    double impactsPerMinute = 1.0;  // upper bound on picture effects (spin-outs / burns)
    std::vector<std::string> disabledModels;
};

struct Globals {
    std::string serverPath = "images";
    std::string quality = "quarter";   // full | half | quarter
    int serverStart = 1;
    int serverEnd = 1075;
    bool showStats = false;
    bool useStereo = false;            // 3D SBS (desktop builds only; the Pi build ignores it)
    std::vector<std::string> availableTextures = {"Bricks003_1K-JPG", "OfficeCeiling001_1K-PNG",
                                                  "Tiles084_1K-PNG", "WoodFloor071_1K-PNG"};
    std::vector<std::string> imageFolders = {"transparentimages", "movieposters", "images", "AIimages"};
    PiSettings pi;
    FxSettings fx;
};

// Hardware limits per platform. The Pi values are the cuts from PI_NATIVE_PLAN.md section 3; the
// desktop values restore index.html's ranges (and a bit more where a desktop GPU allows it).
namespace caps {
#if defined(IT_DESKTOP_GL)
constexpr bool kDesktop = true;
constexpr int kMaxTunnelRows = 50;
constexpr int kMaxGridDim = 20;
constexpr int kMaxFloating = 500;
constexpr int kMaxMazeComplexity = 41;
constexpr int kMaxMazeImages = 200;
constexpr int kMaxChristmasImages = 90;
constexpr int kMaxLightCount = 20;
constexpr int kMaxLightsPerDraw = 8;
constexpr int kMaxAnisotropy = 16;
constexpr int kMaxShadowRes = 4096;
constexpr int kMaxMsaa = 8;
constexpr double kMaxRenderScale = 2.0;
constexpr int kMaxSpots = 6;
constexpr int kMaxParticles = 65536;
constexpr int kMaxShadowedSpots = 4;
constexpr int kMaxFxShadowRes = 4096;
#else
constexpr bool kDesktop = false;
constexpr int kMaxTunnelRows = 20;
constexpr int kMaxGridDim = 12;
constexpr int kMaxFloating = 150;
constexpr int kMaxMazeComplexity = 31;
constexpr int kMaxMazeImages = 120;
constexpr int kMaxChristmasImages = 44;
constexpr int kMaxLightCount = 8;
constexpr int kMaxLightsPerDraw = 4;
constexpr int kMaxAnisotropy = 4;
constexpr int kMaxShadowRes = 512;
constexpr int kMaxMsaa = 4;
constexpr double kMaxRenderScale = 1.0;
constexpr int kMaxSpots = 4;
constexpr int kMaxParticles = 4096;
constexpr int kMaxShadowedSpots = 1;
constexpr int kMaxFxShadowRes = 512;
#endif
#if defined(IT_VIDEO)
constexpr bool kVideo = true;   // video-folder image source (Windows build with ffmpeg)
#else
constexpr bool kVideo = false;
#endif
// Shader array sizes (must be >= the largest platform value above).
constexpr int kShaderLights = 8;
constexpr int kShaderSpots = 6;
}  // namespace caps

struct Config {
    std::string activeMode = "tunnel";
    Globals globals;
    std::map<std::string, ModeSettings> modes;

    // Runtime-only values (index.html does not persist these either).
    double opacity = 1.0;
    double wobbleStrength = 0.5;
    double wobbleSpeed = 0.5;

    // Merged source documents; written back on save so unknown keys survive.
    json raw = json::object();

    Config();

    static const std::vector<std::string>& modeNames();
    static ModeSettings defaultsFor(const std::string& mode);

    ModeSettings& cur() { return modes.at(activeMode); }
    const ModeSettings& cur() const { return modes.at(activeMode); }

    // Applies a v2.2 document on top of the current values (same semantics as applyConfiguration()).
    void apply(const json& doc);
    // Builds a v2.2 document from current values on top of `raw`.
    json toJson() const;
    // Clamps all values to this platform's limits (caps::).
    void clampToPlatform();
};

std::string qualityFolder(const std::string& quality);  // "" | "halfres/" | "quarterres/"

// Desktop / Pi quality presets ("low" | "medium" | "high" | "ultra" on desktop; "performance" |
// "quality" on Pi). Sets render quality only, never scene content.
bool applyQualityPreset(Config& c, const std::string& name);

// Artistic / mood presets ("museum" | "neon" | "cinema" | "chaos" | "classic"). Tunes atmosphere,
// lighting, Light FX chaos, and mode aesthetics without touching GPU quality budgets.
bool applyMoodPreset(Config& c, const std::string& name);

}  // namespace it
