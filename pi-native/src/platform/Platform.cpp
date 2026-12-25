#include "platform/Platform.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>

#if defined(_WIN32)
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#endif

namespace it::platform {

#if defined(_WIN32)
namespace {
std::string knownFolder(REFKNOWNFOLDERID id) {
    PWSTR w = nullptr;
    std::string out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &w))) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
        out.resize(static_cast<size_t>(n > 0 ? n - 1 : 0));
        if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), n, nullptr, nullptr);
    }
    CoTaskMemFree(w);
    return out;
}

LRESULT CALLBACK previewProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;  // GL paints everything
    return DefWindowProcW(h, msg, wp, lp);
}
}  // namespace

std::string configDir() { return knownFolder(FOLDERID_RoamingAppData) + "\\ImageTunnel"; }
std::string cacheDir() { return knownFolder(FOLDERID_LocalAppData) + "\\ImageTunnel\\cache"; }

void* createPreviewChild(void* parentHwnd) {
    HWND parent = static_cast<HWND>(parentHwnd);
    if (!IsWindow(parent)) return nullptr;
    RECT rc;
    GetClientRect(parent, &rc);
    WNDCLASSW wc{};
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;  // CS_OWNDC: required for a GL pixel format
    wc.lpfnWndProc = previewProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ImageTunnelPreview";
    RegisterClassW(&wc);
    return CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN, 0, 0,
                           rc.right - rc.left, rc.bottom - rc.top, parent, nullptr, wc.hInstance, nullptr);
}

bool windowAlive(void* hwnd) { return hwnd && IsWindow(static_cast<HWND>(hwnd)); }

void enableHighDpi() {
    // Per-monitor v2, looked up at runtime so it doesn't depend on the headers' _WIN32_WINNT.
    using SetCtxFn = BOOL(WINAPI*)(HANDLE);
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        if (auto fn = reinterpret_cast<SetCtxFn>(
                reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")))) {
            fn(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4)));  // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
        }
    }
}

bool acquireSingleInstance() {
    // Intentionally leaked: the mutex lives until the process exits.
    CreateMutexW(nullptr, TRUE, L"Local\\ImageTunnelScreensaver");
    return GetLastError() != ERROR_ALREADY_EXISTS;
}

namespace {
std::wstring widen(const std::string& s) {
    std::wstring w(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), static_cast<int>(w.size()));
    if (!w.empty()) w.pop_back();  // terminator
    return w;
}
std::string narrow(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), n, nullptr, nullptr);
    return out;
}
}  // namespace

void showError(const std::string& title, const std::string& message) {
    std::fprintf(stderr, "%s: %s\n", title.c_str(), message.c_str());
    MessageBoxW(nullptr, widen(message).c_str(), widen(title).c_str(), MB_OK | MB_ICONERROR);
}

std::string pickFolder(void* ownerHwnd, const std::string& title, const std::string& startDir) {
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    std::string result;
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        DWORD flags = 0;
        dlg->GetOptions(&flags);
        dlg->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        dlg->SetTitle(widen(title).c_str());
        if (!startDir.empty()) {
            IShellItem* start = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(widen(startDir).c_str(), nullptr, IID_PPV_ARGS(&start)))) {
                dlg->SetFolder(start);
                start->Release();
            }
        }
        if (SUCCEEDED(dlg->Show(static_cast<HWND>(ownerHwnd)))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    result = narrow(path);
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dlg->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return result;
}

std::string pickVideoFile(void* ownerHwnd, const std::string& title, const std::string& startPath) {
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    std::string result;
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        DWORD flags = 0;
        dlg->GetOptions(&flags);
        dlg->SetOptions(flags | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
        dlg->SetTitle(widen(title).c_str());
        static const COMDLG_FILTERSPEC kFilters[] = {
            {L"Video Files", L"*.mp4;*.m4v;*.mkv;*.avi;*.mov;*.wmv;*.flv;*.webm;*.mpg;*.mpeg;*.ts;*.m2ts;*.mts;*.ogv;*.vob"},
            {L"All Files", L"*.*"},
        };
        dlg->SetFileTypes(2, kFilters);
        dlg->SetFileTypeIndex(1);
        if (!startPath.empty()) {
            std::error_code ec;
            std::filesystem::path sp(widen(startPath));
            if (std::filesystem::is_regular_file(sp, ec)) sp = sp.parent_path();
            if (!sp.empty()) {
                IShellItem* start = nullptr;
                if (SUCCEEDED(SHCreateItemFromParsingName(sp.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
                    dlg->SetFolder(start);
                    start->Release();
                }
            }
        }
        if (SUCCEEDED(dlg->Show(static_cast<HWND>(ownerHwnd)))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    result = narrow(path);
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dlg->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return result;
}

#else
namespace {
std::string envOr(const char* name, const std::string& fallback) {
    const char* v = std::getenv(name);
    return (v && *v) ? std::string(v) : fallback;
}
std::string xdgDir(const char* xdgVar, const char* homeSub) {
    const std::string xdg = envOr(xdgVar, "");
    if (!xdg.empty()) return xdg + "/imagetunnel";
    return envOr("HOME", "/tmp") + "/" + homeSub + "/imagetunnel";
}
}  // namespace

std::string configDir() { return xdgDir("XDG_CONFIG_HOME", ".config"); }
std::string cacheDir() { return xdgDir("XDG_CACHE_HOME", ".cache"); }
void* createPreviewChild(void*) { return nullptr; }
bool windowAlive(void*) { return false; }
void enableHighDpi() {}
bool acquireSingleInstance() { return true; }
void showError(const std::string& title, const std::string& message) {
    std::fprintf(stderr, "%s: %s\n", title.c_str(), message.c_str());
}

namespace {
std::string shellQuote(const std::string& s) {
    std::string o = "'";
    for (char c : s) {
        if (c == '\'') o += "'\\''";
        else o += c;
    }
    o += "'";
    return o;
}
std::string runPicker(const std::string& cmd) {
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) return {};
    std::string out;
    char buf[512];
    while (std::fgets(buf, sizeof(buf), p)) out += buf;
    const int rc = pclose(p);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return rc == 0 ? out : std::string();
}
}  // namespace

std::string pickFolder(void*, const std::string& title, const std::string& startDir) {
    std::string dir = startDir.empty() ? envOr("HOME", "/") : startDir;
    if (!dir.empty() && dir.back() != '/') dir += '/';
    // Prefer zenity (GNOME/GTK), fall back to kdialog (KDE).
    std::string res = runPicker("command -v zenity >/dev/null 2>&1 && zenity --file-selection --directory --title=" +
                                shellQuote(title) + " --filename=" + shellQuote(dir) + " 2>/dev/null");
    if (!res.empty()) return res;
    return runPicker("command -v kdialog >/dev/null 2>&1 && kdialog --title " + shellQuote(title) +
                     " --getexistingdirectory " + shellQuote(dir) + " 2>/dev/null");
}

std::string pickVideoFile(void*, const std::string& title, const std::string& startPath) {
    std::string dir = startPath.empty() ? envOr("HOME", "/") : startPath;
    std::error_code ec;
    if (std::filesystem::is_regular_file(dir, ec)) dir = std::filesystem::path(dir).parent_path().string();
    if (!dir.empty() && dir.back() != '/') dir += '/';
    const std::string zFilter =
        "Video files | *.mp4 *.m4v *.mkv *.avi *.mov *.wmv *.flv *.webm *.mpg *.mpeg *.ts *.m2ts *.mts *.ogv *.vob";
    std::string res = runPicker("command -v zenity >/dev/null 2>&1 && zenity --file-selection --title=" +
                                shellQuote(title) + " --filename=" + shellQuote(dir) + " --file-filter=" +
                                shellQuote(zFilter) + " --file-filter='All files | *' 2>/dev/null");
    if (!res.empty()) return res;
    const std::string kFilter =
        "*.mp4 *.m4v *.mkv *.avi *.mov *.wmv *.flv *.webm *.mpg *.mpeg *.ts *.m2ts *.mts *.ogv *.vob|Video files";
    return runPicker("command -v kdialog >/dev/null 2>&1 && kdialog --title " + shellQuote(title) +
                     " --getopenfilename " + shellQuote(dir) + " " + shellQuote(kFilter) + " 2>/dev/null");
}
#endif

}  // namespace it::platform
