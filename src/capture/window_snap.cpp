#include "capture/window_snap.h"
#include "common/dpi.h"

#include <dwmapi.h>

namespace qs {

namespace {

struct EnumCtx {
    HWND excludeHwnd = nullptr;
    RectI virtualBounds{};
    std::vector<RectI> rects;
};

BOOL CALLBACK EnumWinProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumCtx*>(lp);
    if (hwnd == ctx->excludeHwnd) return TRUE;
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;

    LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) {
        // Still allow visible taskbar/shell-like bars if sizable, skip tiny tooltips
        RECT rc{};
        GetWindowRect(hwnd, &rc);
        if ((rc.right - rc.left) < 80 || (rc.bottom - rc.top) < 40) return TRUE;
    }

    // Skip cloaked UWP/hidden virtual desktop windows
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) {
        return TRUE;
    }

    RECT rc{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
        if (!GetWindowRect(hwnd, &rc)) return TRUE;
    }

    RectI r = RectI::fromRECT(rc).clamp(ctx->virtualBounds);
    if (r.w >= 24 && r.h >= 24) {
        // Skip transparent full-screen desktop helper shells that would hide windows behind
        wchar_t cls[64] = {};
        GetClassNameW(hwnd, cls, 64);
        if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
            wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0) {
            return TRUE;
        }
        ctx->rects.push_back(r);
    }
    return TRUE;
}

BOOL CALLBACK EnumMonProc(HMONITOR, HDC, LPRECT lprc, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumCtx*>(lp);
    if (lprc) {
        RectI r = RectI::fromRECT(*lprc).clamp(ctx->virtualBounds);
        if (!r.empty()) ctx->rects.push_back(r);
    }
    return TRUE;
}

} // namespace

std::vector<RectI> EnumSnapRects(HWND excludeHwnd) {
    EnumCtx ctx;
    ctx.excludeHwnd = excludeHwnd;
    ctx.virtualBounds = GetVirtualScreenRect();
    EnumWindows(EnumWinProc, reinterpret_cast<LPARAM>(&ctx));
    EnumDisplayMonitors(nullptr, nullptr, EnumMonProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.rects;
}

RectI HitTestSnapRect(const std::vector<RectI>& rects, int x, int y, const RectI& fallbackBounds) {
    for (const auto& r : rects) {
        if (r.contains(x, y)) return r;
    }
    return fallbackBounds;
}

} // namespace qs
