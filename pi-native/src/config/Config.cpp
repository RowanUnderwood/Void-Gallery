#include "config/Config.h"

#include <algorithm>
#include <chrono>
#include <type_traits>

namespace it {

namespace {

template <class T>
void readField(const json& j, const char* key, T& out) {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return;
    try {
        if constexpr (std::is_same_v<T, bool>) {
            if (it->is_boolean()) out = it->template get<bool>();
            else if (it->is_number()) out = it->template get<double>() != 0.0;
        } else if constexpr (std::is_arithmetic_v<T>) {
            if (it->is_number()) out = static_cast<T>(it->template get<double>());
            else if (it->is_boolean()) out = static_cast<T>(it->template get<bool>());
        } else {
            out = it->template get<T>();
        }
    } catch (const std::exception&) {
        // Wrong type in the file: keep the current value.
    }
}

void readMode(const json& j, ModeSettings& m) {
#define IT_READ(type, name) readField(j, #name, m.name);
    IT_MODE_FIELDS(IT_READ)
#undef IT_READ
}

void writeMode(json& j, const ModeSettings& m) {
#define IT_WRITE(type, name) j[#name] = m.name;
    IT_MODE_FIELDS(IT_WRITE)
#undef IT_WRITE
}

void readPi(const json& j, PiSettings& p) {
    readField(j, "frameCap", p.frameCap);
    readField(j, "rotation", p.rotation);
    readField(j, "randomMode", p.randomMode);
    readField(j, "randomInterval", p.randomInterval);
    readField(j, "renderScale", p.renderScale);
    readField(j, "msaa", p.msaa);
    readField(j, "maxTextureEdge", p.maxTextureEdge);
    readField(j, "uploadBytesPerFrame", p.uploadBytesPerFrame);
    readField(j, "mazeShadows", p.mazeShadows);
    readField(j, "maxLights", p.maxLights);
    readField(j, "normalMaps", p.normalMaps);
    readField(j, "regenTransition", p.regenTransition);
    readField(j, "autoQuality", p.autoQuality);
    readField(j, "textureMemoryMB", p.textureMemoryMB);
    readField(j, "localFolder", p.localFolder);
    readField(j, "roughnessMaps", p.roughnessMaps);
    readField(j, "qualityPreset", p.qualityPreset);
    readField(j, "source", p.source);
    readField(j, "useLocalFolder", p.useLocalFolder);
    readField(j, "useVideoFolder", p.useVideoFolder);
    readField(j, "videoFolder", p.videoFolder);
    readField(j, "useVideoFile", p.useVideoFile);
    readField(j, "videoFile", p.videoFile);
    readField(j, "videoSkipEnds", p.videoSkipEnds);
    readField(j, "videoSkipMode", p.videoSkipMode);
    readField(j, "videoSkipStartMin", p.videoSkipStartMin);
    readField(j, "videoSkipEndMin", p.videoSkipEndMin);
    readField(j, "videoMinLengthSec", p.videoMinLengthSec);
    readField(j, "videoRejectBlack", p.videoRejectBlack);
    readField(j, "videoCropLetterbox", p.videoCropLetterbox);
    readField(j, "videoHwAccel", p.videoHwAccel);
    readField(j, "videoHdrToneMap", p.videoHdrToneMap);
    readField(j, "videoKeyframeOnly", p.videoKeyframeOnly);
    readField(j, "livingFrames", p.livingFrames);
    readField(j, "livingFramesCount", p.livingFramesCount);
    readField(j, "hdrPipeline", p.hdrPipeline);
    readField(j, "toneMap", p.toneMap);
    readField(j, "exposure", p.exposure);
    readField(j, "softShadows", p.softShadows);
    readField(j, "dofEnabled", p.dofEnabled);
    readField(j, "dofStrength", p.dofStrength);
    readField(j, "moodPreset", p.moodPreset);
    readField(j, "adaptivePalette", p.adaptivePalette);
    readField(j, "adaptiveStrength", p.adaptiveStrength);
    readField(j, "volumetricLights", p.volumetricLights);
    readField(j, "volumetricIntensity", p.volumetricIntensity);
    readField(j, "volumetricQuality", p.volumetricQuality);
    readField(j, "dustMotes", p.dustMotes);
    readField(j, "tunnelCurve", p.tunnelCurve);
    readField(j, "tunnelCurveStrength", p.tunnelCurveStrength);
    readField(j, "cardBevel", p.cardBevel);
    readField(j, "gridWave", p.gridWave);
    readField(j, "randomTransition", p.randomTransition);
    readField(j, "audioReactive", p.audioReactive);
    readField(j, "audioSensitivity", p.audioSensitivity);
    readField(j, "includeChristmasInRandom", p.includeChristmasInRandom);
    readField(j, "treeRegenInterval", p.treeRegenInterval);
    readField(j, "treeTheme", p.treeTheme);
    readField(j, "treeLightStyle", p.treeLightStyle);
    readField(j, "treeBlinkPattern", p.treeBlinkPattern);
    readField(j, "treeOrnamentDensity", p.treeOrnamentDensity);
    readField(j, "treeNeedles", p.treeNeedles);
    readField(j, "showNowPlaying", p.showNowPlaying);
    readField(j, "uiScale", p.uiScale);
    readField(j, "multiMonitorAll", p.multiMonitorAll);
    readField(j, "webRemote", p.webRemote);
    readField(j, "webRemotePort", p.webRemotePort);
}

void writePi(json& j, const PiSettings& p) {
    j["frameCap"] = p.frameCap;
    j["rotation"] = p.rotation;
    j["randomMode"] = p.randomMode;
    j["randomInterval"] = p.randomInterval;
    j["renderScale"] = p.renderScale;
    j["msaa"] = p.msaa;
    j["maxTextureEdge"] = p.maxTextureEdge;
    j["uploadBytesPerFrame"] = p.uploadBytesPerFrame;
    j["mazeShadows"] = p.mazeShadows;
    j["maxLights"] = p.maxLights;
    j["normalMaps"] = p.normalMaps;
    j["regenTransition"] = p.regenTransition;
    j["autoQuality"] = p.autoQuality;
    j["textureMemoryMB"] = p.textureMemoryMB;
    j["localFolder"] = p.localFolder;
    j["roughnessMaps"] = p.roughnessMaps;
    j["qualityPreset"] = p.qualityPreset;
    j["source"] = p.source;
    j["useLocalFolder"] = p.useLocalFolder;
    j["useVideoFolder"] = p.useVideoFolder;
    j["videoFolder"] = p.videoFolder;
    j["useVideoFile"] = p.useVideoFile;
    j["videoFile"] = p.videoFile;
    j["videoSkipEnds"] = p.videoSkipEnds;
    j["videoSkipMode"] = p.videoSkipMode;
    j["videoSkipStartMin"] = p.videoSkipStartMin;
    j["videoSkipEndMin"] = p.videoSkipEndMin;
    j["videoMinLengthSec"] = p.videoMinLengthSec;
    j["videoRejectBlack"] = p.videoRejectBlack;
    j["videoCropLetterbox"] = p.videoCropLetterbox;
    j["videoHwAccel"] = p.videoHwAccel;
    j["videoHdrToneMap"] = p.videoHdrToneMap;
    j["videoKeyframeOnly"] = p.videoKeyframeOnly;
    j["livingFrames"] = p.livingFrames;
    j["livingFramesCount"] = p.livingFramesCount;
    j["hdrPipeline"] = p.hdrPipeline;
    j["toneMap"] = p.toneMap;
    j["exposure"] = p.exposure;
    j["softShadows"] = p.softShadows;
    j["dofEnabled"] = p.dofEnabled;
    j["dofStrength"] = p.dofStrength;
    j["moodPreset"] = p.moodPreset;
    j["adaptivePalette"] = p.adaptivePalette;
    j["adaptiveStrength"] = p.adaptiveStrength;
    j["volumetricLights"] = p.volumetricLights;
    j["volumetricIntensity"] = p.volumetricIntensity;
    j["volumetricQuality"] = p.volumetricQuality;
    j["dustMotes"] = p.dustMotes;
    j["tunnelCurve"] = p.tunnelCurve;
    j["tunnelCurveStrength"] = p.tunnelCurveStrength;
    j["cardBevel"] = p.cardBevel;
    j["gridWave"] = p.gridWave;
    j["randomTransition"] = p.randomTransition;
    j["audioReactive"] = p.audioReactive;
    j["audioSensitivity"] = p.audioSensitivity;
    j["includeChristmasInRandom"] = p.includeChristmasInRandom;
    j["treeRegenInterval"] = p.treeRegenInterval;
    j["treeTheme"] = p.treeTheme;
    j["treeLightStyle"] = p.treeLightStyle;
    j["treeBlinkPattern"] = p.treeBlinkPattern;
    j["treeOrnamentDensity"] = p.treeOrnamentDensity;
    j["treeNeedles"] = p.treeNeedles;
    j["showNowPlaying"] = p.showNowPlaying;
    j["uiScale"] = p.uiScale;
    j["multiMonitorAll"] = p.multiMonitorAll;
    j["webRemote"] = p.webRemote;
    j["webRemotePort"] = p.webRemotePort;
}

#define IT_FX_FIELDS(X)                                                                                   \
    X(enabled) X(chaos) X(models) X(paths) X(emitters) X(impacts) X(spotlights) X(shadows) X(flashes)     \
    X(bloom) X(maxParticles) X(maxShadowedSpots) X(shadowRes) X(impactsPerMinute) X(disabledModels)

void readFx(const json& j, FxSettings& f) {
#define IT_READ_FX(name) readField(j, #name, f.name);
    IT_FX_FIELDS(IT_READ_FX)
#undef IT_READ_FX
}

void writeFx(json& j, const FxSettings& f) {
#define IT_WRITE_FX(name) j[#name] = f.name;
    IT_FX_FIELDS(IT_WRITE_FX)
#undef IT_WRITE_FX
}

int clampOdd(int v, int lo, int hi) {
    v = std::clamp(v, lo, hi);
    if (v % 2 == 0) v = (v + 1 <= hi) ? v + 1 : v - 1;
    return v;
}

}  // namespace

const std::vector<std::string>& Config::modeNames() {
    static const std::vector<std::string> names = {"floating", "tunnel", "grid", "maze", "Christmas"};
    return names;
}

// Per-mode defaults copied from `modeStore` in index.html.
ModeSettings Config::defaultsFor(const std::string& mode) {
    ModeSettings m;
    if (mode == "floating") {
        m.stereoEyeSep = 0.5;
        m.noRotation = false;
        m.lightCount = 15;
        m.anisotropyLevel = 1;
    } else if (mode == "tunnel") {
        m.stereoEyeSep = 0.1;
        m.stereoFOVBoost = 50;
        m.fogDensity = 0.0025;
        m.tunnelRows = 10;
        m.totalImages = 10;
        m.tunnelRotation = 270;
        m.lightCount = 2;
        m.ambientIntensity = 0.2;
        m.lightSpeed = 5.0;
        m.lightIntensity = 800;
        m.lightColorMode = "random";
        m.maxUploadsPerFrame = 1;
        m.anisotropyLevel = 4;
    } else if (mode == "grid") {
        m.stereoEyeSep = 0.8;
        m.cameraSpeed = 1.5;
        m.fogDensity = 0.0015;
        m.imageSize = 50;
        m.rotationSpeed = 0.0;
        m.lightCount = 5;
        m.gridCols = 8;
        m.gridRows = 6;
        m.gridSpacing = 300;
        m.pathRandomness = 0.5;
        m.lightSpeed = 2.0;
        m.maxUploadsPerFrame = 4;
        m.anisotropyLevel = 4;
    } else if (mode == "maze") {
        m.stereoEyeSep = 0.5;
        m.fogDensity = 0.012;
        m.imageSize = 40;
        m.rotationSpeed = 0.0;
        m.lightCount = 0;
        m.ambientIntensity = 0.08;
        m.lightIntensity = 800;
        m.maxUploadsPerFrame = 1;
        m.anisotropyLevel = 4;
        m.mazeShadowRes = 512;
    } else if (mode == "Christmas") {
        m.stereoEyeSep = 0.25;
        m.cameraSpeed = 1.0;
        m.fogDensity = 0.0020;
        m.totalImages = caps::kDesktop ? 56 : 32;
        m.ambientIntensity = 0.16;
        m.lightIntensity = 1200;
        m.lightColorMode = "adaptive";
        m.maxUploadsPerFrame = 2;
        m.anisotropyLevel = 4;
    }
    return m;
}

Config::Config() {
    for (const auto& name : modeNames()) modes[name] = defaultsFor(name);
    if (caps::kDesktop) {
        auto& pi = globals.pi;
        pi.frameCap = 60;
        pi.maxLights = caps::kMaxLightsPerDraw;
        pi.uploadBytesPerFrame = 32 * 1024 * 1024;
        pi.textureMemoryMB = 4096;
        pi.hdrPipeline = true;
        pi.softShadows = true;
        pi.cardBevel = true;
        pi.randomTransition = "crossfade";
        pi.treeNeedles = "high";
        pi.qualityPreset = "ultra";  // tuned on RTX 5090 / RTX Spark; pick a lower preset for weaker GPUs
        applyQualityPreset(*this, pi.qualityPreset);
    } else {
        // The kiosk default is the 30 fps "quality" preset (Light FX on); "performance" is 60 fps.
        globals.pi.qualityPreset = "quality";
        applyQualityPreset(*this, globals.pi.qualityPreset);
    }
}

bool applyQualityPreset(Config& c, const std::string& name) {
    auto& pi = c.globals.pi;
    auto& fx = c.globals.fx;
    if (!caps::kDesktop) {
        // Raspberry Pi 5. "performance": 60 fps direct scanout, Light FX off.
        // "quality": 30 fps direct scanout with cached maze shadows, volumetric cones, dust motes,
        // adaptive palette, and Light FX. Offscreen HDR/bloom add ~15-20 ms on VideoCore VII so they
        // stay off in presets (still toggleable manually in Settings).
        const bool quality = name == "quality";
        if (!quality && name != "performance") return false;
        pi.frameCap = quality ? 30 : 60;
        pi.renderScale = 1.0;  // < 1 is slower on the Pi (measured)
        pi.msaa = 0;
        pi.mazeShadows = quality ? "nearest" : "off";
        pi.maxLights = 4;
        pi.normalMaps = true;
        pi.maxTextureEdge = 1024;
        pi.hdrPipeline = false;
        pi.softShadows = false;
        pi.cardBevel = false;
        pi.volumetricLights = quality;
        pi.volumetricQuality = 0;
        pi.dustMotes = quality;
        pi.dofEnabled = false;
        for (auto& [mode, m] : c.modes) m.mazeShadowRes = 512;
        fx.enabled = quality;
        fx.models = fx.paths = fx.emitters = fx.impacts = fx.flashes = fx.spotlights = true;
        fx.maxParticles = 1500;
        fx.shadows = true;
        fx.maxShadowedSpots = quality ? 1 : 0;
        fx.shadowRes = 512;
        fx.bloom = false;
        pi.qualityPreset = name;
        return true;
    }
    struct Preset {
        const char* name;
        double renderScale;
        int msaa;
        const char* shadows;
        int shadowRes;
        int lightsPerDraw;
        bool roughness;
        int textureEdge;
        int anisotropy;
        const char* images;  // server folder resolution: quarter | half | full
        // Light FX budgets (render cost only; chaos and the feature switches are left alone,
        // except that low drops the particle effects)
        int particles;
        int shadowedSpots;
        int fxShadowRes;
        bool bloom;
        bool hdr;
        bool softShadows;
        int volQuality;
    };
    // ultra = every quality setting at its maximum. Measured on the dev machine (RTX 5090, 3840x2160,
    // vsync off): worst GPU p99 1.4 ms per frame, and 4 ms with every content limit maxed + 3D SBS,
    // i.e. far above 60 fps. Lower presets are for weaker GPUs / integrated graphics.
    static const Preset presets[] = {
        {"low", 0.75, 0, "off", 1024, 4, false, 1024, 4, "quarter", 0, 0, 512, false, false, false, 0},
        {"medium", 1.0, 2, "nearest", 1024, 6, false, 1024, 8, "half", 4000, 0, 1024, true, true, true, 1},
        {"high", 1.0, 4, "all", 2048, 8, true, 2048, 16, "half", 12000, 2, 1024, true, true, true, 2},
        {"ultra", 2.0, 8, "all", 4096, 8, true, 4096, 16, "full", 32000, 4, 2048, true, true, true, 2},
    };
    for (const auto& p : presets) {
        if (name != p.name) continue;
        pi.renderScale = p.renderScale;
        pi.msaa = p.msaa;
        pi.mazeShadows = p.shadows;
        pi.maxLights = p.lightsPerDraw;
        pi.normalMaps = true;
        pi.roughnessMaps = p.roughness;
        pi.maxTextureEdge = p.textureEdge;
        pi.hdrPipeline = p.hdr;
        pi.softShadows = p.softShadows;
        pi.volumetricQuality = p.volQuality;
        c.globals.quality = p.images;
        fx.emitters = p.particles > 0;
        if (p.particles > 0) fx.maxParticles = p.particles;
        fx.maxShadowedSpots = p.shadowedSpots;
        fx.shadowRes = p.fxShadowRes;
        fx.bloom = p.bloom;
        for (auto& [mode, m] : c.modes) {
            m.anisotropyLevel = p.anisotropy;
            m.mazeShadowRes = p.shadowRes;
        }
        pi.qualityPreset = name;
        return true;
    }
    return false;
}

bool applyMoodPreset(Config& c, const std::string& name) {
    auto& pi = c.globals.pi;
    auto& fx = c.globals.fx;
    if (name == "museum") {
        pi.adaptivePalette = true;
        pi.adaptiveStrength = 0.25;
        pi.volumetricLights = true;
        pi.dustMotes = true;
        pi.tunnelCurve = false;
        pi.cardBevel = true;
        pi.gridWave = false;
        pi.toneMap = "pbr_neutral";
        pi.exposure = 1.05;
        pi.randomTransition = "crossfade";
        pi.regenTransition = "fade";
        fx.enabled = true;
        fx.chaos = 0.2;
        fx.impacts = false;
        c.modes["maze"].navStyle = "curator";
        c.modes["maze"].ambientIntensity = 0.12;
        c.modes["maze"].lightColorMode = "white";
        c.modes["floating"].lightColorMode = "white";
        c.modes["tunnel"].lightColorMode = "adaptive";
        c.modes["grid"].lightColorMode = "white";
    } else if (name == "neon") {
        pi.adaptivePalette = true;
        pi.adaptiveStrength = 0.5;
        pi.volumetricLights = true;
        pi.dustMotes = true;
        pi.tunnelCurve = true;
        pi.tunnelCurveStrength = 0.65;
        pi.cardBevel = true;
        pi.gridWave = true;
        pi.toneMap = "agx";
        pi.exposure = 1.15;
        pi.randomTransition = "warp";
        pi.regenTransition = "warp";
        fx.enabled = true;
        fx.chaos = 0.7;
        fx.impacts = true;
        for (auto& [k, m] : c.modes) m.lightColorMode = "random";
        c.modes["maze"].navStyle = "modern";
    } else if (name == "cinema") {
        pi.adaptivePalette = true;
        pi.adaptiveStrength = 0.45;
        pi.volumetricLights = true;
        pi.dustMotes = true;
        pi.tunnelCurve = true;
        pi.tunnelCurveStrength = 0.35;
        pi.cardBevel = true;
        pi.gridWave = true;
        pi.dofEnabled = caps::kDesktop;
        pi.dofStrength = 0.3;
        pi.toneMap = "agx";
        pi.exposure = 1.0;
        pi.randomTransition = "crossfade";
        pi.regenTransition = "fade";
        fx.enabled = true;
        fx.chaos = 0.3;
        fx.impacts = false;
        for (auto& [k, m] : c.modes) m.lightColorMode = "adaptive";
        c.modes["maze"].navStyle = "curator";
    } else if (name == "chaos") {
        pi.adaptivePalette = true;
        pi.adaptiveStrength = 0.4;
        pi.volumetricLights = true;
        pi.dustMotes = true;
        pi.tunnelCurve = true;
        pi.tunnelCurveStrength = 0.8;
        pi.cardBevel = true;
        pi.gridWave = true;
        pi.toneMap = "aces";
        pi.exposure = 1.1;
        pi.randomTransition = "warp";
        pi.regenTransition = "warp";
        fx.enabled = true;
        fx.chaos = 0.95;
        fx.models = fx.paths = fx.emitters = fx.impacts = fx.flashes = fx.spotlights = true;
        fx.impactsPerMinute = 6.0;
        c.modes["floating"].floatingCollisions = "physics";
        for (auto& [k, m] : c.modes) m.lightColorMode = "random";
    } else if (name == "classic") {
        pi.adaptivePalette = false;
        pi.volumetricLights = false;
        pi.dustMotes = false;
        pi.tunnelCurve = false;
        pi.cardBevel = false;
        pi.gridWave = false;
        pi.dofEnabled = false;
        pi.toneMap = "pbr_neutral";
        pi.exposure = 1.0;
        pi.randomTransition = "fade";
        pi.regenTransition = "fade";
        fx.enabled = false;
        c.modes["maze"].navStyle = "win95";
        c.modes["floating"].lightColorMode = "white";
        c.modes["tunnel"].lightColorMode = "random";
        c.modes["grid"].lightColorMode = "white";
        c.modes["maze"].lightColorMode = "white";
    } else {
        return false;
    }
    pi.moodPreset = name;
    return true;
}

void Config::apply(const json& doc) {
    if (!doc.is_object()) return;
    if (auto g = doc.find("globals"); g != doc.end() && g->is_object()) {
        readField(*g, "serverPath", globals.serverPath);
        readField(*g, "quality", globals.quality);
        readField(*g, "serverStart", globals.serverStart);
        readField(*g, "serverEnd", globals.serverEnd);
        readField(*g, "showStats", globals.showStats);
        readField(*g, "useStereo", globals.useStereo);
        readField(*g, "availableTextures", globals.availableTextures);
        readField(*g, "imageFolders", globals.imageFolders);
        if (auto p = g->find("pi"); p != g->end() && p->is_object()) readPi(*p, globals.pi);
        if (auto f = g->find("fx"); f != g->end() && f->is_object()) readFx(*f, globals.fx);
    }
    if (auto ms = doc.find("modes"); ms != doc.end() && ms->is_object()) {
        for (auto it = ms->begin(); it != ms->end(); ++it) {
            auto mode = modes.find(it.key());
            if (mode != modes.end() && it->is_object()) readMode(*it, mode->second);
        }
    }
    if (auto am = doc.find("activeMode"); am != doc.end() && am->is_string()) {
        const std::string m = am->get<std::string>();
        if (modes.count(m)) activeMode = m;
    }
    raw.merge_patch(doc);
}

json Config::toJson() const {
    json j = raw.is_object() ? raw : json::object();
    j["version"] = kConfigVersion;
    j["savedAt"] = std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                       .count();
    j["activeMode"] = activeMode;

    json& g = j["globals"];
    if (!g.is_object()) g = json::object();
    g["serverPath"] = globals.serverPath;
    g["quality"] = globals.quality;
    g["serverStart"] = globals.serverStart;
    g["serverEnd"] = globals.serverEnd;
    g["showStats"] = globals.showStats;
    g["useStereo"] = globals.useStereo;
    g["availableTextures"] = globals.availableTextures;
    g["imageFolders"] = globals.imageFolders;
    json& p = g["pi"];
    if (!p.is_object()) p = json::object();
    writePi(p, globals.pi);
    json& f = g["fx"];
    if (!f.is_object()) f = json::object();
    writeFx(f, globals.fx);

    json& ms = j["modes"];
    if (!ms.is_object()) ms = json::object();
    for (const auto& [name, m] : modes) {
        json& mj = ms[name];
        if (!mj.is_object()) mj = json::object();
        writeMode(mj, m);
    }
    return j;
}

void Config::clampToPlatform() {
    for (auto& [name, m] : modes) {
        m.tunnelRows = std::clamp(m.tunnelRows, 1, caps::kMaxTunnelRows);
        m.gridCols = std::clamp(m.gridCols, 2, caps::kMaxGridDim);
        m.gridRows = std::clamp(m.gridRows, 2, caps::kMaxGridDim);
        m.totalImages = std::clamp(m.totalImages, 1, caps::kMaxFloating);
        m.mazeComplexity = clampOdd(m.mazeComplexity, 11, caps::kMaxMazeComplexity);
        m.mazeImageCount = std::clamp(m.mazeImageCount, 0, caps::kMaxMazeImages);
        m.lightCount = std::clamp(m.lightCount, 0, caps::kMaxLightCount);
        m.anisotropyLevel = std::clamp(m.anisotropyLevel, 1, caps::kMaxAnisotropy);
        int res = 256;  // power of two in [256, kMaxShadowRes]
        while (res < m.mazeShadowRes && res < caps::kMaxShadowRes) res *= 2;
        m.mazeShadowRes = res;
        m.stereoEyeSep = std::clamp(m.stereoEyeSep, 0.0, 2.0);
        m.stereoFOVBoost = std::clamp(m.stereoFOVBoost, 0.0, 80.0);
        m.maxUploadsPerFrame = std::clamp(m.maxUploadsPerFrame, 1, 20);
        m.tunnelRotation = ((m.tunnelRotation % 360) + 360) % 360 / 90 * 90;
        m.mazeWalkingSpeed = std::clamp(m.mazeWalkingSpeed, 0.1, 5.0);
        if (m.navStyle != "win95" && m.navStyle != "modern" && m.navStyle != "curator") m.navStyle = "win95";
        if (m.floatingCollisions != "off" && m.floatingCollisions != "makeway" && m.floatingCollisions != "physics")
            m.floatingCollisions = "makeway";
        if (m.lightColorMode != "white" && m.lightColorMode != "random" && m.lightColorMode != "adaptive")
            m.lightColorMode = "white";
    }
    auto& pi = globals.pi;
    if (caps::kDesktop) {
        pi.frameCap = pi.frameCap <= 0 ? 0 : pi.frameCap <= 30 ? 30 : pi.frameCap <= 60 ? 60 : 120;
    } else {
        pi.frameCap = pi.frameCap <= 30 ? 30 : 60;
    }
    pi.rotation = ((pi.rotation % 360) + 360) % 360 / 90 * 90;
    pi.randomInterval = std::clamp(pi.randomInterval, 10.0, 3600.0);
    pi.renderScale = std::clamp(pi.renderScale, 0.5, caps::kMaxRenderScale);
    pi.msaa = pi.msaa >= 8 ? 8 : pi.msaa >= 4 ? 4 : pi.msaa >= 2 ? 2 : 0;
    pi.msaa = std::min(pi.msaa, caps::kMaxMsaa);
    pi.maxTextureEdge = std::clamp(pi.maxTextureEdge, 128, caps::kDesktop ? 4096 : 2048);
    pi.uploadBytesPerFrame =
        std::clamp(pi.uploadBytesPerFrame, 256 * 1024, caps::kDesktop ? 128 * 1024 * 1024 : 32 * 1024 * 1024);
    pi.maxLights = std::clamp(pi.maxLights, 0, caps::kMaxLightsPerDraw);
    pi.textureMemoryMB = std::clamp(pi.textureMemoryMB, 128, caps::kDesktop ? 16384 : 2048);
    if (pi.mazeShadows != "off" && pi.mazeShadows != "nearest" && pi.mazeShadows != "all") pi.mazeShadows = "off";
    if (!caps::kDesktop && pi.mazeShadows == "all") pi.mazeShadows = "nearest";
    if (pi.regenTransition != "fade" && pi.regenTransition != "cut" && pi.regenTransition != "flip" &&
        pi.regenTransition != "warp")
        pi.regenTransition = "fade";
    if (!caps::kDesktop) {
        if (pi.regenTransition == "flip") pi.regenTransition = "fade";
        pi.roughnessMaps = false;
        pi.dofEnabled = false;
        // useStereo is left as-is; the GLES renderer ignores it.
    }
    if (pi.toneMap != "agx" && pi.toneMap != "pbr_neutral" && pi.toneMap != "aces" && pi.toneMap != "none")
        pi.toneMap = "agx";
    pi.exposure = std::clamp(pi.exposure, 0.25, 3.0);
    pi.dofStrength = std::clamp(pi.dofStrength, 0.0, 1.0);
    pi.adaptiveStrength = std::clamp(pi.adaptiveStrength, 0.0, 1.0);
    pi.volumetricIntensity = std::clamp(pi.volumetricIntensity, 0.0, 2.0);
    pi.volumetricQuality = std::clamp(pi.volumetricQuality, 0, caps::kDesktop ? 2 : 1);
    pi.uiScale = std::clamp(pi.uiScale, 0.75, 1.5);
    pi.tunnelCurveStrength = std::clamp(pi.tunnelCurveStrength, 0.0, 1.0);
    pi.audioSensitivity = std::clamp(pi.audioSensitivity, 0.0, 2.0);
    pi.treeRegenInterval = std::clamp(pi.treeRegenInterval, 20.0, 600.0);
    if (pi.treeTheme != "random" && pi.treeTheme != "classic" && pi.treeTheme != "winter" &&
        pi.treeTheme != "jewel" && pi.treeTheme != "peppermint" && pi.treeTheme != "woodland" &&
        pi.treeTheme != "adaptive")
        pi.treeTheme = "random";
    if (pi.treeLightStyle != "random" && pi.treeLightStyle != "string" && pi.treeLightStyle != "fairy" &&
        pi.treeLightStyle != "cluster" && pi.treeLightStyle != "cascade")
        pi.treeLightStyle = "random";
    if (pi.treeBlinkPattern != "random" && pi.treeBlinkPattern != "combination" && pi.treeBlinkPattern != "waves" &&
        pi.treeBlinkPattern != "sequential" && pi.treeBlinkPattern != "slo_glo" && pi.treeBlinkPattern != "chasing" &&
        pi.treeBlinkPattern != "slow_fade" && pi.treeBlinkPattern != "twinkle" && pi.treeBlinkPattern != "steady" &&
        pi.treeBlinkPattern != "red_tip" && pi.treeBlinkPattern != "red_tip_parallel" &&
        pi.treeBlinkPattern != "thermal_flasher" && pi.treeBlinkPattern != "marquee")
        pi.treeBlinkPattern = "random";
    pi.treeOrnamentDensity = std::clamp(pi.treeOrnamentDensity, 0.4, 1.6);
    if (pi.treeNeedles != "off" && pi.treeNeedles != "medium" && pi.treeNeedles != "high" && pi.treeNeedles != "ultra")
        pi.treeNeedles = caps::kDesktop ? "high" : "off";
    if (!caps::kDesktop) pi.treeNeedles = "off";
    if (pi.randomTransition != "fade" && pi.randomTransition != "crossfade" && pi.randomTransition != "warp")
        pi.randomTransition = "crossfade";
    pi.livingFramesCount = std::clamp(pi.livingFramesCount, 1, 6);
    if (!caps::kVideo || !caps::kDesktop) pi.livingFrames = false;
    pi.webRemotePort = std::clamp(pi.webRemotePort, 1024, 65535);
    if (pi.videoSkipMode != "auto" && pi.videoSkipMode != "custom") pi.videoSkipMode = "auto";
    pi.videoSkipStartMin = std::clamp(pi.videoSkipStartMin, 0.0, 30.0);
    pi.videoSkipEndMin = std::clamp(pi.videoSkipEndMin, 0.0, 30.0);
    pi.videoMinLengthSec = std::clamp(pi.videoMinLengthSec, 0.0, 600.0);
    if (!caps::kVideo) {
        pi.useVideoFolder = false;  // kept in the file, but this build can't decode video
        pi.useVideoFile = false;
    }
    if (pi.useVideoFile) {
        pi.useVideoFolder = false;
        pi.useLocalFolder = false;
    } else if (pi.useVideoFolder) {
        pi.useLocalFolder = false;
    }
    auto& fx = globals.fx;
    fx.chaos = std::clamp(fx.chaos, 0.0, 1.0);
    fx.maxParticles = std::clamp(fx.maxParticles, 0, caps::kMaxParticles);
    fx.maxShadowedSpots = std::clamp(fx.maxShadowedSpots, 0, caps::kMaxShadowedSpots);
    {
        int res = 256;  // power of two in [256, kMaxFxShadowRes]
        while (res < fx.shadowRes && res < caps::kMaxFxShadowRes) res *= 2;
        fx.shadowRes = res;
    }
    fx.impactsPerMinute = std::clamp(fx.impactsPerMinute, 0.0, 60.0);
    if (globals.quality != "full" && globals.quality != "half" && globals.quality != "quarter")
        globals.quality = "quarter";
    globals.serverStart = std::max(1, globals.serverStart);
    globals.serverEnd = std::max(globals.serverStart, globals.serverEnd);
}

std::string qualityFolder(const std::string& quality) {
    if (quality == "half") return "halfres/";
    if (quality == "quarter") return "quarterres/";
    return "";
}

}  // namespace it
