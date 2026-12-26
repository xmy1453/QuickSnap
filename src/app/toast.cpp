#include "app/toast.h"
#include "common/dpi.h"

#include <shellapi.h>

namespace qs {

namespace {
constexpr const wchar_t* kToastClass = L"QuickSnap_ToastWindow";
constexpr UINT_PTR kTimerHold = 5001;
constexpr UINT_PTR kTimerFade = 5002;

void RegisterToastClass() {
    static bool done = false;
    if (done) return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = ToastWindow::WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.lpszClassName = kToastClass;
    RegisterClassExW(&wc);
    done = true;
}
} // namespace

ToastWindow::ToastWindow() = default;
ToastWindow::~ToastWindow() { Hide(); }

void ToastWindow::Show(const std::wstring& title, const std::wstring& subtitle, const std::wstring& clickSelectPath) {
    Hide();
    RegisterToastClass();

    title_ = title;
    subtitle_ = subtitle;
    clickPath_ = clickSelectPath;
    alpha_ = 242;
    fading_ = false;

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);

    float scale = GetWindowDpiScale(nullptr);
    int w = ScalePx(320, scale);
    int h = ScalePx(clickPath_.empty() ? 66 : 74, scale);
    int x = work.right - w - ScalePx(16, scale);
    int y = work.bottom - h - ScalePx(16, scale);

    hwnd_ = CreateWindowExW(
        WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
        kToastClass, L"", WS_POPUP,
        x, y, w, h,
        nullptr, nullptr, GetModuleHandleW(nullptr), this
    );
    if (!hwnd_) return;

    HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, ScalePx(14, scale), ScalePx(14, scale));
    SetWindowRgn(hwnd_, rgn, TRUE);
    SetLayeredWindowAttributes(hwnd_, 0, alpha_, LWA_ALPHA);

    titleFont_ = CreateFontW(ScalePx(15, scale), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    subFont_ = CreateFontW(ScalePx(13, scale), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");

    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    SetTimer(hwnd_, kTimerHold, 2600, nullptr);
}

void ToastWindow::Hide() {
    if (hwnd_) {
        KillTimer(hwnd_, kTimerHold);
        KillTimer(hwnd_, kTimerFade);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (titleFont_) { DeleteObject(titleFont_); titleFont_ = nullptr; }
    if (subFont_) { DeleteObject(subFont_); subFont_ = nullptr; }
}

LRESULT CALLBACK ToastWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ToastWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<ToastWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<ToastWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT ToastWindow::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            RECT rc{};
            GetClientRect(hwnd_, &rc);

            HBRUSH bg = CreateSolidBrush(RGB(19, 27, 42));
            FillRect(hdc, &rc, bg);
            DeleteObject(bg);

            // Left accent stripe
            RECT stripe{ 0, 0, 5, rc.bottom };
            HBRUSH acc = CreateSolidBrush(RGB(56, 189, 248));
            FillRect(hdc, &stripe, acc);
            DeleteObject(acc);

            SetBkMode(hdc, TRANSPARENT);
            if (titleFont_) SelectObject(hdc, titleFont_);
            SetTextColor(hdc, RGB(248, 250, 252));
            RECT rTitle{ 18, 12, rc.right - 12, 34 };
            DrawTextW(hdc, title_.c_str(), -1, &rTitle, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

            if (subFont_) SelectObject(hdc, subFont_);
            SetTextColor(hdc, RGB(148, 163, 184));
            RECT rSub{ 18, 36, rc.right - 12, rc.bottom - 8 };
            std::wstring sub = clickPath_.empty() ? subtitle_ : (subtitle_ + L"  (点击查看)");
            DrawTextW(hdc, sub.c_str(), -1, &rSub, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_LBUTTONUP: {
            if (!clickPath_.empty()) {
                std::wstring arg = L"/select,\"" + clickPath_ + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOW);
            }
            Hide();
            return 0;
        }
        case WM_TIMER: {
            if (wp == kTimerHold) {
                KillTimer(hwnd_, kTimerHold);
                fading_ = true;
                SetTimer(hwnd_, kTimerFade, 25, nullptr);
            } else if (wp == kTimerFade && fading_) {
                if (alpha_ <= 24) {
                    Hide();
                } else {
                    alpha_ -= 24;
                    SetLayeredWindowAttributes(hwnd_, 0, alpha_, LWA_ALPHA);
                }
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace qs
