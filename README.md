# Void-Gallery 🌌

Void-Gallery is an immersive, high-performance 3D image & video gallery and screensaver. All active development now targets the **native C++20 / SDL2 viewer** in [`pi-native/`](pi-native/) (built for **Raspberry Pi 5 kiosks**, **RTX Spark / Linux GPUs**, and **Windows x64 / ARM64 `.scr` screensavers**); the legacy Three.js web frontend (`index.html`) is deprecated.

The repository also includes a multithreaded Python asset pipeline (`process_assets.py` / `gui.py`) that optimizes, resizes, and sequences large image collections into WebP + manifest format for HTTP serving.

---

## ✨ Features

### Frontend (WebGL)

#### Four Display Modes:
1. **Floating**: Images float in a chaotic, zero-gravity void with wobble effects.
2. **Tunnel**: An infinite, cylindrical tunnel of images with adjustable curvature and speed.
3. **Grid**: A multi-layered, spiraling grid system that moves toward the camera.
4. **Maze**: A procedurally generated first-person maze with images hung as spotlit paintings, a minimap and an exit portal that regenerates the maze.

#### Performance Optimized:
- Uses shared geometry instancing to reduce draw calls.
- Implements texture upload throttling to prevent frame drops during loading.
- Smart resource recycling (infinite scrolling illusion).

#### Interactive:
- **Drag & Drop**: Drop local images directly into the browser to view them instantly.
- **Live Settings**: Press `H` to toggle a GUI for tweaking fog, speed, lighting, and geometry in real-time.
- **Mouse Parallax**: Scene reacts subtly to cursor movement for added depth.

---

### Backend (Python Pipeline)

#### Automated Optimization:
- Converts images to high-efficiency `.webp` format.
- Mipmap generation: Automatically generates half-resolution and quarter-resolution copies for performance scaling.

#### Smart Sequencing:
- Renames files to sequential integers (e.g., `1.webp`, `2.webp`) to allow simple looping logic in the frontend.
- Generates a `manifest.json` to map the new numbered filenames back to their original source names.

#### Multithreaded:
- Uses multiprocessing to process thousands of images in parallel.

---

## 🚀 Installation & Setup

### 1. Prerequisites
1. **Python 3.x**: Required for the asset pipeline.
2. **Web Server**: Since the project uses ES Modules (e.g., `import * as THREE`), you cannot run it directly by opening `index.html`. Use a local server, such as:
   - VS Code Live Server
   - Python `http.server`
   - Node.js HTTP server

---

### 2. Python Environment
Install the required dependencies for the asset processor:

```bash
pip install tqdm Pillow
```

---

### 3. Directory Structure
Ensure your project folder follows this structure:

```plaintext
/
├── index.html
├── process_assets.py
├── transparentimages/      <-- Source images go here
├── movieposters/           <-- Or here
└── images/                 <-- Or here
```

---

## 🛠 Usage

### Step 1: Process Assets
Place your raw images (`.jpg`, `.png`, `.jpeg`) into one of the target directories (e.g., `transparentimages`). Then run the script:

```bash
python process_assets.py
```

The script will:
- Convert images to `.webp`.
- Create `halfres/` and `quarterres/` subfolders.
- Rename files to `1.webp`, `2.webp`, etc.
- Update `config.json` with the total image count.

---

### Step 2: Run the Frontend
Start your local web server and open `index.html`.

- **Default Behavior**: The app attempts to load images from the folder defined in `config.serverPath` (default: `transparentimages`).
- **Quality Settings**: Switch between Full, Half, and Quarter resolution in the settings menu.

---

## ⚙️ Configuration

### In-App Controls (GUI)
Press `H` to open the settings panel. Key controls include:
- **Mode**: Switch between Floating, Tunnel, Grid, and Maze.
- **Texture Throttle**: Adjust textures per frame to balance loading speed and frame rate.
- **Geometry**: Modify tunnel radius, image size, and grid spacing.
- **Lighting**: Adjust ambient intensity and moving point lights.
- **Save Config**: Saves your current settings in the browser (localStorage). They override `tunnel_config.json` on that browser.

---

### Backend Configuration
Modify the top of `process_assets.py` to change target folders:

```python
TARGET_DIRS = ["movieposters", "transparentimages", "images"]
TARGET_EXT = ".webp"
```

---

### Management GUI
`python gui.py` (or `rungui.bat`) starts a Gradio app at http://127.0.0.1:7860. It has three tabs:
- **Ingestion & Pipeline:** upload images and run the asset pipeline.
- **Gallery:** browse and delete processed images.
- **Manage Global Settings:** edit `tunnel_config.json` on disk.

Raspberry Pi browsers load `tunnel_config_potato.json`, a lighter preset, instead of `tunnel_config.json`.

Maze mode needs wall, floor and ceiling textures in `textures/<Name>/<Name>_{Color,NormalGL,Roughness}.{jpg,png}`. The ones used here are ambientCG sets such as `Bricks003_1K-JPG`. They aren't stored in this repo because of their size; download them and list them in `globals.availableTextures`.

---

## 🖥️ Native Viewers (Raspberry Pi 5, RTX Spark & Windows)

`pi-native/` is a standalone C++20 / SDL2 engine supporting **five display modes** (*Floating*, *Tunnel*, *Grid*, *Maze*, and procedural **Christmas Tree**) plus *Random* mode across Raspberry Pi 5, Linux/Spark GPUs, and Windows desktop/ARM64.

| | Raspberry Pi 5 | RTX Spark (Linux GPU / Windows ARM64) | Windows Desktop (e.g. RTX 5090) |
|---|---|---|---|
| Graphics | OpenGL ES 3.1 (Mesa V3D) | OpenGL 4.3+ core | OpenGL 4.3+ core |
| Runs as | KMS/DRM kiosk under systemd | Fullscreen / windowed / kiosk | `ImageTunnel.scr` screensaver + `imagetunnel.exe` |
| Frame rate | Locked 30 / 60 fps (incl. portrait rotation) | 30 / 60 / 120 or unlocked (VRR) | 30 / 60 / 120 or unlocked (VRR) |
| Highlights | Linear HDR / Dual Kawase bloom, full 5-tab LAN Web Remote, steady 30+ fps Christmas mode | Linear `RGBA16F` HDR, AgX/PBR-Neutral/ACES, 3D pine needles & physical 3D light bulbs, video folder & single video file + Living Frames | 2× SSAA + 8× MSAA Ultra preset, 3D SBS, shadowed raymarched volumetric cones, 3D pine needles & 3D light bulbs (12 blink patterns), `--christmas-reel` 60 fps video capture |

### Recent Highlights in `pi-native/`
- **Procedural Christmas Tree Mode:** Floating evergreens in 4 silhouettes & 6 themes, desktop hardware-instanced **3D pine needles** (`medium` / `high` / `ultra`), **physical 3D glass bulbs & wires** (classic mini-bulbs, vintage 10-petal floral reflector cups, twisted-cable cluster LEDs, weeping-willow cascade & fairy micro-wires), **12 modern & retro blink patterns** (including red-tipped bimetallic flashers, plug-in thermal flashers, and rotary marquee chasers), sculpted ornaments, snow globes, floating presents with photo tags, non-overlapping photo ornaments, Steadicam camera director, and single-run `--christmas-reel <out.mp4>` hero video capture.
- **Video Folder & Single Video File Sources:** Grab random stills + **Living Frames** looping video clips from an entire video library or a single video file (with HDR10 PQ/HLG tone mapping, letterbox cropping, black-frame rejection, and HW decode).
- **Full 5-Tab LAN Web Remote (`--web-remote [port]`):** Control every mode, source, Light FX model, Christmas light/blink setting, and quality option on a Pi 5 kiosk or desktop box from any browser or phone.
- **Shadowed Raymarched Volumetric Cones & Maze Polish:** High-quality volumetric light beams with Intensity/Quality controls, ceiling-mounted track fixtures in Maze mode, foreground depth-occluded dust motes, and wormhole-aligned particle emitters.

### 🍓 Raspberry Pi 5 kiosk

```bash
cd pi-native
./deploy/install.sh http://<your-server>/ --kiosk
```

The script installs the dependencies, then builds, tests and installs the viewer to `/opt/imagetunnel`. It also sets up a systemd service.

### 🪟 Windows screensaver

Build it with [MSYS2](https://www.msys2.org/) from the **UCRT64** shell:

```bash
pacman -S mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,SDL2,libwebp,glm,nlohmann-json,pkgconf,nasm,dav1d,zlib} make diffutils
cd pi-native
tools/windows/build-ffmpeg.sh        # once: static, decode-only FFmpeg for the video folder
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DIT_FFMPEG_DIR=/h/imagetunnel-deps/ffmpeg
cmake --build build-win
```

On a **Windows on ARM64** laptop, build natively from the **CLANGARM64** shell instead (`mingw-w64-clang-aarch64-…` packages, no nasm). See [`pi-native/README.md`](pi-native/README.md#build-for-windows-on-arm64-msys2-clangarm64).

- **Output:** `build-win/ImageTunnel.scr`, a single self-contained file of about 23 MB (mostly FFmpeg) that needs no extra DLLs on Windows 10/11.
- **Local images:** in *Source*, click **Browse…** or drop a folder onto the viewer. Both include JPEG, PNG and WebP images in all subfolders. On Windows, the viewer leaves fullscreen while you browse and returns when you select a folder or cancel.
- **Video folder:** in *Server / Local Images*, **Use local video folder** shows random stills grabbed live from every video under a folder, with options to avoid intros and credits, skip short videos, reject black frames and crop letterbox bars. Without FFmpeg the build still works, just without this option.
- **Install:** right-click the `.scr` and choose **Install** (or copy it to `C:\Windows\System32`). Then pick **Image Tunnel** under *Settings → Personalization → Lock screen → Screen saver*.
- **Settings:** the screensaver's **Settings** button opens the live scene with the full settings panel. Set **Image Source** there to your server's URL or a local folder.
- **Where files go:** settings are saved to `%APPDATA%\ImageTunnel\config.json`. The image cache and the log are in `%LOCALAPPDATA%\ImageTunnel\`.

See [`pi-native/README.md`](pi-native/README.md) for the full build, configuration and benchmarking details, and [`PI_NATIVE_PLAN.md`](PI_NATIVE_PLAN.md) for the original design.

---

## 📂 Project Architecture

### TextureManager:
- Handles the loading buffer, shuffles the "deck" of images, and manages WebGL texture uploads.

---

### Geometry Recycling:
- **Floating/Grid**: Uses shared 1x1 plane geometry, scaling it per mesh to reduce memory overhead.
- **Tunnel**: Uses a custom cylinder geometry with UV mapping logic to curve images around the player.

---

### Smart Caching:
- The Python script checks file modification times (`mtime`) to avoid re-processing unchanged images.

---

## 📄 License

MIT License. Free to use and modify.