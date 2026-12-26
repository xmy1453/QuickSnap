#include "overlay/screenshot_overlay.h"
#include "capture/screen_capture.h"
#include "capture/window_snap.h"
#include "clipboard/clipboard.h"
#include "common/dpi.h"

#include <commctrl.h>
#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace qs {

namespace {

constexpr const wchar_t* kOverlayClass = L"QuickSnap_ScreenshotOverlay";
constexpr int kEditCtrlId = 2001;
constexpr int kEscHotkeyId = 9001;

const D2D1_COLOR_F kPaletteColors[6] = {
    { 0.96f, 0.25f, 0.37f, 1.0f }, // Rose Red
    { 0.98f, 0.57f, 0.24f, 1.0f }, // Orange
    { 0.98f, 0.80f, 0.08f, 1.0f }, // Yellow
    { 0.13f, 0.77f, 0.37f, 1.0f }, // Green
    { 0.22f, 0.74f, 0.97f, 1.0f }, // Sky Cyan
    { 0.97f, 0.98f, 0.99f, 1.0f }  // White
};

const float kStrokeWidths[3] = { 2.0f, 4.0f, 7.0f };

void RegisterOverlayClass() {
    static bool registered = false;
    if (registered) return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = ScreenshotOverlay::WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    wc.lpszClassName = kOverlayClass;
    RegisterClassExW(&wc);
    registered = true;
}

bool PtInRectF(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

} // namespace

ScreenshotOverlay::ScreenshotOverlay() {
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                      reinterpret_cast<void**>(d2dFactory_.ReleaseAndGetAddressOf()));
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(dwriteFactory_.ReleaseAndGetAddressOf()));
}

ScreenshotOverlay::~ScreenshotOverlay() {
    Cancel();
}

bool ScreenshotOverlay::Start(HWND appHwnd, const AppConfig& cfg, Callback onComplete) {
    if (hwnd_) return false;
    appHwnd_ = appHwnd;
    cfg_ = cfg;
    onComplete_ = std::move(onComplete);
    closing_ = false;
    doc_.Clear();
    previewItem_ = {};
    activeTool_ = ToolType::None;
    mode_ = Mode::Hovering;
    selRect_ = {};
    hoverRect_ = {};
    hoveredBtn_ = ActionId::None;

    if (!CaptureVirtualScreen(fullImg_, virtualBounds_)) {
        return false;
    }

    auto rawSnaps = EnumSnapRects(appHwnd_);
    snapRects_.clear();
    snapRects_.reserve(rawSnaps.size());
    for (const auto& r : rawSnaps) {
        snapRects_.push_back({ r.x - virtualBounds_.x, r.y - virtualBounds_.y, r.w, r.h });
    }

    POINT pt{};
    GetCursorPos(&pt);
    uiScale_ = GetMonitorDpiScaleAtPoint(pt);
    cursorPt_ = { pt.x - virtualBounds_.x, pt.y - virtualBounds_.y };
    RectI localBounds{ 0, 0, virtualBounds_.w, virtualBounds_.h };
    hoverRect_ = HitTestSnapRect(snapRects_, cursorPt_.x, cursorPt_.y, localBounds);

    RegisterOverlayClass();
    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kOverlayClass,
        L"QuickSnap",
        WS_POPUP | WS_CLIPCHILDREN,
        virtualBounds_.x, virtualBounds_.y, virtualBounds_.w, virtualBounds_.h,
        nullptr, nullptr, GetModuleHandleW(nullptr), this
    );
    if (!hwnd_) return false;

    CreateRenderResources();
    ShowWindow(hwnd_, SW_SHOW);
    ForceForegroundWindow(hwnd_);
    escHotkeyRegistered_ = (RegisterHotKey(hwnd_, kEscHotkeyId, 0, VK_ESCAPE) != FALSE);
    InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

void ScreenshotOverlay::Cancel() {
    if (hwnd_) {
        ScreenshotResult res{};
        CloseOverlay(res);
    }
}

bool ScreenshotOverlay::CreateRenderResources() {
    if (rt_ || !hwnd_ || !d2dFactory_) return rt_ != nullptr;

    D2D1_RENDER_TARGET_PROPERTIES rtProps{};
    rtProps.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
    rtProps.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    rtProps.pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
    rtProps.dpiX = 96.0f;
    rtProps.dpiY = 96.0f;

    D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps{};
    hwndProps.hwnd = hwnd_;
    hwndProps.pixelSize = D2D1_SIZE_U{ static_cast<UINT32>(virtualBounds_.w), static_cast<UINT32>(virtualBounds_.h) };
    hwndProps.presentOptions = D2D1_PRESENT_OPTIONS_IMMEDIATELY;

    if (FAILED(d2dFactory_->CreateHwndRenderTarget(rtProps, hwndProps, rt_.ReleaseAndGetAddressOf()))) {
        return false;
    }
    rt_->SetDpi(96.0f, 96.0f);

    if (!fullImg_.empty()) {
        D2D1_BITMAP_PROPERTIES bmpProps{};
        bmpProps.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
        bmpProps.pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
        bmpProps.dpiX = 96.0f;
        bmpProps.dpiY = 96.0f;
        rt_->CreateBitmap(
            D2D1_SIZE_U{ static_cast<UINT32>(fullImg_.width), static_cast<UINT32>(fullImg_.height) },
            fullImg_.pixels.data(),
            static_cast<UINT32>(fullImg_.stride()),
            bmpProps,
            screenBmp_.ReleaseAndGetAddressOf()
        );
    }

    if (dwriteFactory_) {
        dwriteFactory_->CreateTextFormat(
            L"Microsoft YaHei UI", nullptr,
            DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            14.5f * uiScale_, L"zh-CN", uiFont_.ReleaseAndGetAddressOf()
        );
        if (uiFont_) {
            uiFont_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            uiFont_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
        dwriteFactory_->CreateTextFormat(
            L"Consolas", nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            13.0f * uiScale_, L"en-US", smallFont_.ReleaseAndGetAddressOf()
        );
    }
    return true;
}

void ScreenshotOverlay::DiscardRenderResources() {
    smallFont_.Reset();
    uiFont_.Reset();
    screenBmp_.Reset();
    rt_.Reset();
}

void ScreenshotOverlay::UpdateToolbarLayout() {
    toolbarBtns_.clear();
    swatchRects_.clear();
    strokeRects_.clear();
    toolbarRect_ = {};
    subBarRect_ = {};

    if (selRect_.empty()) return;

    const float sc = uiScale_;
    struct BtnDef { ActionId id; const wchar_t* label; float w; };
    const BtnDef defs[] = {
        { ActionId::ToolRect,    L"矩形",   52.0f * sc },
        { ActionId::ToolEllipse, L"椭圆",   52.0f * sc },
        { ActionId::ToolArrow,   L"箭头",   52.0f * sc },
        { ActionId::ToolPen,     L"画笔",   52.0f * sc },
        { ActionId::ToolMosaic,  L"马赛克", 66.0f * sc },
        { ActionId::ToolText,    L"文字",   52.0f * sc },
        { ActionId::Undo,        L"撤销",   52.0f * sc },
        { ActionId::Redo,        L"重做",   52.0f * sc },
        { ActionId::Save,        L"保存",   54.0f * sc },
        { ActionId::Cancel,      L"取消",   54.0f * sc },
        { ActionId::Copy,        L"复制 ✓", 76.0f * sc }
    };

    float padX = 10.0f * sc;
    float gap = 4.0f * sc;
    float divGap = 12.0f * sc;
    float barH = 42.0f * sc;
    float totalW = padX * 2;
    for (size_t i = 0; i < sizeof(defs) / sizeof(defs[0]); ++i) {
        totalW += defs[i].w;
        if (i == 5 || i == 7) totalW += divGap;
        else if (i + 1 < sizeof(defs) / sizeof(defs[0])) totalW += gap;
    }

    float margin = 8.0f * sc;
    float bx = static_cast<float>(selRect_.right()) - totalW;
    bx = std::clamp(bx, margin, std::max(margin, static_cast<float>(virtualBounds_.w) - totalW - margin));
    float by = static_cast<float>(selRect_.bottom()) + margin;
    bool placedAbove = false;
    if (by + barH + 48.0f * sc > virtualBounds_.h) {
        float aboveY = static_cast<float>(selRect_.y) - barH - margin;
        if (aboveY >= margin) {
            by = aboveY;
            placedAbove = true;
        } else {
            by = static_cast<float>(selRect_.bottom()) - barH - margin;
        }
    }

    toolbarRect_ = D2D1_RECT_F{ bx, by, bx + totalW, by + barH };
    float curX = bx + padX;
    for (size_t i = 0; i < sizeof(defs) / sizeof(defs[0]); ++i) {
        D2D1_RECT_F r{ curX, by + 4.0f * sc, curX + defs[i].w, by + barH - 4.0f * sc };
        toolbarBtns_.push_back({ defs[i].id, r, defs[i].label });
        curX += defs[i].w;
        if (i == 5 || i == 7) curX += divGap;
        else curX += gap;
    }

    if (activeTool_ != ToolType::None) {
        float subW = 304.0f * sc;
        float subH = 38.0f * sc;
        float sx = std::clamp(bx, margin, std::max(margin, static_cast<float>(virtualBounds_.w) - subW - margin));
        float sy = placedAbove ? (by - subH - 6.0f * sc) : (by + barH + 6.0f * sc);
        if (sy < 6.0f * sc) sy = by + barH + 6.0f * sc;
        subBarRect_ = D2D1_RECT_F{ sx, sy, sx + subW, sy + subH };

        float px = sx + 14.0f * sc;
        float cy = sy + subH * 0.5f;
        for (int i = 0; i < 6; ++i) {
            swatchRects_.push_back(D2D1_RECT_F{ px, cy - 11.0f * sc, px + 22.0f * sc, cy + 11.0f * sc });
            px += 29.0f * sc;
        }
        px += 14.0f * sc;
        for (int i = 0; i < 3; ++i) {
            strokeRects_.push_back(D2D1_RECT_F{ px, cy - 12.0f * sc, px + 30.0f * sc, cy + 12.0f * sc });
            px += 34.0f * sc;
        }
    }
}

void ScreenshotOverlay::DrawMagnifier(ID2D1RenderTarget* rt, int mx, int my) {
    if (fullImg_.empty() || !smallFont_) return;
    const float sc = uiScale_;
    const int grid = 11; // 11x11 pixels
    const float cell = 11.0f * sc;
    const float boxW = grid * cell;
    const float boxH = grid * cell;
    const float panelH = boxH + 54.0f * sc;
    const float pad = 22.0f * sc;

    float px = static_cast<float>(mx) + pad;
    float py = static_cast<float>(my) + pad;
    if (px + boxW + 12.0f * sc > virtualBounds_.w) px = static_cast<float>(mx) - boxW - pad;
    if (py + panelH + 12.0f * sc > virtualBounds_.h) py = static_cast<float>(my) - panelH - pad;

    ComPtr<ID2D1SolidColorBrush> br;
    rt->CreateSolidColorBrush(D2D1_COLOR_F{ 0.07f, 0.09f, 0.14f, 0.94f }, br.ReleaseAndGetAddressOf());
    D2D1_RECT_F panel{ px - 2.0f * sc, py - 2.0f * sc, px + boxW + 2.0f * sc, py + panelH + 2.0f * sc };
    rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{ panel, 8.0f * sc, 8.0f * sc }, br.Get());

    auto oldAA = rt->GetAntialiasMode();
    rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    int half = grid / 2;
    for (int dy = -half; dy <= half; ++dy) {
        for (int dx = -half; dx <= half; ++dx) {
            int ix = std::clamp(mx + dx, 0, fullImg_.width - 1);
            int iy = std::clamp(my + dy, 0, fullImg_.height - 1);
            const uint8_t* p = fullImg_.pixels.data() + static_cast<size_t>(iy) * fullImg_.stride() + static_cast<size_t>(ix) * 4;
            br->SetColor(D2D1_COLOR_F{ p[2] / 255.0f, p[1] / 255.0f, p[0] / 255.0f, 1.0f });
            float cx = px + (dx + half) * cell;
            float cy = py + (dy + half) * cell;
            rt->FillRectangle(D2D1_RECT_F{ cx, cy, cx + cell, cy + cell }, br.Get());
        }
    }
    // Crosshair on center pixel
    br->SetColor(D2D1_COLOR_F{ 0.22f, 0.74f, 0.97f, 0.95f });
    rt->DrawRectangle(D2D1_RECT_F{ px + half * cell, py + half * cell, px + (half + 1) * cell, py + (half + 1) * cell }, br.Get(), 1.5f * sc);
    rt->SetAntialiasMode(oldAA);

    // Info text
    int cx = std::clamp(mx, 0, fullImg_.width - 1);
    int cy = std::clamp(my, 0, fullImg_.height - 1);
    const uint8_t* center = fullImg_.pixels.data() + static_cast<size_t>(cy) * fullImg_.stride() + static_cast<size_t>(cx) * 4;
    wchar_t info[96];
    swprintf_s(info, L"(%d, %d)  #%02X%02X%02X\n按 C 复制色值 · Esc 退出",
               mx + virtualBounds_.x, my + virtualBounds_.y, center[2], center[1], center[0]);
    br->SetColor(D2D1_COLOR_F{ 0.92f, 0.95f, 0.98f, 1.0f });
    D2D1_RECT_F textR{ px + 6.0f * sc, py + boxH + 6.0f * sc, px + boxW - 2.0f * sc, py + panelH };
    rt->DrawText(info, static_cast<UINT32>(wcslen(info)), smallFont_.Get(), textR, br.Get());
}

void ScreenshotOverlay::DrawSelectionHandlesAndBadge(ID2D1RenderTarget* rt) {
    if (selRect_.empty()) return;
    const float sc = uiScale_;
    ComPtr<ID2D1SolidColorBrush> br;
    rt->CreateSolidColorBrush(D2D1_COLOR_F{ 0.22f, 0.74f, 0.97f, 1.0f }, br.ReleaseAndGetAddressOf());

    D2D1_RECT_F sr{
        static_cast<float>(selRect_.x), static_cast<float>(selRect_.y),
        static_cast<float>(selRect_.right()), static_cast<float>(selRect_.bottom())
    };
    rt->DrawRectangle(sr, br.Get(), 2.0f * sc);

    // 8 resize handles
    float mx = (sr.left + sr.right) * 0.5f;
    float my = (sr.top + sr.bottom) * 0.5f;
    D2D1_POINT_2F pts[8] = {
        { sr.left, sr.top }, { mx, sr.top }, { sr.right, sr.top },
        { sr.right, my }, { sr.right, sr.bottom }, { mx, sr.bottom },
        { sr.left, sr.bottom }, { sr.left, my }
    };
    float hr = 5.0f * sc;
    for (const auto& p : pts) {
        br->SetColor(D2D1_COLOR_F{ 1.0f, 1.0f, 1.0f, 1.0f });
        rt->FillEllipse(D2D1_ELLIPSE{ p, hr, hr }, br.Get());
        br->SetColor(D2D1_COLOR_F{ 0.22f, 0.74f, 0.97f, 1.0f });
        rt->DrawEllipse(D2D1_ELLIPSE{ p, hr, hr }, br.Get(), 1.8f * sc);
    }

    // Size badge
    if (smallFont_) {
        wchar_t badge[64];
        swprintf_s(badge, L"%d × %d", selRect_.w, selRect_.h);
        float bw = 104.0f * sc, bh = 28.0f * sc;
        float bx = sr.left;
        float by = sr.top - bh - 6.0f * sc;
        if (by < 4.0f) by = sr.top + 6.0f * sc;
        D2D1_RECT_F badgeR{ bx, by, bx + bw, by + bh };
        br->SetColor(D2D1_COLOR_F{ 0.06f, 0.09f, 0.14f, 0.88f });
        rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{ badgeR, 6.0f * sc, 6.0f * sc }, br.Get());
        br->SetColor(D2D1_COLOR_F{ 0.95f, 0.97f, 1.0f, 1.0f });
        D2D1_RECT_F tr{ bx + 8.0f * sc, by + 5.0f * sc, bx + bw - 4.0f * sc, by + bh };
        rt->DrawText(badge, static_cast<UINT32>(wcslen(badge)), smallFont_.Get(), tr, br.Get());
    }
}

void ScreenshotOverlay::DrawToolbar(ID2D1RenderTarget* rt) {
    if (toolbarBtns_.empty() || !uiFont_) return;
    const float sc = uiScale_;
    ComPtr<ID2D1SolidColorBrush> br;
    rt->CreateSolidColorBrush(D2D1_COLOR_F{ 0.09f, 0.12f, 0.18f, 0.94f }, br.ReleaseAndGetAddressOf());

    rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{ toolbarRect_, 10.0f * sc, 10.0f * sc }, br.Get());
    br->SetColor(D2D1_COLOR_F{ 1.0f, 1.0f, 1.0f, 0.14f });
    rt->DrawRoundedRectangle(D2D1_ROUNDED_RECT{ toolbarRect_, 10.0f * sc, 10.0f * sc }, br.Get(), 1.0f * sc);

    for (const auto& btn : toolbarBtns_) {
        bool active = (btn.id == ActionId::ToolRect && activeTool_ == ToolType::Rect) ||
                      (btn.id == ActionId::ToolEllipse && activeTool_ == ToolType::Ellipse) ||
                      (btn.id == ActionId::ToolArrow && activeTool_ == ToolType::Arrow) ||
                      (btn.id == ActionId::ToolPen && activeTool_ == ToolType::Pen) ||
                      (btn.id == ActionId::ToolMosaic && activeTool_ == ToolType::Mosaic) ||
                      (btn.id == ActionId::ToolText && activeTool_ == ToolType::Text);
        bool hovered = (btn.id == hoveredBtn_);
        bool isCopy = (btn.id == ActionId::Copy);

        if (isCopy) {
            br->SetColor(hovered ? D2D1_COLOR_F{ 0.14f, 0.68f, 0.96f, 1.0f } : D2D1_COLOR_F{ 0.07f, 0.57f, 0.85f, 1.0f });
            rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{ btn.rect, 7.0f * sc, 7.0f * sc }, br.Get());
        } else if (active) {
            br->SetColor(D2D1_COLOR_F{ 0.22f, 0.74f, 0.97f, 0.28f });
            rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{ btn.rect, 7.0f * sc, 7.0f * sc }, br.Get());
        } else if (hovered) {
            br->SetColor(D2D1_COLOR_F{ 1.0f, 1.0f, 1.0f, 0.12f });
            rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{ btn.rect, 7.0f * sc, 7.0f * sc }, br.Get());
        }

        br->SetColor(isCopy ? D2D1_COLOR_F{ 1.0f, 1.0f, 1.0f, 1.0f }
                            : (active ? D2D1_COLOR_F{ 0.45f, 0.86f, 1.0f, 1.0f }
                                      : D2D1_COLOR_F{ 0.90f, 0.93f, 0.97f, 1.0f }));
        rt->DrawText(btn.label.c_str(), static_cast<UINT32>(btn.label.size()), uiFont_.Get(), btn.rect, br.Get());
    }

    // Secondary style bar (color + stroke)
    if (activeTool_ != ToolType::None && !swatchRects_.empty()) {
        br->SetColor(D2D1_COLOR_F{ 0.09f, 0.12f, 0.18f, 0.94f });
        rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{ subBarRect_, 9.0f * sc, 9.0f * sc }, br.Get());
        br->SetColor(D2D1_COLOR_F{ 1.0f, 1.0f, 1.0f, 0.14f });
        rt->DrawRoundedRectangle(D2D1_ROUNDED_RECT{ subBarRect_, 9.0f * sc, 9.0f * sc }, br.Get(), 1.0f * sc);

        for (size_t i = 0; i < swatchRects_.size(); ++i) {
            const auto& r = swatchRects_[i];
            D2D1_POINT_2F c{ (r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f };
            br->SetColor(kPaletteColors[i]);
            rt->FillEllipse(D2D1_ELLIPSE{ c, 8.0f * sc, 8.0f * sc }, br.Get());
            if (static_cast<int>(i) == colorIndex_) {
                br->SetColor(D2D1_COLOR_F{ 0.22f, 0.74f, 0.97f, 1.0f });
                rt->DrawEllipse(D2D1_ELLIPSE{ c, 10.5f * sc, 10.5f * sc }, br.Get(), 2.0f * sc);
            }
        }

        for (size_t i = 0; i < strokeRects_.size(); ++i) {
            const auto& r = strokeRects_[i];
            bool sel = (static_cast<int>(i) == strokeIndex_);
            if (sel) {
                br->SetColor(D2D1_COLOR_F{ 0.22f, 0.74f, 0.97f, 0.28f });
                rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{ r, 5.0f * sc, 5.0f * sc }, br.Get());
            }
            D2D1_POINT_2F c{ (r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f };
            float rad = (2.2f + static_cast<float>(i) * 2.0f) * sc;
            br->SetColor(D2D1_COLOR_F{ 0.95f, 0.97f, 1.0f, 1.0f });
            rt->FillEllipse(D2D1_ELLIPSE{ c, rad, rad }, br.Get());
        }
    }
}

void ScreenshotOverlay::Render() {
    if (!CreateRenderResources() || !rt_) return;

    rt_->BeginDraw();
    if (screenBmp_) {
        rt_->DrawBitmap(screenBmp_.Get(), D2D1_RECT_F{
            0.0f, 0.0f, static_cast<float>(virtualBounds_.w), static_cast<float>(virtualBounds_.h)
        });
    }

    ComPtr<ID2D1SolidColorBrush> dimBrush;
    rt_->CreateSolidColorBrush(D2D1_COLOR_F{ 0.0f, 0.0f, 0.0f, 0.45f }, dimBrush.ReleaseAndGetAddressOf());

    RectI activeRect = (mode_ == Mode::Hovering) ? hoverRect_ : selRect_;
    if (activeRect.empty()) {
        rt_->FillRectangle(D2D1_RECT_F{ 0, 0, static_cast<float>(virtualBounds_.w), static_cast<float>(virtualBounds_.h) }, dimBrush.Get());
    } else {
        float W = static_cast<float>(virtualBounds_.w);
        float H = static_cast<float>(virtualBounds_.h);
        float l = static_cast<float>(activeRect.x);
        float t = static_cast<float>(activeRect.y);
        float r = static_cast<float>(activeRect.right());
        float b = static_cast<float>(activeRect.bottom());

        rt_->FillRectangle(D2D1_RECT_F{ 0, 0, W, t }, dimBrush.Get());
        rt_->FillRectangle(D2D1_RECT_F{ 0, b, W, H }, dimBrush.Get());
        rt_->FillRectangle(D2D1_RECT_F{ 0, t, l, b }, dimBrush.Get());
        rt_->FillRectangle(D2D1_RECT_F{ r, t, W, b }, dimBrush.Get());

        if (mode_ == Mode::Hovering) {
            ComPtr<ID2D1SolidColorBrush> br;
            rt_->CreateSolidColorBrush(D2D1_COLOR_F{ 0.22f, 0.74f, 0.97f, 0.95f }, br.ReleaseAndGetAddressOf());
            rt_->DrawRectangle(D2D1_RECT_F{ l, t, r, b }, br.Get(), 3.0f);
        } else {
            // Clip annotations to selection rect
            rt_->PushAxisAlignedClip(D2D1_RECT_F{ l, t, r, b }, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            RenderAnnotationsD2D(rt_.Get(), dwriteFactory_.Get(), fullImg_, 0.0f, 0.0f, doc_,
                                 (mode_ == Mode::DrawingAnnotation) ? &previewItem_ : nullptr);
            rt_->PopAxisAlignedClip();

            DrawSelectionHandlesAndBadge(rt_.Get());
        }
    }

    if (mode_ == Mode::Hovering) {
        DrawMagnifier(rt_.Get(), cursorPt_.x, cursorPt_.y);
    } else if (mode_ == Mode::Selected || mode_ == Mode::EditingText) {
        UpdateToolbarLayout();
        DrawToolbar(rt_.Get());
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == static_cast<HRESULT>(D2DERR_RECREATE_TARGET)) {
        DiscardRenderResources();
    }
}

int ScreenshotOverlay::HitTestResizeHandle(int x, int y) const {
    if (selRect_.empty()) return -1;
    int l = selRect_.x, t = selRect_.y, r = selRect_.right(), b = selRect_.bottom();
    int mx = (l + r) / 2, my = (t + b) / 2;
    POINT pts[8] = { {l,t}, {mx,t}, {r,t}, {r,my}, {r,b}, {mx,b}, {l,b}, {l,my} };
    int tol = std::max(10, static_cast<int>(10.0f * uiScale_));
    for (int i = 0; i < 8; ++i) {
        if (std::abs(x - pts[i].x) <= tol && std::abs(y - pts[i].y) <= tol) return i;
    }
    return -1;
}

void ScreenshotOverlay::UpdateCursor(int x, int y) {
    LPCWSTR cursorId = IDC_CROSS;
    if (mode_ == Mode::Selected) {
        if (HitTestToolbar(x, y) != ActionId::None ||
            (activeTool_ != ToolType::None && (HitTestColorSwatch(x, y) >= 0 || HitTestStrokeWidth(x, y) >= 0))) {
            cursorId = IDC_HAND;
        } else {
            int h = HitTestResizeHandle(x, y);
            if (h == 0 || h == 4) cursorId = IDC_SIZENWSE;
            else if (h == 2 || h == 6) cursorId = IDC_SIZENESW;
            else if (h == 1 || h == 5) cursorId = IDC_SIZENS;
            else if (h == 3 || h == 7) cursorId = IDC_SIZEWE;
            else if (selRect_.contains(x, y)) {
                cursorId = (activeTool_ == ToolType::None) ? IDC_SIZEALL
                         : (activeTool_ == ToolType::Text) ? IDC_IBEAM : IDC_CROSS;
            }
        }
    }
    SetCursor(LoadCursorW(nullptr, cursorId));
}

ScreenshotOverlay::ActionId ScreenshotOverlay::HitTestToolbar(int x, int y) const {
    for (const auto& btn : toolbarBtns_) {
        if (PtInRectF(btn.rect, static_cast<float>(x), static_cast<float>(y))) return btn.id;
    }
    return ActionId::None;
}

int ScreenshotOverlay::HitTestColorSwatch(int x, int y) const {
    for (size_t i = 0; i < swatchRects_.size(); ++i) {
        if (PtInRectF(swatchRects_[i], static_cast<float>(x), static_cast<float>(y))) return static_cast<int>(i);
    }
    return -1;
}

int ScreenshotOverlay::HitTestStrokeWidth(int x, int y) const {
    for (size_t i = 0; i < strokeRects_.size(); ++i) {
        if (PtInRectF(strokeRects_[i], static_cast<float>(x), static_cast<float>(y))) return static_cast<int>(i);
    }
    return -1;
}

LRESULT CALLBACK ScreenshotOverlay::TextEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                                          UINT_PTR /*uIdSubclass*/, DWORD_PTR dwRefData) {
    auto* self = reinterpret_cast<ScreenshotOverlay*>(dwRefData);
    if (msg == WM_KEYDOWN) {
        if (wp == VK_ESCAPE) {
            self->CommitTextEditor(false);
            if (self->hwnd_) InvalidateRect(self->hwnd_, nullptr, FALSE);
            return 0;
        }
        if (wp == VK_RETURN && (GetKeyState(VK_CONTROL) & 0x8000)) {
            self->CommitTextEditor(true);
            if (self->hwnd_) InvalidateRect(self->hwnd_, nullptr, FALSE);
            return 0;
        }
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void ScreenshotOverlay::StartTextEditor(int imgX, int imgY) {
    CommitTextEditor(true);
    mode_ = Mode::EditingText;
    textOrigin_ = { imgX, imgY };

    int maxW = std::max(ScalePx(100, uiScale_), selRect_.right() - imgX - 4);
    int w = std::min(ScalePx(340, uiScale_), maxW);
    int h = ScalePx(48, uiScale_);
    textEdit_ = CreateWindowExW(
        0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
        imgX, imgY, w, h,
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditCtrlId)),
        GetModuleHandleW(nullptr), nullptr
    );
    if (textFont_) {
        DeleteObject(textFont_);
        textFont_ = nullptr;
    }
    int fontPx = ScalePx(18 + strokeIndex_ * 4, uiScale_);
    textFont_ = CreateFontW(fontPx, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    if (textEdit_) {
        SendMessageW(textEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(textFont_), TRUE);
        SetWindowSubclass(textEdit_, ScreenshotOverlay::TextEditSubclassProc, 1, reinterpret_cast<DWORD_PTR>(this));
        SetFocus(textEdit_);
    }
}

void ScreenshotOverlay::CommitTextEditor(bool accept) {
    if (!textEdit_) return;
    if (accept) {
        int len = GetWindowTextLengthW(textEdit_);
        if (len > 0) {
            std::wstring txt(len + 1, L'\0');
            GetWindowTextW(textEdit_, txt.data(), len + 1);
            txt.resize(len);
            // Trim trailing newlines
            while (!txt.empty() && (txt.back() == L'\r' || txt.back() == L'\n')) txt.pop_back();
            if (!txt.empty()) {
                AnnotationItem item;
                item.type = ToolType::Text;
                item.color = kPaletteColors[colorIndex_];
                item.startPt = D2D1_POINT_2F{ static_cast<float>(textOrigin_.x), static_cast<float>(textOrigin_.y) };
                item.text = std::move(txt);
                item.fontSize = 18.0f + strokeIndex_ * 4.0f;
                doc_.Add(std::move(item));
            }
        }
    }
    DestroyWindow(textEdit_);
    textEdit_ = nullptr;
    if (mode_ == Mode::EditingText) mode_ = Mode::Selected;
    if (hwnd_) SetFocus(hwnd_);
}

void ScreenshotOverlay::HandleToolbarAction(ActionId id) {
    CommitTextEditor(true);
    switch (id) {
        case ActionId::ToolRect:    activeTool_ = (activeTool_ == ToolType::Rect) ? ToolType::None : ToolType::Rect; break;
        case ActionId::ToolEllipse: activeTool_ = (activeTool_ == ToolType::Ellipse) ? ToolType::None : ToolType::Ellipse; break;
        case ActionId::ToolArrow:   activeTool_ = (activeTool_ == ToolType::Arrow) ? ToolType::None : ToolType::Arrow; break;
        case ActionId::ToolPen:     activeTool_ = (activeTool_ == ToolType::Pen) ? ToolType::None : ToolType::Pen; break;
        case ActionId::ToolMosaic:  activeTool_ = (activeTool_ == ToolType::Mosaic) ? ToolType::None : ToolType::Mosaic; break;
        case ActionId::ToolText:    activeTool_ = (activeTool_ == ToolType::Text) ? ToolType::None : ToolType::Text; break;
        case ActionId::Undo:        doc_.Undo(); break;
        case ActionId::Redo:        doc_.Redo(); break;
        case ActionId::Save:        FinishSaveAs(); return;
        case ActionId::Copy:        FinishCopy(); return;
        case ActionId::Cancel:      Cancel(); return;
        default: break;
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void ScreenshotOverlay::FinishCopy() {
    CommitTextEditor(true);
    if (selRect_.empty()) { Cancel(); return; }

    ImageBGRA finalImg;
    if (!FlattenAnnotatedCrop(fullImg_, selRect_, doc_, finalImg)) {
        Cancel();
        return;
    }

    ScreenshotResult res{};
    res.copied = CopyImageToClipboard(hwnd_, finalImg);
    res.width = finalImg.width;
    res.height = finalImg.height;

    if (cfg_.autoSaveCopy && !cfg_.saveDir.empty()) {
        std::wstring path = cfg_.saveDir + L"\\QuickSnap_" + TimestampString() + L".png";
        if (SaveImageToFile(finalImg, path)) {
            res.saved = true;
            res.savedPath = std::move(path);
        }
    }
    CloseOverlay(res);
}

void ScreenshotOverlay::FinishSaveAs() {
    CommitTextEditor(true);
    if (selRect_.empty()) return;

    ImageBGRA finalImg;
    if (!FlattenAnnotatedCrop(fullImg_, selRect_, doc_, finalImg)) return;

    wchar_t fileBuf[MAX_PATH] = {};
    std::wstring defaultName = L"QuickSnap_" + TimestampString() + L".png";
    wcsncpy_s(fileBuf, defaultName.c_str(), MAX_PATH - 1);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"PNG 图片 (*.png)\0*.png\0JPEG 图片 (*.jpg)\0*.jpg\0\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"png";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;

    if (GetSaveFileNameW(&ofn)) {
        ScreenshotResult res{};
        res.width = finalImg.width;
        res.height = finalImg.height;
        res.saved = SaveImageToFile(finalImg, fileBuf);
        res.savedPath = fileBuf;
        res.copied = CopyImageToClipboard(hwnd_, finalImg);
        CloseOverlay(res);
    }
}

void ScreenshotOverlay::CloseOverlay(const ScreenshotResult& result) {
    if (closing_) return;
    closing_ = true;
    CommitTextEditor(false);
    if (textFont_) {
        DeleteObject(textFont_);
        textFont_ = nullptr;
    }
    DiscardRenderResources();
    if (hwnd_) {
        if (escHotkeyRegistered_) {
            UnregisterHotKey(hwnd_, kEscHotkeyId);
            escHotkeyRegistered_ = false;
        }
        HWND w = hwnd_;
        hwnd_ = nullptr;
        DestroyWindow(w);
    }
    auto cb = std::move(onComplete_);
    onComplete_ = nullptr;
    if (cb) cb(result);
}

LRESULT CALLBACK ScreenshotOverlay::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ScreenshotOverlay* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<ScreenshotOverlay*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<ScreenshotOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->HandleMessage(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT ScreenshotOverlay::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            Render();
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                UpdateCursor(cursorPt_.x, cursorPt_.y);
                return TRUE;
            }
            break;
        case WM_HOTKEY:
            if (wp == kEscHotkeyId) {
                if (mode_ == Mode::EditingText) {
                    CommitTextEditor(false);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                } else {
                    Cancel();
                }
                return 0;
            }
            break;
        case WM_MOUSEMOVE: {
            int x = static_cast<short>(LOWORD(lp));
            int y = static_cast<short>(HIWORD(lp));
            cursorPt_ = { x, y };

            if (mode_ == Mode::Hovering) {
                RectI localBounds{ 0, 0, virtualBounds_.w, virtualBounds_.h };
                hoverRect_ = HitTestSnapRect(snapRects_, x, y, localBounds);
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (mode_ == Mode::DraggingSelection) {
                selRect_ = RectI{ dragStart_.x, dragStart_.y, x - dragStart_.x, y - dragStart_.y }.normalized();
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (mode_ == Mode::MovingSelection) {
                int dx = x - dragStart_.x;
                int dy = y - dragStart_.y;
                selRect_.x = std::clamp(selBeforeDrag_.x + dx, 0, virtualBounds_.w - selBeforeDrag_.w);
                selRect_.y = std::clamp(selBeforeDrag_.y + dy, 0, virtualBounds_.h - selBeforeDrag_.h);
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (mode_ == Mode::ResizingSelection) {
                int l = selBeforeDrag_.x, t = selBeforeDrag_.y;
                int r = selBeforeDrag_.right(), b = selBeforeDrag_.bottom();
                if (resizeHandle_ == 0 || resizeHandle_ == 6 || resizeHandle_ == 7) l = x;
                if (resizeHandle_ == 2 || resizeHandle_ == 3 || resizeHandle_ == 4) r = x;
                if (resizeHandle_ == 0 || resizeHandle_ == 1 || resizeHandle_ == 2) t = y;
                if (resizeHandle_ == 4 || resizeHandle_ == 5 || resizeHandle_ == 6) b = y;
                selRect_ = RectI{ l, t, r - l, b - t }.normalized().clamp({ 0, 0, virtualBounds_.w, virtualBounds_.h });
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (mode_ == Mode::DrawingAnnotation) {
                previewItem_.endPt = D2D1_POINT_2F{ static_cast<float>(x), static_cast<float>(y) };
                if (previewItem_.type == ToolType::Pen || previewItem_.type == ToolType::Mosaic) {
                    previewItem_.points.push_back(previewItem_.endPt);
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (mode_ == Mode::Selected) {
                ActionId prev = hoveredBtn_;
                hoveredBtn_ = HitTestToolbar(x, y);
                if (hoveredBtn_ != prev) InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            int x = static_cast<short>(LOWORD(lp));
            int y = static_cast<short>(HIWORD(lp));
            SetCapture(hwnd_);

            if (mode_ == Mode::EditingText) {
                CommitTextEditor(true);
            }

            if (mode_ == Mode::Selected) {
                ActionId btn = HitTestToolbar(x, y);
                if (btn != ActionId::None) {
                    ReleaseCapture();
                    HandleToolbarAction(btn);
                    return 0;
                }
                if (activeTool_ != ToolType::None) {
                    int sw = HitTestColorSwatch(x, y);
                    if (sw >= 0) {
                        colorIndex_ = sw;
                        ReleaseCapture();
                        InvalidateRect(hwnd_, nullptr, FALSE);
                        return 0;
                    }
                    int st = HitTestStrokeWidth(x, y);
                    if (st >= 0) {
                        strokeIndex_ = st;
                        ReleaseCapture();
                        InvalidateRect(hwnd_, nullptr, FALSE);
                        return 0;
                    }
                }
            }

            if (mode_ == Mode::Hovering) {
                dragStart_ = { x, y };
                selRect_ = {};
                mode_ = Mode::DraggingSelection;
                return 0;
            }

            if (mode_ == Mode::Selected) {
                int h = HitTestResizeHandle(x, y);
                if (h >= 0) {
                    resizeHandle_ = h;
                    dragStart_ = { x, y };
                    selBeforeDrag_ = selRect_;
                    mode_ = Mode::ResizingSelection;
                    return 0;
                }
                if (selRect_.contains(x, y)) {
                    if (activeTool_ == ToolType::Text) {
                        ReleaseCapture();
                        StartTextEditor(x, y);
                        InvalidateRect(hwnd_, nullptr, FALSE);
                        return 0;
                    } else if (activeTool_ != ToolType::None) {
                        previewItem_ = {};
                        previewItem_.type = activeTool_;
                        previewItem_.color = kPaletteColors[colorIndex_];
                        previewItem_.strokeWidth = kStrokeWidths[strokeIndex_];
                        previewItem_.startPt = D2D1_POINT_2F{ static_cast<float>(x), static_cast<float>(y) };
                        previewItem_.endPt = previewItem_.startPt;
                        previewItem_.points.push_back(previewItem_.startPt);
                        mode_ = Mode::DrawingAnnotation;
                        return 0;
                    } else {
                        dragStart_ = { x, y };
                        selBeforeDrag_ = selRect_;
                        mode_ = Mode::MovingSelection;
                        return 0;
                    }
                } else {
                    dragStart_ = { x, y };
                    selRect_ = {};
                    doc_.Clear();
                    mode_ = Mode::DraggingSelection;
                    return 0;
                }
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            ReleaseCapture();
            if (mode_ == Mode::DraggingSelection) {
                if (selRect_.w < 5 || selRect_.h < 5) {
                    // Single click selects hovered snapped window
                    selRect_ = hoverRect_;
                }
                mode_ = selRect_.empty() ? Mode::Hovering : Mode::Selected;
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (mode_ == Mode::MovingSelection || mode_ == Mode::ResizingSelection) {
                mode_ = Mode::Selected;
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (mode_ == Mode::DrawingAnnotation) {
                doc_.Add(previewItem_);
                previewItem_ = {};
                mode_ = Mode::Selected;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            int x = static_cast<short>(LOWORD(lp));
            int y = static_cast<short>(HIWORD(lp));
            if (mode_ == Mode::Selected && selRect_.contains(x, y) && activeTool_ == ToolType::None) {
                FinishCopy();
            }
            return 0;
        }
        case WM_RBUTTONDOWN: {
            if (mode_ == Mode::EditingText) {
                CommitTextEditor(false);
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else {
                Cancel();
            }
            return 0;
        }
        case WM_KEYDOWN: {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

            if (wp == VK_ESCAPE) {
                if (mode_ == Mode::EditingText) {
                    CommitTextEditor(false);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                } else {
                    Cancel();
                }
                return 0;
            }
            if (wp == VK_RETURN && mode_ != Mode::EditingText) {
                FinishCopy();
                return 0;
            }
            if (wp == 'C' && mode_ == Mode::Hovering && !fullImg_.empty()) {
                int cx = std::clamp(static_cast<int>(cursorPt_.x), 0, fullImg_.width - 1);
                int cy = std::clamp(static_cast<int>(cursorPt_.y), 0, fullImg_.height - 1);
                const uint8_t* p = fullImg_.pixels.data() + static_cast<size_t>(cy) * fullImg_.stride() + static_cast<size_t>(cx) * 4;
                wchar_t hex[16];
                swprintf_s(hex, L"#%02X%02X%02X", p[2], p[1], p[0]);
                CopyTextToClipboard(hwnd_, hex);
                ScreenshotResult res{};
                res.colorCopied = true;
                res.copiedColor = hex;
                CloseOverlay(res);
                return 0;
            }
            if (ctrl && wp == 'C' && mode_ == Mode::Selected) { FinishCopy(); return 0; }
            if (ctrl && wp == 'S' && mode_ == Mode::Selected) { FinishSaveAs(); return 0; }
            if (ctrl && wp == 'Z' && mode_ == Mode::Selected) { doc_.Undo(); InvalidateRect(hwnd_, nullptr, FALSE); return 0; }
            if (ctrl && wp == 'Y' && mode_ == Mode::Selected) { doc_.Redo(); InvalidateRect(hwnd_, nullptr, FALSE); return 0; }

            if (mode_ == Mode::Selected && !selRect_.empty()) {
                int step = 1;
                bool changed = false;
                if (shift) {
                    if (wp == VK_RIGHT) { selRect_.w = std::min(selRect_.w + step, virtualBounds_.w - selRect_.x); changed = true; }
                    else if (wp == VK_LEFT && selRect_.w > 4) { selRect_.w -= step; changed = true; }
                    else if (wp == VK_DOWN) { selRect_.h = std::min(selRect_.h + step, virtualBounds_.h - selRect_.y); changed = true; }
                    else if (wp == VK_UP && selRect_.h > 4) { selRect_.h -= step; changed = true; }
                } else {
                    if (wp == VK_RIGHT) { selRect_.x = std::min(selRect_.x + step, virtualBounds_.w - selRect_.w); changed = true; }
                    else if (wp == VK_LEFT) { selRect_.x = std::max(0, selRect_.x - step); changed = true; }
                    else if (wp == VK_DOWN) { selRect_.y = std::min(selRect_.y + step, virtualBounds_.h - selRect_.h); changed = true; }
                    else if (wp == VK_UP) { selRect_.y = std::max(0, selRect_.y - step); changed = true; }
                }
                if (changed) {
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    return 0;
                }
            }
            return 0;
        }
        case WM_COMMAND: {
            if (LOWORD(wp) == kEditCtrlId && HIWORD(wp) == EN_KILLFOCUS) {
                CommitTextEditor(true);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_DESTROY:
            if (escHotkeyRegistered_) {
                UnregisterHotKey(hwnd_, kEscHotkeyId);
                escHotkeyRegistered_ = false;
            }
            DiscardRenderResources();
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace qs
