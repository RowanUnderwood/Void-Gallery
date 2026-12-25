#include "App.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>

#include <stb_image_write.h>  // implementation in main.cpp

#include "assets/VideoFrameUtil.h"
#include "assets/VideoIndex.h"
#include "fx/Models.h"
#include "modes/ChristmasMode.h"
#include "modes/FloatingMode.h"
#include "modes/GridMode.h"
#include "modes/MazeMode.h"
#include "modes/TunnelMode.h"
#include "platform/Platform.h"

#if defined(IT_VIDEO)
#include "assets/VideoSource.h"
#endif
#if defined(IT_WINDOWS)
#include <SDL_syswm.h>
#endif

namespace fs = std::filesystem;

namespace it {

namespace {

double seconds(uint64_t ticks) { return static_cast<double>(ticks) / SDL_GetPerformanceFrequency(); }

bool isImageFile(const std::string& p) {
    std::string ext = p.substr(p.find_last_of('.') == std::string::npos ? p.size() : p.find_last_of('.'));
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    return ext == ".webp" || ext == ".png" || ext == ".jpg" || ext == ".jpeg";
}

}  // namespace

// ============================================================================ startup / shutdown
int App::run(const AppOptions& opts) {
    opts_ = opts;
    if (opts_.cacheDir.empty()) opts_.cacheDir = platform::cacheDir();
    if (opts_.configDir.empty()) opts_.configDir = platform::configDir();
    overridePath_ = opts_.configDir + "/config.json";
    const char* dbg = std::getenv("IT_GL_DEBUG");
    glDebug_ = dbg && *dbg;
    if (opts_.decodeThreads <= 0) {
        const int hw = static_cast<int>(std::thread::hardware_concurrency());
        opts_.decodeThreads = caps::kDesktop ? std::clamp(hw - 2, 2, 8) : 3;
    }
    if (opts_.saver == SaverMode::Run && !platform::acquireSingleInstance()) return 0;

    loadConfig(true);
    std::printf("[app] source %s, cache %s, config %s\n", sourceSpec_.empty() ? "(none)" : sourceSpec_.c_str(),
                opts_.cacheDir.c_str(), overridePath_.c_str());
    if (!opts_.reelPath.empty()) {
        cfg_.globals.pi.randomMode = false;
        cfg_.activeMode = "Christmas";
        cfg_.globals.showStats = false;
        cfg_.globals.pi.showNowPlaying = false;
        cfg_.globals.useStereo = false;
        cfg_.globals.pi.webRemote = false;
        cfg_.globals.pi.audioReactive = false;
        cfg_.globals.pi.rotation = 0;
        cfg_.globals.pi.autoQuality = false;
        cfg_.globals.pi.frameCap = 0;  // run uncapped while piping fixed-dt frames to ffmpeg
        opts_.windowed = true;
    }
    if (!opts_.benchMode.empty()) {
        cfg_.globals.pi.randomMode = false;  // benchmark exactly the requested mode
        if (cfg_.modes.count(opts_.benchMode)) cfg_.activeMode = opts_.benchMode;
        else std::fprintf(stderr, "[app] unknown bench mode '%s'\n", opts_.benchMode.c_str());
    }
    // Random mode on a video folder starts in the maze: it shows few images at a time, so the
    // frame reserve fills up before a hungry mode (grid) needs it.
    if (caps::kVideo && opts_.benchMode.empty() && cfg_.globals.pi.randomMode && cfg_.globals.pi.useVideoFolder &&
        !cfg_.globals.pi.videoFolder.empty())
        cfg_.activeMode = "maze";
    if (opts_.saver == SaverMode::Preview) {  // the control-panel preview is ~150 px wide: keep it cheap
        auto& pi = cfg_.globals.pi;
        pi.renderScale = 1.0;
        pi.msaa = 0;
        pi.mazeShadows = "off";
        pi.frameCap = 30;
        pi.hdrPipeline = false;
        pi.volumetricLights = false;
        pi.dustMotes = false;
        pi.dofEnabled = false;
        pi.livingFrames = false;
        pi.webRemote = false;
        pi.audioReactive = false;
        cfg_.globals.fx.bloom = false;
        cfg_.globals.fx.maxShadowedSpots = 0;
        cfg_.globals.showStats = false;
        cfg_.globals.useStereo = false;
    }
    if (opts_.webRemotePort >= 0 && opts_.saver != SaverMode::Preview) {
        cfg_.globals.pi.webRemote = true;
        if (opts_.webRemotePort > 0) cfg_.globals.pi.webRemotePort = opts_.webRemotePort;
    }
    if (opts_.saver == SaverMode::Config) ui_.settingsVisible = true;

    if (!initWindow()) {
        platform::showError("Image Tunnel", std::string("Could not create an OpenGL window: ") + SDL_GetError());
        return 1;
    }

    gfx_ = std::make_unique<Renderer>();
    if (!gfx_->init()) {
        platform::showError("Image Tunnel", "Shader setup failed (see the console build for details).");
        shutdown();
        return 1;
    }
    target_ = std::make_unique<gl::SceneTarget>();
    if (!ui_.init(window_, gl_, std::min(screenW_, screenH_), caps::kDesktop ? "#version 330" : "#version 300 es",
                  static_cast<float>(cfg_.globals.pi.uiScale))) {
        std::fprintf(stderr, "[app] ImGui init failed\n");
        shutdown();
        return 1;
    }

    loader_ = std::make_unique<AsyncLoader>(opts_.decodeThreads);
    streamer_ = std::make_unique<TextureStreamer>(*loader_);
    thermal_ = std::make_unique<ThermalMonitor>();
    gpuTimer_ = std::make_unique<GpuTimer>();
    living_ = std::make_unique<LivingFrames>();
    ctx_.reset(new ModeContext{cfg_, *streamer_, *loader_, source_, *gfx_, cam_, lights_});
    ctx_->living = living_.get();
    ctx_->target = target_.get();
    modes_["floating"] = std::make_unique<FloatingMode>(*ctx_);
    modes_["tunnel"] = std::make_unique<TunnelMode>(*ctx_);
    modes_["grid"] = std::make_unique<GridMode>(*ctx_);
    auto maze = std::make_unique<MazeMode>(*ctx_);
    maze_ = maze.get();
    modes_["maze"] = std::move(maze);
    auto christmas = std::make_unique<ChristmasMode>(*ctx_);
    christmas_ = christmas.get();
    modes_["Christmas"] = std::move(christmas);

    applySwapInterval();
    remote_.configure(cfg_.globals.pi.webRemote && opts_.saver != SaverMode::Preview, cfg_.globals.pi.webRemotePort);
    audio_.setEnabled(cfg_.globals.pi.audioReactive && opts_.saver != SaverMode::Preview);
    mode_ = modes_.at(cfg_.activeMode).get();
    loadSequence();  // builds the active mode once the image list is known
    if (!opts_.reelPath.empty()) initReel();
    cursorShown_ = opts_.saver == SaverMode::Config || (opts_.windowed && opts_.saver == SaverMode::None);
    SDL_ShowCursor(cursorShown_ ? SDL_ENABLE : SDL_DISABLE);

    lastFrame_ = SDL_GetPerformanceCounter();
    while (running_) frame();

    if (!opts_.reelPath.empty()) {
        cfg_.globals.pi.randomMode = false;
        cfg_.activeMode = "Christmas";
        cfg_.globals.showStats = false;
        cfg_.globals.pi.showNowPlaying = false;
        cfg_.globals.useStereo = false;
        cfg_.globals.pi.webRemote = false;
        cfg_.globals.pi.audioReactive = false;
        cfg_.globals.pi.rotation = 0;
        cfg_.globals.pi.autoQuality = false;
        cfg_.globals.pi.frameCap = 0;  // run uncapped while piping fixed-dt frames to ffmpeg
        opts_.windowed = true;
    }
    if (!opts_.benchMode.empty()) {
        if (mode_) std::printf("[bench] %s\n", mode_->status().c_str());
        benchPassed_ = bench_.finish(opts_.benchCsv);
        exitCode_ = benchPassed_ ? 0 : kExitBenchFail;
    }
    shutdown();
    return exitCode_;
}

bool App::initWindow() {
#if defined(IT_DESKTOP_GL)
    // Real pixels on 4K / scaled desktops, and don't minimise the fullscreen window on focus loss.
    platform::enableHighDpi();
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
    SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
    if (opts_.saver == SaverMode::Preview) SDL_SetHint(SDL_HINT_VIDEO_FOREIGN_WINDOW_OPENGL, "1");
#else
    // KMSDRM only accepts swap interval 0/1. For a 30 fps cap, make SwapWindow block until the flip
    // completes so its return time marks the vblank that frame() paces from.
    if (cfg_.globals.pi.frameCap == 30) SDL_SetHint(SDL_HINT_VIDEO_DOUBLE_BUFFER, "1");
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        std::fprintf(stderr, "[app] SDL_Init: %s\n", SDL_GetError());
        return false;
    }
    std::printf("[app] SDL video driver: %s\n", SDL_GetCurrentVideoDriver());

#if defined(IT_DESKTOP_GL)
    struct Ver { int major, minor; };
    const Ver versions[] = {{4, 6}, {4, 3}};
    const int profile = SDL_GL_CONTEXT_PROFILE_CORE;
#else
    struct Ver { int major, minor; };
    const Ver versions[] = {{3, 1}, {3, 0}};
    const int profile = SDL_GL_CONTEXT_PROFILE_ES;
#endif
    SDL_Rect primary{0, 0, opts_.width, opts_.height};
    SDL_GetDisplayBounds(0, &primary);

    for (const Ver& v : versions) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, profile);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, v.major);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, v.minor);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);

        if (opts_.saver == SaverMode::Preview) {
            if (!previewChild_) previewChild_ = platform::createPreviewChild(opts_.previewParent);
            if (!previewChild_) return false;
            window_ = SDL_CreateWindowFrom(previewChild_);
        } else if (opts_.saver == SaverMode::Run ||
                   (!opts_.windowed && caps::kDesktop && opts_.saver != SaverMode::Config)) {
            if (opts_.saver == SaverMode::Run && cfg_.globals.pi.multiMonitorAll && SDL_GetNumVideoDisplays() > 1) {
                // Span across all monitors in multi-monitor screensaver mode.
                int minX = primary.x, minY = primary.y;
                int maxX = primary.x + primary.w, maxY = primary.y + primary.h;
                for (int i = 1; i < SDL_GetNumVideoDisplays(); ++i) {
                    SDL_Rect b;
                    if (SDL_GetDisplayBounds(i, &b) == 0) {
                        minX = std::min(minX, b.x);
                        minY = std::min(minY, b.y);
                        maxX = std::max(maxX, b.x + b.w);
                        maxY = std::max(maxY, b.y + b.h);
                    }
                }
                window_ = SDL_CreateWindow("Image Tunnel", minX, minY, maxX - minX, maxY - minY,
                                           SDL_WINDOW_OPENGL | SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALWAYS_ON_TOP |
                                               SDL_WINDOW_ALLOW_HIGHDPI);
            } else {
                // Borderless fullscreen on the primary display (driver promotes it to flip-model).
                window_ = SDL_CreateWindow("Image Tunnel", primary.x, primary.y, primary.w, primary.h,
                                           SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN_DESKTOP);
            }
        } else if (opts_.saver == SaverMode::Config || opts_.windowed) {
            const bool reel = !opts_.reelPath.empty();
            const int w = opts_.saver == SaverMode::Config ? primary.w * 7 / 10
                          : (reel || opts_.sizeSet)        ? opts_.width
                                                           : 1280;
            const int h = opts_.saver == SaverMode::Config ? primary.h * 7 / 10
                          : (reel || opts_.sizeSet)        ? opts_.height
                                                           : 720;
            const Uint32 flags =
                SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI | (reel ? SDL_WINDOW_BORDERLESS : SDL_WINDOW_RESIZABLE);
            window_ = SDL_CreateWindow(opts_.saver == SaverMode::Config ? "Image Tunnel - Screensaver Settings"
                                       : reel                           ? "Image Tunnel - Christmas Hero Reel Capture"
                                                                        : "Image Tunnel",
                                       SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, flags);
        } else {
            // Pi kiosk: fullscreen in the closest display mode to the requested one (default 1080p60).
            window_ = SDL_CreateWindow("Image Tunnel", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, opts_.width,
                                       opts_.height, SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN);
            if (window_) {
                SDL_DisplayMode want{0, opts_.width, opts_.height, opts_.refresh, nullptr};
                SDL_DisplayMode got;
                if (SDL_GetClosestDisplayMode(0, &want, &got)) SDL_SetWindowDisplayMode(window_, &got);
            }
        }
        if (!window_) break;
        gl_ = SDL_GL_CreateContext(window_);
        if (gl_) break;
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    if (!window_ || !gl_) {
        std::fprintf(stderr, "[app] could not create an OpenGL context: %s\n", SDL_GetError());
        return false;
    }
    SDL_GL_MakeCurrent(window_, gl_);
    if (!gl::loadFunctions(SDL_GL_GetProcAddress)) {
        std::fprintf(stderr, "[app] could not load OpenGL functions\n");
        return false;
    }
    SDL_GL_GetDrawableSize(window_, &screenW_, &screenH_);
    SDL_DisplayMode mode;
    const int display = std::max(0, SDL_GetWindowDisplayIndex(window_));
    if (SDL_GetCurrentDisplayMode(display, &mode) == 0 && mode.refresh_rate > 0) refreshHz_ = mode.refresh_rate;
    std::printf("[app] %s | %s | %dx%d @ %.0f Hz\n", reinterpret_cast<const char*>(glGetString(GL_RENDERER)),
                reinterpret_cast<const char*>(glGetString(GL_VERSION)), screenW_, screenH_, refreshHz_);
    if (opts_.saver == SaverMode::Run && !cfg_.globals.pi.multiMonitorAll) createBlankWindows();
    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);
    return true;
}

// Screensaver: black out every other monitor (the scene runs on the primary display).
void App::createBlankWindows() {
    for (int i = 1; i < SDL_GetNumVideoDisplays(); ++i) {
        SDL_Rect b;
        if (SDL_GetDisplayBounds(i, &b) != 0) continue;
        SDL_Window* w = SDL_CreateWindow("", b.x, b.y, b.w, b.h,
                                         SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALWAYS_ON_TOP | SDL_WINDOW_SKIP_TASKBAR);
        if (!w) continue;
        if (SDL_Surface* s = SDL_GetWindowSurface(w)) {
            SDL_FillRect(s, nullptr, SDL_MapRGB(s->format, 0, 0, 0));
            SDL_UpdateWindowSurface(w);
        }
        blankWindows_.push_back(w);
    }
}

void App::shutdown() {
    closeReel();
    remote_.stop();
    audio_.setEnabled(false);
    // GL objects must go before the context.
    modes_.clear();
    mode_ = nullptr;
    maze_ = nullptr;
    christmas_ = nullptr;
    if (living_) living_->release();
    living_.reset();
    streamer_.reset();
    loader_.reset();  // joins workers; pending callbacks are dropped
    thermal_.reset();
    gpuTimer_.reset();
    target_.reset();
    bloom_.reset();
    if (gfx_) gfx_->shutdown();
    gfx_.reset();
    ui_.shutdown();
    if (gl_) SDL_GL_DeleteContext(gl_);
    if (window_) SDL_DestroyWindow(window_);
    for (SDL_Window* w : blankWindows_) SDL_DestroyWindow(w);
    blankWindows_.clear();
    gl_ = nullptr;
    window_ = nullptr;
    SDL_Quit();
}

// ============================================================================ config
bool App::fetchJson(const std::string& spec, json& out) {
    std::vector<uint8_t> bytes;
    std::string err;
    bool ok = false;
    if (spec.rfind("http://", 0) == 0 || spec.rfind("https://", 0) == 0) {
        const auto slash = spec.find_last_of('/');
        auto src = makeImageSource(spec.substr(0, slash + 1), opts_.cacheDir);
        ok = src->fetch(spec.substr(slash + 1), bytes, &err, true);
    } else if (isAbsolutePath(spec)) {
        ok = readFile(spec, bytes);
        if (!ok) err = "cannot read " + spec;
    } else if (source_) {
        ok = source_->fetch(spec, bytes, &err, true);
    }
    if (!ok) {
        std::fprintf(stderr, "[config] %s\n", err.empty() ? ("no source for " + spec).c_str() : err.c_str());
        return false;
    }
    try {
        out = json::parse(bytes.begin(), bytes.end());
        return true;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[config] %s: %s\n", spec.c_str(), e.what());
        return false;
    }
}

// Image source: --source, else the one saved in the settings, else the platform default
// (the Pi kiosk always passes --source; Windows has none until it is set in the settings window).
std::string App::resolveSource(const json* local) const {
    if (!opts_.source.empty()) return opts_.source;
    if (!cfg_.globals.pi.source.empty()) return cfg_.globals.pi.source;
    if (local) {
        const auto g = local->find("globals");
        if (g != local->end() && g->is_object()) {
            const auto p = g->find("pi");
            if (p != g->end() && p->is_object() && p->contains("source") && (*p)["source"].is_string())
                return (*p)["source"].get<std::string>();
        }
    }
    return caps::kDesktop ? std::string() : std::string("http://localhost/");
}

void App::applySource() {
    sourceSpec_ = resolveSource(nullptr);
    source_ = makeImageSource(sourceSpec_, opts_.cacheDir);
}

void App::loadConfig(bool useOverride) {
    json local;
    bool haveLocal = false;
    if (useOverride) {
        std::vector<uint8_t> bytes;
        if (readFile(overridePath_, bytes)) {
            try {
                local = json::parse(bytes.begin(), bytes.end());
                const double v = local.value("version", 0.0);
                if (std::abs(v - kConfigVersion) < 1e-9) haveLocal = true;
                else std::fprintf(stderr, "[config] local settings are version %.1f, ignoring\n", v);
            } catch (const std::exception& e) {
                std::fprintf(stderr, "[config] local settings corrupt, ignoring: %s\n", e.what());
            }
        }
    }
    cfg_ = Config();  // resolveSource() must not see a stale value
    sourceSpec_ = resolveSource(haveLocal ? &local : nullptr);
    source_ = makeImageSource(sourceSpec_, opts_.cacheDir);

    Config c;
    json base;
    const std::string spec = !opts_.configSpec.empty() ? opts_.configSpec
                             : caps::kDesktop         ? "tunnel_config.json"
                                                      : "tunnel_config_potato.json";
    if (!sourceSpec_.empty() && fetchJson(spec, base)) c.apply(base);
    else std::fprintf(stderr, "[config] base config unavailable, using built-in defaults\n");
    const auto availableTextures = c.globals.availableTextures;  // server-managed inventory

    if (haveLocal) {
        c.apply(local);
        std::printf("[config] applied local settings %s\n", overridePath_.c_str());
    }
    c.globals.availableTextures = availableTextures;
    if (opts_.rotation >= 0) c.globals.pi.rotation = opts_.rotation;  // device-specific: from the CLI
    applyQualityPreset(c, c.globals.pi.qualityPreset);  // "custom" leaves values alone
    if (opts_.frameCap >= 0) c.globals.pi.frameCap = opts_.frameCap;  // an explicit --frame-cap wins
    c.clampToPlatform();
    cfg_ = std::move(c);
}

void App::saveConfig() {
    // globals.pi.source is the settings-window field; a --source given on the command line is not saved.
    const std::string text = cfg_.toJson().dump(2);
    if (writeFileAtomic(overridePath_, text.data(), text.size())) ui_.toast("Settings saved to " + overridePath_);
    else ui_.toast("Could not save settings to " + overridePath_);
}

void App::reloadFromServer() {
    std::error_code ec;
    if (fs::exists(overridePath_, ec)) fs::rename(overridePath_, overridePath_ + ".bak", ec);
    const std::string keepSource = cfg_.globals.pi.source;  // the source is a local setting, keep it
    loadConfig(false);
    if (cfg_.globals.pi.source.empty()) cfg_.globals.pi.source = keepSource;
    if (maze_) maze_->reloadMaterials();
    if (mode_) mode_->exit();
    mode_ = modes_.at(cfg_.activeMode).get();
    applySwapInterval();
    loadSequence();  // rebuilds the mode
    ui_.toast("Reloaded server config (local settings moved to config.json.bak)");
}

// ============================================================================ images
void App::loadSequence() {
    auto& g = cfg_.globals;
    std::vector<std::string> keys;
    manifest_.clear();
    videoActive_ = false;
    if (customFiles_.empty() && startVideoSequence()) {
        rebuildMode();
        return;
    }
    syncLivingFrames();
    if (!customFiles_.empty()) {
        keys = customFiles_;
    } else if (g.pi.useLocalFolder && !g.pi.localFolder.empty()) {
        keys = listImageFiles(g.pi.localFolder);
        if (keys.empty()) {
            ui_.toast("No images in " + g.pi.localFolder + ", using server images");
            g.pi.useLocalFolder = false;
        }
    }
    if (keys.empty() && !sourceSpec_.empty()) {
        json folderCfg;
        if (fetchJson(g.serverPath + "/config.json", folderCfg)) {
            const int total = folderCfg.value("totalImages", 0);
            if (total > 0) g.serverEnd = total;
        }
        json manifest;
        if (fetchJson(g.serverPath + "/manifest.json", manifest) && manifest.is_object()) {
            for (auto it = manifest.begin(); it != manifest.end(); ++it)
                if (it->is_string()) manifest_[it.key()] = it->get<std::string>();
        }
        const std::string folder = g.serverPath + "/" + qualityFolder(g.quality);
        for (int i = std::max(1, g.serverStart); i <= g.serverEnd; ++i)
            keys.push_back(folder + std::to_string(i) + ".webp");
    }
    streamer_->setSequence(source_, std::move(keys));
    rebuildMode();
}

// ---------------------------------------------------------------------------- video folder
#if defined(IT_VIDEO)
namespace {
VideoGrabOptions grabOptions(const PiSettings& pi) {
    VideoGrabOptions o;
    o.skipEnds = pi.videoSkipEnds;
    o.customSkip = pi.videoSkipMode == "custom";
    o.skipStartMin = pi.videoSkipStartMin;
    o.skipEndMin = pi.videoSkipEndMin;
    // Never reject an explicitly chosen single video file for being shorter than the folder min-length filter.
    o.minLengthSec = pi.useVideoFile ? 0.0 : pi.videoMinLengthSec;
    o.rejectBlack = pi.videoRejectBlack;
    o.cropLetterbox = pi.videoCropLetterbox;
    o.hdrToneMap = pi.videoHdrToneMap;
    o.keyframeOnly = pi.videoKeyframeOnly;
    o.hwAccel = pi.videoHwAccel;
    return o;
}
}  // namespace

double App::effectiveVideoMinLength() const {
    return cfg_.globals.pi.useVideoFile ? 0.0 : cfg_.globals.pi.videoMinLengthSec;
}

void App::syncLivingFrames() {
    if (!living_) return;
    const auto& pi = cfg_.globals.pi;
    const bool on = videoActive_ && pi.livingFrames && caps::kDesktop && opts_.saver != SaverMode::Preview;
    living_->configure(on, pi.livingFramesCount, on ? videoIndex_ : nullptr, grabOptions(pi), cfg_.cur().anisotropyLevel);
}

bool App::startVideoSequence() {
    const auto& pi = cfg_.globals.pi;
    const std::string target = pi.useVideoFile     ? pi.videoFile
                               : pi.useVideoFolder ? pi.videoFolder
                                                   : std::string();
    if (target.empty()) {
        syncLivingFrames();
        return false;
    }
    if (!videoIndex_) {
        videoIndex_ = std::make_shared<VideoIndex>(opts_.cacheDir + "/videoindex.json");
        videoSource_ = std::make_shared<VideoSource>(videoIndex_);
    }
    videoSource_->setOptions(grabOptions(pi));
    videoIndex_->setRoot(target);
    videoGen_ = videoIndex_->generation();
    char hash[32];
    std::snprintf(hash, sizeof(hash), "%016llx",
                  static_cast<unsigned long long>(std::hash<std::string>{}(target)));
    auto pooled = videoSource_->setPool(opts_.cacheDir + "/videoframes/" + hash);
    std::printf("[video] %zu saved frames for a quick start\n", pooled.size());
    videoActive_ = true;
    streamer_->setSequence(videoSource_, videoIndex_->usable(effectiveVideoMinLength()), std::move(pooled));
    syncLivingFrames();
    return true;
}

void App::updateVideo() {
    if (!videoActive_) return;
    const uint64_t gen = videoIndex_->generation();
    if (gen != videoGen_) {
        videoGen_ = gen;
        auto keys = videoIndex_->usable(effectiveVideoMinLength());
        streamer_->replaceKeys(std::move(keys));
    }
    videoIndex_->saveIfDirty(time_);
}

void App::applyVideoOptions() {
    if (!videoSource_) return;
    videoSource_->setOptions(grabOptions(cfg_.globals.pi));
    if (videoActive_) streamer_->replaceKeys(videoIndex_->usable(effectiveVideoMinLength()));
    syncLivingFrames();
}

std::string App::videoStatus(bool forOverlay) const {
    if (!videoIndex_) return forOverlay ? std::string() : "Not scanned yet";
    const double minLen = effectiveVideoMinLength();
    const auto p = videoIndex_->progress(minLen);
    std::string s;
    if (!p.error.empty()) return p.error;
    if (cfg_.globals.pi.useVideoFile) {
        const std::string root = videoIndex_->root();
        const std::string base = root.substr(root.find_last_of("/\\") + 1);
        if (p.scanning) return "Opening video: " + base;
        if (p.haveList) {
            if (p.videos == 0) return "Video not found: " + base;
            return "Single video: " + base + (p.unusable ? " (unreadable)" : "");
        }
        return base;
    }
    if (p.scanning) {
        std::string cur = p.current;
        if (cur.size() > 70) cur = "..." + cur.substr(cur.size() - 67);
        s = (p.haveList && !p.partial ? "Refreshing: " : "Scanning: ") + std::to_string(p.found) + " videos in " +
            std::to_string(p.folders) + " folders" + (p.partial ? " (showing those found so far)" : "") + "\n" +
            cur;
        if (forOverlay || !p.haveList || p.partial) return s;
        s += "\n";
    }
    if (p.haveList) {
        s += std::to_string(p.videos) + " videos";
        if (p.unusable) s += " (" + std::to_string(p.unusable) + " unreadable or too short)";
        if (p.scannedAt > 0) {
            const std::time_t t = static_cast<std::time_t>(p.scannedAt);
            char buf[64];
            if (std::strftime(buf, sizeof(buf), ", scanned %d %b %H:%M", std::localtime(&t))) s += buf;
        }
    }
    return s;
}
#else
double App::effectiveVideoMinLength() const { return 0.0; }
void App::syncLivingFrames() {}
bool App::startVideoSequence() { return false; }
void App::updateVideo() {}
void App::applyVideoOptions() {}
std::string App::videoStatus(bool) const { return {}; }
#endif

void App::browseFolder(bool video) {
    void* owner = nullptr;
#if defined(IT_WINDOWS)
    // SDL can keep a fullscreen window above the native picker, even with an owner HWND.
    const bool restoreFullscreen = (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) &&
                                   SDL_SetWindowFullscreen(window_, 0) == 0;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (SDL_GetWindowWMInfo(window_, &info) && info.subsystem == SDL_SYSWM_WINDOWS) owner = info.info.win.window;
#endif
    auto& pi = cfg_.globals.pi;
    std::string& target = video ? pi.videoFolder : pi.localFolder;
    const std::string picked =
        platform::pickFolder(owner, video ? "Choose the video folder" : "Choose the image folder", target);
#if defined(IT_WINDOWS)
    if (restoreFullscreen && SDL_SetWindowFullscreen(window_, SDL_WINDOW_FULLSCREEN_DESKTOP) != 0)
        ui_.toast("Could not restore fullscreen");
#endif
    if (picked.empty()) return;
    target = picked;
    pi.useVideoFolder = video;
    pi.useVideoFile = false;
    pi.useLocalFolder = !video;
    customFiles_.clear();
    loadSequence();
}

void App::browseVideoFile() {
    void* owner = nullptr;
#if defined(IT_WINDOWS)
    const bool restoreFullscreen = (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) &&
                                   SDL_SetWindowFullscreen(window_, 0) == 0;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (SDL_GetWindowWMInfo(window_, &info) && info.subsystem == SDL_SYSWM_WINDOWS) owner = info.info.win.window;
#endif
    auto& pi = cfg_.globals.pi;
    const std::string start = !pi.videoFile.empty() ? pi.videoFile : pi.videoFolder;
    const std::string picked = platform::pickVideoFile(owner, "Choose a video file", start);
#if defined(IT_WINDOWS)
    if (restoreFullscreen && SDL_SetWindowFullscreen(window_, SDL_WINDOW_FULLSCREEN_DESKTOP) != 0)
        ui_.toast("Could not restore fullscreen");
#endif
    if (picked.empty()) return;
    pi.videoFile = picked;
    pi.useVideoFile = true;
    pi.useVideoFolder = false;
    pi.useLocalFolder = false;
    customFiles_.clear();
    loadSequence();
}

// Video frames: at most 1280 px on the long side (keeps 720p sources whole; 1080p is barely softer
// on a painting or tile) and never more than the quality setting allows.
int App::videoTextureEdge() const { return std::min(1280, effectiveTextureEdge(1280)); }

// Reserve of ready video frames: 40% of the texture budget, 48..300 frames.
size_t App::videoReserveFrames() const {
    const double e = videoTextureEdge();
    const double frameBytes = e * e * 9.0 / 16.0 * 4.0 * (4.0 / 3.0);  // 16:9 RGBA + mips
    const double budget = cfg_.globals.pi.textureMemoryMB * 1024.0 * 1024.0 * 0.4;
    return std::clamp<size_t>(static_cast<size_t>(budget / frameBytes), 48, 300);
}

int App::effectiveTextureEdge(int preferred) const {
    // Desktop: the mode's preference is a Pi-sized hint; let the quality setting decide.
    int edge = caps::kDesktop ? cfg_.globals.pi.maxTextureEdge : std::min(preferred, cfg_.globals.pi.maxTextureEdge);
    if (autoQ_.level() >= 4) edge = std::max(256, edge / 2);
    return edge;
}

void App::configureStreamer() {
    const size_t needed = std::max<size_t>(1, mode_->texturesNeeded());
    if (videoActive_) {
        // Video frames are slow to make (disk / network seeks), so keep grabbing ahead into a reserve
        // sized by the texture budget, not by the current mode: quiet modes (maze, floating) then
        // stock up for hungry ones (grid). A mode switch keeps the reserve (see configure()).
        const size_t reserve = videoReserveFrames();
        int edge = videoTextureEdge();
        // Like the image path below: smaller frames for a mode with very many images (a big grid).
        const double budget = cfg_.globals.pi.textureMemoryMB * 1024.0 * 1024.0;
        auto estimate = [&](int e) {
            return static_cast<double>(needed + reserve) * e * e * 9.0 / 16.0 * 4.0 * (4.0 / 3.0);
        };
        while (edge > 256 && estimate(edge) > budget) edge = edge * 3 / 4;
        streamer_->configure(reserve, std::min<size_t>(needed, 10), edge);
        // A mode that needs more pictures than the reserve can ever hold would otherwise show gaps:
        // let it reuse frames that are still on screen too (off-screen ones are preferred).
        streamer_->setAllowVisibleReuse(needed > reserve);
        streamer_->setAnisotropy(cfg_.cur().anisotropyLevel);
        return;
    }
    const size_t buffer = std::clamp<size_t>(needed / 3, 12, caps::kDesktop ? 96 : 48);
    int edge = effectiveTextureEdge(mode_->preferredTextureEdge());
    // Shrink the decode size until the worst case (all visible + buffered at full size) fits the budget.
    const double budget = cfg_.globals.pi.textureMemoryMB * 1024.0 * 1024.0;
    auto estimate = [&](int e) { return static_cast<double>(needed + buffer) * e * e * 4.0 * (4.0 / 3.0) * 0.75; };
    while (edge > 192 && estimate(edge) > budget) edge = edge * 3 / 4;
    streamer_->configure(buffer, std::min<size_t>(needed, 10), edge);
    streamer_->setAnisotropy(cfg_.cur().anisotropyLevel);
}

// ============================================================================ modes
void App::switchMode(const std::string& name) {
    if (!modes_.count(name)) return;
    if (mode_) mode_->exit();
    cfg_.activeMode = name;
    mode_ = modes_.at(name).get();
    if (maze_) maze_->setAnisotropy(cfg_.cur().anisotropyLevel);
    rebuildMode();
}

void App::rebuildMode() {
    if (!mode_) return;
    mode_->exit();
    configureStreamer();
    if (mode_->usesMovingLights()) lights_.setup(cfg_.cur());
    else lights_.clear();
    mode_->enter();
    readySince_ = -1.0f;
}

void App::applySwapInterval() {
#if defined(IT_DESKTOP_GL)
    const int cap = cfg_.globals.pi.frameCap;
    const int interval = pacer_.configure(cap, refreshHz_);
    if (SDL_GL_SetSwapInterval(interval) != 0 && interval > 1) {
        SDL_GL_SetSwapInterval(1);  // driver refused interval N: fall back to the software limiter
        pacer_.configure(cap, cap * 1.5);
    }
    std::printf("[app] frame pacing: %s\n", pacer_.description().c_str());
#else
    // Swap interval 2 is not reliable: SDL 2.32's KMSDRM backend accepts it but still flips every
    // vblank. So a 30 fps cap always uses interval 1 and paces swaps to every 2nd vblank in frame().
    if (opts_.frameCap == 0) {  // diagnostic: --frame-cap 0 disables vsync to measure raw render time
        SDL_GL_SetSwapInterval(0);
        pace30_ = false;
        std::printf("[app] vsync: OFF (diagnostic)\n");
        return;
    }
    SDL_GL_SetSwapInterval(1);
    pace30_ = cfg_.globals.pi.frameCap == 30 && refreshHz_ > 45.0f;
    std::printf("[app] vsync: %s\n", pace30_ ? "30 fps (every 2nd vblank)" : "every vblank");
#endif
}

void App::toggleFullscreen() {
    if (opts_.saver == SaverMode::Run || opts_.saver == SaverMode::Preview || !caps::kDesktop) return;
    const bool fs = (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP;
    SDL_SetWindowFullscreen(window_, fs ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
}

void App::applyActions(const UiActions& a) {
    if (a.quit) {
        running_ = false;
        exitCode_ = kExitStop;
    }
    if (a.save || a.saveAndClose) saveConfig();
    if (a.saveAndClose || a.closeNoSave) {
        running_ = false;
        return;
    }
    if (a.toggleFullscreen) toggleFullscreen();
    if (a.reloadServer) {
        reloadFromServer();
        return;
    }
    if (a.presetChanged && applyQualityPreset(cfg_, cfg_.globals.pi.qualityPreset)) {
        cfg_.clampToPlatform();
        applySwapInterval();  // the Pi presets change the frame cap
        if (mode_->usesMovingLights()) lights_.setup(cfg_.cur());
        streamer_->setAnisotropy(cfg_.cur().anisotropyLevel);
        if (maze_) maze_->setAnisotropy(cfg_.cur().anisotropyLevel);
        loadSequence();  // image resolution may have changed
        return;
    }
    if (a.moodChanged && applyMoodPreset(cfg_, cfg_.globals.pi.moodPreset)) {
        cfg_.clampToPlatform();
        if (mode_->usesMovingLights()) lights_.setup(cfg_.cur());
        if (maze_) maze_->resetSpotColors();
        ui_.toast("Mood preset: " + cfg_.globals.pi.moodPreset);
    }
    if (a.remoteChanged) {
        cfg_.clampToPlatform();
        remote_.configure(cfg_.globals.pi.webRemote && opts_.saver != SaverMode::Preview, cfg_.globals.pi.webRemotePort);
        if (remote_.running()) ui_.toast("Web remote listening on port " + std::to_string(remote_.port()));
        else if (!cfg_.globals.pi.webRemote) ui_.toast("Web remote stopped");
    }
    if (a.audioChanged) {
        audio_.setEnabled(cfg_.globals.pi.audioReactive && opts_.saver != SaverMode::Preview);
    }
    if (a.togglePause) {
        paused_ = !paused_;
        ui_.toast(paused_ ? "Paused" : "Resumed", 1.5f);
    }
    if (a.regenerateTree && christmas_ && cfg_.activeMode == "Christmas") {
        christmas_->requestNewTree();
        ui_.toast("Generating a new Christmas tree...", 1.8f);
    }
    if (a.uiScaleChanged) ui_.applyScale(static_cast<float>(cfg_.globals.pi.uiScale));
    if (a.nextMode) triggerNextMode();
    if (a.favoriteCurrent) favoriteCurrent();
    if (a.sourceChanged) {
        applySource();
        if (maze_) maze_->reloadMaterials();
        ui_.toast("Image source: " + (sourceSpec_.empty() ? std::string("(none)") : sourceSpec_));
        loadSequence();
        return;
    }
    if (a.modeChanged) {
        switchMode(a.newMode);
        return;
    }
    if (a.frameCapChanged) applySwapInterval();
    if (a.anisoChanged) {
        streamer_->setAnisotropy(cfg_.cur().anisotropyLevel);
        if (maze_) maze_->setAnisotropy(cfg_.cur().anisotropyLevel);
    }
    if (a.materialsChanged && maze_) maze_->syncMaterials();
    if (a.lightsChanged) {
        if (mode_->usesMovingLights()) lights_.setup(cfg_.cur());
        if (maze_) maze_->resetSpotColors();
    }
    if (a.clearCustom) customFiles_.clear();
    if (a.browseLocalFolder || a.browseVideoFolder) {
        browseFolder(a.browseVideoFolder);
        return;
    }
    if (a.browseVideoFile) {
        browseVideoFile();
        return;
    }
    if (a.videoOptionsChanged) applyVideoOptions();
    if (a.rescanVideos) {
        auto& pi = cfg_.globals.pi;
        const std::string target = pi.useVideoFile ? pi.videoFile : pi.videoFolder;
        if (videoIndex_ && !videoIndex_->root().empty() && videoIndex_->root() == target) {
            videoIndex_->rescan();
            ui_.toast((pi.useVideoFile ? "Reloading " : "Rescanning ") + target);
        } else if (!target.empty()) {
            if (!pi.useVideoFile) pi.useVideoFolder = true;
            pi.useLocalFolder = false;
            loadSequence();  // starts the scan
            return;
        }
    }
    if (a.reloadSequence) {
        loadSequence();
        return;
    }
    if (a.resetReload) {
        streamer_->clearBuffer();
        rebuildMode();
        return;
    }
    if (a.rebuild) rebuildMode();
}

// ============================================================================ frame loop
void App::handleDrop() {
    std::vector<std::string> files;
    std::string droppedVideo;
    for (const auto& p : dropPending_) {
        std::error_code ec;
        const fs::path path(std::u8string(reinterpret_cast<const char8_t*>(p.data()), p.size()));
        if (fs::is_directory(path, ec)) {
            auto list = listImageFiles(p);
            files.insert(files.end(), list.begin(), list.end());
        } else if (isImageFile(p)) {
            files.push_back(p);
        } else if (caps::kVideo && droppedVideo.empty() && isVideoFile(p) && fs::is_regular_file(path, ec)) {
            droppedVideo = p;
        }
    }
    dropPending_.clear();
    if (files.empty() && !droppedVideo.empty()) {
        auto& pi = cfg_.globals.pi;
        pi.videoFile = droppedVideo;
        pi.useVideoFile = true;
        pi.useVideoFolder = false;
        pi.useLocalFolder = false;
        customFiles_.clear();
        const std::string base = droppedVideo.substr(droppedVideo.find_last_of("/\\") + 1);
        ui_.toast("Single video source: " + base);
        loadSequence();
        return;
    }
    if (files.empty()) {
        ui_.toast("No images in what was dropped");
        return;
    }
    customFiles_ = std::move(files);
    ui_.toast(std::to_string(customFiles_.size()) + " dropped images (Clear custom in Server / Local Images to undo)");
    loadSequence();
}

void App::handleEvents() {
    SDL_Event e;
    int winW = 1, winH = 1;
    SDL_GetWindowSize(window_, &winW, &winH);
    while (SDL_PollEvent(&e)) {
        // Screensaver: any real input ends it (after a short grace period for spurious events).
        if (opts_.saver == SaverMode::Run && time_ > 0.75f) {
            switch (e.type) {
                case SDL_KEYDOWN:
                case SDL_MOUSEBUTTONDOWN:
                case SDL_MOUSEWHEEL:
                case SDL_CONTROLLERBUTTONDOWN:
                case SDL_FINGERDOWN:
                    running_ = false;
                    break;
                case SDL_MOUSEMOTION:
                    mouseTravel_ += std::abs(static_cast<float>(e.motion.xrel)) + std::abs(static_cast<float>(e.motion.yrel));
                    if (mouseTravel_ > 12.0f) running_ = false;
                    break;
                default:
                    break;
            }
            if (!running_) return;
        }
        // Rotated monitor: on KMSDRM (Pi, no OS cursor) track a virtual pointer from relative motion.
        // On desktop, map the real OS cursor through the exact inverse of kPresentVS so the native
        // arrow pointer stays un-trapped and clicks the exact rotated pixel beneath it.
        const int rotation = cfg_.globals.pi.rotation;
        const glm::vec2 scaleToPx = glm::vec2(screenW_, screenH_) / glm::vec2(std::max(1, winW), std::max(1, winH));
        if (e.type == SDL_MOUSEMOTION) {
            if (relativeMouse_) {
                cursor_ = glm::clamp(cursor_ + glm::vec2(e.motion.xrel, e.motion.yrel), glm::vec2(0.0f),
                                     glm::vec2(logicalW_ - 1, logicalH_ - 1));
            } else {
                cursor_ = screenToLogical(glm::vec2(e.motion.x, e.motion.y) * scaleToPx, screenW_, screenH_, rotation);
            }
            e.motion.x = static_cast<Sint32>(cursor_.x);
            e.motion.y = static_cast<Sint32>(cursor_.y);
        }
        if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) {
            if (!relativeMouse_) {
                cursor_ = screenToLogical(glm::vec2(e.button.x, e.button.y) * scaleToPx, screenW_, screenH_, rotation);
            }
            e.button.x = static_cast<Sint32>(cursor_.x);
            e.button.y = static_cast<Sint32>(cursor_.y);
        }
        const bool uiWants = ui_.processEvent(e);
        switch (e.type) {
            case SDL_QUIT:
                running_ = false;
                break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) SDL_GL_GetDrawableSize(window_, &screenW_, &screenH_);
                if (e.window.event == SDL_WINDOWEVENT_CLOSE) running_ = false;
                break;
            case SDL_DROPBEGIN:
                dropPending_.clear();
                break;
            case SDL_DROPFILE:
                dropPending_.emplace_back(e.drop.file);
                SDL_free(e.drop.file);
                break;
            case SDL_DROPCOMPLETE:
                handleDrop();
                break;
            case SDL_MOUSEMOTION:
                ctx_->mouse = glm::clamp(glm::vec2((cursor_.x / logicalW_) * 2.0f - 1.0f,
                                                   -(cursor_.y / logicalH_) * 2.0f + 1.0f),
                                         glm::vec2(-1.0f), glm::vec2(1.0f));
                break;
            case SDL_KEYDOWN: {
                if (uiWants && ui_.wantsKeyboard()) break;
                const SDL_Keycode k = e.key.keysym.sym;
                const bool ctrl = (e.key.keysym.mod & KMOD_CTRL) != 0;
                const bool alt = (e.key.keysym.mod & KMOD_ALT) != 0;
                if (k == SDLK_h) ui_.settingsVisible = !ui_.settingsVisible;
                else if (k == SDLK_p) cfg_.globals.showStats = !cfg_.globals.showStats;
                else if (k == SDLK_i) cfg_.globals.pi.showNowPlaying = !cfg_.globals.pi.showNowPlaying;
                else if (k == SDLK_SPACE) {
                    paused_ = !paused_;
                    ui_.toast(paused_ ? "Paused" : "Resumed", 1.5f);
                } else if (k == SDLK_n) {
                    triggerNextMode();
                } else if (k == SDLK_f) {
                    favoriteCurrent();
                } else if (k == SDLK_1) {
                    cfg_.globals.pi.randomMode = false;
                    switchMode("floating");
                } else if (k == SDLK_2) {
                    cfg_.globals.pi.randomMode = false;
                    switchMode("tunnel");
                } else if (k == SDLK_3) {
                    cfg_.globals.pi.randomMode = false;
                    switchMode("grid");
                } else if (k == SDLK_4) {
                    cfg_.globals.pi.randomMode = false;
                    switchMode("maze");
                } else if (k == SDLK_5) {
                    cfg_.globals.pi.randomMode = false;
                    switchMode("Christmas");
                } else if (k == SDLK_6) {
                    cfg_.globals.pi.randomMode = !cfg_.globals.pi.randomMode;
                    ui_.toast(cfg_.globals.pi.randomMode ? "Random mode ON" : "Random mode OFF", 1.8f);
                } else if (k == SDLK_r && !ctrl) reloadFromServer();
                else if (k == SDLK_F11 || (k == SDLK_RETURN && alt)) toggleFullscreen();
                else if (k == SDLK_q && ctrl) {
                    running_ = false;
                    exitCode_ = kExitStop;
                } else if (k == SDLK_ESCAPE) {
                    running_ = false;  // settings window: Esc = close without saving
                    exitCode_ = kExitRestart;
                }
                break;
            }
            default:
                break;
        }
    }
}

void App::favoriteCurrent() {
    const std::string item = !ctx_->frontLabel.empty() ? ctx_->frontLabel : streamer_->lastTakenKey();
    if (item.empty()) {
        ui_.toast("Nothing to favorite yet");
        return;
    }
    std::error_code ec;
    fs::create_directories(opts_.configDir, ec);
    const std::string path = opts_.configDir + "/favorites.txt";
    std::ofstream f(path, std::ios::app);
    if (f) {
        f << item;
        if (!ctx_->frontKey.empty() && ctx_->frontKey != item) f << "\t" << ctx_->frontKey;
        f << "\n";
        ui_.toast("Saved favorite: " + item);
    } else {
        ui_.toast("Could not write " + path);
    }
}

void App::triggerNextMode() {
    std::string next = pickRandomNext();
    if (next.empty()) {
        const auto& names = Config::modeNames();
        auto it = std::find(names.begin(), names.end(), cfg_.activeMode);
        next = (it != names.end() && std::next(it) != names.end()) ? *std::next(it) : names.front();
    }
    randomNext_ = next;
    if (cfg_.globals.pi.randomTransition == "crossfade") {
        captureCrossfade_ = true;
    } else {
        randomPhase_ = RandomPhase::Out;
    }
}

void App::pollWebRemote() {
    if (!remote_.running()) return;
    if (frameIndex_ % 15 == 0) {
        static const std::vector<std::string> kModelNames = [] {
            std::vector<std::string> out;
            for (const auto& def : fx::modelLibrary()) out.push_back(def.name);
            return out;
        }();
        RemoteSnapshot rs;
        rs.activeMode = cfg_.activeMode;
        rs.randomMode = cfg_.globals.pi.randomMode;
        rs.paused = paused_;
        rs.fps = stats_.fps();
        rs.gpuMs = stats_.gpuMs();
        rs.tempC = thermal_->temperatureC();
        rs.nowPlaying = !ctx_->frontLabel.empty() ? ctx_->frontLabel : streamer_->lastTakenKey();
        rs.qualityPreset = cfg_.globals.pi.qualityPreset;
        rs.moodPreset = cfg_.globals.pi.moodPreset;
        rs.chaos = cfg_.globals.fx.chaos;
        rs.speed = cfg_.cur().cameraSpeed;
        rs.fxEnabled = cfg_.globals.fx.enabled;
        rs.adaptivePalette = cfg_.globals.pi.adaptivePalette;
        rs.volumetricLights = cfg_.globals.pi.volumetricLights;
        rs.tunnelCurve = cfg_.globals.pi.tunnelCurve;
        rs.hdrPipeline = cfg_.globals.pi.hdrPipeline;
        rs.opacity = cfg_.opacity;
        rs.config = cfg_.toJson();
        rs.caps = {
            {"desktop", caps::kDesktop},
            {"video", caps::kVideo},
            {"maxTunnelRows", caps::kMaxTunnelRows},
            {"maxGridDim", caps::kMaxGridDim},
            {"maxFloating", caps::kMaxFloating},
            {"maxMazeComplexity", caps::kMaxMazeComplexity},
            {"maxMazeImages", caps::kMaxMazeImages},
            {"maxChristmasImages", caps::kMaxChristmasImages},
            {"maxLightCount", caps::kMaxLightCount},
            {"maxLightsPerDraw", caps::kMaxLightsPerDraw},
            {"maxAnisotropy", caps::kMaxAnisotropy},
            {"gpuMaxAniso", static_cast<int>(gl::maxAnisotropy())},
            {"maxShadowRes", caps::kMaxShadowRes},
            {"maxMsaa", caps::kMaxMsaa},
            {"maxRenderScale", caps::kMaxRenderScale},
            {"maxParticles", caps::kMaxParticles},
            {"maxShadowedSpots", caps::kMaxShadowedSpots},
            {"maxFxShadowRes", caps::kMaxFxShadowRes},
            {"models", kModelNames},
        };
        rs.runtime = {
            {"source", videoActive_ ? streamer_->source()->describe()
                                    : (sourceSpec_.empty() ? std::string("(none)") : source_->describe())},
            {"offline", !videoActive_ && source_->isOffline()},
            {"throttled", thermal_->throttled()},
            {"autoQualityLevel", autoQ_.level()},
            {"texturesResident", TextureStreamer::residentCount()},
            {"textureMB", TextureStreamer::residentBytes() / (1024 * 1024)},
            {"renderW", target_->width()},
            {"renderH", target_->height()},
            {"hdrActive", target_->isHdr()},
            {"modeStatus", mode_->status()},
            {"videoStatus", caps::kVideo ? videoStatus(false) : std::string()},
            {"lastError", streamer_->lastError()},
        };
        remote_.publishState(rs);
    }
    for (const auto& cmd : remote_.pollCommands()) {
        if (cmd.type == "pause") {
            paused_ = !paused_;
        } else if (cmd.type == "next_mode") {
            triggerNextMode();
        } else if (cmd.type == "favorite") {
            favoriteCurrent();
        } else if (cmd.type == "save") {
            saveConfig();
        } else if (cmd.type == "reload_server") {
            reloadFromServer();
        } else if (cmd.type == "rescan_videos") {
            UiActions a;
            a.rescanVideos = true;
            applyActions(a);
        } else if (cmd.type == "regenerate_tree") {
            UiActions a;
            a.regenerateTree = true;
            applyActions(a);
        } else if (cmd.type == "quit") {
            UiActions a;
            a.quit = true;
            applyActions(a);
        } else if (cmd.type == "switch_mode") {
            if (cmd.value == "random") {
                cfg_.globals.pi.randomMode = true;
            } else if (modes_.count(cmd.value)) {
                cfg_.globals.pi.randomMode = false;
                switchMode(cmd.value);
            }
        } else if (cmd.type == "mood") {
            UiActions a;
            cfg_.globals.pi.moodPreset = cmd.value;
            a.moodChanged = true;
            applyActions(a);
        } else if (cmd.type == "quality_preset") {
            UiActions a;
            cfg_.globals.pi.qualityPreset = cmd.value;
            a.presetChanged = true;
            applyActions(a);
        } else if (cmd.type == "config_patch" && cmd.patch.is_object()) {
            const auto& j = cmd.patch;
            // Structured full-settings patch (globals / modes) routed through Config::apply + UiActions.
            if (j.contains("globals") || j.contains("modes")) {
                json clean = json::object();
                if (j.contains("globals") && j["globals"].is_object()) clean["globals"] = j["globals"];
                if (j.contains("modes") && j["modes"].is_object()) clean["modes"] = j["modes"];
                cfg_.apply(clean);
                cfg_.clampToPlatform();
            }
            if (j.contains("opacity") && j["opacity"].is_number())
                cfg_.opacity = std::clamp(j["opacity"].get<double>(), 0.0, 1.0);
            // Backward-compatible flat shortcuts
            if (j.contains("speed") && j["speed"].is_number())
                cfg_.cur().cameraSpeed = std::clamp(j["speed"].get<double>(), 0.1, 4.0);
            if (j.contains("chaos") && j["chaos"].is_number())
                cfg_.globals.fx.chaos = std::clamp(j["chaos"].get<double>(), 0.0, 1.0);
            if (j.contains("fxEnabled") && j["fxEnabled"].is_boolean()) {
                cfg_.globals.fx.enabled = j["fxEnabled"].get<bool>();
                if (mode_->usesMovingLights()) lights_.setup(cfg_.cur());
            }
            if (j.contains("adaptivePalette") && j["adaptivePalette"].is_boolean())
                cfg_.globals.pi.adaptivePalette = j["adaptivePalette"].get<bool>();
            if (j.contains("volumetricLights") && j["volumetricLights"].is_boolean())
                cfg_.globals.pi.volumetricLights = j["volumetricLights"].get<bool>();
            if (j.contains("tunnelCurve") && j["tunnelCurve"].is_boolean())
                cfg_.globals.pi.tunnelCurve = j["tunnelCurve"].get<bool>();
            if (j.contains("hdrPipeline") && j["hdrPipeline"].is_boolean())
                cfg_.globals.pi.hdrPipeline = j["hdrPipeline"].get<bool>();

            UiActions a;
            a.rebuild = j.value("rebuild", false);
            a.reloadSequence = j.value("reloadSequence", false);
            a.resetReload = j.value("resetReload", false);
            a.lightsChanged = j.value("lightsChanged", false);
            a.materialsChanged = j.value("materialsChanged", false);
            a.anisoChanged = j.value("anisoChanged", false);
            a.frameCapChanged = j.value("frameCapChanged", false);
            a.sourceChanged = j.value("sourceChanged", false);
            a.videoOptionsChanged = j.value("videoOptionsChanged", false);
            a.audioChanged = j.value("audioChanged", false);
            a.uiScaleChanged = j.value("uiScaleChanged", false);
            applyActions(a);
        }
    }
}

void App::updateAdaptivePalette(float dt) {
    if (ctx_->sampleAccentCount > 0) {
        const glm::vec3 avg = ctx_->sampleAccentSum / static_cast<float>(ctx_->sampleAccentCount);
        const float k = std::min(1.0f, dt * 0.85f);
        ctx_->accentColor = glm::mix(ctx_->accentColor, glm::clamp(avg, glm::vec3(0.04f), glm::vec3(1.0f)), k);
    }
    if (cfg_.globals.pi.adaptivePalette) {
        const float s = static_cast<float>(cfg_.globals.pi.adaptiveStrength);
        // Very subtle deep obsidian tint in linear space (0.0018 linear ~= 6/255 sRGB).
        gfx_->fogColor = ctx_->accentColor * (0.0018f * s);
    } else {
        gfx_->fogColor = glm::vec3(0.0f);
    }
}

// Random mode: supports "fade" (to black), "crossfade" (seamless dissolve from captured frame),
// and "warp" (radial zoom/bloom swell).
bool App::updateRandomMode(float dt, bool loading) {
    const auto& pi = cfg_.globals.pi;
    const bool crossfade = pi.randomTransition == "crossfade";
    const float fadeDur = crossfade ? 0.9f : 0.6f;
    if (randomPhase_ == RandomPhase::None) {
        if (pi.randomMode && !loading && readySince_ >= 0 && time_ - readySince_ >= pi.randomInterval) {
            randomNext_ = pickRandomNext();
            if (randomNext_.empty()) {
                readySince_ = time_ - static_cast<float>(pi.randomInterval) + 5.0f;
            } else if (crossfade) {
                captureCrossfade_ = true;  // snapshot current frame at end of render, then switch seamlessly
            } else {
                randomPhase_ = RandomPhase::Out;
            }
        }
        return false;
    }
    if (randomPhase_ == RandomPhase::Out) {
        randomFade_ = std::min(1.0f, randomFade_ + dt / fadeDur);
        if (randomFade_ < 1.0f) return false;
        const std::string next = randomNext_;
        std::printf("[app] random: %s -> %s\n", cfg_.activeMode.c_str(), next.c_str());
        switchMode(next);
        randomPhase_ = RandomPhase::In;
        return true;
    }
    if (!loading) {
        randomFade_ = std::max(0.0f, randomFade_ - dt / fadeDur);
        if (randomFade_ <= 0.0f) {
            randomPhase_ = RandomPhase::None;
            target_->clearSnapshot();
        }
    }
    return false;
}

// A random other mode. With a video folder, only modes whose images are already in the frame reserve
// (or nearly the whole reserve, for a mode that needs more than it holds) qualify; "" = none yet.
std::string App::pickRandomNext() {
    std::vector<std::string> others;
    const std::string current = cfg_.activeMode;
    for (const auto& n : Config::modeNames()) {
        if (n == current) continue;
        if (n == "Christmas" && !cfg_.globals.pi.includeChristmasInRandom) continue;
        if (videoActive_) {
            cfg_.activeMode = n;  // texturesNeeded() reads the active mode's settings
            const size_t needed = modes_.at(n)->texturesNeeded();
            cfg_.activeMode = current;
            const size_t want = std::min(needed, streamer_->maxBuffer() * 9 / 10);
            if (streamer_->ready() < want) continue;
        }
        others.push_back(n);
    }
    if (others.empty()) return {};
    return others[std::uniform_int_distribution<size_t>(0, others.size() - 1)(rng())];
}

float App::effectiveRenderScale() const {
    float s = static_cast<float>(cfg_.globals.pi.renderScale);
    if (autoQ_.level() >= 1) s = std::min(s, 0.85f);
    if (autoQ_.level() >= 2) s = std::min(s, 0.75f);
    return s;
}

// Renders the mode into the bound scene target. 3D SBS (three.js StereoEffect): each eye renders
// into one half of the target with the full-frame aspect (half-width squeeze, as 3D TVs expect),
// cameras offset along X with an off-axis frustum converging at focus = 10.
void App::renderScene(bool stereo) {
    if (!stereo) {
        mode_->render();
        return;
    }
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    const ModeSettings& m = cfg_.cur();
    const float baseFov = cam_.fovDeg;
    cam_.fovDeg = baseFov + static_cast<float>(m.stereoFOVBoost);
    const float half = static_cast<float>(m.stereoEyeSep) * 0.5f;
    const float focus = 10.0f;
    const float shift = half / (focus * std::tan(glm::radians(cam_.fovDeg) * 0.5f) * cam_.aspect);
    const int w = vp[2] / 2;
    for (int eye = 0; eye < 2; ++eye) {
        cam_.eyeOffset = eye == 0 ? -half : half;
        cam_.projShiftX = eye == 0 ? shift : -shift;
        glViewport(vp[0] + eye * w, vp[1], w, vp[3]);
        mode_->render();
    }
    cam_.eyeOffset = 0.0f;
    cam_.projShiftX = 0.0f;
    cam_.fovDeg = baseFov;
    glViewport(vp[0], vp[1], vp[2], vp[3]);
}

void App::frame() {
    const uint64_t start = SDL_GetPerformanceCounter();
    const float frameMs = static_cast<float>(seconds(start - lastFrame_) * 1000.0);
    lastFrame_ = start;
    const float realDt = std::clamp(frameMs / 1000.0f, 0.0f, 0.1f);
    const bool reelMode = !opts_.reelPath.empty();
    const float reelDt = 1.0f / static_cast<float>(std::max(24, opts_.reelFps));
    const float dt = (reelMode && reelRecording_ && !reelWaitingFill_) ? reelDt : realDt;
    const float simDt = paused_ ? 0.0f : ((reelMode && reelWaitingFill_) ? 0.0f : dt);
    time_ += simDt;
    ctx_->time = time_;
    ctx_->frameIndex = ++frameIndex_;

    if (opts_.saver == SaverMode::Preview && !platform::windowAlive(opts_.previewParent)) {
        running_ = false;
        return;
    }

    int rotation = cfg_.globals.pi.rotation;
    logicalW_ = std::max(1, (rotation == 90 || rotation == 270) ? screenH_ : screenW_);
    logicalH_ = std::max(1, (rotation == 90 || rotation == 270) ? screenW_ : screenH_);

    const bool wantRelative = !caps::kDesktop && rotation != 0;
    if (wantRelative != relativeMouse_) {
        relativeMouse_ = wantRelative;
        SDL_SetRelativeMouseMode(wantRelative ? SDL_TRUE : SDL_FALSE);
        cursor_ = glm::vec2(logicalW_, logicalH_) * 0.5f;
        cursorShown_ = !wantRelative;
    }
    if (!relativeMouse_ && rotation != 0) {
        int mx = 0, my = 0, winW = 1, winH = 1;
        SDL_GetMouseState(&mx, &my);
        SDL_GetWindowSize(window_, &winW, &winH);
        const glm::vec2 sp =
            glm::vec2(mx, my) * glm::vec2(screenW_, screenH_) / glm::vec2(std::max(1, winW), std::max(1, winH));
        cursor_ = screenToLogical(sp, screenW_, screenH_, rotation);
    }

    handleEvents();
    if (!running_) return;
    pollWebRemote();
    if (!running_) return;
    if (rotation != cfg_.globals.pi.rotation) return;

    loader_->poll();
    updateVideo();
    audio_.sample(ctx_->audioEnergy, ctx_->audioBeat);
    if (living_) living_->update(simDt);

    const ModeSettings& m = cfg_.cur();
    const auto& pi = cfg_.globals.pi;
    streamer_->update(static_cast<size_t>(pi.uploadBytesPerFrame), m.maxUploadsPerFrame);

    ctx_->screenW = logicalW_;
    ctx_->screenH = logicalH_;
    ctx_->maxLightsPerDraw = autoQ_.level() >= 4 ? std::min(2, pi.maxLights) : pi.maxLights;
    ctx_->normalMaps = autoQ_.level() < 3;
    ctx_->sampleAccentSum = glm::vec3(0.0f);
    ctx_->sampleAccentCount = 0;

    cam_.aspect = static_cast<float>(logicalW_) / std::max(1, logicalH_);
    cam_.fovDeg = cam_.aspect >= 1.0f
                      ? 75.0f
                      : glm::degrees(2.0f * std::atan(std::tan(glm::radians(37.5f)) / cam_.aspect));
    cam_.farZ = fogFarPlane(static_cast<float>(m.fogDensity));

    mode_->update(simDt, time_);

    bool loading = !streamer_->preloaded() || mode_->busy();
    if (!loading && readySince_ < 0) readySince_ = time_;
    if (updateRandomMode(simDt, loading)) loading = !streamer_->preloaded() || mode_->busy();

    const bool stereo = caps::kDesktop && cfg_.globals.useStereo;
    const bool showStats = cfg_.globals.showStats && !stereo;
    const bool noSource = sourceSpec_.empty() && customFiles_.empty() && !pi.useLocalFolder && !videoActive_;
    const bool showWelcome = noSource && !ui_.settingsVisible && opts_.saver != SaverMode::Run &&
                             opts_.saver != SaverMode::Preview;
    const bool showNow = (pi.showNowPlaying || paused_) && !stereo && opts_.saver != SaverMode::Preview && !reelMode;
    const bool needUi = !reelMode && (ui_.settingsVisible || showStats || loading || showWelcome || showNow || ui_.toastActive());
    const float squish = mode_->frameSquish();

    const bool composed = (rotation != 0 && (needUi || stereo)) || squish < 0.999f;
    const glm::mat4 clipRot = (rotation != 0 && !composed) ? screenRotation(rotation) : glm::mat4(1.0f);
    cam_.clipRotation = clipRot;
    gfx_->overlayRotation = clipRot;

    const bool wantDof = caps::kDesktop && pi.dofEnabled && cfg_.activeMode == "floating" && !stereo;

    // ---- 3D scene (linear HDR or SDR, scaled / MSAA)
    gpuTimer_->begin();
    gfx_->drawCalls = 0;
    if (composed) target_->begin(logicalW_, logicalH_, effectiveRenderScale(), pi.msaa, true, pi.hdrPipeline, wantDof);
    else target_->begin(screenW_, screenH_, effectiveRenderScale(), pi.msaa, false, pi.hdrPipeline, wantDof);
    gfx_->hdrOut = target_->isHdr();

    const glm::vec3 clearCol = target_->isHdr() ? gfx_->fogColor : glm::pow(glm::max(gfx_->fogColor, glm::vec3(0.0f)), glm::vec3(1.0f / 2.2f));
    glClearColor(clearCol.r, clearCol.g, clearCol.b, 1.0f);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    renderScene(stereo);
    glDisable(GL_CULL_FACE);

    updateAdaptivePalette(dt);

    // ---- Bloom & Post-processing (HDR tone map, sharpened resolve, DoF, crossfade/warp, dither)
    const bool wantBloom =
        cfg_.globals.fx.bloom && ((mode_->usesMovingLights() && cfg_.globals.fx.enabled) || target_->isHdr());
    if (!target_->isDirect()) {
        target_->resolveScene();
        GLuint bloomTex = 0;
        if (wantBloom) {
            if (!bloom_) {
                bloom_ = std::make_unique<Bloom>();
                if (!bloom_->init()) cfg_.globals.fx.bloom = false;
            }
            if (cfg_.globals.fx.bloom) {
                const float thresh = target_->isHdr() ? 1.0f : 0.78f;
                bloomTex = bloom_->build(*gfx_, target_->sceneTexture(), target_->width(), target_->height(),
                                         target_->isHdr(), thresh);
            }
        }
        target_->bindOverlaySurface();
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);

        PostParams pp;
        pp.sceneTex = target_->sceneTexture();
        pp.bloomTex = bloomTex;
        pp.depthTex = wantDof ? target_->sceneDepthTexture() : 0;
        pp.sceneW = target_->width();
        pp.sceneH = target_->height();
        pp.hdrIn = target_->isHdr();
        pp.supersampled = target_->isSupersampled();
        pp.bloomStrength = (target_->isHdr() ? 0.55f : 0.65f) +
                           ctx_->audioEnergy * static_cast<float>(pi.audioSensitivity) * 0.25f;
        pp.toneMap = pi.toneMap == "agx" ? 1 : pi.toneMap == "pbr_neutral" ? 2 : pi.toneMap == "aces" ? 3 : 0;
        pp.exposure = static_cast<float>(pi.exposure);
        pp.dofStrength = wantDof ? static_cast<float>(pi.dofStrength) : 0.0f;
        pp.dofFocus = 240.0f;
        pp.nearZ = cam_.nearZ;
        pp.farZ = cam_.farZ;
        if (pi.randomTransition == "crossfade" && randomPhase_ == RandomPhase::In && target_->hasSnapshot()) {
            pp.prevTex = target_->snapshotTexture();
            pp.crossfade = smoothstep01(randomFade_);
        }
        float warp = mode_->frameWarp();
        if (pi.randomTransition == "warp" && randomFade_ > 0.0f) warp = std::max(warp, smoothstep01(randomFade_));
        pp.warp = warp;
        gfx_->drawPost(pp);
    } else {
        target_->bindOverlaySurface();
        if (wantBloom) {
            if (!bloom_) {
                bloom_ = std::make_unique<Bloom>();
                if (!bloom_->init()) cfg_.globals.fx.bloom = false;
            }
            if (cfg_.globals.fx.bloom) bloom_->applyDirect(*gfx_);
        }
    }
    gfx_->hdrOut = false;

    // Crossfade transition snapshot: capture resolved LDR scene right before switching modes.
    if (captureCrossfade_) {
        GLint curFbo = 0;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &curFbo);
        const int capW = composed ? logicalW_ : screenW_;
        const int capH = composed ? logicalH_ : screenH_;
        target_->captureSnapshot(capW, capH, static_cast<GLuint>(curFbo));
        captureCrossfade_ = false;
        const std::string next = randomNext_;
        std::printf("[app] random crossfade: %s -> %s\n", cfg_.activeMode.c_str(), next.c_str());
        switchMode(next);
        randomFade_ = 1.0f;
        randomPhase_ = RandomPhase::In;
    }

    // ---- 2D overlays at native resolution
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    if (!stereo) mode_->renderOverlay();
    if (randomFade_ > 0.0f && pi.randomTransition == "fade")
        gfx_->drawRect2D(0, 0, static_cast<float>(logicalW_), static_cast<float>(logicalH_), {0, 0, 0, randomFade_},
                         logicalW_, logicalH_);
    if (reelMode) {
        const float rf = reelFadeAlpha();
        if (rf > 0.002f)
            gfx_->drawRect2D(0, 0, static_cast<float>(logicalW_), static_cast<float>(logicalH_), {0, 0, 0, rf},
                             logicalW_, logicalH_);
    }

    if (needUi && opts_.saver != SaverMode::Preview) {
        ui_.beginFrame(logicalW_, logicalH_, rotation != 0 || relativeMouse_, cursor_);
        UiActions welcomeActions;
        if (showWelcome) {
            welcomeActions = ui_.welcomeOverlay();
        } else if (loading) {
            std::string title = "Loading...";
            std::string sub;
            if (noSource)
                sub = caps::kDesktop ? "No image source set: open Settings (H) to choose one"
                                     : "No image source set (--source)";
            else if (videoActive_ && streamer_->sequenceSize() == 0) {
                sub = videoStatus(true);
                if (sub.rfind("Scanning", 0) == 0) title = "Scanning video folder...";
                else if (sub.find("not found") == std::string::npos) sub = "No usable videos in " + pi.videoFolder;
            } else if (streamer_->sequenceSize() == 0) sub = "No images found. " + streamer_->lastError();
            else if (mode_->busy()) sub = "Building maze...";
            else
                sub = std::to_string(std::min(streamer_->ready(), streamer_->preloadTarget())) + " / " +
                      std::to_string(streamer_->preloadTarget());
            ui_.loadingOverlay(title, sub);
        }
        auto resolveLabel = [&](const std::string& raw) -> std::string {
            if (raw.empty()) return {};
            const std::string file = raw.substr(raw.find_last_of("/\\") + 1);
            auto it = manifest_.find(file);
            return it != manifest_.end() ? it->second : file;
        };
        const std::string nowLabel =
            !ctx_->frontLabel.empty() ? resolveLabel(ctx_->frontLabel) : resolveLabel(streamer_->lastTakenKey());
        if (showNow) ui_.nowPlayingOverlay(nowLabel, paused_);

        if (showStats) {
            StatsInfo info;
            info.frames = &stats_;
            info.gpuMs = stats_.gpuMs();
            info.drawCalls = gfx_->drawCalls;
            info.texturesResident = TextureStreamer::residentCount();
            info.textureMB = TextureStreamer::residentBytes() / (1024 * 1024);
            info.texturesReady = streamer_->ready();
            info.texturesInflight = streamer_->inflight();
            info.sequenceSize = streamer_->sequenceSize();
            info.temperatureC = thermal_->temperatureC();
            info.throttled = thermal_->throttled();
            info.autoQualityLevel = autoQ_.level();
            info.source = videoActive_ ? streamer_->source()->describe()
                          : sourceSpec_.empty() ? "(none)" : source_->describe();
            info.offline = !videoActive_ && source_->isOffline();
            info.hdrActive = target_->isHdr();
            info.livingClips = living_ ? living_->activeClipCount() : 0;
#if defined(IT_VIDEO)
            if (videoActive_) {
                const auto vs = videoSource_->stats();
                char buf[320];
                std::snprintf(buf, sizeof(buf),
                              "video frames %zu from %zu opens (p50 %.0f ms, p95 %.0f ms per open)   from pool %zu   "
                              "unreadable %zu\nreserve %zu / %zu   reshown %zu (while visible %zu)",
                              vs.grabs, vs.opens, vs.p50Ms, vs.p95Ms, vs.poolLoads, vs.failures, streamer_->ready(),
                              streamer_->maxBuffer(), streamer_->reusedCount(), streamer_->reusedVisibleCount());
                info.videoStats = buf;
            }
#endif
            info.modeStatus = mode_->status();
            if (cfg_.globals.pi.randomMode && readySince_ >= 0) {
                const int left = static_cast<int>(cfg_.globals.pi.randomInterval - (time_ - readySince_));
                info.modeStatus = "random: " + cfg_.activeMode + ", next in " + std::to_string(std::max(0, left)) +
                                  " s\n" + info.modeStatus;
            }
            info.lastError = streamer_->lastError();
            info.lastImage = nowLabel;
            info.renderW = target_->width();
            info.renderH = target_->height();
            ui_.statsOverlay(info);
        }
        PanelContext pc;
        pc.configMode = opts_.saver == SaverMode::Config;
        pc.windowed = opts_.saver == SaverMode::Config || opts_.windowed || !caps::kDesktop;
        pc.hasCustomFiles = !customFiles_.empty();
        pc.paused = paused_;
        pc.remoteRunning = remote_.running();
        pc.remotePort = remote_.port();
        if (maze_) {
            pc.mazeTex[0] = maze_->materialColorTex(0);
            pc.mazeTex[1] = maze_->materialColorTex(1);
            pc.mazeTex[2] = maze_->materialColorTex(2);
        }
        if (caps::kVideo && ui_.settingsVisible) pc.videoStatus = videoStatus(false);
        pc.pacing = caps::kDesktop ? pacer_.description() : std::string();
        const UiActions actions = ui_.settingsPanel(cfg_, gl::maxAnisotropy(), pc);
        ui_.drawToast();
        ui_.endFrame();
        if (welcomeActions.browseLocalFolder || welcomeActions.browseVideoFolder) applyActions(welcomeActions);
        applyActions(actions);
    }
    glDisable(GL_BLEND);

    const bool interactiveUi = ui_.settingsVisible || showWelcome;
    ui_.setSoftwareCursor(relativeMouse_ && interactiveUi);
    const bool sdlCursor = interactiveUi && !relativeMouse_ && opts_.saver != SaverMode::Run;
    if (sdlCursor != cursorShown_) {
        SDL_ShowCursor(sdlCursor ? SDL_ENABLE : SDL_DISABLE);
        cursorShown_ = sdlCursor;
    }

    if (glDebug_) {
        for (GLenum err = glGetError(); err != GL_NO_ERROR; err = glGetError())
            std::fprintf(stderr, "[gl] error 0x%04x in mode %s\n", err, cfg_.activeMode.c_str());
    }

    if (composed) {  // copy the composed logical frame onto the scan-out (rotated and/or squeezed)
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, screenW_, screenH_);
        glDisable(GL_BLEND);
        glDisable(GL_DEPTH_TEST);
        if (squish < 0.999f) {
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        // The squeeze is along the logical horizontal axis, which is the window's Y when rotated 90/270.
        const glm::vec2 scale = (rotation == 90 || rotation == 270) ? glm::vec2(1.0f, squish) : glm::vec2(squish, 1.0f);
        gfx_->drawRotated(target_->presentTexture(), rotation, scale);
    }

    gpuTimer_->end();
    const float cpuMs = static_cast<float>(seconds(SDL_GetPerformanceCounter() - start) * 1000.0);
    if (reelMode) reelStepAfterRender();
    if (!opts_.shotPath.empty() && readySince_ >= 0) {
        // Test hook: IT_SHOT_AFTER_HIT=1 waits for the first Light FX picture hit instead.
        static const bool afterHit = std::getenv("IT_SHOT_AFTER_HIT") != nullptr;
        static float hitAt = -1.0f;
        if (afterHit && hitAt < 0.0f && fx::impactCount() > 0) hitAt = time_;
        if (afterHit ? (hitAt >= 0.0f && time_ - hitAt > opts_.shotDelay) : (time_ - readySince_ > opts_.shotDelay))
            saveShot();
    }
#if defined(IT_DESKTOP_GL)
    pacer_.beforeSwap();
#else
    if (pace30_) {
        // Flip on every 2nd vblank: the previous swap returned at a vblank (blocking flips), so a
        // swap issued after the next vblank lands on the one after it. Flush first so the GPU
        // renders while we wait; otherwise Mesa submits at swap time and the GPU only gets the
        // ~15 ms left before the target vblank.
        glFlush();
        const double earliest = 1.0 / refreshHz_ + 0.002;
        while (seconds(SDL_GetPerformanceCounter() - lastSwap_) < earliest) SDL_Delay(1);
    }
#endif
    SDL_GL_SwapWindow(window_);
    lastSwap_ = SDL_GetPerformanceCounter();

    if (frameMs > 0.0f && frameMs < 1000.0f) stats_.push(frameMs, cpuMs, gpuTimer_->lastMs());

    // Auto-quality (off by default).
    const float budgetMs = 1000.0f / static_cast<float>(cfg_.globals.pi.frameCap > 0 ? cfg_.globals.pi.frameCap : 60);
    if (cfg_.globals.pi.autoQuality && !loading && stats_.count() >= FrameStats::kHistory) {
        if (autoQ_.update(dt, stats_.percentileMs(0.95f), budgetMs)) {
            ui_.toast("Auto quality level " + std::to_string(autoQ_.level()));
            const int edge = effectiveTextureEdge(mode_->preferredTextureEdge());
            if (edge != streamer_->maxEdge()) rebuildMode();
        }
    } else if (!cfg_.globals.pi.autoQuality && autoQ_.level() != 0) {
        autoQ_.reset();
    }

    // Benchmark: start after the scene has been ready for 2 s.
    if (!opts_.reelPath.empty()) {
        cfg_.globals.pi.randomMode = false;
        cfg_.activeMode = "Christmas";
        cfg_.globals.showStats = false;
        cfg_.globals.pi.showNowPlaying = false;
        cfg_.globals.useStereo = false;
        cfg_.globals.pi.webRemote = false;
        cfg_.globals.pi.audioReactive = false;
        cfg_.globals.pi.rotation = 0;
        cfg_.globals.pi.autoQuality = false;
        cfg_.globals.pi.frameCap = 0;  // run uncapped while piping fixed-dt frames to ffmpeg
        opts_.windowed = true;
    }
    if (!opts_.benchMode.empty()) {
        if (!benchStarted_ && readySince_ >= 0 && time_ - readySince_ > 2.0f) {
            float targetHz = refreshHz_;
#if defined(IT_DESKTOP_GL)
            if (pacer_.targetHz() > 0) targetHz = static_cast<float>(pacer_.targetHz());
#else
            if (cfg_.globals.pi.frameCap == 30) targetHz = std::min(30.0f, refreshHz_);
#endif
            bench_.start(cfg_.activeMode, opts_.benchSeconds, targetHz);
            benchStarted_ = true;
            std::printf("[bench] recording %s for %.0f s\n", cfg_.activeMode.c_str(), opts_.benchSeconds);
        } else if (benchStarted_ &&
                   !bench_.record(frameMs, cpuMs, gpuTimer_->lastMs(), TextureStreamer::residentBytes() / (1024 * 1024),
                                  thermal_->throttled())) {
            running_ = false;
        }
    }
}

// --shot: reads back the window (the frame about to be presented) and saves it as PNG, then quits.
void App::saveShot() {
    std::vector<unsigned char> px(static_cast<size_t>(screenW_) * screenH_ * 4);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, screenW_, screenH_, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    stbi_flip_vertically_on_write(1);
    const bool ok = stbi_write_png(opts_.shotPath.c_str(), screenW_, screenH_, 4, px.data(), screenW_ * 4) != 0;
    std::printf("[shot] %s %s (%dx%d)\n", ok ? "saved" : "FAILED", opts_.shotPath.c_str(), screenW_, screenH_);
    opts_.shotPath.clear();
    running_ = false;
}

// --christmas-reel: choreographed 4-act hero showcase capture piped at fixed timestep straight to ffmpeg.
void App::initReel() {
    reelActs_ = {
        {"Classic Holiday + Floral Crown Reflector Bulbs (In Waves)",
         "classic", "string", "floral", "waves", 0, 0.35f, 122509u, 11.5f, 4.6f, 1, 7.5f, ""},
        {"Jewel Theme + Retro Red-Tipped Parallel Flashers (Canopy -> Interior)",
         "jewel", "string", "mini", "red_tip_parallel", 1, 1.40f, 122502u, 11.0f, 5.2f, 2, 6.4f, ""},
        {"Frosted Winter + Weeping-Willow Cascade Lights (Presents Ascent -> Orbit)",
         "winter", "cascade", "random", "chasing", 3, 2.55f, 122517u, 10.5f, 6.2f, 0, 5.2f, ""},
        {"Candlelit Woodland + Cluster LEDs (Marquee -> Thermal Flasher Finale)",
         "woodland", "cluster", "random", "marquee", 1, 4.10f, 122504u, 11.0f, 4.8f, 0, 6.8f, "thermal_flasher"},
    };
    reelAct_ = 0;
    reelActTime_ = 0.0f;
    reelWarmupSec_ = 0.0f;
    reelFillWaitSec_ = 0.0f;
    reelMidFired_ = false;
    reelRecording_ = false;
    reelWaitingFill_ = false;
    reelFrames_ = 0;
    if (christmas_ && !reelActs_.empty()) {
        const auto& a = reelActs_[0];
        christmas_->startReelTree({a.theme, a.lightStyle, a.bulbStyle, a.blinkPattern, a.startShot, a.startAngle, a.seed});
        std::printf("[reel] warming up Act 1/4: %s (%dx%d @ %d fps)\n", a.label.c_str(), screenW_, screenH_,
                    opts_.reelFps);
    }
}

void App::closeReel() {
    if (!reelPipe_) return;
#if defined(_WIN32)
    const int rc = _pclose(reelPipe_);
#else
    const int rc = pclose(reelPipe_);
#endif
    reelPipe_ = nullptr;
    std::printf("[reel] finished %d frames -> %s (ffmpeg exit %d)\n", reelFrames_, opts_.reelPath.c_str(), rc);
}

float App::reelFadeAlpha() const {
    if (!reelRecording_ || reelWaitingFill_ || reelAct_ >= static_cast<int>(reelActs_.size())) return 1.0f;
    const auto& a = reelActs_[static_cast<size_t>(reelAct_)];
    const float fadeIn = 0.65f;
    const float fadeOut = (reelAct_ + 1 == static_cast<int>(reelActs_.size())) ? 1.10f : 0.65f;
    float alpha = 0.0f;
    if (reelActTime_ < fadeIn) alpha = std::max(alpha, 1.0f - smoothstep01(reelActTime_ / fadeIn));
    const float rem = a.duration - reelActTime_;
    if (rem < fadeOut) alpha = std::max(alpha, 1.0f - smoothstep01(std::max(0.0f, rem) / fadeOut));
    return std::clamp(alpha, 0.0f, 1.0f);
}

void App::reelStepAfterRender() {
    if (!christmas_ || reelActs_.empty()) return;

    // 1. Pre-warm until video frames, all Act 1 photo slots, and initial LivingFrames clips are ready.
    if (!reelRecording_) {
        reelWarmupSec_ += 1.0f / 60.0f;
        const bool wantLive = videoActive_ && cfg_.globals.pi.livingFrames && living_ && cfg_.globals.pi.livingFramesCount > 0;
        const int needClips = wantLive ? std::min(3, cfg_.globals.pi.livingFramesCount) : 0;
        const bool liveReady = !wantLive || living_->activeClipCount() >= needClips || reelWarmupSec_ >= 14.0f;
        const bool photosReady = streamer_->preloaded() && christmas_->allPhotosReady();
        if (!(photosReady && liveReady) && reelWarmupSec_ < 20.0f) {
            SDL_Delay(12);
            return;
        }
        std::printf("[reel] warmup complete in %.1fs (photos=%zu, livingClips=%d, source=%s)\n", reelWarmupSec_,
                    christmas_->photoCount(), living_ ? living_->activeClipCount() : 0,
                    videoActive_ ? streamer_->source()->describe().c_str() : sourceSpec_.c_str());

        std::error_code ec;
        const fs::path outP = toPath(opts_.reelPath);
        if (outP.has_parent_path()) fs::create_directories(outP.parent_path(), ec);

        char cmd[2048];
        std::snprintf(cmd, sizeof(cmd),
                      "ffmpeg -y -loglevel error -f rawvideo -pixel_format rgba -video_size %dx%d -framerate %d -i - "
                      "-vf vflip -c:v libx264 -preset medium -crf 20 -maxrate 14M -bufsize 28M -pix_fmt yuv420p "
                      "-color_primaries bt709 -color_trc bt709 -colorspace bt709 -movflags +faststart \"%s\"",
                      screenW_, screenH_, opts_.reelFps, opts_.reelPath.c_str());
#if defined(_WIN32)
        reelPipe_ = _popen(cmd, "wb");
#else
        reelPipe_ = popen(cmd, "w");
#endif
        if (!reelPipe_) {
            std::fprintf(stderr, "[reel] FAILED to launch ffmpeg pipe: %s\n", cmd);
            exitCode_ = 1;
            running_ = false;
            return;
        }
        reelBuf_.resize(static_cast<size_t>(screenW_) * static_cast<size_t>(screenH_) * 4);
        christmas_->resetReelCamera();
        reelRecording_ = true;
        reelActTime_ = 0.0f;
        reelMidFired_ = false;
        std::printf("[reel] recording Act 1/%zu: %s\n", reelActs_.size(), reelActs_[0].label.c_str());
        return;  // next frame renders cleanly from the reset Act 1 starting camera
    }

    // 2. While waiting for a freshly rebuilt tree's photo slots to fill (screen is black), hold pipe writes.
    if (reelWaitingFill_) {
        reelFillWaitSec_ += 1.0f / 60.0f;
        if (!christmas_->allPhotosReady() && reelFillWaitSec_ < 3.0f) {
            SDL_Delay(6);
            return;
        }
        reelWaitingFill_ = false;
        christmas_->resetReelCamera();
        std::printf("[reel] recording Act %d/%zu: %s (photos=%zu)\n", reelAct_ + 1, reelActs_.size(),
                    reelActs_[static_cast<size_t>(reelAct_)].label.c_str(), christmas_->photoCount());
        return;
    }

    // 3. Read back the current resolved frame and stream it to ffmpeg.
    if (reelPipe_) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, screenW_, screenH_, GL_RGBA, GL_UNSIGNED_BYTE, reelBuf_.data());
        for (size_t i = 3; i < reelBuf_.size(); i += 4) reelBuf_[i] = 255;
        if (std::fwrite(reelBuf_.data(), 1, reelBuf_.size(), reelPipe_) != reelBuf_.size()) {
            std::fprintf(stderr, "[reel] ffmpeg pipe write error at frame %d\n", reelFrames_);
            closeReel();
            exitCode_ = 1;
            running_ = false;
            return;
        }
        ++reelFrames_;
    }

    const float reelDt = 1.0f / static_cast<float>(std::max(24, opts_.reelFps));
    reelActTime_ += reelDt;
    const auto& act = reelActs_[static_cast<size_t>(reelAct_)];

    if (reelFrames_ % opts_.reelFps == 0) {
        std::printf("[reel] act %d/%zu  t=%.1fs/%.1fs  total=%d frames  %s\n", reelAct_ + 1, reelActs_.size(),
                    reelActTime_, act.duration, reelFrames_, christmas_->status().c_str());
    }

    if (!reelMidFired_ && reelActTime_ >= act.midTime) {
        reelMidFired_ = true;
        if (act.midShot >= 0) christmas_->setReelShot(act.midShot, act.midShotDur);
        if (!act.midBlink.empty()) christmas_->setReelBlink(act.midBlink);
    }

    if (reelActTime_ >= act.duration) {
        ++reelAct_;
        if (reelAct_ >= static_cast<int>(reelActs_.size())) {
            closeReel();
            exitCode_ = 0;
            running_ = false;
            return;
        }
        const auto& next = reelActs_[static_cast<size_t>(reelAct_)];
        christmas_->startReelTree(
            {next.theme, next.lightStyle, next.bulbStyle, next.blinkPattern, next.startShot, next.startAngle, next.seed});
        reelActTime_ = 0.0f;
        reelFillWaitSec_ = 0.0f;
        reelMidFired_ = false;
        reelWaitingFill_ = true;
    }
}

}  // namespace it
