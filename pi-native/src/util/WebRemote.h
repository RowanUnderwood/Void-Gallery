#pragma once
// Lightweight zero-dependency embedded LAN HTTP remote control server. Ideal for controlling a
// headless Raspberry Pi 5 kiosk or RTX Spark appliance from a phone or desktop browser.

#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

namespace it {

struct RemoteCommand {
    std::string type;   // "switch_mode" | "next_mode" | "pause" | "mood" | "quality" | "favorite" | "save" | "config_patch"
    std::string value;
    nlohmann::json patch;
};

struct RemoteSnapshot {
    std::string activeMode;
    bool randomMode = false;
    bool paused = false;
    float fps = 0.0f;
    float gpuMs = 0.0f;
    float tempC = -1.0f;
    std::string nowPlaying;
    std::string qualityPreset;
    std::string moodPreset;
    double chaos = 0.5;
    double speed = 1.0;
    bool fxEnabled = true;
    bool adaptivePalette = true;
    bool volumetricLights = true;
    bool tunnelCurve = false;
    bool hdrPipeline = true;
    double opacity = 1.0;
    nlohmann::json config;   // full Config::toJson() snapshot
    nlohmann::json caps;     // platform limits, feature flags, and 3D model list
    nlohmann::json runtime;  // live stats/diagnostics (source, render size, textures, status, errors)
};

class WebRemote {
public:
    WebRemote() = default;
    ~WebRemote();

    // Starts/restarts or stops the server. Safe to call when settings change.
    void configure(bool enabled, int port);
    void stop();
    bool running() const { return running_.load(); }
    int port() const { return port_; }

    // Main thread calls once per frame to publish current state and drain pending remote commands.
    void publishState(const RemoteSnapshot& s);
    std::vector<RemoteCommand> pollCommands();

private:
    void serverLoop();
    void handleClient(intptr_t sock);

    std::atomic<bool> running_{false};
    std::atomic<bool> stopFlag_{false};
    int port_ = 0;
    intptr_t listenSock_ = -1;
    std::thread thread_;

    std::mutex stateMu_;
    RemoteSnapshot state_;

    std::mutex cmdMu_;
    std::deque<RemoteCommand> cmds_;
};

}  // namespace it
