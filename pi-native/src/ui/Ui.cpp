#include "ui/Ui.h"

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl2.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>

#include "fx/Models.h"
#include "util/FrameStats.h"

namespace it {

namespace {

bool sliderD(const char* label, double& v, double lo, double hi, const char* fmt = "%.3f") {
    return ImGui::SliderScalar(label, ImGuiDataType_Double, &v, &lo, &hi, fmt);
}
bool sliderI(const char* label, int& v, int lo, int hi) { return ImGui::SliderInt(label, &v, lo, hi); }

bool sliderIFinish(const char* label, int& v, int lo, int hi) {
    ImGui::SliderInt(label, &v, lo, hi);
    return ImGui::IsItemDeactivatedAfterEdit();
}
bool sliderDFinish(const char* label, double& v, double lo, double hi, const char* fmt = "%.1f") {
    sliderD(label, v, lo, hi, fmt);
    return ImGui::IsItemDeactivatedAfterEdit();
}

bool comboStr(const char* label, std::string& v, const std::vector<std::string>& items) {
    bool changed = false;
    if (ImGui::BeginCombo(label, v.c_str())) {
        for (const auto& it : items) {
            const bool sel = it == v;
            if (ImGui::Selectable(it.c_str(), sel)) {
                if (!sel) changed = true;
                v = it;
            }
            if (sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return changed;
}

bool comboInt(const char* label, int& v, const std::vector<int>& items) {
    bool changed = false;
    const std::string cur = std::to_string(v);
    if (ImGui::BeginCombo(label, cur.c_str())) {
        for (int it : items) {
            const bool sel = it == v;
            if (ImGui::Selectable(std::to_string(it).c_str(), sel)) {
                if (!sel) changed = true;
                v = it;
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

void applyModernTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 10.0f;
    st.ChildRounding = 7.0f;
    st.FrameRounding = 6.0f;
    st.PopupRounding = 7.0f;
    st.ScrollbarRounding = 6.0f;
    st.GrabRounding = 6.0f;
    st.TabRounding = 6.0f;
    st.WindowPadding = ImVec2(14.0f, 12.0f);
    st.FramePadding = ImVec2(8.0f, 5.0f);
    st.ItemSpacing = ImVec2(8.0f, 6.0f);
    st.WindowBorderSize = 1.0f;
    st.FrameBorderSize = 0.0f;

    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = ImVec4(0.92f, 0.94f, 0.98f, 1.00f);
    c[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.61f, 0.72f, 1.00f);
    c[ImGuiCol_WindowBg] = ImVec4(0.06f, 0.08f, 0.12f, 0.90f);
    c[ImGuiCol_ChildBg] = ImVec4(0.09f, 0.11f, 0.16f, 0.65f);
    c[ImGuiCol_PopupBg] = ImVec4(0.08f, 0.10f, 0.15f, 0.96f);
    c[ImGuiCol_Border] = ImVec4(0.22f, 0.28f, 0.40f, 0.55f);
    c[ImGuiCol_FrameBg] = ImVec4(0.13f, 0.17f, 0.24f, 0.85f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.18f, 0.24f, 0.34f, 0.95f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.22f, 0.32f, 0.48f, 1.00f);
    c[ImGuiCol_TitleBg] = ImVec4(0.06f, 0.08f, 0.12f, 0.95f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.09f, 0.13f, 0.20f, 0.98f);
    c[ImGuiCol_Header] = ImVec4(0.16f, 0.22f, 0.33f, 0.80f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.22f, 0.36f, 0.58f, 0.90f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.26f, 0.46f, 0.78f, 1.00f);
    c[ImGuiCol_Button] = ImVec4(0.17f, 0.24f, 0.36f, 0.92f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.24f, 0.40f, 0.66f, 1.00f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.28f, 0.48f, 0.82f, 1.00f);
    c[ImGuiCol_SliderGrab] = ImVec4(0.32f, 0.56f, 0.94f, 1.00f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.45f, 0.68f, 1.00f, 1.00f);
    c[ImGuiCol_CheckMark] = ImVec4(0.42f, 0.68f, 1.00f, 1.00f);
    c[ImGuiCol_Tab] = ImVec4(0.11f, 0.15f, 0.22f, 0.90f);
    c[ImGuiCol_TabHovered] = ImVec4(0.24f, 0.42f, 0.72f, 0.95f);
    c[ImGuiCol_TabActive] = ImVec4(0.22f, 0.40f, 0.70f, 1.00f);
    c[ImGuiCol_Separator] = ImVec4(0.22f, 0.28f, 0.40f, 0.55f);
}

bool loadNativeDpiFont(ImGuiIO& io, float scale) {
    namespace fs = std::filesystem;
    static const char* const kCandidates[] = {
#if defined(_WIN32)
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "C:/Windows/Fonts/calibri.ttf",
#else
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
#endif
    };
    const float px = std::clamp(16.0f * scale, 14.0f, 44.0f);
    for (const char* path : kCandidates) {
        std::error_code ec;
        if (!fs::exists(path, ec)) continue;
        ImFontConfig cfg;
        cfg.OversampleH = 2;
        cfg.OversampleV = 2;
        if (io.Fonts->AddFontFromFileTTF(path, px, &cfg)) return true;
    }
    return false;
}

bool isInSet(const std::string& name, const std::initializer_list<const char*>& set) {
    for (const char* s : set)
        if (name == s) return true;
    return false;
}

}  // namespace

bool Ui::init(SDL_Window* window, SDL_GLContext ctx, int minScreenDim, const char* glslVersion, float uiScale) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // kiosk: no imgui.ini next to the binary
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    minScreenDim_ = std::max(480, minScreenDim);
    if (!ImGui_ImplSDL2_InitForOpenGL(window, ctx)) return false;
    if (!ImGui_ImplOpenGL3_Init(glslVersion)) return false;
    initialized_ = true;
    applyScale(uiScale);
    return true;
}

void Ui::applyScale(float uiScale) {
    if (!initialized_) return;
    ImGuiIO& io = ImGui::GetIO();
    // Desktop monitors are viewed up close like a PC monitor (~21 px font at 4K);
    // Pi kiosks keep the larger living-room TV scale.
    const float baseK = caps::kDesktop ? std::clamp(0.75f + (minScreenDim_ / 1080.0f) * 0.30f, 1.0f, 1.50f)
                                       : std::max(1.0f, minScreenDim_ / 720.0f);
    scale_ = std::clamp(baseK * std::clamp(uiScale, 0.75f, 1.50f), 0.75f, 3.0f);

    ImGui::GetStyle() = ImGuiStyle();
    applyModernTheme();
    ImGui::GetStyle().ScaleAllSizes(scale_);

    io.Fonts->Clear();
    if (loadNativeDpiFont(io, scale_)) io.FontGlobalScale = 1.0f;
    else io.FontGlobalScale = scale_;
    io.Fonts->Build();
    ImGui_ImplOpenGL3_DestroyFontsTexture();
    ImGui_ImplOpenGL3_CreateFontsTexture();
    resetWindowSize_ = true;
}

void Ui::shutdown() {
    if (!initialized_) return;
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    initialized_ = false;
}

bool Ui::processEvent(const SDL_Event& e) {
    ImGui_ImplSDL2_ProcessEvent(&e);
    const ImGuiIO& io = ImGui::GetIO();
    if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP || e.type == SDL_TEXTINPUT) return io.WantCaptureKeyboard;
    if (e.type == SDL_MOUSEMOTION || e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEWHEEL)
        return io.WantCaptureMouse;
    return false;
}

bool Ui::wantsKeyboard() const { return ImGui::GetIO().WantTextInput; }

void Ui::beginFrame(int logicalW, int logicalH, bool overrideMouse, glm::vec2 mousePos) {
    if (logicalW != lastDisplayW_ || logicalH != lastDisplayH_) {
        lastDisplayW_ = logicalW;
        lastDisplayH_ = logicalH;
        resetWindowSize_ = true;
        resetWindowPos_ = true;
    }
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(logicalW), static_cast<float>(logicalH));
    io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
    if (overrideMouse) io.AddMousePosEvent(mousePos.x, mousePos.y);
    ImGui::NewFrame();
}

void Ui::endFrame() {
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void Ui::toast(const std::string& msg, float seconds) {
    toast_ = msg;
    toastUntil_ = SDL_GetTicks64() / 1000.0 + seconds;
}

void Ui::setSoftwareCursor(bool on) {
    if (initialized_) ImGui::GetIO().MouseDrawCursor = on;
}

bool Ui::toastActive() const { return !toast_.empty() && SDL_GetTicks64() / 1000.0 < toastUntil_; }

void Ui::drawToast() {
    if (!toastActive()) return;
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(ds.x * 0.5f, ds.y - 44.0f * scale_), ImGuiCond_Always, ImVec2(0.5f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.84f);
    ImGui::Begin("##toast", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::TextUnformatted(toast_.c_str());
    ImGui::End();
}

void Ui::loadingOverlay(const std::string& title, const std::string& sub) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(ds.x * 0.5f, ds.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowBgAlpha(0.82f);
    ImGui::Begin("##loading", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoSavedSettings);
    ImGui::SetWindowFontScale(1.45f);
    ImGui::TextUnformatted(title.c_str());
    ImGui::SetWindowFontScale(1.0f);
    if (!sub.empty()) ImGui::TextDisabled("%s", sub.c_str());
    ImGui::End();
}

UiActions Ui::welcomeOverlay() {
    UiActions a;
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(ds.x * 0.5f, ds.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowBgAlpha(0.90f);
    ImGui::Begin("##welcome", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    ImGui::SetWindowFontScale(1.4f);
    ImGui::TextUnformatted("Welcome to Image Tunnel");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextDisabled("Pick a local folder of photos or videos, or open Settings to enter a server URL.");
    ImGui::Spacing();
    if (ImGui::Button("Choose Image Folder...")) a.browseLocalFolder = true;
    if (caps::kVideo) {
        ImGui::SameLine();
        if (ImGui::Button("Choose Video Folder...")) a.browseVideoFolder = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Open Settings (H)")) settingsVisible = true;
    ImGui::End();
    return a;
}

void Ui::nowPlayingOverlay(const std::string& label, bool paused) {
    if (label.empty() && !paused) return;
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(14.0f * scale_, ds.y - 14.0f * scale_), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.55f);
    ImGui::Begin("##nowplaying", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
    if (paused) {
        ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.32f, 1.0f), "[PAUSED]");
        if (!label.empty()) ImGui::SameLine();
    }
    if (!label.empty()) ImGui::TextUnformatted(label.c_str());
    ImGui::End();
}

void Ui::statsOverlay(const StatsInfo& s) {
    ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.65f);
    ImGui::Begin("##stats", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
    const FrameStats& f = *s.frames;
    ImGui::Text("%.1f fps   avg %.2f ms   p99 %.2f ms   cpu %.2f ms", f.fps(), f.avgMs(), f.percentileMs(0.99f),
                f.cpuMs());
    if (s.gpuMs > 0.0f) ImGui::Text("gpu %.2f ms   %s", s.gpuMs, s.hdrActive ? "HDR" : "SDR");
    else ImGui::Text("pipeline %s", s.hdrActive ? "HDR" : "SDR");
    ImGui::PlotLines("##ft", f.history(), static_cast<int>(f.count()), static_cast<int>(f.historyOffset()), nullptr,
                     0.0f, 50.0f, ImVec2(280.0f * scale_, 42.0f * scale_));
    ImGui::Text("draws %d   render %dx%d   auto-quality L%d", s.drawCalls, s.renderW, s.renderH, s.autoQualityLevel);
    ImGui::Text("textures %zu (%zu MB)   ready %zu   loading %zu   images %zu", s.texturesResident, s.textureMB,
                s.texturesReady, s.texturesInflight, s.sequenceSize);
    if (s.livingClips > 0) ImGui::Text("living frames: %d active clips", s.livingClips);
    if (s.temperatureC >= 0) ImGui::Text("SoC %.1f C   throttled %s", s.temperatureC, s.throttled.c_str());
    ImGui::Text("source %s%s", s.source.c_str(), s.offline ? "  [OFFLINE - cache]" : "");
    if (!s.modeStatus.empty()) ImGui::TextUnformatted(s.modeStatus.c_str());
    if (!s.lastImage.empty()) ImGui::Text("showing: %s", s.lastImage.c_str());
    if (!s.videoStats.empty()) ImGui::TextUnformatted(s.videoStats.c_str());
    if (!s.lastError.empty()) ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "%s", s.lastError.c_str());
    ImGui::End();
}

UiActions Ui::settingsPanel(Config& cfg, float maxAniso, const PanelContext& pc) {
    UiActions a;
    if (!settingsVisible) return a;
    ModeSettings& m = cfg.cur();
    auto& g = cfg.globals;
    auto& pi = g.pi;
    auto& fx = g.fx;
    const std::string& mode = cfg.activeMode;

    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float fontPx = ImGui::GetFontSize();
    const bool portrait = ds.x < ds.y;
    const float maxW = std::max(280.0f, ds.x * (portrait ? 0.88f : 0.48f));
    const float minW = std::min(440.0f, maxW);
    const float winW = std::clamp(fontPx * 29.0f, minW, maxW);
    const float winH = std::clamp(std::max(ds.y * 0.72f, fontPx * 36.0f), std::min(280.0f, ds.y * 0.90f), ds.y * 0.88f);
    const ImGuiCond sizeCond = resetWindowSize_ ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
    const ImGuiCond posCond = resetWindowPos_ ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
    resetWindowSize_ = false;
    resetWindowPos_ = false;
    ImGui::SetNextWindowPos(ImVec2(ds.x - 16.0f * scale_, 16.0f * scale_), posCond, ImVec2(1, 0));
    ImGui::SetNextWindowSize(ImVec2(winW, winH), sizeCond);
    const float cMaxW = std::max(280.0f, ds.x * (portrait ? 0.94f : 0.85f));
    const float cMinW = std::min(winW * 0.85f, cMaxW);
    const float cMaxH = std::max(240.0f, ds.y * 0.94f);
    const float cMinH = std::min(280.0f, cMaxH);
    ImGui::SetNextWindowSizeConstraints(ImVec2(cMinW, cMinH), ImVec2(cMaxW, cMaxH));
    const char* title = pc.configMode ? "Image Tunnel Screensaver Settings" : "Image Tunnel Settings  (H to hide)";
    if (!ImGui::Begin(title, pc.configMode ? nullptr : &settingsVisible)) {
        ImGui::End();
        return a;
    }

    // Top action bar
    if (pc.configMode) {
        if (ImGui::Button("Save & Close")) a.saveAndClose = true;
        ImGui::SameLine();
        if (ImGui::Button("Save")) a.save = true;
        ImGui::SameLine();
        if (ImGui::Button("Close without saving")) a.closeNoSave = true;
    } else {
        if (ImGui::Button("Save")) a.save = true;
        ImGui::SameLine();
        if (ImGui::Button(pc.paused ? "Resume (Space)" : "Pause (Space)")) a.togglePause = true;
        ImGui::SameLine();
        if (ImGui::Button("Next (N)")) a.nextMode = true;
        ImGui::SameLine();
        if (ImGui::Button("Favorite (F)")) a.favoriteCurrent = true;
    }
    ImGui::Separator();

    const float availW = ImGui::GetContentRegionAvail().x;
    ImGui::PushItemWidth(std::max(140.0f, availW * 0.46f));

    if (ImGui::BeginTabBar("##settings_tabs")) {
        // ===================================================================== MODE & SCENE
        if (ImGui::BeginTabItem("Mode")) {
            std::vector<std::string> modeItems = Config::modeNames();
            modeItems.push_back("random");
            std::string shown = pi.randomMode ? "random" : mode;
            if (comboStr("Display Mode", shown, modeItems)) {
                if (shown == "random") {
                    pi.randomMode = true;
                } else {
                    pi.randomMode = false;
                    a.modeChanged = true;
                    a.newMode = shown;
                }
            }
            if (pi.randomMode) {
                sliderD("Switch Every (s)", pi.randomInterval, 10, 600, "%.0f");
                comboStr("Mode Transition", pi.randomTransition, {"crossfade", "fade", "warp"});
                ImGui::Checkbox("Include Christmas in Random", &pi.includeChristmasInRandom);
                ImGui::TextDisabled("Active: %s (settings below apply to it)", mode.c_str());
            }

            if (comboStr("Mood Preset", pi.moodPreset, {"museum", "neon", "cinema", "chaos", "classic", "custom"}))
                a.moodChanged = true;

            ImGui::Separator();
            sliderD("Speed", m.cameraSpeed, 0.1, 4.0);
            sliderD("Fog Density", m.fogDensity, 0.0, 0.02, "%.4f");
            sliderD("Opacity", cfg.opacity, 0, 1);
            ImGui::Checkbox("Card Bevel / 3D Slab", &pi.cardBevel);

            if (mode == "floating") {
                ImGui::Separator();
                a.rebuild |= sliderDFinish("Float Radius", m.tunnelRadius, 10, 100);
                a.rebuild |= sliderDFinish("Image Size", m.imageSize, 30, 90);
                a.resetReload |= sliderIFinish("Float Count", m.totalImages, 10, caps::kMaxFloating);
                comboStr("Collisions", m.floatingCollisions, {"off", "makeway", "physics"});
                sliderD("Spin Speed", m.rotationSpeed, 0, 5);
                ImGui::Checkbox("Stop Rotation", &m.noRotation);
            } else if (mode == "tunnel") {
                ImGui::Separator();
                a.rebuild |= sliderDFinish("Tunnel Radius", m.tunnelRadius, 10, 100);
                a.rebuild |= sliderDFinish("Image Size", m.imageSize, 30, 90);
                a.rebuild |= sliderIFinish("Tunnel Depth", m.tunnelRows, 1, caps::kMaxTunnelRows);
                if (comboInt("Image Rotation", m.tunnelRotation, {0, 90, 180, 270})) a.rebuild = true;
                ImGui::Checkbox("Wormhole Curve", &pi.tunnelCurve);
                if (pi.tunnelCurve) sliderD("Curve Strength", pi.tunnelCurveStrength, 0.0, 1.0, "%.2f");
            } else if (mode == "grid") {
                ImGui::Separator();
                a.rebuild |= sliderDFinish("Image Size", m.imageSize, 30, 90);
                a.rebuild |= sliderIFinish("Grid Width", m.gridCols, 2, caps::kMaxGridDim);
                a.rebuild |= sliderIFinish("Grid Height", m.gridRows, 2, caps::kMaxGridDim);
                a.rebuild |= sliderDFinish("Grid Spacing", m.gridSpacing, 100, 1000, "%.0f");
                sliderD("Path Randomness", m.pathRandomness, 0, 1);
                sliderI("Edge Buffer", m.gridEdgeBuffer, 0, 5);
                ImGui::Checkbox("Wave & Banking", &pi.gridWave);
            } else if (mode == "maze") {
                ImGui::Separator();
                ImGui::Checkbox("Show Minimap", &m.showMazeMap);
                if (ImGui::SliderInt("Maze Size", &m.mazeComplexity, 11, caps::kMaxMazeComplexity)) {
                    if (m.mazeComplexity % 2 == 0) m.mazeComplexity += 1;
                }
                a.rebuild |= ImGui::IsItemDeactivatedAfterEdit();
                a.rebuild |= sliderIFinish("Image Count", m.mazeImageCount, 5, caps::kMaxMazeImages);
                sliderD("Walking Speed", m.mazeWalkingSpeed, 0.2, 5.0);
                comboStr("Nav Style", m.navStyle, {"win95", "modern", "curator"});
                sliderD("Spotlight Size", m.mazeSpotlightAngle, 0.1, 3.14159 / 2);
                sliderD("Spotlight Height", m.mazeSpotlightHeight, 2.0, 15.0);
                sliderD("Texture Tiling", m.mazeTextureTiling, 0.5, 8.0);
                if (caps::kDesktop) comboStr("Regen Transition", pi.regenTransition, {"fade", "warp", "flip", "cut"});
                else comboStr("Regen Transition", pi.regenTransition, {"fade", "warp", "cut"});

                // Material pickers with live texture swatches.
                const float sw = std::round(18.0f * scale_);
                auto materialRow = [&](const char* label, std::string& val, GLuint tex) {
                    if (tex) {
                        ImGui::Image(static_cast<ImTextureID>(static_cast<uintptr_t>(tex)), ImVec2(sw, sw));
                        ImGui::SameLine();
                    }
                    a.materialsChanged |= comboStr(label, val, g.availableTextures);
                };
                materialRow("Wall Texture", m.mazeWallTexture, pc.mazeTex[0]);
                materialRow("Floor Texture", m.mazeFloorTexture, pc.mazeTex[1]);
                materialRow("Ceiling Texture", m.mazeCeilingTexture, pc.mazeTex[2]);
            } else if (mode == "Christmas") {
                ImGui::Separator();
                if (ImGui::Button("Generate New Tree")) a.regenerateTree = true;
                ImGui::SameLine();
                ImGui::Checkbox("Include in Random", &pi.includeChristmasInRandom);
                sliderD("New Tree Every (s)", pi.treeRegenInterval, 20.0, 600.0, "%.0f");
                a.rebuild |= comboStr("Tree Theme", pi.treeTheme,
                                      {"random", "classic", "winter", "jewel", "peppermint", "woodland", "adaptive"});
                a.rebuild |= comboStr("Light Style", pi.treeLightStyle,
                                      {"random", "string", "fairy", "cluster", "cascade"});
                {
                    static const char* kBlinkIds[] = {
                        "random",      "combination", "waves",   "sequential",     "slo_glo",         "chasing",
                        "slow_fade",   "twinkle",     "steady",  "red_tip",        "red_tip_parallel",
                        "thermal_flasher", "marquee"};
                    static const char* kBlinkLabels[] = {
                        "Random",                 "Combination (Auto)",  "In Waves",
                        "Sequential",             "Slo-Glo",             "Chasing / Flash",
                        "Slow Fade",              "Twinkle / Flash",     "Steady On",
                        "Retro: Red-Tip Series",  "Retro: Red-Tip Random",
                        "Retro: Plug-In Thermal", "Retro: Marquee Chaser"};
                    int cur = 0;
                    for (int i = 0; i < 13; ++i)
                        if (pi.treeBlinkPattern == kBlinkIds[i]) cur = i;
                    if (ImGui::Combo("Light Pattern", &cur, kBlinkLabels, 13)) pi.treeBlinkPattern = kBlinkIds[cur];
                }
                if (caps::kDesktop) {
                    a.rebuild |= comboStr("Pine Needles", pi.treeNeedles, {"off", "medium", "high", "ultra"});
                }
                a.rebuild |= sliderDFinish("Ornament Density", pi.treeOrnamentDensity, 0.4, 1.6, "%.2f");
                a.resetReload |= sliderIFinish("Photo Ornaments", m.totalImages, 8, caps::kMaxChristmasImages);
                comboStr("Regen Transition", pi.regenTransition, {"fade", "warp", "cut"});
            }
            ImGui::EndTabItem();
        }

        // ===================================================================== SOURCES
        if (ImGui::BeginTabItem("Sources")) {
            ImGui::InputTextWithHint("Server / Root", "http://server:port/  or  /path/to/web-root", &pi.source);
            if (ImGui::IsItemDeactivatedAfterEdit()) a.sourceChanged = true;
            ImGui::SameLine();
            if (ImGui::SmallButton("Apply")) a.sourceChanged = true;

            if (comboStr("Server Folder", g.serverPath, g.imageFolders)) {
                g.serverStart = 1;
                a.reloadSequence = true;
            }
            if (comboStr("Server Quality", g.quality, {"full", "half", "quarter"})) a.reloadSequence = true;
            ImGui::InputInt("Start #", &g.serverStart);
            ImGui::InputInt("End #", &g.serverEnd);
            if (ImGui::Button("Reload Range")) a.reloadSequence = true;
            ImGui::SameLine();
            if (ImGui::Button("Reload Server Config (R)")) a.reloadServer = true;

            ImGui::Separator();
            ImGui::TextDisabled(caps::kDesktop ? "Local images (includes subfolders) or drag & drop files and folders"
                                               : "Local images (includes subfolders)");
            ImGui::InputText("Folder path", &pi.localFolder);
            ImGui::SameLine();
            if (ImGui::SmallButton("Browse...##images")) a.browseLocalFolder = true;
            if (ImGui::Checkbox("Use local image folder", &pi.useLocalFolder)) {
                if (pi.useLocalFolder) {
                    pi.useVideoFolder = false;
                    pi.useVideoFile = false;
                }
                a.reloadSequence = true;
            }

            if (caps::kVideo) {
                ImGui::Separator();
                ImGui::TextDisabled("Local video source: random stills & Living Frames from a folder or single file");
                ImGui::InputText("Video folder", &pi.videoFolder);
                if (ImGui::IsItemDeactivatedAfterEdit() && pi.useVideoFolder) a.reloadSequence = true;
                ImGui::SameLine();
                if (ImGui::SmallButton("Browse...##videos")) a.browseVideoFolder = true;
                if (ImGui::Checkbox("Use local video folder", &pi.useVideoFolder)) {
                    if (pi.useVideoFolder) {
                        pi.useVideoFile = false;
                        pi.useLocalFolder = false;
                    }
                    a.reloadSequence = true;
                }

                ImGui::InputText("Single video file", &pi.videoFile);
                if (ImGui::IsItemDeactivatedAfterEdit() && pi.useVideoFile) a.reloadSequence = true;
                ImGui::SameLine();
                if (ImGui::SmallButton("Browse...##videofile")) a.browseVideoFile = true;
                if (ImGui::Checkbox("Use single video file", &pi.useVideoFile)) {
                    if (pi.useVideoFile) {
                        pi.useVideoFolder = false;
                        pi.useLocalFolder = false;
                    }
                    a.reloadSequence = true;
                }

                bool opts = ImGui::Checkbox("Avoid intros & credits", &pi.videoSkipEnds);
                if (pi.videoSkipEnds) {
                    opts |= comboStr("Skip Amount", pi.videoSkipMode, {"auto", "custom"});
                    if (pi.videoSkipMode == "custom") {
                        opts |= sliderD("Skip Start (min)", pi.videoSkipStartMin, 0.0, 30.0, "%.1f");
                        opts |= sliderD("Skip End (min)", pi.videoSkipEndMin, 0.0, 30.0, "%.1f");
                    }
                }
                if (!pi.useVideoFile) {
                    opts |= sliderD("Skip Shorter Than (s)", pi.videoMinLengthSec, 0.0, 600.0, "%.0f");
                }
                opts |= ImGui::Checkbox("Reject black frames", &pi.videoRejectBlack);
                ImGui::SameLine();
                opts |= ImGui::Checkbox("Crop letterbox", &pi.videoCropLetterbox);
                opts |= ImGui::Checkbox("HDR Tone Map", &pi.videoHdrToneMap);
                ImGui::SameLine();
                opts |= ImGui::Checkbox("Fast Keyframe Grab", &pi.videoKeyframeOnly);
                opts |= ImGui::Checkbox("HW Video Decode (NVDEC/VAAPI)", &pi.videoHwAccel);
                if (caps::kDesktop) {
                    opts |= ImGui::Checkbox("Living Frames (looping video clips)", &pi.livingFrames);
                    if (pi.livingFrames) opts |= sliderI("Active Living Clips", pi.livingFramesCount, 1, 6);
                }
                a.videoOptionsChanged |= opts;
                if (ImGui::Button(pi.useVideoFile ? "Reload video file" : "Rescan video folder")) a.rescanVideos = true;
                if (!pc.videoStatus.empty()) ImGui::TextWrapped("%s", pc.videoStatus.c_str());
            }

            if ((pi.useLocalFolder || pi.useVideoFolder || pi.useVideoFile || pc.hasCustomFiles)) {
                ImGui::Separator();
                if (ImGui::Button("Clear custom (back to server)")) {
                    pi.useLocalFolder = false;
                    pi.useVideoFolder = false;
                    pi.useVideoFile = false;
                    a.clearCustom = true;
                    a.reloadSequence = true;
                }
            }
            ImGui::EndTabItem();
        }

        // ===================================================================== LIGHTING & FX
        if (ImGui::BeginTabItem("Light FX")) {
            const bool hasMoving = (mode != "maze" && mode != "Christmas");
            if (hasMoving) sliderD("Light Speed", m.lightSpeed, 0, 30);
            sliderD("Ambient Brightness", m.ambientIntensity, 0, 3);
            if (hasMoving) a.lightsChanged |= sliderIFinish("Light Count", m.lightCount, 0, caps::kMaxLightCount);
            sliderD("Light Intensity", m.lightIntensity, 0, 3000, "%.0f");
            if (mode != "Christmas") a.lightsChanged |= comboStr("Light Color", m.lightColorMode, {"white", "random", "adaptive"});

            ImGui::Separator();
            ImGui::Checkbox("Adaptive Image Palette", &pi.adaptivePalette);
            if (pi.adaptivePalette) sliderD("Palette Strength", pi.adaptiveStrength, 0.0, 1.0, "%.2f");
            ImGui::Checkbox("Volumetric Light Shafts", &pi.volumetricLights);
            ImGui::SameLine();
            ImGui::Checkbox("Dust Motes", &pi.dustMotes);
            if (pi.volumetricLights) {
                sliderD("Volumetric Intensity", pi.volumetricIntensity, 0.0, 2.0, "%.2f");
                if (caps::kDesktop) {
                    const char* vqLabels[] = {"Fast (Analytic)", "Medium (Raymarched)", "High (God-Rays)"};
                    int vq = std::clamp(pi.volumetricQuality, 0, 2);
                    if (ImGui::Combo("Volumetric Quality", &vq, vqLabels, 3)) pi.volumetricQuality = vq;
                } else {
                    const char* vqLabels[] = {"Fast (Analytic)", "Medium (Raymarched)"};
                    int vq = std::clamp(pi.volumetricQuality, 0, 1);
                    if (ImGui::Combo("Volumetric Quality", &vq, vqLabels, 2)) pi.volumetricQuality = vq;
                }
            }
            if (ImGui::Checkbox("Audio Reactive Pulse", &pi.audioReactive)) a.audioChanged = true;
            if (pi.audioReactive) sliderD("Audio Sensitivity", pi.audioSensitivity, 0.0, 2.0, "%.2f");

            if (hasMoving) {
                ImGui::Separator();
                a.lightsChanged |= ImGui::Checkbox("Light FX (off = classic orbs)", &fx.enabled);
                if (fx.enabled) {
                    sliderD("Chaos", fx.chaos, 0.0, 1.0, "%.2f");
                    a.lightsChanged |= ImGui::Checkbox("Flight Paths", &fx.paths);
                    ImGui::SameLine();
                    a.lightsChanged |= ImGui::Checkbox("Models", &fx.models);
                    ImGui::SameLine();
                    ImGui::Checkbox("Particles", &fx.emitters);
                    ImGui::Checkbox("Light Flashes", &fx.flashes);
                    ImGui::SameLine();
                    ImGui::Checkbox("Picture Hits", &fx.impacts);
                    ImGui::SameLine();
                    ImGui::Checkbox("Bloom", &fx.bloom);
                    a.lightsChanged |= ImGui::Checkbox("Spotlights", &fx.spotlights);
                    if (fx.spotlights) {
                        ImGui::SameLine();
                        ImGui::Checkbox("Spotlight Shadows", &fx.shadows);
                    }
                    if (fx.impacts) sliderD("Max Hits / min", fx.impactsPerMinute, 0.0, 20.0, "%.1f");
                    if (fx.emitters) sliderI("Max Particles", fx.maxParticles, 0, caps::kMaxParticles);
                    if (fx.spotlights && fx.shadows) {
                        sliderI("Shadowed Spots", fx.maxShadowedSpots, 0, caps::kMaxShadowedSpots);
                        std::vector<int> res;
                        for (int r = 256; r <= caps::kMaxFxShadowRes; r *= 2) res.push_back(r);
                        comboInt("Spot Shadow Res", fx.shadowRes, res);
                    }

                    // Expose FxSettings::disabledModels with theme pack quick toggles!
                    if (fx.models && ImGui::CollapsingHeader("Enabled 3D Models")) {
                        const auto& lib = fx::modelLibrary();
                        auto setFilter = [&](auto keepPred) {
                            fx.disabledModels.clear();
                            for (const auto& def : lib)
                                if (!keepPred(def.name)) fx.disabledModels.push_back(def.name);
                            a.lightsChanged = true;
                        };
                        if (ImGui::SmallButton("All")) setFilter([](const std::string&) { return true; });
                        ImGui::SameLine();
                        if (ImGui::SmallButton("None")) setFilter([](const std::string&) { return false; });
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Cozy")) {
                            setFilter([](const std::string& n) {
                                return isInSet(n, {"lantern", "candle", "lava_lamp", "desk_lamp", "flashlight",
                                                   "lighthouse", "teapot", "campfire", "chandelier", "bulb", "torch"});
                            });
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Sci-Fi")) {
                            setFilter([](const std::string& n) {
                                return isInSet(n, {"ufo", "rocket", "planet", "saturn", "raygun", "satellite", "robot",
                                                   "comet", "star", "crystal", "orb"});
                            });
                        }
                        if (ImGui::BeginTable("##models_tbl", 2, ImGuiTableFlags_SizingStretchSame)) {
                            for (const auto& def : lib) {
                                ImGui::TableNextColumn();
                                auto it = std::find(fx.disabledModels.begin(), fx.disabledModels.end(), def.name);
                                bool enabled = (it == fx.disabledModels.end());
                                if (ImGui::Checkbox(def.name.c_str(), &enabled)) {
                                    if (enabled && it != fx.disabledModels.end()) fx.disabledModels.erase(it);
                                    else if (!enabled && it == fx.disabledModels.end())
                                        fx.disabledModels.push_back(def.name);
                                    a.lightsChanged = true;
                                }
                            }
                            ImGui::EndTable();
                        }
                    }
                }
            }
            ImGui::EndTabItem();
        }

        // ===================================================================== QUALITY & DISPLAY
        if (ImGui::BeginTabItem("Quality")) {
            bool q = false;
            if (caps::kDesktop) {
                if (comboStr("Quality Preset", pi.qualityPreset, {"low", "medium", "high", "ultra", "custom"}))
                    a.presetChanged = true;
                const char* capLabels[] = {"Unlocked (VRR / no vsync)", "30 fps", "60 fps", "120 fps"};
                const int values[] = {0, 30, 60, 120};
                int idx = pi.frameCap == 0 ? 0 : pi.frameCap <= 30 ? 1 : pi.frameCap <= 60 ? 2 : 3;
                if (ImGui::Combo("Frame Cap", &idx, capLabels, 4)) {
                    pi.frameCap = values[idx];
                    a.frameCapChanged = true;
                }
                if (!pc.pacing.empty()) ImGui::TextDisabled("pacing: %s", pc.pacing.c_str());
            } else {
                if (comboStr("Quality Preset", pi.qualityPreset, {"performance", "quality", "custom"}))
                    a.presetChanged = true;
                ImGui::TextDisabled("performance: 60 fps   quality: 30 fps + HDR, bloom, Light FX");
                if (comboInt("Frame Cap", pi.frameCap, {60, 30})) {
                    a.frameCapChanged = true;
                    pi.qualityPreset = "custom";
                }
            }
            comboInt("Monitor Rotation (CW)", pi.rotation, {0, 90, 180, 270});

            ImGui::Separator();
            q |= ImGui::Checkbox("Linear HDR Pipeline", &pi.hdrPipeline);
            if (pi.hdrPipeline) {
                comboStr("Tone Mapper", pi.toneMap, {"agx", "pbr_neutral", "aces", "none"});
                sliderD("Exposure", pi.exposure, 0.25, 3.0, "%.2f");
            }
            q |= ImGui::Checkbox("Soft Shadows (PCF)", &pi.softShadows);
            if (caps::kDesktop) {
                ImGui::Checkbox("Depth of Field (Floating)", &pi.dofEnabled);
                if (pi.dofEnabled) sliderD("DoF Strength", pi.dofStrength, 0.0, 1.0, "%.2f");
            }

            ImGui::Separator();
            q |= sliderD("Render Scale", pi.renderScale, 0.5, caps::kMaxRenderScale, "%.2f");
            if (caps::kDesktop) q |= comboInt("MSAA", pi.msaa, {0, 2, 4, 8});
            else q |= comboInt("MSAA", pi.msaa, {0, 4});
            const int maxA = std::max(1, std::min(caps::kMaxAnisotropy, static_cast<int>(maxAniso)));
            if (sliderI("Anisotropy", m.anisotropyLevel, 1, maxA)) a.anisoChanged = true;
            q |= sliderI("Lights per Draw", pi.maxLights, 1, caps::kMaxLightsPerDraw);
            if (caps::kDesktop) {
                if (comboStr("Maze Shadows", pi.mazeShadows, {"off", "nearest", "all"})) q = true;
                if (pi.mazeShadows != "off" &&
                    comboInt("Maze Shadow Res", m.mazeShadowRes, {256, 512, 1024, 2048, 4096}))
                    q = true;
            } else {
                if (comboStr("Maze Shadows", pi.mazeShadows, {"off", "nearest"})) q = true;
                if (pi.mazeShadows == "nearest" && comboInt("Maze Shadow Res", m.mazeShadowRes, {256, 512})) q = true;
            }
            q |= ImGui::Checkbox("Normal Maps (maze)", &pi.normalMaps);
            if (caps::kDesktop) {
                ImGui::SameLine();
                q |= ImGui::Checkbox("Roughness/PBR (maze)", &pi.roughnessMaps);
            }
            const std::vector<int> edges =
                caps::kDesktop ? std::vector<int>{512, 1024, 2048, 4096} : std::vector<int>{256, 512, 1024, 2048};
            if (comboInt("Max Texture Edge", pi.maxTextureEdge, edges)) {
                a.resetReload = true;
                q = true;
            }
            a.resetReload |= sliderIFinish("Texture Budget (MB)", pi.textureMemoryMB, 128, caps::kDesktop ? 16384 : 2048);
            int uploadMB = std::max(1, pi.uploadBytesPerFrame / (1024 * 1024));
            if (sliderI("Upload MB / Frame", uploadMB, 1, caps::kDesktop ? 128 : 32))
                pi.uploadBytesPerFrame = uploadMB * 1024 * 1024;
            sliderI("Textures / Frame", m.maxUploadsPerFrame, 1, 20);
            ImGui::Checkbox("Auto Quality", &pi.autoQuality);
            if (q) pi.qualityPreset = "custom";
            ImGui::EndTabItem();
        }

        // ===================================================================== SYSTEM & EXTRAS
        if (ImGui::BeginTabItem("System")) {
            ImGui::Checkbox("Show Performance (P)", &g.showStats);
            ImGui::Checkbox("Show Now Playing Caption (I)", &pi.showNowPlaying);
            if (sliderDFinish("UI Scale", pi.uiScale, 0.75, 1.50, "%.2f")) a.uiScaleChanged = true;
            if (caps::kDesktop) {
                ImGui::Checkbox("3D SBS Mode", &g.useStereo);
                if (g.useStereo) {
                    sliderD("3D Separation", m.stereoEyeSep, 0.0, 2.0);
                    sliderD("SBS FOV Widen", m.stereoFOVBoost, 0.0, 80.0, "%.0f");
                }
#if defined(IT_WINDOWS)
                ImGui::Checkbox("Run on All Monitors (/s)", &pi.multiMonitorAll);
#endif
                if (pc.windowed && ImGui::Button("Toggle Fullscreen (F11)")) a.toggleFullscreen = true;
            }

            ImGui::Separator();
            if (ImGui::Checkbox("LAN Web Remote Control", &pi.webRemote)) a.remoteChanged = true;
            if (pi.webRemote) {
                ImGui::InputInt("Remote Port", &pi.webRemotePort);
                if (ImGui::IsItemDeactivatedAfterEdit()) a.remoteChanged = true;
                if (pc.remoteRunning)
                    ImGui::TextColored(ImVec4(0.45f, 0.88f, 0.55f, 1.0f), "Listening on http://<this-ip>:%d/",
                                       pc.remotePort);
            }

            ImGui::Separator();
            ImGui::TextDisabled("Hotkeys:");
            ImGui::TextDisabled("  H: Settings    P: Stats    I: Now Playing    Space: Pause");
            ImGui::TextDisabled("  1-5: Modes     6: Random   N: Next Mode      F: Favorite");
            ImGui::TextDisabled("  R: Reload      F11: Fullscreen   Esc / Ctrl+Q: Quit");

            ImGui::Separator();
            if (!caps::kDesktop) {
                if (ImGui::Button("Quit (stop kiosk)")) a.quit = true;
            } else if (!pc.configMode) {
                if (ImGui::Button("Quit")) a.quit = true;
            }
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::PopItemWidth();
    ImGui::End();
    return a;
}

}  // namespace it
