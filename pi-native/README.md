# Image Tunnel — native viewer (Raspberry Pi 5 kiosk, RTX Spark, Windows screensaver)

A standalone C++20 / SDL2 native 3D image & video viewer and screensaver. The legacy web version (`../index.html`) is
deprecated; all active rendering, audio, video, and artistic development targets the native codebase across three
platforms:

| | Raspberry Pi 5 | RTX Spark (Linux GPU / Windows ARM64) | Windows Desktop (e.g. RTX 5090) |
|---|---|---|---|
| Graphics | OpenGL ES 3.1 (Mesa V3D) | OpenGL 4.3+ core (`-DIT_GL_BACKEND=DESKTOP` or CLANGARM64) | OpenGL 4.3+ core via [glad](third_party/glad) |
| Runs as | KMS/DRM kiosk under systemd | Fullscreen / windowed / kiosk | `ImageTunnel.scr` screensaver + `imagetunnel.exe` |
| HTTP | libcurl | libcurl (Linux) / WinHTTP (Windows) | WinHTTP |
| Frame cap | 30 / 60 (vsync) | 30 / 60 / 120 (vsync) or unlocked (VRR) | 30 / 60 / 120 (vsync) or unlocked (VRR) |
| Pipeline | Direct SDR (60 fps) or linear HDR + ¼-res Kawase bloom (30 fps) | Linear `RGBA16F` HDR, AgX/PBR-Neutral/ACES, PCF soft shadows, GGX PBR, DoF | Linear `RGBA16F` HDR, 2× SSAA sharpened resolve, 8× MSAA, AgX/PBR-Neutral/ACES, DoF |
| [Video folder](#video-folder) | Optional (`libav*` via `pkg-config`) | Yes (with HDR PQ/HLG tone mapping, NVDEC/VAAPI, Living Frames) | Yes (static FFmpeg, HDR PQ/HLG tone mapping, HW decode, Living Frames) |
| LAN Web Remote | Yes (`--web-remote [port]` or Settings → System) | Yes | Yes |

See [Windows screensaver](#windows-screensaver) below for the Windows builds.

## Build (Linux / Raspberry Pi 5 / RTX Spark)

On Raspberry Pi OS (Bookworm or Trixie, 64-bit), or any Linux machine with Mesa:

```bash
sudo apt-get install build-essential cmake ninja-build pkg-config git \
    libsdl2-dev libgles-dev libegl-dev libwebp-dev libcurl4-openssl-dev nlohmann-json3-dev libglm-dev \
    libavformat-dev libavcodec-dev libswscale-dev libavutil-dev
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

On **Linux with an NVIDIA GPU (RTX Spark / DGX Spark / desktop Linux)**, enable the full Desktop OpenGL 4.3+
pipeline (roughness/PBR, `RGBA16F` HDR, 4K textures, 120 Hz/VRR, GPU timer, 3D SBS, Living Frames) with
`-DIT_GL_BACKEND=DESKTOP`:

```bash
sudo apt-get install build-essential cmake ninja-build pkg-config git \
    libsdl2-dev libgl-dev libwebp-dev libcurl4-openssl-dev nlohmann-json3-dev libglm-dev \
    libavformat-dev libavcodec-dev libswscale-dev libavutil-dev zenity
cmake -S . -B build-desktop -G Ninja -DCMAKE_BUILD_TYPE=Release -DIT_GL_BACKEND=DESKTOP
cmake --build build-desktop
ctest --test-dir build-desktop --output-on-failure
```

`libav*` packages automatically enable the **Video Folder** source on Linux (`Video folder source: ON`); omit them if
you only want image sources.

Dear ImGui, Jolt Physics, and stb are downloaded by CMake at configure time. glm and nlohmann/json are also
downloaded if they aren't installed.

## Run

```bash
# Kiosk, from a console (no desktop running): takes over the display via KMS/DRM
SDL_VIDEODRIVER=kmsdrm ./build/imagetunnel --source http://192.168.1.10/

# Desktop development: a window under X11/Wayland
./build/imagetunnel --source /path/to/nginx/html --windowed
```

`--source` takes either the nginx base URL or a local copy of the web root. Run `--help` to see all options.

| Key | Action |
|---|---|
| `H` | Modernized tabbed Settings panel (shows the mouse cursor) |
| `P` | Performance overlay: fps, frame-time graph, draw calls, HDR/SDR, texture MB, SoC temp |
| `I` | Toggle "Now Playing" caption for the front-most image / video frame |
| `Space` | Pause / resume simulation |
| `N` | Skip to next mode (with configured crossfade / warp / fade transition) |
| `F` | Save the front-most image / video path to `favorites.txt` |
| `1`–`5` / `6` | Jump directly to Floating / Tunnel / Grid / Maze / Christmas, or toggle Random mode |
| `R` | Reload the server config and discard local settings (kept as `config.json.bak`) |
| `F11` / `Alt+Enter` | Toggle fullscreen (desktop) |
| `Esc` | Quit. The systemd service restarts the app. |
| `Ctrl+Q` | Quit and stay stopped (exit code 10) |

### New Native Engine Capabilities

- **Linear HDR Pipeline & Tone Mapping:** Renders 3D scenes into a linear `RGBA16F` (desktop) or `R11F_G11F_B10F` (Pi 5) framebuffer, runs a **4-level Dual Kawase HDR bloom** pyramid (¼-res start on Pi 5, ½-res on desktop), and finishes with selectable **AgX**, **Khronos PBR Neutral**, or **ACES** tone mapping, sharpened 2× SSAA resolve, optional Floating **Depth-of-Field bokeh**, and triangular IGN dithering (eliminating 8-bit dark fog banding).
- **Static Maze Shadow Caching, Soft PCF Shadows & GGX PBR:** Maze spotlight shadow maps are cached per painting (near-zero steady-state shadow GPU cost), sampled with rotated Poisson-disk PCF, and shaded with Cook-Torrance GGX PBR + optional AmbientCG `_AmbientOcclusion` maps, baked architectural baseboards/crown molding, ceiling-mounted track spotlight fixtures that smoothly fade in and out, beveled frames, and satin canvas sheen.
- **Video Folder & Single Video File Sources:** Point at an entire media library **or a single movie/video file** (via **Browse…**, Web Remote, or drag-and-drop). Includes fast **keyframe-only** random still grabbing, calibrated **PQ (ST 2084) & HLG BT.2020 → BT.709 HDR video tone mapping**, optional **NVDEC / D3D11VA / VA-API** hardware decode, dedicated background WebP pool writer, and optional **Living Frames** (2 s looping animated video clips on hero ornaments, paintings, and cards on desktop builds).
- **Procedural Christmas Tree Mode (`Christmas`):** Floating procedural evergreens with desktop hardware-instanced **3D pine needles** (`off` / `medium` / `high` / `ultra`), **physical 3D light bulbs on wires** (classic incandescent mini-bulbs, vintage 10-petal scalloped floral reflector cups, twisted-cable cluster LEDs, and weeping-willow cascade / metallic fairy micro-wires), **12 modern & retro blink patterns** (including crimson red-tipped bimetallic flashers with incandescent amber decay, plug-in thermal flashers, and rotary marquee chasers), sculpted ornaments, continuous ribbons/garlands, blown-glass snow globes, bobbing presents with photo gift tags, and Steadicam `Orbit` / `CanopyGlide` / `InteriorFly` / `LowAscent` camera choreography (see [Christmas tree mode](#christmas-tree-mode)).
- **Artistic Vision & Mood Presets:** Five curated mood presets (*Museum*, *Neon*, *Cinema*, *Chaos*, *Classic*) separate from GPU quality presets, **image-driven adaptive palette** tinting ambient/fog/lights, **shadowed raymarched volumetric light cones** (with configurable Volumetric Quality & Intensity) & foreground depth-occluded atmospheric dust motes, **procedural wormhole curvature** in Tunnel mode, **thin 3D card slabs** in Floating mode, **Z-wave & camera banking** in Grid mode, **Curator** auto-glancing nav & **Warp** transitions in Maze mode, **crossfade / warp** transitions in Random mode, and optional **Audio Reactive** loopback pulsing.
- **Modern UI & Full 5-Tab LAN Web Remote:** Native-DPI TTF typography, 5-tab settings UI, per-model Light FX checklist (`disabledModels`) with theme pack buttons, Maze texture preview swatches, Windows multi-monitor screensaver spanning (`Run on All Monitors`), Linux file/folder pickers (`zenity`/`kdialog`), and an embedded **LAN Web Remote** (`--web-remote [port]`, default `8080`) mirroring the full 5-tab settings panel so you can control a Pi 5 kiosk or desktop viewer from any phone or browser.
- **Single-Run Hero Showcase Video Capture (`--christmas-reel`):** Built-in deterministic fixed-timestep recorder that pipes 60 fps frames straight to `ffmpeg` to produce a Reddit-ready H.264 MP4 showcasing multiple procedural trees, light styles, blink patterns, and camera moves using your saved image or video source.

## Windows screensaver

### Build (MSYS2 UCRT64)

```bash
pacman -S mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,SDL2,libwebp,glm,nlohmann-json,pkgconf,nasm,dav1d,zlib} make diffutils
tools/windows/build-ffmpeg.sh                      # once: static FFmpeg for the video folder (see below)
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DIT_FFMPEG_DIR=/h/imagetunnel-deps/ffmpeg
cmake --build build-win
build-win/imagetunnel_tests.exe
```

`build-ffmpeg.sh` needs git (it clones FFmpeg 7.1.1); MSYS2 has none, so if it's missing, clone
`https://github.com/FFmpeg/FFmpeg.git` at tag `n7.1.1` to `<prefix>/../src/FFmpeg-n7.1.1` first, with
`core.autocrlf=false` (CRLF line endings break FFmpeg's `configure`). Without FFmpeg the build still works, just
without the video folder: CMake prints `Video folder source: OFF`.

### Build for Windows on ARM64 (MSYS2 CLANGARM64)

On ARM64 laptops (Snapdragon X, NVIDIA N1X), build natively from the **CLANGARM64** shell. The x64 build does
run there under emulation, but its CPU work (WebP and video decoding, physics) is then translated; the native build
uses NEON throughout. It needs a GPU driver with native OpenGL 4.3. NVIDIA's ARM64 driver has one; Qualcomm
drivers only map OpenGL onto DirectX 12, which is slower.

```bash
pacman -S mingw-w64-clang-aarch64-{clang,cmake,ninja,SDL2,libwebp,glm,nlohmann-json,pkgconf,dav1d,zlib} make diffutils git
tools/windows/build-ffmpeg.sh                      # default prefix /c/imagetunnel-deps/ffmpeg-arm64, no nasm needed
cmake -S . -B build-arm64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DIT_FFMPEG_DIR=C:/imagetunnel-deps/ffmpeg-arm64
cmake --build build-arm64
build-arm64/imagetunnel_tests.exe
```

If pacman reports a conflict between `SDL2` and `sdl2-compat`, leave `sdl2-compat` installed. Its static
`libSDL2.a` has SDL3 linked in, so the `.scr` is still a single file that needs only Windows DLLs.

This produces:
- **`ImageTunnel.scr`:** the screensaver, about 23 MB (17 MB stripped), most of it FFmpeg. It is fully static
  (SDL2, libwebp, FFmpeg and the C++ runtime are linked in) and needs only DLLs that ship with Windows 10/11.
- **`imagetunnel.exe`:** the same program built for the console, for `--bench` runs and logs.

### Install

Copy `ImageTunnel.scr` to `C:\Windows\System32`, or right-click it and choose **Install**. Then select
**Image Tunnel** in *Settings → Personalization → Lock screen → Screen saver*.

The control panel uses the standard screensaver arguments:

| Argument | What happens |
|---|---|
| `/s` | Fullscreen on the primary monitor. Other monitors go black. Any key, click or real mouse movement exits. |
| `/c` | Settings window: the live scene plus the full settings panel, with **Save & Close**. Also opens when the `.scr` is run with no arguments. |
| `/p <hwnd>` | Live preview inside the control panel's monitor picture, at 30 fps with cheap settings. |

Settings are saved to `%APPDATA%\ImageTunnel\config.json`, and **Image Source** (the nginx URL or a web-root
folder) is set in the same window. Downloads are cached in `%LOCALAPPDATA%\ImageTunnel\cache`. Because the screensaver
has no console, it writes its log to `%LOCALAPPDATA%\ImageTunnel\imagetunnel.log`.

Launching the `.scr` from a script goes through ShellExecute, which Windows rewrites to `"%1" /S` for `.scr` files, so the
script's own arguments are dropped. Use `CreateProcess`, or run `imagetunnel.exe`, when testing `/c` and `/p`.
`tools/windows/saver-test.ps1 [-BuildDir <dir>]` does this for you: it runs `/p` inside a small host window (and saves
`<dir>\test\preview.png`), then runs `/s` and checks that moving the mouse exits it. `tools/windows/shot.ps1 -Out <png>`
takes a screenshot of the primary screen after a delay, scaled down to 1920 wide.

### Quality presets and frame cap

The **Display & Quality** section of the settings has a **Quality Preset**:

| Preset | Render scale | MSAA | Maze shadows | Lights / draw | Roughness | Textures | Anisotropy | Images | [Light FX](#light-fx) |
|---|---|---|---|---|---|---|---|---|---|
| low | 0.75 | off | off | 4 | no | 1024 | 4× | quarter-res | models and paths only |
| medium | 1.0 | 2× | nearest, 1024 | 6 | no | 1024 | 8× | half-res | + 4k particles |
| high | 1.0 | 4× | all, 2048 | 8 | yes | 2048 | 16× | half-res | + 12k particles, 2 shadowed spots (1024), bloom |
| **ultra** (default) | 2.0 (supersampled) | 8× | all, 4096 | 8 | yes | 4096 | 16× | full-res | 32k particles, 4 shadowed spots (2048), bloom |

Ultra is the maximum of every quality setting. It was measured on an RTX 5090 at 3840×2160, with vsync off:
- **Ultra:** the worst mode's GPU p99 is 1.4 ms per frame, with Light FX at chaos 1 included.
- **Ultra with every content limit maxed and 3D SBS on:** the worst frame p99 is 4 ms. The content limits are 20 lights, a 50-row tunnel, a 20×20 grid, 500 floating images, and a 41×41 maze with 200 paintings.

Pick a lower preset on weaker GPUs; the stats overlay (`P`) shows GPU time per frame. Changing any individual
setting switches the preset to "custom".

The **Frame Cap** options are 30, 60 (the default), 120 or Unlocked.
- **When the cap divides the refresh rate:** it is locked with vsync (swap interval = refresh / cap), for example 60 fps on a 120 Hz display.
- **When it doesn't** (for example 60 on 144 Hz): vsync plus a precise software limiter, which is what G-Sync/FreeSync displays want.
- **Unlocked:** vsync is off.

### Features the Pi build cuts, restored on Windows

- **3D SBS:** half-width side by side, with per-mode separation and FOV widening, as in `index.html`'s StereoEffect.
- **Drag & drop:** drop images or a folder onto the window (`imagetunnel.exe --windowed` or the settings window).
  **Clear custom** goes back to the server images.
- **Fullscreen toggle:** F11 or Alt+Enter.
- **Maze shadows on all 6 spotlights:** one depth-texture-array layer per spotlight, up to 4096².
- **Roughness maps:** a normalised Blinn-Phong lobe driven by `_Roughness` textures, approximating three's
  MeshStandardMaterial.
- **"flip" maze transition:** the web version's CSS `rotateY(90deg)` squeeze.
- **Full limits:** 50 tunnel rows, a 20×20 grid, 500 floating images, a 41×41 maze, 200 paintings, 20 lights, 16× anisotropy, MSAA 8×,
  render scale up to 2×.

### Local images

In the **Source** tab, enter a folder path and enable **Use local image folder** (or click **Browse…** / drop a folder onto the viewer).
The viewer scans that folder and all subfolders for JPEG, PNG and WebP images.
On Windows, both the image and video folder pickers temporarily leave fullscreen and restore it on selection or cancellation.

### Video folder & single video file

**Sources → Use local video folder** or **Use single video file** grabs random stills (and optional **Living Frames** looping clips) directly from your own videos. Pick a root folder (**Browse…** scans all subfolders) or a single movie/video file (also supported via drag-and-drop onto the window). Single-file mode automatically bypasses the minimum-length filter so short clips work immediately. Frames are discarded as images scroll out, so nothing is written to disk except the video index and small warm-start WebP pool.

- **Formats:** MP4/M4V, MKV, AVI, MOV, WMV, FLV, WebM, MPEG/VOB, TS/M2TS, OGV, with H.264, HEVC
  (8 and 10 bit), VP8/VP9, AV1, MPEG-1/2/4 (incl. DivX/XviD), WMV 1–3/VC-1, ProRes, MJPEG, Theora and
  Sorenson/VP6 Flash video. Files that can't be read are skipped (after two failures) and counted as unreadable.
  HDR10 (PQ / ST 2084) and HLG BT.2020 video frames are automatically tone-mapped to SDR BT.709.
- **Avoid intros & credits** (on by default) only picks frames from the middle of each video.
  - **auto:** up to 15 min, the whole video; up to 40 min, it skips the first 2 and last 4 minutes; longer,
    the first 4 and last 8.
  - **custom:** you set the minutes to skip at the start and end.
  - If skipping would leave almost nothing, the middle 80% is used instead.
- **Skip Videos Shorter Than** (60 s by default) leaves out samples, trailers and short clips.
- **Reject black frames:** a frame that is (almost) black or one flat colour, such as a fade, a scene cut or a
  title card, is retried at another time, up to 4 times.
- **Crop letterbox bars:** black bars above/below or beside the picture are cut off. Only bars of equal
  size on both sides count, so a dark wall on one side of a shot is never cropped.
- **Non-square pixels and rotation:** anamorphic DVDs and rotated phone videos are shown at their real shape.

**Scanning.** The first scan of a big library takes a while (71,000 videos in 26,000 folders on a network
share: about 3 minutes; 8 folders are listed at once). Images start appearing after a second anyway, using
the videos found so far. The list is saved to `%LOCALAPPDATA%\ImageTunnel\cache\videoindex.json`, so later
starts use it immediately and rescan in the background. A finished rescan swaps in the new list without
resetting what's on screen. **Rescan video folder** forces a rescan. The list also remembers each video's
length and whether it could be read, so short or broken files are skipped without being opened again.

**Speed and duplicates.** Random reads on the disks are the limit (on a network share, opening a video is
the slow part), so several things keep the same picture from showing up twice:
- **3 frames per opened video,** from different thirds of it. That's about 3× the frames per second of one
  frame per open. The extra frames are handed out later in random order, so frames of one video don't sit
  side by side.
- **Frame reserve:** frames are grabbed ahead into a reserve of 48–300 (40% of *Texture Budget*, at most
  1280 px wide each) whatever the mode needs right now. Quiet modes (maze, floating) stock up for hungry
  ones (grid). Mode switches keep the reserve. A mode with very many pictures (a big grid) gets smaller
  frames, so everything still fits the *Texture Budget*.
- **Random mode** starts in the maze and only switches to a mode the reserve can already fill. If none
  qualifies, it waits 5 s and checks again.
- **Warm start:** about once a second a delivered frame is also saved to a pool of 300 small WebP files
  (`%LOCALAPPDATA%\ImageTunnel\cache\videoframes\`, one folder per video folder, about 30–40 MB). Each start
  shows those first, so a screensaver that has just kicked in has hundreds of different pictures within
  seconds, even while the disks spin up.
- **If the supply still runs dry,** a frame shown earlier that is no longer on screen is used again. A frame
  still on screen is not shown a second time; the tile or painting waits for a new one instead. The exception
  is a mode that needs more pictures than the reserve can ever hold (a grid of thousands of tiles): there a
  visible frame is reused rather than leaving black gaps.

The stats overlay (`P`) shows frames and opens, time per open, frames loaded from the pool, unreadable
files, the reserve, and how many frames were shown again (and how many of those while still visible).

`imagetunnel.exe --grab-test <folder> <N> [K]` opens N random videos, grabs K frames from each (default 1),
saves them as PNG in `./grab-test/` and prints the time each took, which is useful for checking a library.

The video folder needs the static FFmpeg built by `tools/windows/build-ffmpeg.sh`: FFmpeg 7.1.1, decoders and
demuxers only, LGPL 2.1 or later (no GPL parts), with dav1d (BSD) for AV1 and zlib. This project's full source is
public, so the static link meets the LGPL's relinking terms. FFmpeg's source is at https://ffmpeg.org.

### Floating mode collisions

The images fly toward the camera at speeds between 1.0× and 1.5×, so faster ones catch up with slower ones.
`index.html` let them pass through each other, which made a visible "pop" whenever two overlapping images
swapped depth order. **Collisions** in the floating settings (`modes.floating.floatingCollisions`) controls this:

| Value | Behaviour | Cost (measured) |
|---|---|---|
| `off` | Pass through, as `index.html` did. About 2.5 pops per second with 112 images. | none |
| `makeway` (default) | Overlapping images slide apart sideways before they meet; if they still touch, they bump gently (momentum conserved) and stay a small gap apart. Zero pops measured. | 0.07 ms for 500 images |
| `physics` | Native only. [Jolt](https://github.com/jrouwe/JoltPhysics) rigid bodies: off-centre hits make images spin, unless **Stop Rotation** is ticked, in which case they only translate. The same gentle drift toward the camera and containment in the ring apply. | 0.2 ms for 112 images, 1.2 ms for 500 (Ryzen 9950X3D) |

Collisions use each image's visible pixels, not the whole rectangle, so cut-out (transparent) images
bump where they actually look solid. The web version supports `off` and `makeway`, and treats `physics` as `makeway`.

### Christmas tree mode

**Christmas** generates a brand-new procedurally decorated Christmas tree floating in the black void on a
configurable timer (excluded from Random mode by default, with an **Include Christmas in Random** option in
**Mode** settings). Light FX is intentionally kept off so the tree is illuminated purely by its own glowing
lights and topper beam.

- **Procedural silhouettes & themes:** Randomizes between *Classic Fir*, *Full Spruce*, *Alpine Spruce*, and
  *Tiered Pine* silhouettes across six color themes (*Classic*, *Winter*, *Jewel*, *Peppermint*, *Woodland*,
  and *Adaptive* tinted from your images).
- **Hardware-instanced 3D pine needles (desktop):** Configurable `off` / `medium` / `high` / `ultra` (up to
  ~600k individual tapered 3D pine needles at 250+ fps in 4K on RTX 5090), with automatic clearance around
  every photo frame, Polaroid, and snow globe. Raspberry Pi 5 keeps lightweight foliage cones + an opaque
  depth pre-pass to hold a steady 30+ fps even during close-ups.
- **Physical 3D light bulbs & wires (desktop):** Four distinct strand styles — *String* (classic tapered glass
  incandescent mini-bulbs in dark PVC sockets or vintage 10-petal scalloped floral reflector cups), *Cluster*
  (braided dark multi-strand cable with radiating micro-LED stalks), *Cascade* (weeping-willow vertical draping
  strands), and *Fairy* (thin metallic micro-wires) — while Pi 5 retains its fast billboard lights.
- **12 modern & retro blink patterns:** Live-switchable from Settings or the Web Remote:
  - *Modern:* `Combination`, `In Waves`, `Sequential`, `Slo-Glo`, `Chasing / Flash`, `Slow Fade`, `Twinkle / Flash`, `Steady On`.
  - *Retro:* `Red-Tip Series` (bimetallic flasher bulbs blinking 4 series-wired sections), `Red-Tip Parallel`
    (organic unsynchronized twinkle on crimson-tipped bulbs), `Thermal Flasher` (inline wall-plug switch pulsing
    the whole tree with amber filament cool-down), and `Marquee Chaser` (3-circuit motorized rotary chase).
- **Ornaments, keepsake photos & floating presents:** Sculpted baubles (matte/glossy/metallic/glitter),
  finials, crystal icicles & snowflakes, bells & jingle bells, candy canes, origami, honeycomb puffs, pinecones,
  dried botanicals, continuous tinsel/bead/popcorn/satin-ribbon garlands, decorative floating skirt, bobbing
  wrapped presents with photo gift tags (guaranteed clear of the tree base), blown-glass snow globes with
  swirling micro-snow, and framed hanging photos & garland Polaroids with strict photo-to-photo separation
  and balanced front/back lighting.
- **Steadicam camera director & hero video capture:** Smoothly cycles through `Orbit`, `CanopyGlide` (with
  hero-photo dwell), `InteriorFly` (branch-corridor fly-through), and `LowAscent` (rising from beneath the
  presents to the topper). To capture a standalone 60 fps H.264 showcase reel using your saved source:

```bash
imagetunnel --christmas-reel christmas_hero.mp4 --size 1920x1080 --reel-fps 60
```

### Random mode

"random" is a sixth choice in **Display Mode**. Every *Switch Every (s)* seconds it transitions (`crossfade`,
`warp`, or `fade`) to a different mode (Floating, Tunnel, Grid, Maze — plus Christmas if opted in). The timer
starts once the new mode has finished loading.
- Each mode keeps its own settings, and the panel shows the settings of the mode currently on screen.
- Random mode is stored as `globals.pi.randomMode` / `randomInterval`, not as `activeMode`, so a saved file
  still works in `index.html`. Use **Save Config** to keep it across restarts.

### Light FX

In floating, tunnel and grid mode the moving lights can be much more than drifting orbs. Each time a light
spawns it rolls, at random, for:
- **A flight path:** varied speed, angled entry, corkscrew, erratic firefly, stop-and-go darts, chasing
  another light, orbiting a partner, bouncing off pictures and the tunnel wall, swooping past the camera,
  or hovering nearby for a while.
- **A model** instead of the orb: 27 low-poly objects built in code (no asset files), from lanterns,
  candles and lava lamps to planets, a UFO, a teapot, a rubber duck, a skull, a garden gnome and a lucky cat.
  Glowing parts take the light's colour.
- **A particle effect:** fire, smoke, sparks, lightning, blaster shots, fireworks, steam, rocket exhaust,
  comet trails, sparkles, bubbles or embers. Models use their natural spot (candle flame, rocket engine,
  ray-gun barrel, teapot spout).
- **Spotlights:** the flashlight, desk lamp and lighthouse cast a sweeping cone; the nearest ones get
  shadow maps of the pictures and models.
- **Flashes:** muzzle flashes, lightning strikes and firework bursts briefly light up nearby pictures.
- **Lightning** strikes every second or so: a jagged white-hot channel with a blue glow that flickers 2–4
  times (return strokes), arcing to a nearby picture, the tunnel wall or another light.
- **Picture hits (rare):** a shot, strike or firework that reaches a picture can knock it tumbling out of
  the scene or burn it away. In floating and grid mode a fresh image then takes its slot; in tunnel mode the
  hole stays until it has passed the camera. Rate-limited (default: at most one a minute, up to 20 in the
  settings).

The **Light FX** section of the settings has a master switch (off = the classic orbs), **Chaos** (0–1, how
often lights get each feature) and a switch for every feature, plus the particle and shadow budgets. The
settings are stored under `globals.fx`, which the web viewer ignores. Maze mode never uses Light FX.

Test hooks (for screenshots): `IT_FX_TEST=burn` or `IT_FX_TEST=knock` hits the picture nearest the camera
every 4 s; with `IT_SHOT_AFTER_HIT=1`, `--shot <png>` waits for the first hit instead of a fixed delay.
`--shot <png> [--shot-delay s]` saves the window from inside the app and quits.

### Rotated monitors and frame cap

`--rotate 90` handles a monitor turned 90° clockwise (portrait); 180 and 270 also work. KMS on the Pi can't
rotate the display by 90°, so the app rotates its own output:
- **Normally:** the turn is folded into the projection and overlay matrices, so it costs nothing.
- **While an ImGui window is open** (settings, stats, loading): the frame is drawn into a portrait buffer
  first and then copied to the screen rotated.

`--frame-cap 30` locks presentation to every second vblank. SDL's KMSDRM backend accepts swap interval 2 but
ignores it, so the app paces the swaps itself and uses blocking page flips. `--frame-cap 0` turns vsync off;
it's for measuring raw render time only.

With a rotated monitor:
- **Mouse:** SDL switches to relative mouse mode and the app keeps its own pointer in rotated
  coordinates. Moving the mouse right moves the pointer right on screen. ImGui draws the pointer while
  settings are open.
- **Field of view:** in portrait, the 75° applies to the short (horizontal) axis instead of the vertical
  one. That keeps the web version's framing; the taller screen just shows more.

On the kiosk, both flags go in `IMAGETUNNEL_ARGS` in `/etc/default/imagetunnel`, which is device-specific and
overrides the config files. Keep the value in quotes:
`IMAGETUNNEL_ARGS="--rotate 90 --frame-cap 30"`.

On the Pi the settings panel offers two presets:

| Preset | Frame cap | Maze shadows | Light FX | Uncapped p99 per mode (floating / tunnel / grid / maze) |
|---|---|---|---|---|
| performance | 60 | off | off | 9.9 / 13 / 18 / 27 ms (maze can't hold 60) |
| **quality** (default) | 30 | nearest, 512 | on: 1500 particles, 1 shadowed spot, no bloom | 12 / 18 / 27 / 26 ms |

Both use MSAA off. On the Pi, MSAA at any sample count adds 10–20 ms per frame (the multisampled target is
the cost), and bloom adds about 15 ms, so neither fits even at 30 fps. Light FX itself costs about 1–3 ms. A
saved `qualityPreset: "custom"` (what older builds wrote) keeps its own values.

Measured on the Pi 5: **Render Scale below 1.0 is slower, not faster.** The extra offscreen buffer and blit cost
more than the pixels saved, so leave it at 1.0.

## Deploy as a kiosk

```bash
./deploy/install.sh http://192.168.1.10/ --kiosk
```

The script:
- installs the build dependencies, then builds, tests and installs to `/opt/imagetunnel`;
- adds the user to the `video`, `render` and `input` groups;
- writes `/etc/default/imagetunnel` and enables `imagetunnel.service`;
- with `--kiosk`, stops the Pi from booting into the desktop.

To redeploy from the Windows PC without typing a password, run the one-time setup in `tools/pi-key-setup/`. Upload
`imagetunnel-key-setup.sh` and `imagetunnel_ed25519.pub` to your home folder on the Pi, then run
`bash ~/imagetunnel-key-setup.sh`. The script lets that key log in, but only from the LAN (`192.168.2.*`). It hands
`/opt/imagetunnel` to your user and adds a sudo rule that covers only stopping, starting and restarting
`imagetunnel`. The script hardcodes the user `rowan`, so edit it if your Pi user is different.

Logs: `journalctl -u imagetunnel -f`.

## Configuration

Settings are applied in this order, each overriding the previous one:
1. Built-in defaults. These match `config` and `modeStore` in `index.html`.
2. `tunnel_config_potato.json` from the source. Use `--config` to pick a different file or URL.
3. `~/.config/imagetunnel/config.json`, written by **Save Config**. It replaces the browser's
   localStorage and is only used if its `version` is `2.2`.
4. `availableTextures` always comes from step 2, because it lists the textures that exist on the server.

Saving keeps keys the Pi doesn't use (such as the stereo settings), so the saved file still works in
`index.html`. Settings that only matter on the Pi are stored under `globals.pi`:

```json
"pi": { "frameCap": 60, "renderScale": 1.0, "msaa": 0, "maxTextureEdge": 1024,
        "uploadBytesPerFrame": 6291456, "mazeShadows": "off", "maxLights": 4,
        "normalMaps": true, "regenTransition": "fade", "autoQuality": false,
        "textureMemoryMB": 600, "localFolder": "", "useLocalFolder": false }
```

Values are clamped to Pi limits when loaded:
- tunnel depth: 20 or less
- grid size: 12×12 or less
- floating images: 150 or less
- maze size: 31 or less
- maze images: 120 or less
- moving lights: 8 or less
- anisotropy: 4 or less
- shadow resolution: 512 or less

### Offline cache

HTTP downloads are cached in `~/.cache/imagetunnel/<host>/…`, together with each file's ETag.
- **Revalidation:** each file is checked with the server once per session using `If-None-Match`. This matters because the asset pipeline renumbers `N.webp` files when it fills gaps, so a cached `N.webp` can go stale.
- **Offline:** if the server can't be reached, the app keeps running from the cache and tries the network again every 30 s.

## Benchmark (acceptance test)

```bash
tools/bench.sh http://192.168.1.10/ 120
```

Runs each mode for 120 s and prints the frame-time average and percentiles plus missed vsyncs. It
writes a CSV per mode. A mode passes if its **p99 frame time is 33.3 ms or less**.

## Headless test from Windows (Docker)

`tools/docker/` holds a Debian Bookworm image (the same base as Raspberry Pi OS) with Xvfb and Mesa's
llvmpipe software renderer. The test script does the following:
1. builds the app and runs the unit tests;
2. creates a synthetic web root (numbered test images and procedural textures);
3. runs each mode for a few seconds;
4. fails if any GL or shader error is logged.

Screenshots and logs end up in `/out`. The V: drive isn't visible to Docker, so the source is streamed
in with `tar`:

```bash
docker build -t imagetunnel-dev tools/docker
tar -cf - --exclude=./build . | docker run --rm -i -v it-out:/out imagetunnel-dev \
    bash -c 'mkdir -p /src && tar -xf - -C /src && bash /src/tools/docker/headless-test.sh'
```

Frame times measured this way say nothing about the Pi. Use `tools/bench.sh` on the Pi for performance.

## How this differs from PI_NATIVE_PLAN.md

- **Shaders** are embedded in `src/render/ShaderSources.h` instead of separate `shaders/*.glsl` files, so
  there's nothing extra to install.
- **Texture memory** is controlled by choosing the decode size per mode so everything fits
  `textureMemoryMB`, instead of evicting least-recently-used textures. Textures already on screen can't be
  evicted anyway. Identical images share one GPU texture.
- **Maze regeneration** offers `fade` (default) or `cut`. The optional FBO "flip" transition (M8) is not
  implemented.
- **Picture frames** drop the fake-AO gasket and the black backing plane from the web version. The
  backing plane sat inside the frame box and was never visible.
- **Maze textures** ignore the `Roughness` map. Walls use Lambert lighting plus a faint specular term,
  with a normal map if one exists.
- **Desktop development** uses Mesa's GLES 3 through SDL, which is the same code path as the Pi. There is
  no separate desktop-GL build.
- **Texture arrays** for paintings (M8) are not implemented. Paintings beyond the fog distance are
  skipped instead.

## Layout

```
src/config     Config model, v2.2 JSON load/save, Pi clamps
src/assets     ImageSource (HTTP + cache / files), decoder (libwebp, stb), worker pool, TextureStreamer,
               video folder (VideoIndex scan, VideoFrameGrabber via FFmpeg, VideoSource)
src/render     GL helpers, primitives, shaders, scaled/MSAA scene target
src/modes      Floating, Tunnel (+UV math), Grid, Maze (+generator / line of sight), CardBatch, MovingLights
src/fx         Light FX: flight paths, models, particles / emitters / projectiles, debris, spotlight shadows
src/ui         Dear ImGui settings / stats / loading overlays
src/util       Frame statistics, benchmark recorder, auto-quality, thermal monitor
deploy/        systemd unit + install script
tools/         bench.sh, docker/ (headless test), windows/ (FFmpeg build, screensaver test, screenshots),
               pi-key-setup/ (password-less deploys)
tests/         unit tests (maze connectivity, line of sight vs brute force, tunnel UVs, config round-trip,
               video skip window / letterbox / black frames, video folder scan + saved list, Light FX
               config and flight paths)
```
