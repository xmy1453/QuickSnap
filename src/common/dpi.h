#pragma once

#include "common/types.h"

namespace qs {

inline void EnablePerMonitorDpiV2() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using FnSetCtx = BOOL(WINAPI*)(HANDLE);
        auto fn = reinterpret_cast<FnSetCtx>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (fn) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (HANDLE)-4
            if (fn(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)))) {
                return;
            }
            // Fallback to PER_MONITOR_AWARE = -3
            if (fn(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-3)))) {
                return;
            }
        }
    }
    SetProcessDPIAware();
}

inline RectI GetVirtualScreenRect() {
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (w <= 0 || h <= 0) {
        w = GetSystemMetrics(SM_CXSCREEN);
        h = GetSystemMetrics(SM_CYSCREEN);
        x = 0;
        y = 0;
    }
    return { x, y, w, h };
}

inline UINT GetWindowDpiSafe(HWND hwnd) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 && hwnd) {
        using FnGetDpiForWindow = UINT(WINAPI*)(HWND);
        auto fn = reinterpret_cast<FnGetDpiForWindow>(GetProcAddress(user32, "GetDpiForWindow"));
        if (fn) {
            UINT dpi = fn(hwnd);
            if (dpi > 0) return dpi;
        }
    }
    HDC hdc = GetDC(hwnd);
    UINT dpi = hdc ? static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return dpi > 0 ? dpi : 96;
}

inline float GetWindowDpiScale(HWND hwnd) {
    return static_cast<float>(GetWindowDpiSafe(hwnd)) / 96.0f;
}

inline int ScalePx(int px, float scale) {
    return static_cast<int>(px * scale + 0.5f);
}

inline void ExcludeWindowFromCapture(HWND hwnd) {
    if (!hwnd) return;
    // WDA_EXCLUDEFROMCAPTURE = 0x11 (Windows 10 2004+)
    constexpr DWORD kExclude = 0x00000011;
    if (!SetWindowDisplayAffinity(hwnd, kExclude)) {
        // Fallback to WDA_MONITOR (0x01) on older builds
        SetWindowDisplayAffinity(hwnd, 0x00000001);
    }
}

} // namespace qs
