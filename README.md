# Void-Gallery 🌌

Void-Gallery is an immersive, high-performance WebGL image gallery built with Three.js. It transforms standard image directories into mesmerizing 3D environments, featuring infinite tunnels, floating chaos, and grid-based galleries.

The project includes a robust Python asset pipeline that optimizes, resizes, and sequences large image collections for web delivery. It also has a native C++ viewer that runs as a Raspberry Pi 5 kiosk and as a Windows screensaver (see [Native Viewers](#-native-viewers-raspberry-pi-5--windows)).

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

## 🖥️ Native Viewers (Raspberry Pi 5 + Windows)

`pi-native/` is a C++20 / SDL2 port of all four modes, plus a fifth "random" mode that switches between them on a timer. The same code builds for two platforms. Both read the same image folders and config files as the web version, either over HTTP from this site or from a local copy of it.

| | Raspberry Pi 5 | Windows |
|---|---|---|
| Graphics | OpenGL ES 3.1 | OpenGL 4.3+ |
| Runs as | Fullscreen kiosk under systemd | `ImageTunnel.scr` screensaver, plus `imagetunnel.exe` for the console |
| Frame rate | Locked 30 fps, also on a portrait (rotated) monitor | 30 / 60 / 120 or unlocked |
| Extras | — | 3D side-by-side, roughness maps, shadows on every maze spotlight, drag & drop, quality presets up to 2× supersampling, hardware-instanced 3D Christmas tree pine needles (`medium` / `high` / `ultra`), **video folder** (random stills from your own videos) |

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