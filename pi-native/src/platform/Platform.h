#pragma once
// OS-specific bits: where settings/caches live and the Windows screensaver plumbing.

#include <string>

namespace it::platform {

std::string configDir();  // Linux: $XDG_CONFIG_HOME|~/.config/imagetunnel   Windows: %APPDATA%\ImageTunnel
std::string cacheDir();   // Linux: $XDG_CACHE_HOME|~/.cache/imagetunnel     Windows: %LOCALAPPDATA%\ImageTunnel\cache

// Windows screensaver helpers (no-ops / false elsewhere). Handles are HWNDs as void*.
void* createPreviewChild(void* parentHwnd);  // child window filling the control-panel preview
bool windowAlive(void* hwnd);
// Render in real pixels on scaled (HiDPI) displays: per-monitor-v2 DPI awareness, before SDL_Init.
// SDL2 does this from SDL_HINT_WINDOWS_DPI_AWARENESS, but sdl2-compat/SDL3 (CLANGARM64) ignores the hint.
void enableHighDpi();
bool acquireSingleInstance();                // false if another /s instance is already running
void showError(const std::string& title, const std::string& message);
// Windows/Linux folder & video-file pickers (modal). Returns UTF-8 path, or "" if cancelled / unavailable.
std::string pickFolder(void* ownerHwnd, const std::string& title, const std::string& startDir);
std::string pickVideoFile(void* ownerHwnd, const std::string& title, const std::string& startPath);

}  // namespace it::platform
