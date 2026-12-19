#include "util/WebRemote.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
using SockLen = int;
static void closeSock(intptr_t s) { closesocket(static_cast<SOCKET>(s)); }
static bool sockValid(intptr_t s) { return static_cast<SOCKET>(s) != INVALID_SOCKET; }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SockLen = socklen_t;
static void closeSock(intptr_t s) { close(static_cast<int>(s)); }
static bool sockValid(intptr_t s) { return s >= 0; }
#endif

namespace it {

namespace {

const char* kRemoteHtml = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Image Tunnel Remote</title>
<style>
*{box-sizing:border-box}body{margin:0;padding:18px;font-family:-apple-system,BlinkMacSystemFont,Segoe UI,Roboto,sans-serif;
background:#0b0e14;color:#e8edf5;max-width:520px;margin:0 auto}
h1{font-size:1.35rem;margin:0 0 4px;font-weight:600;letter-spacing:.02em}
.sub{color:#8b97ab;font-size:.85rem;margin-bottom:16px}
.card{background:#151b26;border:1px solid #253045;border-radius:14px;padding:14px;margin-bottom:14px}
.row{display:flex;gap:8px;flex-wrap:wrap;margin-top:8px}
button{flex:1;min-width:86px;padding:10px 12px;border-radius:10px;border:1px solid #2d3b55;background:#1c2536;
color:#e8edf5;font-size:.9rem;font-weight:500;cursor:pointer}
button.active{background:#2d6cdf;border-color:#4f8bff;color:#fff}
button:active{transform:scale(.98)}
label{display:flex;justify-content:space-between;align-items:center;font-size:.9rem;margin:10px 0 4px;color:#c7d2e4}
input[type=range]{width:100%;accent-color:#4f8bff}
.pill{display:inline-block;padding:3px 9px;border-radius:999px;background:#1d2738;color:#9cc2ff;font-size:.78rem;margin-right:6px}
.now{font-size:.86rem;color:#b8c6db;word-break:break-word;margin-top:6px}
</style></head><body>
<h1>Image Tunnel</h1>
<div class="sub" id="stats">Connecting...</div>
<div class="card">
  <div style="font-size:.8rem;color:#8b97ab;text-transform:uppercase;letter-spacing:.06em">Display Mode</div>
  <div class="row" id="modes"></div>
  <div class="row">
    <button onclick="act('pause')" id="pauseBtn">Pause</button>
    <button onclick="act('next_mode')">Next Mode</button>
    <button onclick="act('favorite')">Favorite</button>
  </div>
</div>
<div class="card">
  <div style="font-size:.8rem;color:#8b97ab;text-transform:uppercase;letter-spacing:.06em">Mood Presets</div>
  <div class="row" id="moods"></div>
</div>
<div class="card">
  <div style="font-size:.8rem;color:#8b97ab;text-transform:uppercase;letter-spacing:.06em">Live Controls</div>
  <label>Speed <span id="speedVal">1.0</span></label>
  <input id="speed" type="range" min="0.1" max="4.0" step="0.05" oninput="speedVal.textContent=this.value" onchange="patch({speed:+this.value})">
  <label>Light FX Chaos <span id="chaosVal">0.50</span></label>
  <input id="chaos" type="range" min="0" max="1" step="0.05" oninput="chaosVal.textContent=this.value" onchange="patch({chaos:+this.value})">
  <div class="row">
    <button id="fxBtn" onclick="toggle('fxEnabled')">Light FX</button>
    <button id="palBtn" onclick="toggle('adaptivePalette')">Palette</button>
    <button id="volBtn" onclick="toggle('volumetricLights')">Volumetric</button>
    <button id="crvBtn" onclick="toggle('tunnelCurve')">Wormhole</button>
  </div>
</div>
<div class="card">
  <div style="font-size:.8rem;color:#8b97ab;text-transform:uppercase;letter-spacing:.06em">Now Showing</div>
  <div class="now" id="now">-</div>
  <div class="row"><button onclick="act('save')">Save Config</button></div>
</div>
<script>
let S={};
const MODES=['floating','tunnel','grid','maze','random'];
const MOODS=['museum','neon','cinema','chaos','classic'];
async function act(type,value=''){await fetch('/api/action',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({type,value})});setTimeout(poll,150);}
async function patch(obj){await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(obj)});setTimeout(poll,150);}
function toggle(k){const o={};o[k]=!S[k];patch(o);}
function render(){
  const cur=S.randomMode?'random':S.activeMode;
  modes.innerHTML=MODES.map(m=>`<button class="${cur===m?'active':''}" onclick="act('switch_mode','${m}')">${m}</button>`).join('');
  moods.innerHTML=MOODS.map(m=>`<button class="${S.moodPreset===m?'active':''}" onclick="act('mood','${m}')">${m}</button>`).join('');
  pauseBtn.textContent=S.paused?'Resume':'Pause';
  pauseBtn.className=S.paused?'active':'';
  fxBtn.className=S.fxEnabled?'active':'';
  palBtn.className=S.adaptivePalette?'active':'';
  volBtn.className=S.volumetricLights?'active':'';
  crvBtn.className=S.tunnelCurve?'active':'';
  if(document.activeElement!==speed){speed.value=S.speed??1;speedVal.textContent=(S.speed??1).toFixed(2);}
  if(document.activeElement!==chaos){chaos.value=S.chaos??0.5;chaosVal.textContent=(S.chaos??0.5).toFixed(2);}
  const t=S.tempC>=0?` · ${S.tempC.toFixed(0)}°C`:'';
  const g=S.gpuMs>0?` · GPU ${S.gpuMs.toFixed(1)} ms`:'';
  stats.innerHTML=`<span class="pill">${(S.fps||0).toFixed(0)} fps${g}${t}</span><span class="pill">${S.activeMode||''}</span>`;
  now.textContent=S.nowPlaying||'-';
}
async function poll(){try{const r=await fetch('/api/state');S=await r.json();render();}catch(e){stats.textContent='Disconnected';}}
poll();setInterval(poll,1500);
</script></body></html>)HTML";

void sendResponse(intptr_t sock, int code, const char* status, const char* contentType, const std::string& body) {
    char hdr[384];
    const int n = std::snprintf(
        hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n"
        "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type\r\n\r\n",
        code, status, contentType, body.size());
    if (n > 0) {
        send(static_cast<int>(sock), hdr, n, 0);
        if (!body.empty()) send(static_cast<int>(sock), body.data(), static_cast<int>(body.size()), 0);
    }
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool parseHeaders(const std::string& headerBlock, size_t& contentLength, bool& expectContinue) {
    contentLength = 0;
    expectContinue = false;
    size_t pos = headerBlock.find("\r\n");
    if (pos == std::string::npos) return true;
    pos += 2;
    while (pos < headerBlock.size()) {
        size_t end = headerBlock.find("\r\n", pos);
        if (end == std::string::npos) end = headerBlock.size();
        const std::string line = headerBlock.substr(pos, end - pos);
        const size_t colon = line.find(':');
        if (colon != std::string::npos) {
            const std::string name = toLowerAscii(line.substr(0, colon));
            size_t v0 = colon + 1;
            while (v0 < line.size() && (line[v0] == ' ' || line[v0] == '\t')) ++v0;
            const std::string val = line.substr(v0);
            if (name == "content-length") {
                char* endp = nullptr;
                const long long parsed = std::strtoll(val.c_str(), &endp, 10);
                if (endp == val.c_str() || parsed < 0) return false;
                contentLength = static_cast<size_t>(parsed);
            } else if (name == "expect") {
                if (toLowerAscii(val).find("100-continue") != std::string::npos) expectContinue = true;
            }
        }
        pos = end + 2;
    }
    return true;
}

}  // namespace

WebRemote::~WebRemote() { stop(); }

void WebRemote::configure(bool enabled, int port) {
    if (!enabled) {
        stop();
        return;
    }
    if (running_.load() && port_ == port) return;
    stop();
#if defined(_WIN32)
    static const bool wsa = [] {
        WSADATA wd;
        return WSAStartup(MAKEWORD(2, 2), &wd) == 0;
    }();
    (void)wsa;
#endif
    const intptr_t s = static_cast<intptr_t>(socket(AF_INET, SOCK_STREAM, 0));
    if (!sockValid(s)) return;
    int yes = 1;
    setsockopt(static_cast<int>(s), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (bind(static_cast<int>(s), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        listen(static_cast<int>(s), 8) != 0) {
        std::fprintf(stderr, "[remote] could not listen on port %d\n", port);
        closeSock(s);
        return;
    }
    listenSock_ = s;
    port_ = port;
    stopFlag_.store(false);
    running_.store(true);
    std::printf("[remote] web remote listening on http://0.0.0.0:%d/\n", port_);
    thread_ = std::thread(&WebRemote::serverLoop, this);
}

void WebRemote::stop() {
    if (!running_.load() && !thread_.joinable()) return;
    stopFlag_.store(true);
    if (sockValid(listenSock_)) {
        closeSock(listenSock_);
        listenSock_ = -1;
    }
    if (thread_.joinable()) thread_.join();
    running_.store(false);
    port_ = 0;
}

void WebRemote::publishState(const RemoteSnapshot& s) {
    std::lock_guard<std::mutex> lk(stateMu_);
    state_ = s;
}

std::vector<RemoteCommand> WebRemote::pollCommands() {
    std::lock_guard<std::mutex> lk(cmdMu_);
    std::vector<RemoteCommand> out(cmds_.begin(), cmds_.end());
    cmds_.clear();
    return out;
}

void WebRemote::serverLoop() {
    while (!stopFlag_.load()) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(static_cast<unsigned>(listenSock_), &fds);
        timeval tv{0, 250000};
        const int r = select(static_cast<int>(listenSock_) + 1, &fds, nullptr, nullptr, &tv);
        if (r <= 0) continue;
        sockaddr_in peer{};
        SockLen len = sizeof(peer);
        const intptr_t client =
            static_cast<intptr_t>(accept(static_cast<int>(listenSock_), reinterpret_cast<sockaddr*>(&peer), &len));
        if (!sockValid(client)) continue;
        handleClient(client);
        closeSock(client);
    }
}

void WebRemote::handleClient(intptr_t sock) {
    constexpr size_t kMaxHeaderBytes = 8192;
    constexpr size_t kMaxBodyBytes = 65536;
#if defined(_WIN32)
    const DWORD timeoutMs = 2000;
    setsockopt(static_cast<int>(sock), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs),
               sizeof(timeoutMs));
#else
    const timeval timeout{2, 0};
    setsockopt(static_cast<int>(sock), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
#endif

    std::string req;
    char buf[4096];
    size_t bodyPos = std::string::npos;
    while (bodyPos == std::string::npos && req.size() < kMaxHeaderBytes) {
        const int n = recv(static_cast<int>(sock), buf, sizeof(buf), 0);
        if (n <= 0) break;
        req.append(buf, static_cast<size_t>(n));
        bodyPos = req.find("\r\n\r\n");
    }
    if (req.empty() || bodyPos == std::string::npos) return;

    const size_t sp1 = req.find(' ');
    const size_t sp2 = sp1 == std::string::npos ? std::string::npos : req.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos || sp2 > bodyPos) return;
    const std::string method = req.substr(0, sp1);
    const std::string path = req.substr(sp1 + 1, sp2 - sp1 - 1);

    size_t contentLength = 0;
    bool expectContinue = false;
    if (!parseHeaders(req.substr(0, bodyPos), contentLength, expectContinue)) {
        sendResponse(sock, 400, "Bad Request", "application/json", "{\"ok\":false}");
        return;
    }
    if (contentLength > kMaxBodyBytes) {
        sendResponse(sock, 413, "Payload Too Large", "application/json", "{\"ok\":false}");
        return;
    }

    const size_t bodyStart = bodyPos + 4;
    if (expectContinue && req.size() - bodyStart < contentLength) {
        static constexpr char kContinue[] = "HTTP/1.1 100 Continue\r\n\r\n";
        send(static_cast<int>(sock), kContinue, static_cast<int>(sizeof(kContinue) - 1), 0);
    }
    while (req.size() - bodyStart < contentLength) {
        const size_t remaining = contentLength - (req.size() - bodyStart);
        const int want = static_cast<int>(std::min(sizeof(buf), remaining));
        const int n = recv(static_cast<int>(sock), buf, want, 0);
        if (n <= 0) break;
        req.append(buf, static_cast<size_t>(n));
    }
    const std::string body =
        contentLength > 0 ? req.substr(bodyStart, std::min(contentLength, req.size() - bodyStart))
                          : req.substr(bodyStart);

    if (method == "OPTIONS") {
        sendResponse(sock, 204, "No Content", "text/plain", "");
        return;
    }

    if (method == "GET" && (path == "/" || path == "/index.html")) {
        sendResponse(sock, 200, "OK", "text/html; charset=utf-8", kRemoteHtml);
        return;
    }
    if (method == "GET" && path == "/api/state") {
        RemoteSnapshot s;
        {
            std::lock_guard<std::mutex> lk(stateMu_);
            s = state_;
        }
        nlohmann::json j = {
            {"activeMode", s.activeMode},           {"randomMode", s.randomMode},
            {"paused", s.paused},                   {"fps", s.fps},
            {"gpuMs", s.gpuMs},                     {"tempC", s.tempC},
            {"nowPlaying", s.nowPlaying},           {"qualityPreset", s.qualityPreset},
            {"moodPreset", s.moodPreset},           {"chaos", s.chaos},
            {"speed", s.speed},                     {"fxEnabled", s.fxEnabled},
            {"adaptivePalette", s.adaptivePalette}, {"volumetricLights", s.volumetricLights},
            {"tunnelCurve", s.tunnelCurve},         {"hdrPipeline", s.hdrPipeline},
        };
        sendResponse(sock, 200, "OK", "application/json", j.dump());
        return;
    }
    if (method == "POST" && path == "/api/action") {
        try {
            const auto j = nlohmann::json::parse(body);
            RemoteCommand cmd;
            cmd.type = j.value("type", "");
            cmd.value = j.value("value", "");
            if (!cmd.type.empty()) {
                std::lock_guard<std::mutex> lk(cmdMu_);
                if (cmds_.size() < 32) cmds_.push_back(std::move(cmd));
            }
            sendResponse(sock, 200, "OK", "application/json", "{\"ok\":true}");
        } catch (...) {
            sendResponse(sock, 400, "Bad Request", "application/json", "{\"ok\":false}");
        }
        return;
    }
    if (method == "POST" && path == "/api/config") {
        try {
            const auto j = nlohmann::json::parse(body);
            RemoteCommand cmd;
            cmd.type = "config_patch";
            cmd.patch = j;
            {
                std::lock_guard<std::mutex> lk(cmdMu_);
                if (cmds_.size() < 32) cmds_.push_back(std::move(cmd));
            }
            sendResponse(sock, 200, "OK", "application/json", "{\"ok\":true}");
        } catch (...) {
            sendResponse(sock, 400, "Bad Request", "application/json", "{\"ok\":false}");
        }
        return;
    }
    sendResponse(sock, 404, "Not Found", "text/plain", "not found");
}

}  // namespace it
