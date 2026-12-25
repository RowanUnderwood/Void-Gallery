#pragma once

#include <SDL.h>

#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "assets/AsyncLoader.h"
#include "assets/LivingFrames.h"
#include "assets/TextureStreamer.h"
#include "config/Config.h"
#include "modes/Mode.h"
#include "modes/MovingLights.h"
#include "render/Bloom.h"
#include "render/Gl.h"
#include "render/Renderer.h"
#include "ui/Ui.h"
#include "util/AudioReactive.h"
#include "util/FramePacer.h"
#include "util/FrameStats.h"
#include "util/GpuTimer.h"
#include "util/Thermal.h"
#include "util/WebRemote.h"

namespace it {

class ChristmasMode;
class MazeMode;
class VideoIndex;
class VideoSource;
struct VideoGrabOptions;

// Windows screensaver protocol: /s run, /c configure, /p <hwnd> preview. None = normal program.
enum class SaverMode { None, Run, Config, Preview };

struct AppOptions {
    std::string source;          // nginx base URL or local web-root directory (overrides the saved one)
    std::string configSpec;      // default: tunnel_config_potato.json (Pi) / tunnel_config.json (desktop)
    std::string cacheDir;        // default: platform::cacheDir()
    std::string configDir;       // default: platform::configDir()
    bool windowed = false;
    bool sizeSet = false;
    int width = 1920, height = 1080, refresh = 60;  // Pi display mode / --windowed --size / --christmas-reel
    int rotation = -1;  // --rotate: monitor rotation (deg CW); overrides config when >= 0
    int frameCap = -1;  // --frame-cap: 30 | 60 | 120 overrides config; 0 = vsync off / unlocked
    int decodeThreads = 0;  // 0 = auto
    std::string benchMode;
    float benchSeconds = 120.0f;
    std::string benchCsv;
    std::string shotPath;        // --shot: save the window as PNG `shotDelay` s after the scene is ready, then quit
    float shotDelay = 4.0f;
    std::string reelPath;        // --christmas-reel: single-run multi-tree hero video capture via ffmpeg pipe
    int reelFps = 60;
    SaverMode saver = SaverMode::None;
    void* previewParent = nullptr;  // HWND for /p
    int webRemotePort = -1;         // --web-remote [port]: >= 0 enables LAN web remote
};

// Exit codes understood by deploy/imagetunnel.service.
constexpr int kExitRestart = 0;    // Esc / crash: systemd restarts the app
constexpr int kExitStop = 10;      // Ctrl+Q: RestartPreventExitStatus=10
constexpr int kExitBenchFail = 2;

class App {
public:
    int run(const AppOptions& opts);

private:
    bool initWindow();
    void createBlankWindows();
    void shutdown();
    void saveShot();  // --shot
    void initReel();
    void closeReel();
    float reelFadeAlpha() const;
    void reelStepAfterRender();

    void loadConfig(bool useOverride);
    std::string resolveSource(const json* local) const;
    void applySource();
    bool fetchJson(const std::string& spec, json& out);
    void saveConfig();
    void reloadFromServer();
    void loadSequence();
    void switchMode(const std::string& name);
    void rebuildMode();
    void configureStreamer();
    void applySwapInterval();
    void applyActions(const UiActions& a);
    void handleEvents();
    void handleDrop();
    void toggleFullscreen();
    void frame();
    void renderScene(bool stereo);

    // Video source (folder or single file; IT_VIDEO builds, no-ops elsewhere).
    bool startVideoSequence();      // true if a local video folder or single file is now the image source
    void updateVideo();             // per frame: pick up a finished scan, save learned facts
    void applyVideoOptions();
    std::string videoStatus(bool forOverlay) const;
    double effectiveVideoMinLength() const;
    void browseFolder(bool video);
    void browseVideoFile();
    void pollWebRemote();
    void favoriteCurrent();
    void triggerNextMode();
    void updateAdaptivePalette(float dt);
    void syncLivingFrames();

    float effectiveRenderScale() const;
    bool updateRandomMode(float dt, bool loading);
    int effectiveTextureEdge(int preferred) const;
    int videoTextureEdge() const;
    size_t videoReserveFrames() const;
    std::string pickRandomNext();  // random mode: the next mode, or "" to wait for more video frames

    AppOptions opts_;
    std::string overridePath_;
    std::string sourceSpec_;
    SDL_Window* window_ = nullptr;
    SDL_GLContext gl_ = nullptr;
    std::vector<SDL_Window*> blankWindows_;  // screensaver: black windows on the other monitors
    void* previewChild_ = nullptr;
    int screenW_ = 0, screenH_ = 0;    // scan-out (window) size
    int logicalW_ = 1, logicalH_ = 1;  // virtual screen after monitor rotation
    float refreshHz_ = 60.0f;
#if !defined(IT_DESKTOP_GL)
    bool pace30_ = false;              // Pi: 30 fps via paced swaps (KMSDRM ignores interval 2)
#endif
    FramePacer pacer_;                 // desktop: 30 / 60 / 120 / unlocked

    Config cfg_;
    std::shared_ptr<ImageSource> source_;
    std::unordered_map<std::string, std::string> manifest_;
    std::vector<std::string> customFiles_;   // drag & dropped images (desktop)
    std::vector<std::string> dropPending_;
    std::shared_ptr<VideoIndex> videoIndex_;
    std::shared_ptr<VideoSource> videoSource_;
    bool videoActive_ = false;         // the video folder is the current image source
    uint64_t videoGen_ = 0;            // index generation the streamer's list was built from

    std::unique_ptr<AsyncLoader> loader_;
    std::unique_ptr<TextureStreamer> streamer_;
    std::unique_ptr<Renderer> gfx_;
    std::unique_ptr<Bloom> bloom_;  // Light FX glow, created on first use
    std::unique_ptr<gl::SceneTarget> target_;
    Camera cam_;
    MovingLights lights_;
    std::unique_ptr<ModeContext> ctx_;
    std::map<std::string, std::unique_ptr<Mode>> modes_;
    Mode* mode_ = nullptr;
    MazeMode* maze_ = nullptr;
    ChristmasMode* christmas_ = nullptr;

    Ui ui_;
    FrameStats stats_;
    BenchRecorder bench_;
    AutoQuality autoQ_;
    std::unique_ptr<ThermalMonitor> thermal_;
    std::unique_ptr<GpuTimer> gpuTimer_;
    std::unique_ptr<LivingFrames> living_;
    WebRemote remote_;
    AudioReactive audio_;

    bool running_ = true;
    bool paused_ = false;
    int exitCode_ = kExitRestart;
    bool benchStarted_ = false;
    bool benchPassed_ = true;
    float time_ = 0.0f;
    float readySince_ = -1.0f;
    float mouseTravel_ = 0.0f;         // screensaver: exit once the mouse really moves
    uint64_t lastFrame_ = 0;
    uint64_t lastSwap_ = 0;
    uint64_t frameIndex_ = 0;
    bool cursorShown_ = true;
    bool relativeMouse_ = false;       // rotated monitor: own cursor from relative motion
    glm::vec2 cursor_{0.0f};           // mouse position in logical (rotated) pixels
    enum class RandomPhase { None, Out, In };
    RandomPhase randomPhase_ = RandomPhase::None;
    std::string randomNext_;
    float randomFade_ = 0.0f;
    bool captureCrossfade_ = false;
    bool glDebug_ = false;  // IT_GL_DEBUG=1: report glGetError() every frame

    // Single-run Christmas hero showcase video capture (--christmas-reel)
    struct ReelAct {
        std::string label;
        std::string theme;
        std::string lightStyle;
        std::string bulbStyle;
        std::string blinkPattern;
        int startShot = 0;
        float startAngle = 0.0f;
        uint32_t seed = 0;
        float duration = 11.0f;
        float midTime = 5.0f;
        int midShot = -1;
        float midShotDur = 6.0f;
        std::string midBlink;
    };
    std::vector<ReelAct> reelActs_;
    FILE* reelPipe_ = nullptr;
    std::vector<unsigned char> reelBuf_;
    int reelAct_ = 0;
    float reelActTime_ = 0.0f;
    float reelWarmupSec_ = 0.0f;
    float reelFillWaitSec_ = 0.0f;
    bool reelMidFired_ = false;
    bool reelRecording_ = false;
    bool reelWaitingFill_ = false;
    int reelFrames_ = 0;
};

}  // namespace it
