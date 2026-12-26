#pragma once

#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

namespace qs {

// Minimal RAII COM pointer compatible with MinGW-w64
template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ComPtr(std::nullptr_t) noexcept {}
    ComPtr(const ComPtr& other) noexcept : ptr_(other.ptr_) {
        if (ptr_) ptr_->AddRef();
    }
    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) {
        other.ptr_ = nullptr;
    }
    ~ComPtr() { Reset(); }

    ComPtr& operator=(std::nullptr_t) noexcept {
        Reset();
        return *this;
    }
    ComPtr& operator=(const ComPtr& other) noexcept {
        if (this != &other) {
            if (other.ptr_) other.ptr_->AddRef();
            Reset();
            ptr_ = other.ptr_;
        }
        return *this;
    }
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            Reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    T* Get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }
    bool operator==(std::nullptr_t) const noexcept { return ptr_ == nullptr; }
    bool operator!=(std::nullptr_t) const noexcept { return ptr_ != nullptr; }

    T** GetAddressOf() noexcept { return &ptr_; }
    T** ReleaseAndGetAddressOf() noexcept {
        Reset();
        return &ptr_;
    }

    void Reset(T* newPtr = nullptr) noexcept {
        if (ptr_) ptr_->Release();
        ptr_ = newPtr;
    }

    T* Detach() noexcept {
        T* tmp = ptr_;
        ptr_ = nullptr;
        return tmp;
    }

    void Attach(T* p) noexcept {
        if (ptr_ != p) {
            Reset();
            ptr_ = p;
        }
    }

private:
    T* ptr_ = nullptr;
};

struct RectI {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    int right() const noexcept { return x + w; }
    int bottom() const noexcept { return y + h; }
    bool empty() const noexcept { return w <= 0 || h <= 0; }

    RectI normalized() const noexcept {
        RectI r = *this;
        if (r.w < 0) { r.x += r.w; r.w = -r.w; }
        if (r.h < 0) { r.y += r.h; r.h = -r.h; }
        return r;
    }

    RectI clamp(const RectI& bounds) const noexcept {
        RectI r = normalized();
        int l = std::max(r.x, bounds.x);
        int t = std::max(r.y, bounds.y);
        int rr = std::min(r.right(), bounds.right());
        int bb = std::min(r.bottom(), bounds.bottom());
        if (rr <= l || bb <= t) return { 0, 0, 0, 0 };
        return { l, t, rr - l, bb - t };
    }

    bool contains(int px, int py) const noexcept {
        return px >= x && px < right() && py >= y && py < bottom();
    }

    RECT toRECT() const noexcept {
        return RECT{ x, y, x + w, y + h };
    }

    static RectI fromRECT(const RECT& rc) noexcept {
        return RectI{ rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top };
    }

    bool operator==(const RectI& o) const noexcept {
        return x == o.x && y == o.y && w == o.w && h == o.h;
    }
    bool operator!=(const RectI& o) const noexcept {
        return !(*this == o);
    }
};

struct ImageBGRA {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels; // tightly packed width * height * 4 (B, G, R, A)

    bool empty() const noexcept {
        return width <= 0 || height <= 0 || pixels.size() < static_cast<size_t>(width) * height * 4;
    }

    size_t stride() const noexcept {
        return static_cast<size_t>(width) * 4;
    }

    void resize(int w, int h) {
        width = w;
        height = h;
        pixels.assign(static_cast<size_t>(std::max(0, w)) * std::max(0, h) * 4, 0);
    }
};

struct HotkeyBinding {
    UINT modifiers = 0; // MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN
    UINT vk = 0;
    bool enabled = true;

    bool operator==(const HotkeyBinding& o) const noexcept {
        return modifiers == o.modifiers && vk == o.vk && enabled == o.enabled;
    }
    bool operator!=(const HotkeyBinding& o) const noexcept {
        return !(*this == o);
    }
};

struct AppConfig {
    HotkeyBinding hkScreenshot { 0, VK_F1, true };
    HotkeyBinding hkRecordGif  { 0, VK_F2, true };
    HotkeyBinding hkFullscreen { MOD_CONTROL | MOD_SHIFT, 'A', true };

    int gifFps = 15;              // 10, 15, 20, 24, 30
    int gifQuality = 1;           // 0 = Fast/Small, 1 = Balanced, 2 = High
    int gifScalePercent = 100;    // 100, 75, 50
    int gifMaxDurationSec = 60;   // seconds
    bool captureCursor = true;
    bool autoSaveCopy = false;
    std::wstring saveDir;         // default %USERPROFILE%\Pictures\QuickSnap
    int cacheMaxFiles = 50;
    RectI lastRecordRect { 0, 0, 0, 0 };
};

// App window messages
constexpr UINT WM_TRAYICON            = WM_APP + 1;
constexpr UINT WM_APP_RECORD_FINISHED = WM_APP + 2;
constexpr UINT WM_APP_SCREENSHOT_DONE = WM_APP + 3;
constexpr UINT WM_APP_SHOW_TOAST      = WM_APP + 4;
constexpr UINT WM_APP_SETTINGS_SAVED  = WM_APP + 5;
constexpr UINT WM_APP_PAUSE_HOTKEYS   = WM_APP + 6;
constexpr UINT WM_APP_RESUME_HOTKEYS  = WM_APP + 7;

constexpr int IDI_APP_ICON = 101;

inline std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(needed, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

inline std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(needed, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

inline bool EnsureDirectory(const std::wstring& path) {
    if (path.empty()) return false;
    int res = SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
    return res == ERROR_SUCCESS || res == ERROR_ALREADY_EXISTS || res == ERROR_FILE_EXISTS;
}

inline std::wstring GetAppDataDir() {
    wchar_t buf[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buf))) {
        std::wstring dir = std::wstring(buf) + L"\\QuickSnap";
        EnsureDirectory(dir);
        return dir;
    }
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::wstring(tmp) + L"QuickSnap";
    EnsureDirectory(dir);
    return dir;
}

inline std::wstring GetCacheDir() {
    std::wstring dir = GetAppDataDir() + L"\\cache";
    EnsureDirectory(dir);
    return dir;
}

inline std::wstring GetDefaultSaveDir() {
    wchar_t buf[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_MYPICTURES, nullptr, 0, buf))) {
        return std::wstring(buf) + L"\\QuickSnap";
    }
    return GetAppDataDir() + L"\\captures";
}

inline std::wstring GetConfigPath() {
    return GetAppDataDir() + L"\\config.json";
}

inline std::wstring TimestampString() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[64];
    swprintf_s(buf, L"%04u%02u%02u_%02u%02u%02u_%03u",
               st.wYear, st.wMonth, st.wDay,
               st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    return buf;
}

inline std::wstring FormatBytes(uint64_t bytes) {
    wchar_t buf[64];
    if (bytes < 1024) {
        swprintf_s(buf, L"%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024 * 1024) {
        swprintf_s(buf, L"%.1f KB", bytes / 1024.0);
    } else {
        swprintf_s(buf, L"%.2f MB", bytes / (1024.0 * 1024.0));
    }
    return buf;
}

inline std::wstring FormatDurationMs(uint64_t ms) {
    uint64_t totalSec = ms / 1000;
    uint64_t mins = totalSec / 60;
    uint64_t secs = totalSec % 60;
    wchar_t buf[32];
    swprintf_s(buf, L"%02llu:%02llu", static_cast<unsigned long long>(mins), static_cast<unsigned long long>(secs));
    return buf;
}

} // namespace qs
