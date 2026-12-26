#include "overlay/record_overlay.h"
#include "capture/screen_capture.h"
#include "capture/window_snap.h"
#include "clipboard/clipboard.h"
#include "common/dpi.h"

#include <algorithm>
#include <cstdio>

namespace qs {

namespace {

constexpr const wchar_t* kPickerClass = L"QuickSnap_RecordPicker";
constexpr const wchar_t* kBorderClass = L"QuickSnap_RecordBorder";
constexpr const wchar_t* kBarClass    = L"QuickSnap_RecordBar";

constexpr int kBtnPauseId  = 3001;
constexpr int kBtnStopId   = 3002;
constexpr int kBtnCancelId = 3003;
constexpr int kPickerEscHotkeyId = 9002;
constexpr UINT_PTR kTimerRefreshId = 4001;
constexpr COLORREF kKeyColor = RGB(255, 0, 255);

void RegisterRecordClasses() {
    static bool done = false;
    if (done) return;
    HINSTANCE hInst = GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = RecordOverlay::PickerWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    wc.lpszClassName = kPickerClass;
    RegisterClassExW(&wc);

    WNDCLASSEXW wb{};
    wb.cbSize = sizeof(wb);
    wb.lpfnWndProc = RecordOverlay::BorderWndProc;
    wb.hInstance = hInst;
    wb.hbrBackground = nullptr;
    wb.lpszClassName = kBorderClass;
    RegisterClassExW(&wb);

    WNDCLASSEXW wcBar{};
    wcBar.cbSize = sizeof(wcBar);
    wcBar.lpfnWndProc = RecordOverlay::BarWndProc;
    wcBar.hInstance = hInst;
    wcBar.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcBar.lpszClassName = kBarClass;
    RegisterClassExW(&wcBar);

    done = true;
}

bool PtInRectF(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

} // namespace

RecordOverlay::RecordOverlay() {
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                      reinterpret_cast<void**>(d2dFactory_.ReleaseAndGetAddressOf()));
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(dwriteFactory_.ReleaseAndGetAddressOf()));
}

RecordOverlay::~RecordOverlay() {
    Cancel();
    if (finishThread_.joinable()) finishThread_.join();
}

bool RecordOverlay::StartRegionSelect(HWND appHwnd, const AppConfig& cfg, Callback onComplete) {
    if (IsActive()) return false;
    appHwnd_ = appHwnd;
    cfg_ = cfg;
    onComplete_ = std::move(onComplete);
    dragging_ = false;
    selRect_ = {};
    hoverRect_ = {};

    if (!CaptureVirtualScreen(fullImg_, virtualBounds_)) return false;

    auto rawSnaps = EnumSnapRects(appHwnd_);
    snapRects_.clear();
    for (const auto& r : rawSnaps) {
        snapRects_.push_back({ r.x - virtualBounds_.x, r.y - virtualBounds_.y, r.w, r.h });
    }

    POINT pt{};
    GetCursorPos(&pt);
    uiScale_ = GetMonitorDpiScaleAtPoint(pt);
    hoverRect_ = HitTestSnapRect(snapRects_, pt.x - virtualBounds_.x, pt.y - virtualBounds_.y,
                                 { 0, 0, virtualBounds_.w, virtualBounds_.h });

    RegisterRecordClasses();
    pickerHwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kPickerClass, L"QuickSnap Record Picker",
        WS_POPUP,
        virtualBounds_.x, virtualBounds_.y, virtualBounds_.w, virtualBounds_.h,
        nullptr, nullptr, GetModuleHandleW(nullptr), this
    );
    if (!pickerHwnd_) return false;

    CreatePickerResources();
    ShowWindow(pickerHwnd_, SW_SHOW);
    ForceForegroundWindow(pickerHwnd_);
    escHotkeyRegistered_ = (RegisterHotKey(pickerHwnd_, kPickerEscHotkeyId, 0, VK_ESCAPE) != FALSE);
    InvalidateRect(pickerHwnd_, nullptr, FALSE);
    return true;
}

bool RecordOverlay::CreatePickerResources() {
    if (rt_ || !pickerHwnd_ || !d2dFactory_) return rt_ != nullptr;

    D2D1_RENDER_TARGET_PROPERTIES props{};
    props.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
    props.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
    props.dpiX = 96.0f;
    props.dpiY = 96.0f;

    D2D1_HWND_RENDER_TARGET_PROPERTIES hprops{};
    hprops.hwnd = pickerHwnd_;
    hprops.pixelSize = D2D1_SIZE_U{ static_cast<UINT32>(virtualBounds_.w), static_cast<UINT32>(virtualBounds_.h) };
    hprops.presentOptions = D2D1_PRESENT_OPTIONS_IMMEDIATELY;

    if (FAILED(d2dFactory_->CreateHwndRenderTarget(props, hprops, rt_.ReleaseAndGetAddressOf()))) return false;
    rt_->SetDpi(96.0f, 96.0f);

    if (!fullImg_.empty()) {
        D2D1_BITMAP_PROPERTIES bprops{};
        bprops.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
        bprops.pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
        bprops.dpiX = 96.0f;
        bprops.dpiY = 96.0f;
        rt_->CreateBitmap(
            D2D1_SIZE_U{ static_cast<UINT32>(fullImg_.width), static_cast<UINT32>(fullImg_.height) },
            fullImg_.pixels.data(), static_cast<UINT32>(fullImg_.stride()),
            bprops, screenBmp_.ReleaseAndGetAddressOf()
        );
    }

    if (dwriteFactory_) {
        dwriteFactory_->CreateTextFormat(
            L"Microsoft YaHei UI", nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            14.5f * uiScale_, L"zh-CN", uiFont_.ReleaseAndGetAddressOf()
        );
        if (uiFont_) {
            uiFont_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            uiFont_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }
    return true;
}

void RecordOverlay::DiscardPickerResources() {
    uiFont_.Reset();
    screenBmp_.Reset();
    rt_.Reset();
}

void RecordOverlay::RenderPicker() {
    if (!CreatePickerResources() || !rt_) return;
    rt_->BeginDraw();

    if (screenBmp_) {
        rt_->DrawBitmap(screenBmp_.Get(), D2D1_RECT_F{
            0, 0, static_cast<float>(virtualBounds_.w), static_cast<float>(virtualBounds_.h)
        });
    }

    ComPtr<ID2D1SolidColorBrush> dim;
    rt_->CreateSolidColorBrush(D2D1_COLOR_F{ 0.0f, 0.0f, 0.0f, 0.45f }, dim.ReleaseAndGetAddressOf());

    RectI active = selRect_.empty() ? hoverRect_ : selRect_;
    float W = static_cast<float>(virtualBounds_.w);
    float H = static_cast<float>(virtualBounds_.h);
    if (active.empty()) {
        rt_->FillRectangle(D2D1_RECT_F{ 0, 0, W, H }, dim.Get());
    } else {
        float l = static_cast<float>(active.x);
        float t = static_cast<float>(active.y);
        float r = static_cast<float>(active.right());
        float b = static_cast<float>(active.bottom());
        rt_->FillRectangle(D2D1_RECT_F{ 0, 0, W, t }, dim.Get());
        rt_->FillRectangle(D2D1_RECT_F{ 0, b, W, H }, dim.Get());
        rt_->FillRectangle(D2D1_RECT_F{ 0, t, l, b }, dim.Get());
        rt_->FillRectangle(D2D1_RECT_F{ r, t, W, b }, dim.Get());

        ComPtr<ID2D1SolidColorBrush> br;
        rt_->CreateSolidColorBrush(D2D1_COLOR_F{ 0.96f, 0.25f, 0.37f, 1.0f }, br.ReleaseAndGetAddressOf());
        rt_->DrawRectangle(D2D1_RECT_F{ l, t, r, b }, br.Get(), 3.0f);

        if (uiFont_) {
            const float sc = uiScale_;
            wchar_t badge[64];
            swprintf_s(badge, L"录制区域  %d × %d", active.w, active.h);
            float bw = 176.0f * sc, bh = 32.0f * sc;
            float by = (t - bh - 8.0f * sc >= 4.0f) ? (t - bh - 8.0f * sc) : (t + 8.0f * sc);
            D2D1_RECT_F brR{ l, by, l + bw, by + bh };
            br->SetColor(D2D1_COLOR_F{ 0.08f, 0.11f, 0.17f, 0.90f });
            rt_->FillRoundedRectangle(D2D1_ROUNDED_RECT{ brR, 7.0f * sc, 7.0f * sc }, br.Get());
            br->SetColor(D2D1_COLOR_F{ 0.98f, 0.98f, 1.0f, 1.0f });
            rt_->DrawText(badge, static_cast<UINT32>(wcslen(badge)), uiFont_.Get(), brR, br.Get());
        }
    }

    // Floating action bar after region selected
    startBtnRect_ = {};
    lastBtnRect_ = {};
    fpsBtnRect_ = {};
    cancelBtnRect_ = {};

    if (!selRect_.empty() && uiFont_) {
        const float sc = uiScale_;
        float barW = 320.0f * sc, barH = 44.0f * sc;
        float bx = std::clamp(static_cast<float>(selRect_.right()) - barW, 8.0f * sc, std::max(8.0f * sc, W - barW - 8.0f * sc));
        float by = static_cast<float>(selRect_.bottom()) + 10.0f * sc;
        if (by + barH > H - 8.0f * sc) by = std::max(8.0f * sc, static_cast<float>(selRect_.y) - barH - 10.0f * sc);

        ComPtr<ID2D1SolidColorBrush> br;
        rt_->CreateSolidColorBrush(D2D1_COLOR_F{ 0.09f, 0.12f, 0.18f, 0.95f }, br.ReleaseAndGetAddressOf());
        D2D1_RECT_F bar{ bx, by, bx + barW, by + barH };
        rt_->FillRoundedRectangle(D2D1_ROUNDED_RECT{ bar, 10.0f * sc, 10.0f * sc }, br.Get());

        fpsBtnRect_ = D2D1_RECT_F{ bx + 8.0f * sc, by + 5.0f * sc, bx + 92.0f * sc, by + barH - 5.0f * sc };
        cancelBtnRect_ = D2D1_RECT_F{ bx + 98.0f * sc, by + 5.0f * sc, bx + 162.0f * sc, by + barH - 5.0f * sc };
        startBtnRect_ = D2D1_RECT_F{ bx + 168.0f * sc, by + 5.0f * sc, bx + barW - 8.0f * sc, by + barH - 5.0f * sc };

        br->SetColor(D2D1_COLOR_F{ 1.0f, 1.0f, 1.0f, 0.12f });
        rt_->FillRoundedRectangle(D2D1_ROUNDED_RECT{ fpsBtnRect_, 7.0f * sc, 7.0f * sc }, br.Get());
        rt_->FillRoundedRectangle(D2D1_ROUNDED_RECT{ cancelBtnRect_, 7.0f * sc, 7.0f * sc }, br.Get());

        br->SetColor(D2D1_COLOR_F{ 0.90f, 0.19f, 0.34f, 1.0f });
        rt_->FillRoundedRectangle(D2D1_ROUNDED_RECT{ startBtnRect_, 7.0f * sc, 7.0f * sc }, br.Get());

        wchar_t fpsTxt[32];
        swprintf_s(fpsTxt, L"%d FPS", cfg_.gifFps);
        br->SetColor(D2D1_COLOR_F{ 0.95f, 0.97f, 1.0f, 1.0f });
        rt_->DrawText(fpsTxt, static_cast<UINT32>(wcslen(fpsTxt)), uiFont_.Get(), fpsBtnRect_, br.Get());
        rt_->DrawText(L"取消", 2, uiFont_.Get(), cancelBtnRect_, br.Get());
        rt_->DrawText(L"● 开始录制", 6, uiFont_.Get(), startBtnRect_, br.Get());
    } else if (!cfg_.lastRecordRect.empty() && uiFont_) {
        // Quick pill to reuse last recorded region
        const float sc = uiScale_;
        float pw = 240.0f * sc, ph = 38.0f * sc;
        float px = (W - pw) * 0.5f;
        float py = 24.0f * sc;
        lastBtnRect_ = D2D1_RECT_F{ px, py, px + pw, py + ph };
        ComPtr<ID2D1SolidColorBrush> br;
        rt_->CreateSolidColorBrush(D2D1_COLOR_F{ 0.09f, 0.12f, 0.18f, 0.92f }, br.ReleaseAndGetAddressOf());
        rt_->FillRoundedRectangle(D2D1_ROUNDED_RECT{ lastBtnRect_, 19.0f * sc, 19.0f * sc }, br.Get());
        wchar_t txt[64];
        swprintf_s(txt, L"使用上次区域 (%d×%d)", cfg_.lastRecordRect.w, cfg_.lastRecordRect.h);
        br->SetColor(D2D1_COLOR_F{ 0.45f, 0.86f, 1.0f, 1.0f });
        rt_->DrawText(txt, static_cast<UINT32>(wcslen(txt)), uiFont_.Get(), lastBtnRect_, br.Get());
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == static_cast<HRESULT>(D2DERR_RECREATE_TARGET)) DiscardPickerResources();
}

void RecordOverlay::BeginRecording(const RectI& screenRect) {
    DiscardPickerResources();
    if (pickerHwnd_) {
        if (escHotkeyRegistered_) {
            UnregisterHotKey(pickerHwnd_, kPickerEscHotkeyId);
            escHotkeyRegistered_ = false;
        }
        HWND w = pickerHwnd_;
        pickerHwnd_ = nullptr;
        DestroyWindow(w);
    }

    recordScreenRect_ = screenRect.clamp(virtualBounds_);
    if (recordScreenRect_.w < 16 || recordScreenRect_.h < 16) {
        Cancel();
        return;
    }

    currentOutputPath_ = GetCacheDir() + L"\\QuickSnap_" + TimestampString() + L".gif";

    // Hollow click-through border window positioned 3px outside capture rect
    constexpr int kThick = 3;
    borderHwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kBorderClass, L"", WS_POPUP,
        recordScreenRect_.x - kThick, recordScreenRect_.y - kThick,
        recordScreenRect_.w + kThick * 2, recordScreenRect_.h + kThick * 2,
        nullptr, nullptr, GetModuleHandleW(nullptr), this
    );
    if (borderHwnd_) {
        SetLayeredWindowAttributes(borderHwnd_, kKeyColor, 255, LWA_COLORKEY);
        ExcludeWindowFromCapture(borderHwnd_);
        ShowWindow(borderHwnd_, SW_SHOWNOACTIVATE);
    }

    // Mini control bar positioned just below or above capture rect
    barScale_ = GetMonitorDpiScaleAtPoint({ recordScreenRect_.x + recordScreenRect_.w / 2,
                                            recordScreenRect_.y + recordScreenRect_.h / 2 });
    auto S = [this](int px) { return ScalePx(px, barScale_); };
    int barW = S(376), barH = S(46);
    int barX = std::clamp(recordScreenRect_.x + (recordScreenRect_.w - barW) / 2,
                          virtualBounds_.x + S(8), virtualBounds_.right() - barW - S(8));
    int barY = recordScreenRect_.bottom() + S(10);
    if (barY + barH > virtualBounds_.bottom() - S(8)) {
        barY = std::max(virtualBounds_.y + S(8), recordScreenRect_.y - barH - S(10));
    }

    barHwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kBarClass, L"QuickSnap 录制中", WS_POPUP,
        barX, barY, barW, barH,
        nullptr, nullptr, GetModuleHandleW(nullptr), this
    );
    if (barHwnd_) {
        ExcludeWindowFromCapture(barHwnd_);
        HRGN rgn = CreateRoundRectRgn(0, 0, barW + 1, barH + 1, S(14), S(14));
        SetWindowRgn(barHwnd_, rgn, TRUE);

        barFont_ = CreateFontW(S(15), 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");

        btnPause_ = CreateWindowW(L"BUTTON", L"暂停", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                  S(156), S(8), S(58), S(30), barHwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kBtnPauseId)),
                                  GetModuleHandleW(nullptr), nullptr);
        btnStop_ = CreateWindowW(L"BUTTON", L"完成并复制", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                 S(218), S(8), S(104), S(30), barHwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kBtnStopId)),
                                 GetModuleHandleW(nullptr), nullptr);
        btnCancel_ = CreateWindowW(L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                   S(326), S(8), S(42), S(30), barHwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kBtnCancelId)),
                                   GetModuleHandleW(nullptr), nullptr);

        SendMessageW(btnPause_, WM_SETFONT, reinterpret_cast<WPARAM>(barFont_), TRUE);
        SendMessageW(btnStop_, WM_SETFONT, reinterpret_cast<WPARAM>(barFont_), TRUE);
        SendMessageW(btnCancel_, WM_SETFONT, reinterpret_cast<WPARAM>(barFont_), TRUE);

        ShowWindow(barHwnd_, SW_SHOWNOACTIVATE);
        SetTimer(barHwnd_, kTimerRefreshId, 200, nullptr);
    }

    recording_ = session_.Start(recordScreenRect_, currentOutputPath_, cfg_);
    if (!recording_) {
        DestroyRecordingWindows();
        RecordOverlayResult res{};
        res.stats.errorMsg = L"无法启动录屏会话";
        auto cb = std::move(onComplete_);
        onComplete_ = nullptr;
        if (cb) cb(res);
    }
}

void RecordOverlay::DestroyRecordingWindows() {
    if (barHwnd_) {
        KillTimer(barHwnd_, kTimerRefreshId);
        DestroyWindow(barHwnd_);
        barHwnd_ = nullptr;
        btnPause_ = btnStop_ = btnCancel_ = nullptr;
    }
    if (borderHwnd_) {
        DestroyWindow(borderHwnd_);
        borderHwnd_ = nullptr;
    }
    if (barFont_) {
        DeleteObject(barFont_);
        barFont_ = nullptr;
    }
}

void RecordOverlay::TogglePause() {
    if (!recording_) return;
    if (session_.IsPaused()) {
        session_.Resume();
        if (btnPause_) SetWindowTextW(btnPause_, L"暂停");
    } else {
        session_.Pause();
        if (btnPause_) SetWindowTextW(btnPause_, L"继续");
    }
    if (barHwnd_) InvalidateRect(barHwnd_, nullptr, TRUE);
}

void RecordOverlay::StopAndCopy() {
    if (!recording_ || encoding_) return;
    recording_ = false;
    encoding_ = true;

    if (btnStop_) {
        EnableWindow(btnStop_, FALSE);
        SetWindowTextW(btnStop_, L"编码中...");
    }
    if (btnPause_) EnableWindow(btnPause_, FALSE);
    if (btnCancel_) EnableWindow(btnCancel_, FALSE);
    if (barHwnd_) InvalidateRect(barHwnd_, nullptr, TRUE);

    if (finishThread_.joinable()) finishThread_.join();
    finishThread_ = std::thread(&RecordOverlay::FinishAsync, this);
}

void RecordOverlay::FinishAsync() {
    GifStats stats = session_.StopAndWait();
    bool copied = false;
    if (stats.success && !stats.outputPath.empty()) {
        copied = CopyGifFileToClipboard(appHwnd_, stats.outputPath);
        if (cfg_.autoSaveCopy && !cfg_.saveDir.empty()) {
            EnsureDirectory(cfg_.saveDir);
            std::wstring archive = cfg_.saveDir + L"\\QuickSnap_" + TimestampString() + L".gif";
            CopyFileW(stats.outputPath.c_str(), archive.c_str(), FALSE);
        }
    }

    auto* res = new RecordOverlayResult{};
    res->finished = true;
    res->copied = copied;
    res->stats = std::move(stats);
    res->recordedRect = recordScreenRect_;

    if (appHwnd_) {
        PostMessageW(appHwnd_, WM_APP_RECORD_FINISHED, 0, reinterpret_cast<LPARAM>(res));
    } else {
        delete res;
    }
}

void RecordOverlay::CompleteFinishOnUiThread(RecordOverlayResult* res) {
    if (finishThread_.joinable()) finishThread_.join();
    DestroyRecordingWindows();
    encoding_ = false;
    if (res) {
        auto cb = std::move(onComplete_);
        onComplete_ = nullptr;
        RecordOverlayResult local = *res;
        delete res;
        if (cb) cb(local);
    }
}

void RecordOverlay::Cancel() {
    DiscardPickerResources();
    if (pickerHwnd_) {
        if (escHotkeyRegistered_) {
            UnregisterHotKey(pickerHwnd_, kPickerEscHotkeyId);
            escHotkeyRegistered_ = false;
        }
        HWND w = pickerHwnd_;
        pickerHwnd_ = nullptr;
        DestroyWindow(w);
    }
    if (recording_) {
        recording_ = false;
        session_.Cancel();
    }
    DestroyRecordingWindows();
    encoding_ = false;
    if (onComplete_) {
        auto cb = std::move(onComplete_);
        onComplete_ = nullptr;
        cb(RecordOverlayResult{});
    }
}

LRESULT CALLBACK RecordOverlay::PickerWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    RecordOverlay* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<RecordOverlay*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->pickerHwnd_ = hwnd;
    } else {
        self = reinterpret_cast<RecordOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandlePickerMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT RecordOverlay::HandlePickerMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(pickerHwnd_, &ps);
            RenderPicker();
            EndPaint(pickerHwnd_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_MOUSEMOVE: {
            int x = static_cast<short>(LOWORD(lp));
            int y = static_cast<short>(HIWORD(lp));
            if (dragging_) {
                selRect_ = RectI{ dragStart_.x, dragStart_.y, x - dragStart_.x, y - dragStart_.y }.normalized();
            } else if (selRect_.empty()) {
                hoverRect_ = HitTestSnapRect(snapRects_, x, y, { 0, 0, virtualBounds_.w, virtualBounds_.h });
            }
            InvalidateRect(pickerHwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            int x = static_cast<short>(LOWORD(lp));
            int y = static_cast<short>(HIWORD(lp));
            if (!selRect_.empty()) {
                if (PtInRectF(startBtnRect_, static_cast<float>(x), static_cast<float>(y))) {
                    BeginRecording({ selRect_.x + virtualBounds_.x, selRect_.y + virtualBounds_.y, selRect_.w, selRect_.h });
                    return 0;
                }
                if (PtInRectF(cancelBtnRect_, static_cast<float>(x), static_cast<float>(y))) {
                    Cancel();
                    return 0;
                }
                if (PtInRectF(fpsBtnRect_, static_cast<float>(x), static_cast<float>(y))) {
                    const int cycle[] = { 10, 15, 20, 24, 30 };
                    int next = 15;
                    for (int i = 0; i < 5; ++i) {
                        if (cycle[i] == cfg_.gifFps) { next = cycle[(i + 1) % 5]; break; }
                    }
                    cfg_.gifFps = next;
                    InvalidateRect(pickerHwnd_, nullptr, FALSE);
                    return 0;
                }
            } else if (PtInRectF(lastBtnRect_, static_cast<float>(x), static_cast<float>(y))) {
                BeginRecording(cfg_.lastRecordRect);
                return 0;
            }
            dragging_ = true;
            dragStart_ = { x, y };
            selRect_ = {};
            SetCapture(pickerHwnd_);
            return 0;
        }
        case WM_LBUTTONUP: {
            if (dragging_) {
                dragging_ = false;
                ReleaseCapture();
                if (selRect_.w < 16 || selRect_.h < 16) {
                    selRect_ = hoverRect_;
                }
                InvalidateRect(pickerHwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_RBUTTONDOWN:
            Cancel();
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { Cancel(); return 0; }
            if (wp == VK_RETURN && !selRect_.empty()) {
                BeginRecording({ selRect_.x + virtualBounds_.x, selRect_.y + virtualBounds_.y, selRect_.w, selRect_.h });
                return 0;
            }
            return 0;
        case WM_HOTKEY:
            if (wp == kPickerEscHotkeyId) {
                Cancel();
                return 0;
            }
            break;
        case WM_DESTROY:
            if (escHotkeyRegistered_) {
                UnregisterHotKey(pickerHwnd_, kPickerEscHotkeyId);
                escHotkeyRegistered_ = false;
            }
            DiscardPickerResources();
            return 0;
    }
    return DefWindowProcW(pickerHwnd_, msg, wp, lp);
}

LRESULT CALLBACK RecordOverlay::BorderWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    RecordOverlay* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<RecordOverlay*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->borderHwnd_ = hwnd;
    } else {
        self = reinterpret_cast<RecordOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleBorderMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT RecordOverlay::HandleBorderMessage(UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(borderHwnd_, &ps);
        RECT rc{};
        GetClientRect(borderHwnd_, &rc);
        HBRUSH keyBrush = CreateSolidBrush(kKeyColor);
        FillRect(hdc, &rc, keyBrush);
        DeleteObject(keyBrush);

        HBRUSH redBrush = CreateSolidBrush(RGB(244, 63, 94));
        FrameRect(hdc, &rc, redBrush);
        InflateRect(&rc, -1, -1);
        FrameRect(hdc, &rc, redBrush);
        InflateRect(&rc, -1, -1);
        FrameRect(hdc, &rc, redBrush);
        DeleteObject(redBrush);

        EndPaint(borderHwnd_, &ps);
        return 0;
    }
    return DefWindowProcW(borderHwnd_, msg, wp, lp);
}

LRESULT CALLBACK RecordOverlay::BarWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    RecordOverlay* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<RecordOverlay*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->barHwnd_ = hwnd;
    } else {
        self = reinterpret_cast<RecordOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleBarMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT RecordOverlay::HandleBarMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCHITTEST: {
            LRESULT hit = DefWindowProcW(barHwnd_, msg, wp, lp);
            return (hit == HTCLIENT) ? HTCAPTION : hit;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(barHwnd_, &ps);
            RECT rc{};
            GetClientRect(barHwnd_, &rc);
            HBRUSH bg = CreateSolidBrush(RGB(22, 30, 46));
            FillRect(hdc, &rc, bg);
            DeleteObject(bg);

            // Status dot
            COLORREF dotColor = encoding_ ? RGB(56, 189, 248)
                              : (session_.IsPaused() ? RGB(250, 204, 21) : RGB(244, 63, 94));
            HBRUSH dot = CreateSolidBrush(dotColor);
            HGDIOBJ oldBr = SelectObject(hdc, dot);
            HGDIOBJ oldPen = SelectObject(hdc, GetStockObject(NULL_PEN));
            int dotD = ScalePx(12, barScale_);
            int dotX = ScalePx(14, barScale_);
            int dotY = (rc.bottom - dotD) / 2;
            Ellipse(hdc, dotX, dotY, dotX + dotD, dotY + dotD);
            SelectObject(hdc, oldBr);
            SelectObject(hdc, oldPen);
            DeleteObject(dot);

            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(241, 245, 249));
            if (barFont_) SelectObject(hdc, barFont_);
            wchar_t status[64];
            if (encoding_) {
                swprintf_s(status, L"编码 GIF 中...");
            } else {
                swprintf_s(status, L"%s · %d帧",
                           FormatDurationMs(session_.ElapsedMs()).c_str(),
                           session_.CapturedFrames());
            }
            RECT textRc{ ScalePx(34, barScale_), 0, ScalePx(150, barScale_), rc.bottom };
            DrawTextW(hdc, status, -1, &textRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            EndPaint(barHwnd_, &ps);
            return 0;
        }
        case WM_TIMER:
            if (wp == kTimerRefreshId) {
                if (recording_ && session_.IsAutoStopped()) {
                    StopAndCopy();
                    return 0;
                }
                InvalidateRect(barHwnd_, nullptr, FALSE);
            }
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case kBtnPauseId:  TogglePause(); break;
                case kBtnStopId:   StopAndCopy(); break;
                case kBtnCancelId: Cancel(); break;
            }
            return 0;
    }
    return DefWindowProcW(barHwnd_, msg, wp, lp);
}

} // namespace qs
