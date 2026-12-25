#pragma once
// Dear ImGui overlays: modernized tabbed settings panel, stats overlay, loading/welcome cards,
// Now Playing HUD, and toasts.

#include <SDL.h>

#include <string>

#include <glm/vec2.hpp>

#include "config/Config.h"
#include "render/GlApi.h"

namespace it {

class FrameStats;

struct UiActions {
    bool modeChanged = false;
    std::string newMode;
    bool rebuild = false;           // rebuild current mode scene
    bool reloadSequence = false;    // image list changed (folder / quality / range / local folder)
    bool resetReload = false;       // drop buffered textures and rebuild
    bool lightsChanged = false;     // moving light count / colour mode
    bool materialsChanged = false;  // maze textures
    bool anisoChanged = false;
    bool frameCapChanged = false;
    bool save = false;
    bool reloadServer = false;
    bool quit = false;
    // desktop / screensaver
    bool sourceChanged = false;       // image source field applied
    bool clearCustom = false;         // drop drag & dropped files, back to server/folder images
    bool toggleFullscreen = false;
    bool saveAndClose = false;        // screensaver settings window: Save & Close
    bool closeNoSave = false;
    bool presetChanged = false;       // hardware quality preset picked
    bool moodChanged = false;         // artistic mood preset picked
    bool browseLocalFolder = false;   // folder picker for the image folder
    bool browseVideoFolder = false;   // folder picker for the video folder
    bool browseVideoFile = false;     // file picker for a single video file
    bool rescanVideos = false;
    bool videoOptionsChanged = false; // skip / clean-up / HDR / living-frame options
    bool remoteChanged = false;       // web remote enabled/port changed
    bool audioChanged = false;        // audio reactivity toggled
    bool togglePause = false;
    bool nextMode = false;
    bool favoriteCurrent = false;
    bool uiScaleChanged = false;
    bool regenerateTree = false;
};

struct PanelContext {
    bool configMode = false;        // Windows screensaver settings window (/c)
    bool windowed = false;
    bool hasCustomFiles = false;
    bool paused = false;
    bool remoteRunning = false;
    int remotePort = 8080;
    std::string pacing;             // frame pacing description
    std::string videoStatus;        // video folder: scan progress / video count
    GLuint mazeTex[3] = {0, 0, 0};  // wall / floor / ceiling thumbnails
};

struct StatsInfo {
    const FrameStats* frames = nullptr;
    float gpuMs = 0.0f;  // desktop GL timer queries; 0 = unavailable
    int drawCalls = 0;
    size_t texturesResident = 0;
    size_t textureMB = 0;
    size_t texturesReady = 0;
    size_t texturesInflight = 0;
    size_t sequenceSize = 0;
    float temperatureC = -1;
    std::string throttled;
    int autoQualityLevel = 0;
    std::string source;
    bool offline = false;
    std::string modeStatus;
    std::string lastImage;
    std::string lastError;
    std::string videoStats;
    int renderW = 0, renderH = 0;
    bool hdrActive = false;
    int livingClips = 0;
};

class Ui {
public:
    bool init(SDL_Window* window, SDL_GLContext ctx, int minScreenDim, const char* glslVersion,
              float uiScale = 1.0f);
    void applyScale(float uiScale);
    void shutdown();
    bool processEvent(const SDL_Event& e);  // true if ImGui wants the event
    bool wantsKeyboard() const;

    void beginFrame(int logicalW, int logicalH, bool overrideMouse = false, glm::vec2 mousePos = {0.0f, 0.0f});
    void endFrame();  // renders draw data into the bound framebuffer

    UiActions settingsPanel(Config& cfg, float maxAniso, const PanelContext& pc);
    void statsOverlay(const StatsInfo& info);
    void loadingOverlay(const std::string& title, const std::string& sub);
    UiActions welcomeOverlay();  // first-run prompt when no source is configured
    void nowPlayingOverlay(const std::string& label, bool paused);
    void toast(const std::string& msg, float seconds = 2.5f);
    bool toastActive() const;
    void setSoftwareCursor(bool on);  // ImGui draws the pointer (rotated displays)
    void drawToast();

    bool settingsVisible = false;

private:
    bool initialized_ = false;
    int minScreenDim_ = 1080;
    int lastDisplayW_ = 0;
    int lastDisplayH_ = 0;
    float scale_ = 1.0f;
    bool resetWindowSize_ = false;
    bool resetWindowPos_ = false;
    std::string toast_;
    double toastUntil_ = 0;
};

}  // namespace it
