// Minimal self-contained unit tests (no GL context needed).

#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <glm/gtc/matrix_transform.hpp>

#include "assets/Decoder.h"
#include "assets/ImageSource.h"
#include "assets/VideoFrameUtil.h"
#include "assets/VideoIndex.h"
#include "config/Config.h"
#include "fx/Paths.h"
#include "modes/ChristmasTreeGen.h"
#include "modes/MakeWay.h"
#include "modes/MazeGen.h"
#include "modes/TunnelUv.h"
#include "render/MathUtil.h"
#include "util/WebRemote.h"

static int gFailures = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++gFailures;                                                     \
        }                                                                    \
    } while (0)

using namespace it;

static void testLocalImages() {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / ("it_images_" + std::to_string(std::random_device{}()));
    CHECK(listImageFiles(fromPath(root)).empty());
    fs::create_directories(root / "album" / "nested");
    std::vector<std::string> expected;
    for (const auto* name : {"a.JPG", "album/a.JPG", "album/b.png", "album/nested/c.Jpeg", "z.webp"}) {
        const auto path = root / name;
        std::ofstream(path).put('x');
        expected.push_back(fromPath(fs::absolute(path).make_preferred()));
    }
    std::ofstream(root / "album" / "nested" / "skip.txt").put('x');
    fs::create_directory(root / "folder.png");
    CHECK(listImageFiles(fromPath(root)) == expected);
    fs::remove_all(root);
}

static void testWebRemoteSplitPost() {
    WebRemote remote;
    int port = 0;
    for (int p = 19480; p < 19500; ++p) {
        remote.configure(true, p);
        if (remote.running()) {
            port = p;
            break;
        }
    }
    CHECK(port > 0);
    if (port <= 0) return;

    auto s = socket(AF_INET, SOCK_STREAM, 0);
#if defined(_WIN32)
    CHECK(s != INVALID_SOCKET);
    if (s == INVALID_SOCKET) {
        remote.stop();
        return;
    }
#else
    CHECK(s >= 0);
    if (s < 0) {
        remote.stop();
        return;
    }
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);

    const std::string body = R"({"type":"switch_mode","value":"tunnel"})";
    const std::string hdrs = "POST /api/action HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\n"
                             "Expect: 100-continue\r\nContent-Length: " +
                             std::to_string(body.size()) + "\r\n\r\n";
    send(s, hdrs.data(), static_cast<int>(hdrs.size()), 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    send(s, body.data(), static_cast<int>(body.size()), 0);

    std::string resp;
    char buf[1024];
    for (;;) {
        const int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        resp.append(buf, static_cast<size_t>(n));
    }
#if defined(_WIN32)
    closesocket(s);
#else
    close(s);
#endif
    remote.stop();

    CHECK(resp.find("100 Continue") != std::string::npos);
    CHECK(resp.find("200 OK") != std::string::npos);
    const auto cmds = remote.pollCommands();
    CHECK(cmds.size() == 1);
    if (cmds.size() == 1) {
        CHECK(cmds[0].type == "switch_mode");
        CHECK(cmds[0].value == "tunnel");
    }
}

static void testMazeConnected() {
    std::mt19937 rng(1234);
    for (int size : {11, 12, 21, 31}) {
        MazeGrid g;
        g.generate(size, rng);
        CHECK(g.size() % 2 == 1);
        // Every odd cell must be reachable from (1,1).
        const int n = g.size();
        std::vector<char> seen(static_cast<size_t>(n) * n, 0);
        std::deque<std::pair<int, int>> q{{1, 1}};
        seen[n + 1] = 1;
        while (!q.empty()) {
            auto [r, c] = q.front();
            q.pop_front();
            const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (auto& dd : d) {
                const int nr = r + dd[0], nc = c + dd[1];
                if (!g.wall(nr, nc) && !seen[static_cast<size_t>(nr) * n + nc]) {
                    seen[static_cast<size_t>(nr) * n + nc] = 1;
                    q.push_back({nr, nc});
                }
            }
        }
        for (int r = 1; r < n - 1; r += 2)
            for (int c = 1; c < n - 1; c += 2) CHECK(!g.wall(r, c) && seen[static_cast<size_t>(r) * n + c]);
        int s, er, ec;
        g.startAndExit(s, er, ec);
        CHECK(!g.wall(s, s));
        CHECK(!g.wall(er, ec));
        // A dead end never traps the navigator: every open odd cell can move somewhere.
        for (int r = 1; r < n - 1; r += 2)
            for (int c = 1; c < n - 1; c += 2) {
                const bool any = g.canMove(r, c, 1, 0) || g.canMove(r, c, -1, 0) || g.canMove(r, c, 0, 1) ||
                                 g.canMove(r, c, 0, -1);
                CHECK(any);
            }
    }
}

// Brute-force reference: sample the segment densely.
static bool losReference(const MazeGrid& g, float x0, float z0, float x1, float z1) {
    const int steps = 2000;
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / steps;
        const float x = x0 + (x1 - x0) * t, z = z0 + (z1 - z0) * t;
        const int c = static_cast<int>(std::floor(x / kMazeCell + 0.5f));
        const int r = static_cast<int>(std::floor(z / kMazeCell + 0.5f));
        if (g.wall(r, c)) return false;
    }
    return true;
}

static void testLineOfSight() {
    std::mt19937 rng(99);
    MazeGrid g;
    g.generate(21, rng);
    std::uniform_int_distribution<int> cell(0, 9);
    std::uniform_real_distribution<float> jitter(-6.0f, 6.0f);
    int mismatches = 0, total = 0;
    for (int i = 0; i < 3000; ++i) {
        const int r0 = cell(rng) * 2 + 1, c0 = cell(rng) * 2 + 1, r1 = cell(rng) * 2 + 1, c1 = cell(rng) * 2 + 1;
        const float x0 = c0 * kMazeCell + jitter(rng), z0 = r0 * kMazeCell + jitter(rng);
        const float x1 = c1 * kMazeCell + jitter(rng), z1 = r1 * kMazeCell + jitter(rng);
        ++total;
        if (g.lineOfSight(x0, z0, x1, z1) != losReference(g, x0, z0, x1, z1)) ++mismatches;
    }
    // Sampling can miss corner grazes; DDA is exact. Allow a tiny disagreement rate.
    CHECK(mismatches * 200 < total);
}

static void testTunnelUv() {
    // The affine matrix must reproduce the per-vertex mapping for every rotation/column.
    const float seg = 6.2831853f / 12.0f;
    for (int rot : {0, 90, 180, 270})
        for (int col = 0; col < 12; ++col)
            for (float ratio : {0.6f, 1.0f, 1.7f}) {
                int r;
                float sx, sy;
                const glm::mat3 m = tunnelUvTransform(ratio, col, seg, seg * 85.0f, 60.0f, rot, &r, &sx, &sy);
                for (glm::vec2 uv : {glm::vec2(0, 0), glm::vec2(1, 0), glm::vec2(0, 1), glm::vec2(1, 1),
                                     glm::vec2(0.3f, 0.8f)}) {
                    const glm::vec2 a = glm::vec2(m * glm::vec3(uv, 1.0f));
                    const glm::vec2 b = tunnelUvMap(uv, r, sx, sy);
                    CHECK(std::abs(a.x - b.x) < 1e-4f && std::abs(a.y - b.y) < 1e-4f);
                }
            }
}

static void testConfigRoundTrip() {
    Config c;
    json doc = json::parse(R"({
      "version": 2.2, "activeMode": "grid",
      "globals": {"serverPath": "movieposters", "quality": "half", "useStereo": true, "custom": 7},
      "modes": {"grid": {"gridCols": 40, "stereoEyeSep": 0.8, "cameraSpeed": 0.25},
                "maze": {"mazeComplexity": 22, "navStyle": "modern"}}
    })");
    c.apply(doc);
    c.clampToPlatform();
    CHECK(c.activeMode == "grid");
    CHECK(c.globals.serverPath == "movieposters");
    CHECK(c.modes["grid"].gridCols == caps::kMaxGridDim);
    CHECK(std::abs(c.modes["grid"].cameraSpeed - 0.25) < 1e-9);
    CHECK(c.modes["maze"].mazeComplexity % 2 == 1);
    CHECK(c.modes["maze"].navStyle == "modern");
    const json out = c.toJson();
    CHECK(out["globals"]["useStereo"] == true);        // unknown keys preserved
    CHECK(out["globals"]["custom"] == 7);
    CHECK(out["modes"]["grid"]["stereoEyeSep"] == 0.8);
    CHECK(std::abs(out["version"].get<double>() - 2.2) < 1e-9);
    Config c2;
    c2.apply(out);
    CHECK(c2.modes["grid"].gridCols == c.modes["grid"].gridCols);
    CHECK(c2.globals.quality == "half");
}

static void testDownscale() {
    std::vector<uint8_t> src(4 * 4 * 4, 0);
    for (int i = 0; i < 16; ++i) src[i * 4] = static_cast<uint8_t>(i < 8 ? 0 : 255), src[i * 4 + 3] = 255;
    std::vector<uint8_t> dst(2 * 2 * 4);
    downscaleRgba(src.data(), 4, 4, dst.data(), 2, 2);
    CHECK(dst[0] == 0 && dst[4] == 0);         // top rows black
    CHECK(dst[8] == 255 && dst[12] == 255);    // bottom rows red
    CHECK(dst[3] == 255);
}

// Make-way: an overlapping faster card must never pass a slower one; a non-overlapping card is
// unaffected and keeps its cruise speed.
static void testMakeWay() {
    MakeWayParams p;
    std::vector<FloatBody> b(3);
    b[0].pos = {50, 0, -100};  b[0].cruise = b[0].vel.z = 15;  b[0].half = {30, 30};  // fast, behind
    b[1].pos = {55, 5, -60};   b[1].cruise = b[1].vel.z = 10;  b[1].half = {30, 30};  // slow, ahead, overlapping
    b[2].pos = {-60, 0, -80};  b[2].cruise = b[2].vel.z = 12;  b[2].half = {20, 20};  // far away on screen
    bool passed = false;
    for (int i = 0; i < 1200; ++i) {  // 10 s at 120 Hz
        stepMakeWay(b, 1.0f / 120.0f, p);
        const bool stillOverlap = std::abs(b[0].pos.x - b[1].pos.x) < 60 && std::abs(b[0].pos.y - b[1].pos.y) < 60;
        if (stillOverlap && b[0].pos.z > b[1].pos.z) passed = true;
    }
    CHECK(!passed);
    CHECK(std::abs(b[2].vel.z - 12.0f) < 1e-3f);
    CHECK(std::abs(b[2].vel.x) < 1e-3f);
}

// ---------------------------------------------------------------------------- video folder
static void testVideoTimeWindow() {
    VideoGrabOptions o;
    double s, e;
    videoTimeWindow(10 * 60, o, s, e);  // <= 15 min: whole video (minus the last second)
    CHECK(s == 0.0 && std::abs(e - 599.0) < 1e-9);
    videoTimeWindow(30 * 60, o, s, e);  // <= 40 min: 2 / 4 min
    CHECK(s == 120.0 && e == 1800.0 - 240.0);
    videoTimeWindow(120 * 60, o, s, e);  // longer: 4 / 8 min
    CHECK(s == 240.0 && e == 7200.0 - 480.0);
    o.customSkip = true;
    o.skipStartMin = 1.5;
    o.skipEndMin = 3.0;
    videoTimeWindow(60 * 60, o, s, e);
    CHECK(s == 90.0 && e == 3600.0 - 180.0);
    videoTimeWindow(4 * 60, o, s, e);  // skipping 4.5 of 4 min: middle 80% instead
    CHECK(std::abs(s - 24.0) < 1e-9 && std::abs(e - 216.0) < 1e-9);
    o.skipEnds = false;
    videoTimeWindow(120 * 60, o, s, e);
    CHECK(s == 0.0 && e == 7199.0);
    videoTimeWindow(-1, o, s, e);  // unknown length
    CHECK(s == 0.0 && e == 0.0);
}

// w x h RGBA (top row first) filled with a picture (noise) inside [x0,x1) x [y0,y1), black outside.
static std::vector<uint8_t> framed(int w, int h, int x0, int y0, int x1, int y1, std::mt19937& rng) {
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4, 0);
    std::uniform_int_distribution<int> v(20, 235);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &px[(static_cast<size_t>(y) * w + x) * 4];
            if (x >= x0 && x < x1 && y >= y0 && y < y1) p[0] = v(rng), p[1] = v(rng), p[2] = v(rng);
            p[3] = 255;
        }
    return px;
}

static void testLetterboxAndBlack() {
    std::mt19937 rng(7);
    int x0, y0, x1, y1;
    auto lb = framed(320, 180, 0, 22, 320, 158, rng);  // 2.39:1 film in 16:9
    CHECK(findLetterbox(lb.data(), 320, 180, x0, y0, x1, y1));
    CHECK(x0 == 0 && y0 == 22 && x1 == 320 && y1 == 158);
    auto pb = framed(320, 180, 40, 0, 280, 180, rng);  // 4:3 in 16:9 (pillarbox)
    CHECK(findLetterbox(pb.data(), 320, 180, x0, y0, x1, y1));
    CHECK(x0 == 40 && x1 == 280 && y0 == 0 && y1 == 180);
    // Pillarboxed shot with a dark wall on the left: only the real (equal) bars are cropped.
    auto wall = framed(320, 180, 110, 0, 280, 180, rng);
    CHECK(findLetterbox(wall.data(), 320, 180, x0, y0, x1, y1));
    CHECK(x0 == 40 && x1 == 280);
    // Dark area on one side only, no bars: no crop.
    auto side = framed(320, 180, 90, 0, 320, 180, rng);
    CHECK(!findLetterbox(side.data(), 320, 180, x0, y0, x1, y1));
    auto full = framed(320, 180, 0, 0, 320, 180, rng);
    CHECK(!findLetterbox(full.data(), 320, 180, x0, y0, x1, y1));
    CHECK(!isMostlyBlack(full.data(), 320, 180));
    auto dark = framed(320, 180, 140, 80, 180, 100, rng);  // small lit object in a dark scene: no crop
    CHECK(!findLetterbox(dark.data(), 320, 180, x0, y0, x1, y1));
    CHECK(isMostlyBlack(dark.data(), 320, 180));
    std::vector<uint8_t> grey(320 * 180 * 4, 128);  // flat title card
    CHECK(isMostlyBlack(grey.data(), 320, 180));
}

static void testVideoFileTypes() {
    CHECK(isVideoFile("C:\\TV\\Show\\S01E01.mkv"));
    CHECK(isVideoFile("/movies/a.MP4"));
    CHECK(isVideoFile("clip.webm") && isVideoFile("x.m2ts") && isVideoFile("y.wmv"));
    CHECK(!isVideoFile("poster.jpg") && !isVideoFile("subs.srt") && !isVideoFile("noext"));
    CHECK(!isVideoFile("dir.mkv/readme"));
}

static void testVideoConfigRoundTrip() {
    Config c;
    c.apply(json::parse(R"({"version": 2.2, "globals": {"pi": {"useVideoFolder": true, "useLocalFolder": true,
        "videoFolder": "Z:/TV", "videoSkipMode": "bogus", "videoSkipStartMin": 99, "videoMinLengthSec": 30,
        "videoCropLetterbox": false}}})"));
    c.clampToPlatform();
    const auto& pi = c.globals.pi;
    CHECK(pi.videoFolder == "Z:/TV");
    CHECK(pi.videoSkipMode == "auto");
    CHECK(pi.videoSkipStartMin == 30.0);
    CHECK(pi.videoMinLengthSec == 30.0);
    CHECK(!pi.videoCropLetterbox);
    CHECK(pi.useVideoFolder == caps::kVideo);   // only builds with ffmpeg can use it
    if (caps::kVideo) CHECK(!pi.useLocalFolder);  // one local source at a time
    const json out = c.toJson();
    CHECK(out["globals"]["pi"]["videoFolder"] == "Z:/TV");
    Config c2;
    c2.apply(out);
    CHECK(c2.globals.pi.videoMinLengthSec == 30.0 && !c2.globals.pi.videoCropLetterbox);

    // Single video file config round-trip & mutual exclusion with folder sources.
    Config c3;
    c3.apply(json::parse(R"({"version": 2.2, "globals": {"pi": {"useVideoFile": true, "useVideoFolder": true,
        "useLocalFolder": true, "videoFile": "Z:/Movies/test.mkv"}}})"));
    c3.clampToPlatform();
    CHECK(c3.globals.pi.videoFile == "Z:/Movies/test.mkv");
    CHECK(c3.globals.pi.useVideoFile == caps::kVideo);
    if (caps::kVideo) CHECK(!c3.globals.pi.useVideoFolder && !c3.globals.pi.useLocalFolder);
    const json out3 = c3.toJson();
    CHECK(out3["globals"]["pi"]["videoFile"] == "Z:/Movies/test.mkv");
    CHECK(out3["globals"]["pi"]["useVideoFile"] == caps::kVideo);
}

static void testVideoIndex() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("it_video_test_" + std::to_string(std::random_device{}()));
    auto touch = [](const fs::path& p) {
        fs::create_directories(p.parent_path());
        std::ofstream(p) << "x";
    };
    touch(root / "a.mkv");
    touch(root / "Show" / "S01" / "e1.MP4");
    touch(root / "Show" / "S01" / "e1.srt");
    touch(root / "Show" / "._e1.mp4");  // macOS resource fork
    touch(root / ".hidden" / "x.mkv");
    touch(root / "$RECYCLE.BIN" / "y.avi");
    touch(root / "Movies" / "b.avi");
    const std::string r = fromPath(root);

    VideoIndex::ScanState st;
    std::vector<VideoIndex::Entry> found;
    std::string err;
    CHECK(VideoIndex::walk(r, st, found, &err));
    CHECK(err.empty());
    CHECK(found.size() == 3);
    CHECK(st.found == 3);
    std::vector<VideoIndex::Entry> none;
    VideoIndex::walk(r + "/missing", st, none, &err);
    CHECK(none.empty() && !err.empty());

    // Single video file walk: accepts supported video files and rejects non-video files.
    {
        VideoIndex::ScanState sf;
        std::vector<VideoIndex::Entry> one;
        std::string ferr;
        const std::string singleFile = fromPath(root / "a.mkv");
        CHECK(VideoIndex::walk(singleFile, sf, one, &ferr));
        CHECK(ferr.empty() && one.size() == 1 && one[0].path == singleFile);

        VideoIndex::ScanState sb;
        std::vector<VideoIndex::Entry> bad;
        std::string berr;
        CHECK(VideoIndex::walk(fromPath(root / "Show" / "S01" / "e1.srt"), sb, bad, &berr));
        CHECK(bad.empty() && !berr.empty());
    }

    // Background scan, facts learned while grabbing, saved list on the next start.
    const std::string save = fromPath(root / "index.json");
    auto waitFor = [](auto pred) {
        for (int i = 0; i < 500 && !pred(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return pred();
    };
    {
        VideoIndex idx(save);
        idx.setRoot(r);
        CHECK(waitFor([&] { return !idx.progress(60).scanning && idx.progress(60).haveList; }));
        CHECK(idx.usable(60).size() == 3);
        const std::string a = fromPath(root / "a.mkv");
        idx.report(a, 30.0, false);  // 30 s long: too short for a 60 s minimum
        CHECK(idx.usable(60).size() == 2);
        CHECK(idx.usable(10).size() == 3);
        CHECK(!idx.isUsable(a, 60) && idx.isUsable(a, 10));
        const std::string b = fromPath(root / "Movies" / "b.avi");
        idx.report(b, -1, true);
        idx.report(b, -1, true);  // unreadable twice: skipped
        CHECK(idx.usable(10).size() == 2);
        std::mt19937 rng(1);
        for (int i = 0; i < 20; ++i) CHECK(idx.randomUsable(60, rng) == fromPath(root / "Show" / "S01" / "e1.MP4"));
        idx.saveIfDirty(1e9);
    }
    {
        VideoIndex idx(save);
        idx.setRoot(r);  // saved list is published immediately, before the rescan finishes
        CHECK(idx.progress(60).haveList);
        CHECK(idx.usable(60).size() == 1);
        CHECK(waitFor([&] { return !idx.progress(60).scanning; }));
        CHECK(idx.usable(60).size() == 1);  // unchanged files keep what was learned
    }
    std::error_code ec;
    fs::remove_all(root, ec);
}

static void testFxConfigRoundTrip() {
    Config c;
    json doc = json::parse(R"({"version": 2.2, "globals": {"fx": {"enabled": false, "chaos": 3.0,
        "maxParticles": 99999999, "shadowRes": 300, "disabledModels": ["teapot"], "future": 1}}})");
    c.apply(doc);
    c.clampToPlatform();
    CHECK(!c.globals.fx.enabled);
    CHECK(c.globals.fx.chaos == 1.0);
    CHECK(c.globals.fx.maxParticles == caps::kMaxParticles);
    CHECK(c.globals.fx.shadowRes == std::min(512, caps::kMaxFxShadowRes));
    const json out = c.toJson();
    CHECK(out["globals"]["fx"]["future"] == 1);  // unknown keys preserved
    CHECK(out["globals"]["fx"]["disabledModels"][0] == "teapot");
    Config c2;
    c2.apply(json::parse(R"({"version": 2.2})"));  // old configs (no fx block) keep the defaults
    CHECK(c2.globals.fx.chaos == FxSettings{}.chaos);
}

// Every path keeps its light near the scene volume and eventually leaves through the camera end or
// the sides (never gets stuck), for circle and box cross-sections.
static void testLightPaths() {
    for (int shape = 0; shape < 3; ++shape) {
        fx::Bounds b;
        if (shape == 1) {
            b.box = true;
            b.center = {300.0f, -120.0f};
            b.half = {240.0f, 150.0f};
            b.radius = 150.0f;
        } else if (shape == 2) {
            b.radius = 30.0f;  // small tunnel
            b.wallIsPictures = true;
        }
        std::vector<fx::Target> targets;
        targets.push_back({{b.center.x, b.center.y, -400.0f}, {0, 0, 1}, {1, 0, 0}, {0, 1, 0}, 40.0f, 30.0f, 0});
        fx::Scene sc;
        sc.bounds = b;
        sc.targets = &targets;
        sc.camPos = glm::vec3(b.center, 0.0f);
        for (int pi = 0; pi < static_cast<int>(fx::Path::Count); ++pi) {
            for (float speed : {0.0f, 15.0f, 75.0f}) {
                fx::PathParams p;
                p.baseSpeed = speed;
                std::vector<fx::LightActor> all(6);
                for (int i = 0; i < 6; ++i) fx::spawnLight(all, i, fx::Path::Firefly, sc, p, true);
                for (auto& l : all) l.pos.z = -900.0f;  // chase leaders must be far away
                const fx::Path path = static_cast<fx::Path>(pi);
                fx::spawnLight(all, 0, path, sc, p, false);
                const float margin = std::max(60.0f, 0.5f * (b.box ? glm::length(b.half) : b.radius));
                bool left = false;
                for (int f = 0; f < 60 * 400 && !left; ++f) {  // slowest: varied at 0.3x of 15 u/s over ~1100 units
                    for (int i = 1; i < 6; ++i)
                        if (!fx::stepLight(all, i, 1.0f / 60, sc, p)) fx::spawnLight(all, i, fx::Path::Firefly, sc, p, false);
                    if (!fx::stepLight(all, 0, 1.0f / 60, sc, p)) {
                        left = true;
                        break;
                    }
                    const auto& l = all[0];
                    CHECK(std::isfinite(l.pos.x) && std::isfinite(l.pos.y) && std::isfinite(l.pos.z));
                    if (b.outside(glm::vec2(l.pos)) > margin + 1.0f || l.pos.z > b.zExit + 1.0f) {
                        std::fprintf(stderr, "path %s escaped (shape %d)\n", fx::pathName(path), shape);
                        CHECK(false);
                        break;
                    }
                }
                // Stationary-speed classic lights never move; everything else must leave within ~6.5 minutes.
                if (!(speed == 0.0f && (path == fx::Path::Classic || path == fx::Path::Varied)) && !left) {
                    std::fprintf(stderr, "path %s never left (shape %d, speed %.0f)\n", fx::pathName(path), shape, speed);
                    CHECK(false);
                }
            }
        }
    }
    // FX off: always the classic path, moving exactly like index.html (lightSpeed * 15 units / s).
    fx::PathParams off;
    off.enabled = false;
    off.baseSpeed = 30.0f;
    for (int i = 0; i < 100; ++i) CHECK(fx::choosePath(off) == fx::Path::Classic);
    fx::Scene sc;
    std::vector<fx::LightActor> one(1);
    fx::spawnLight(one, 0, fx::Path::Classic, sc, off, true);
    const float z = one[0].pos.z;
    fx::stepLight(one, 0, 0.5f, sc, off);
    CHECK(std::abs(one[0].pos.z - (z + 15.0f)) < 1e-3f);
}

static void testHdrToneMapAndAccent() {
    // 1. PQ HDR BT.2020 -> SDR BT.709: black stays black, mid/high values stay bounded and preserve hue.
    uint16_t src[4 * 4] = {
        0,     0,     0,     65535,  // black
        33000, 33000, 33000, 65535,  // ~100 nits grey in PQ
        44000, 36000, 24000, 65535,  // bright warm orange in PQ
        60000, 60000, 60000, 65535,  // very bright highlight (~4000 nits)
    };
    uint8_t dst[4 * 4] = {};
    toneMapHdrRgba16ToSrgb8(src, 4, 1, HdrTransfer::PQ, true, dst);
    CHECK(dst[0] == 0 && dst[1] == 0 && dst[2] == 0 && dst[3] == 255);
    CHECK(dst[4] > 60 && dst[4] < 245 && std::abs(dst[4] - dst[5]) <= 2);
    CHECK(dst[8] > dst[9] && dst[9] > dst[10]);  // warm hue preserved
    CHECK(dst[12] > 210 && dst[12] <= 255);

    // 2. HLG transfer works smoothly too.
    toneMapHdrRgba16ToSrgb8(src, 4, 1, HdrTransfer::HLG, true, dst);
    CHECK(dst[0] == 0 && dst[12] > 180);

    // 3. Accent color favors saturated pixels over dark/grey background.
    DecodedImage img;
    img.width = 48;
    img.height = 48;
    img.rgba.resize(48 * 48 * 4, 255);
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 48; ++x) {
            uint8_t* p = &img.rgba[(y * 48 + x) * 4];
            if (x < 24) p[0] = 20, p[1] = 20, p[2] = 20;   // dark half
            else p[0] = 240, p[1] = 60, p[2] = 20;         // vivid orange half
            p[3] = 255;
        }
    computeAccentColor(img);
    CHECK(img.avgColor[0] > img.avgColor[1] * 2.0f && img.avgColor[0] > 0.4f);

    // 4. Zero-copy sub-rect black detection matches full-buffer detection.
    std::mt19937 rng(42);
    auto pic = framed(320, 180, 0, 30, 320, 150, rng);
    CHECK(!isMostlyBlackRect(pic.data(), 320, 0, 30, 320, 150));
    CHECK(isMostlyBlackRect(pic.data(), 320, 0, 0, 320, 28));
}

static void testNewConfigAndMoods() {
    Config c;
    CHECK(applyMoodPreset(c, "museum"));
    CHECK(c.globals.pi.moodPreset == "museum");
    CHECK(c.modes["maze"].navStyle == "curator");
    CHECK(applyMoodPreset(c, "neon"));
    CHECK(c.globals.pi.tunnelCurve);
    CHECK(c.globals.pi.randomTransition == "warp");
    CHECK(!applyMoodPreset(c, "bogus"));

    c.globals.pi.maxTextureEdge = 4096;
    c.globals.pi.textureMemoryMB = 8192;
    c.globals.pi.volumetricIntensity = 1.45;
    c.globals.pi.volumetricQuality = 2;
    c.globals.pi.uiScale = 1.15;
    c.clampToPlatform();
    if (caps::kDesktop) {
        CHECK(c.globals.pi.maxTextureEdge == 4096);
        CHECK(c.globals.pi.textureMemoryMB == 8192);
        CHECK(c.globals.pi.volumetricQuality == 2);
    } else {
        CHECK(c.globals.pi.maxTextureEdge == 2048);
        CHECK(c.globals.pi.textureMemoryMB == 2048);
        CHECK(c.globals.pi.volumetricQuality == 1);
    }
    const json j = c.toJson();
    Config c2;
    c2.apply(j);
    CHECK(c2.globals.pi.moodPreset == "neon");
    CHECK(c2.globals.pi.tunnelCurve);
    CHECK(c2.globals.pi.toneMap == "agx");
    CHECK(std::abs(c2.globals.pi.volumetricIntensity - 1.45) < 1e-6);
    CHECK(std::abs(c2.globals.pi.uiScale - 1.15) < 1e-6);
}

static void testChristmasTreeGen() {
    // 1. Config registration, defaults, and round-trip.
    const auto& names = Config::modeNames();
    CHECK(std::find(names.begin(), names.end(), "Christmas") != names.end());
    Config c;
    CHECK(c.modes.count("Christmas") == 1);
    CHECK(!c.globals.pi.includeChristmasInRandom);  // excluded from random by default
    c.globals.pi.includeChristmasInRandom = true;
    c.globals.pi.treeRegenInterval = 120.0;
    c.globals.pi.treeTheme = "winter";
    c.globals.pi.treeLightStyle = "cascade";
    c.globals.pi.treeOrnamentDensity = 1.25;
    c.globals.pi.treeNeedles = "ultra";
    c.clampToPlatform();
    const json j = c.toJson();
    Config c2;
    c2.apply(j);
    CHECK(c2.globals.pi.includeChristmasInRandom);
    CHECK(std::abs(c2.globals.pi.treeRegenInterval - 120.0) < 1e-6);
    CHECK(c2.globals.pi.treeTheme == "winter");
    CHECK(c2.globals.pi.treeLightStyle == "cascade");
    CHECK(std::abs(c2.globals.pi.treeOrnamentDensity - 1.25) < 1e-6);
    CHECK(c2.globals.pi.treeNeedles == (caps::kDesktop ? "ultra" : "off"));

    // 2. Procedural tree generator produces valid, varied geometry across light styles & seeds.
    std::mt19937 rng1(1225), rng2(2026);
    TreeGenParams p;
    p.highDetail = true;
    p.targetPhotos = 48;
    const GeneratedTree t1 = generateChristmasTree(p, rng1);
    const GeneratedTree t2 = generateChristmasTree(p, rng2);
    CHECK(!t1.foliage.verts.empty() && !t1.foliage.idx.empty());
    CHECK(!t1.ornaments.verts.empty() && !t1.ornaments.idx.empty());
    CHECK(!t1.glass.verts.empty() && !t1.glass.idx.empty());
    CHECK(!t1.presents.empty());
    CHECK(t1.photoSlots.size() >= 12);
    CHECK(t1.bulbs.size() >= 150);
    CHECK(t1.clusterLights.size() >= 8);
    CHECK(!t1.corridors.empty());
    CHECK(t1.seed != t2.seed);
    for (const auto& v : t1.ornaments.verts)
        CHECK(std::isfinite(v.pos.x) && std::isfinite(v.pos.y) && std::isfinite(v.pos.z) &&
              std::isfinite(v.nrm.x) && std::isfinite(v.nrm.y) && std::isfinite(v.nrm.z));

    // 3. Every explicit light style generates bulbs cleanly (Pi keeps billboard-only lights; desktop adds 3D physical bulbs).
    for (const char* ls : {"string", "fairy", "cluster", "cascade"}) {
        TreeGenParams lp;
        lp.lightStyleName = ls;
        lp.highDetail = false;
        std::mt19937 r(99);
        const GeneratedTree t = generateChristmasTree(lp, r);
        CHECK(!t.bulbs.empty());
        CHECK(t.needleShoots.empty());
        CHECK(t.bulbInstances.empty());

        TreeGenParams dp;
        dp.lightStyleName = ls;
        dp.highDetail = true;
        dp.needleDetail = 2;
        std::mt19937 r2(101);
        const GeneratedTree td = generateChristmasTree(dp, r2);
        CHECK(!td.bulbs.empty());
        CHECK(!td.bulbProto.verts.empty() && !td.bulbProto.idx.empty());
        CHECK(td.bulbInstances.size() == td.bulbs.size());
        for (const auto& v : td.bulbProto.verts)
            CHECK(std::isfinite(v.pos.x) && std::isfinite(v.pos.y) && std::isfinite(v.pos.z) &&
                  std::isfinite(v.nrm.x) && std::isfinite(v.nrm.y) && std::isfinite(v.nrm.z));
    }

    // 4. Instanced 3D pine needles scale across medium / high / ultra detail levels.
    size_t prevNeedles = 0;
    for (int nd = 1; nd <= 3; ++nd) {
        TreeGenParams np;
        np.highDetail = true;
        np.needleDetail = nd;
        std::mt19937 r(2026);
        const GeneratedTree t = generateChristmasTree(np, r);
        CHECK(!t.needleProto.verts.empty() && !t.needleProto.idx.empty());
        CHECK(!t.needleShoots.empty());
        const size_t total = t.needleShoots.size() * t.needlesPerShoot;
        CHECK(total > prevNeedles);
        prevNeedles = total;
        for (const auto& v : t.needleProto.verts)
            CHECK(std::isfinite(v.pos.x) && std::isfinite(v.pos.y) && std::isfinite(v.pos.z) &&
                  std::isfinite(v.nrm.x) && std::isfinite(v.nrm.y) && std::isfinite(v.nrm.z));
    }

    // 5. Present clearance guard: no present geometry or attached PresentTag photo can clip the tree base
    //    (trunk, skirt, lowest drooping boughs, or needle shoots) even at peak upward bobbing.
    for (uint32_t seed : {101u, 202u, 303u, 404u, 1225u, 2026u}) {
        for (int nd : {0, 2, 3}) {
            TreeGenParams gp;
            gp.highDetail = true;
            gp.needleDetail = nd;
            std::mt19937 r(seed);
            const GeneratedTree t = generateChristmasTree(gp, r);
            int tagCount = 0;
            for (const auto& sl : t.photoSlots) {
                if (sl.kind != TreePhotoSlot::Kind::PresentTag) continue;
                ++tagCount;
                CHECK(sl.presentIndex >= 0 && static_cast<size_t>(sl.presentIndex) < t.presents.size());
                const auto& p = t.presents[static_cast<size_t>(sl.presentIndex)];
                const float tagHalfVert = 0.5f * (sl.maxSize + 0.44f) * std::cos(std::abs(sl.tilt)) +
                                          0.5f * 0.18f * std::sin(std::abs(sl.tilt));
                const float peakTagTopY = p.basePos.y + p.bobAmp + sl.pos.y + tagHalfVert;
                CHECK(peakTagTopY <= t.baseMinY - 1.5f);
            }
            CHECK(tagCount == 3);
            for (const auto& p : t.presents) {
                for (const auto& v : p.geo.verts) {
                    const float peakY = p.basePos.y + p.bobAmp + v.pos.y;
                    CHECK(peakY <= t.baseMinY - 1.5f);
                }
            }

            // 6. Photo & snow-globe needle clearance guard: no needle shoot tip intrudes into any photo face or dome.
            if (nd > 0) {
                for (const auto& sl : t.photoSlots) {
                    if (sl.presentIndex >= 0) continue;
                    const glm::mat3 invR = glm::transpose(glm::mat3(
                        glm::rotate(glm::mat4(1.0f), sl.yaw, {0, 1, 0}) *
                        glm::rotate(glm::mat4(1.0f), sl.tilt, {1, 0, 0})));
                    for (const auto& sh : t.needleShoots) {
                        const glm::vec3 orig(sh.row0.w, sh.row1.w, sh.row2.w);
                        const glm::vec3 axis(sh.row0.y, sh.row1.y, sh.row2.y);
                        const glm::vec3 tip = orig + axis * 1.15f;
                        if (sl.kind == TreePhotoSlot::Kind::SnowGlobe && sl.globeRadius > 0.1f) {
                            CHECK(glm::distance(tip, sl.pos) >= sl.globeRadius * 0.98f);
                        } else {
                            const glm::vec3 lp = invR * (tip - sl.pos);
                            const bool inside = std::abs(lp.x) < sl.maxSize * 0.48f &&
                                                std::abs(lp.y) < sl.maxSize * 0.48f &&
                                                std::abs(lp.z) < 0.35f;
                            CHECK(!inside);
                        }
                    }
                }
            }
            // 7. Photo-to-photo separation guard: no two tree photo ornaments / Polaroids / snow globes overlap.
            auto slotR = [](const TreePhotoSlot& sl) {
                if (sl.kind == TreePhotoSlot::Kind::SnowGlobe && sl.globeRadius > 0.1f) return sl.globeRadius * 1.15f + 0.35f;
                if (sl.kind == TreePhotoSlot::Kind::GarlandPolaroid) return sl.maxSize * 0.74f + 0.95f;
                if (sl.kind == TreePhotoSlot::Kind::PresentTag) return sl.maxSize * 0.72f + 0.50f;
                return sl.maxSize * 0.72f + 1.10f;
            };
            auto slotWorld = [&](const TreePhotoSlot& sl) {
                if (sl.presentIndex >= 0 && static_cast<size_t>(sl.presentIndex) < t.presents.size())
                    return t.presents[static_cast<size_t>(sl.presentIndex)].basePos + sl.pos;
                return sl.pos;
            };
            CHECK(t.photoSlots.size() >= 18);
            for (size_t i = 0; i < t.photoSlots.size(); ++i) {
                for (size_t j = i + 1; j < t.photoSlots.size(); ++j) {
                    const float minD = slotR(t.photoSlots[i]) + slotR(t.photoSlots[j]) + 1.2f;
                    CHECK(glm::distance(slotWorld(t.photoSlots[i]), slotWorld(t.photoSlots[j])) >= minD);
                }
            }
        }
    }

    // 8. Modern & retro blink pattern evaluation + Config round-trip.
    for (int pi = 0; pi < static_cast<int>(TreeBlinkPattern::Count); ++pi) {
        const auto pat = static_cast<TreeBlinkPattern>(pi);
        CHECK(blinkPatternName(pat)[0] != '\0');
        for (int step = 0; step < 30; ++step) {
            float warmth = -1.0f;
            const float v = evalTreeBlink(pat, step * 0.45f, step & 3, (step / 4) & 3, (step % 10) * 0.1f, 0.7f, 2.4f,
                                          (step % 3) == 0, &warmth);
            CHECK(std::isfinite(v) && v >= 0.0f && v <= 1.0f);
            CHECK(std::isfinite(warmth) && warmth >= 0.0f && warmth <= 1.0f);
        }
    }
    // Plug-in thermal flasher hits both bright ON and dark OFF states with warm decay.
    float wOn = 0.0f, wOff = 0.0f;
    CHECK(evalTreeBlink(TreeBlinkPattern::ThermalFlasher, 0.40f, 0, 0, 0.0f, 0.0f, 2.0f, false, &wOn) > 0.95f);
    CHECK(evalTreeBlink(TreeBlinkPattern::ThermalFlasher, 1.45f, 0, 0, 0.0f, 0.0f, 2.0f, false, &wOff) < 0.05f);
    // Steady On stays constantly bright.
    CHECK(evalTreeBlink(TreeBlinkPattern::SteadyOn, 12.3f, 2, 1, 0.5f, 1.1f, 2.0f, false) > 0.90f);
    // Config round-trip for treeBlinkPattern.
    {
        Config c;
        c.apply(json::parse(R"({"version": 2.2, "globals": {"pi": {"treeBlinkPattern": "red_tip"}}})"));
        c.clampToPlatform();
        CHECK(c.globals.pi.treeBlinkPattern == "red_tip");
        Config cBad;
        cBad.apply(json::parse(R"({"version": 2.2, "globals": {"pi": {"treeBlinkPattern": "invalid"}}})"));
        cBad.clampToPlatform();
        CHECK(cBad.globals.pi.treeBlinkPattern == "random");
    }
}

void testScreenToLogicalRotation() {
    // Verify screenToLogical() is the exact inverse of kPresentVS for all four monitor rotations.
    const int sw = 1920, sh = 1080;
    auto checkCorner = [&](int rot, glm::vec2 screenPt, glm::vec2 expectLogical) {
        const glm::vec2 got = screenToLogical(screenPt, sw, sh, rot);
        CHECK(std::abs(got.x - expectLogical.x) <= 1.01f && std::abs(got.y - expectLogical.y) <= 1.01f);
    };
    // 0 deg: identity
    checkCorner(0, {0, 0}, {0, 0});
    checkCorner(0, {1919, 1079}, {1919, 1079});
    // 90 deg CW: logical (1080x1920) top-left sits at screen bottom-left (0, 1080); top-right at screen top-left (0, 0)
    checkCorner(90, {0, 1080}, {0, 0});
    checkCorner(90, {0, 0}, {1079, 0});
    checkCorner(90, {1920, 0}, {1079, 1919});
    // 180 deg: inverted
    checkCorner(180, {1920, 1080}, {0, 0});
    checkCorner(180, {0, 0}, {1919, 1079});
    // 270 deg CW: logical top-left sits at screen top-right (1920, 0); bottom-left at screen top-left (0, 0)
    checkCorner(270, {1920, 0}, {0, 0});
    checkCorner(270, {0, 0}, {0, 1919});
    checkCorner(270, {0, 1080}, {1079, 1919});
}

int main() {
    testScreenToLogicalRotation();
    testLocalImages();
    testWebRemoteSplitPost();
    testVideoTimeWindow();
    testLetterboxAndBlack();
    testVideoFileTypes();
    testVideoConfigRoundTrip();
    testVideoIndex();
    testMakeWay();
    testMazeConnected();
    testLineOfSight();
    testTunnelUv();
    testConfigRoundTrip();
    testFxConfigRoundTrip();
    testLightPaths();
    testDownscale();
    testHdrToneMapAndAccent();
    testNewConfigAndMoods();
    testChristmasTreeGen();
    if (gFailures) {
        std::fprintf(stderr, "%d check(s) failed\n", gFailures);
        return 1;
    }
    std::printf("all tests passed\n");
    return 0;
}
