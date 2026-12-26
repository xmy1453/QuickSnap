#include "app/tray_app.h"
#include "clipboard/clipboard.h"
#include "capture/screen_capture.h"
#include "config/autostart.h"
#include "config/config.h"

#include <shellapi.h>
#include <algorithm>
#include <vector>

namespace qs {

namespace {

constexpr const wchar_t* kTrayWndClass = L"QuickSnap_TrayHost";
constexpr const wchar_t* kMutexName    = L"Local\\QuickSnap_SingleInstance_v1";
constexpr UINT kTrayIconId = 1;

enum MenuId : UINT {
    IDM_SCREENSHOT = 7001,
    IDM_RECORD_GIF = 7002,
    IDM_FULLSCREEN = 7003,
    IDM_OPEN_DIR   = 7004,
    IDM_SETTINGS   = 7005,
    IDM_AUTOSTART  = 7006,
    IDM_EXIT       = 7007
};

} // namespace

TrayApp::TrayApp() = default;

TrayApp::~TrayApp() {
    RemoveTrayIcon();
    if (hwnd_) {
        hotkeys_.UnregisterAll(hwnd_);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (singleInstanceMutex_) {
        CloseHandle(singleInstanceMutex_);
        singleInstanceMutex_ = nullptr;
    }
}

int TrayApp::Run(HINSTANCE hInst, bool /*minimizedStart*/) {
    hInst_ = hInst;
    notifyRunningMsg_ = RegisterWindowMessageW(L"QuickSnap_NotifyRunning");
    singleInstanceMutex_ = CreateMutexW(nullptr, TRUE, kMutexName);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (notifyRunningMsg_ != 0) {
            PostMessageW(HWND_BROADCAST, notifyRunningMsg_, 0, 0);
        }
        if (singleInstanceMutex_) CloseHandle(singleInstanceMutex_);
        singleInstanceMutex_ = nullptr;
        return 0;
    }

    cfg_ = LoadConfig();
    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = TrayApp::WndProc;
    wc.hInstance = hInst_;
    wc.lpszClassName = kTrayWndClass;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        0, kTrayWndClass, L"QuickSnap", WS_OVERLAPPED,
        0, 0, 0, 0, nullptr, nullptr, hInst_, this
    );
    if (!hwnd_) return 1;

    AddTrayIcon();
    ApplyHotkeys(true);
    PruneCacheDir();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

void TrayApp::AddTrayIcon() {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = LoadIconW(hInst_, MAKEINTRESOURCEW(IDI_APP_ICON));
    std::wstring tip = L"QuickSnap - 截屏 " + HotkeyToString(cfg_.hkScreenshot)
                     + L" / 录屏 " + HotkeyToString(cfg_.hkRecordGif);
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_ADD, &nid);
}

void TrayApp::UpdateTrayTooltip() {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_TIP;
    std::wstring tip = L"QuickSnap - 截屏 " + HotkeyToString(cfg_.hkScreenshot)
                     + L" / 录屏 " + HotkeyToString(cfg_.hkRecordGif);
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void TrayApp::RemoveTrayIcon() {
    if (!hwnd_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

void TrayApp::ApplyHotkeys(bool showWarning) {
    std::vector<std::wstring> failed;
    bool ok = hotkeys_.Apply(hwnd_, cfg_, failed);
    if (!ok && showWarning) {
        std::wstring list;
        for (size_t i = 0; i < failed.size(); ++i) {
            if (i > 0) list += L"、";
            list += failed[i];
        }
        toast_.Show(L"快捷键冲突提醒", list + L" 注册失败");
    }
    UpdateTrayTooltip();
}

void TrayApp::ShowContextMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    std::wstring shotLbl = L"区域截图\t" + HotkeyToString(cfg_.hkScreenshot);
    std::wstring recLbl  = recordOverlay_.IsRecording()
        ? (L"停止并复制 GIF\t" + HotkeyToString(cfg_.hkRecordGif))
        : (L"区域录屏 (GIF)\t" + HotkeyToString(cfg_.hkRecordGif));
    std::wstring fullLbl = L"全屏截图并复制\t" + HotkeyToString(cfg_.hkFullscreen);

    AppendMenuW(menu, MF_STRING, IDM_SCREENSHOT, shotLbl.c_str());
    AppendMenuW(menu, MF_STRING, IDM_RECORD_GIF, recLbl.c_str());
    AppendMenuW(menu, MF_STRING, IDM_FULLSCREEN, fullLbl.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_OPEN_DIR, L"打开输出/缓存目录");
    AppendMenuW(menu, MF_STRING, IDM_SETTINGS, L"偏好设置...");
    UINT autoFlags = MF_STRING | (IsAutoStartEnabled() ? MF_CHECKED : 0);
    AppendMenuW(menu, autoFlags, IDM_AUTOSTART, L"开机自动启动");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出 QuickSnap");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void TrayApp::TriggerScreenshot() {
    if (screenshotOverlay_.IsActive() || recordOverlay_.IsActive()) return;
    screenshotOverlay_.Start(hwnd_, cfg_, [this](const ScreenshotResult& res) {
        if (res.colorCopied) {
            toast_.Show(L"已复制颜色值", res.copiedColor);
        } else if (res.copied) {
            wchar_t sub[128];
            swprintf_s(sub, L"%d × %d 像素，直接 Ctrl+V 粘贴", res.width, res.height);
            toast_.Show(res.saved ? L"已复制并保存截图" : L"已复制截图到剪贴板", sub, res.savedPath);
        }
    });
}

void TrayApp::TriggerFullscreenCopy() {
    if (screenshotOverlay_.IsActive() || recordOverlay_.IsActive()) return;
    ImageBGRA img;
    RectI bounds;
    if (!CaptureVirtualScreen(img, bounds)) return;

    std::wstring savedPath;
    if (cfg_.autoSaveCopy && !cfg_.saveDir.empty()) {
        savedPath = cfg_.saveDir + L"\\QuickSnap_" + TimestampString() + L".png";
        SaveImageToFile(img, savedPath);
    }

    if (CopyImageToClipboard(hwnd_, img)) {
        wchar_t sub[128];
        swprintf_s(sub, L"%d × %d 像素，直接 Ctrl+V 粘贴", img.width, img.height);
        toast_.Show(L"已复制全屏截图", sub, savedPath);
    }
}

void TrayApp::TriggerRecordGif() {
    if (recordOverlay_.IsRecording()) {
        recordOverlay_.StopAndCopy();
        return;
    }
    if (screenshotOverlay_.IsActive() || recordOverlay_.IsActive()) return;

    recordOverlay_.StartRegionSelect(hwnd_, cfg_, [this](const RecordOverlayResult& res) {
        if (!res.finished) return;
        if (res.stats.success && res.copied) {
            cfg_.lastRecordRect = res.recordedRect;
            SaveConfig(cfg_);
            PruneCacheDir();

            wchar_t sub[160];
            swprintf_s(sub, L"%s · %.1fs · %d帧 (直接 Ctrl+V 发送动图)",
                       FormatBytes(res.stats.fileSizeBytes).c_str(),
                       res.stats.totalDurationMs / 1000.0,
                       res.stats.frameCount);
            pendingToastTitle_ = L"已复制动态 GIF 到剪贴板";
            pendingToastSub_ = sub;
            pendingToastPath_ = res.stats.outputPath;
            PostMessageW(hwnd_, WM_APP_SHOW_TOAST, 0, 0);
        } else if (!res.stats.errorMsg.empty()) {
            pendingToastTitle_ = L"录屏失败";
            pendingToastSub_ = res.stats.errorMsg;
            pendingToastPath_.clear();
            PostMessageW(hwnd_, WM_APP_SHOW_TOAST, 0, 0);
        }
    });
}

void TrayApp::OpenOutputDir() {
    std::wstring dir = (cfg_.autoSaveCopy && !cfg_.saveDir.empty()) ? cfg_.saveDir : GetCacheDir();
    EnsureDirectory(dir);
    ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOW);
}

void TrayApp::OpenSettings() {
    settingsWindow_.Show(hwnd_, cfg_, [this](const AppConfig& newCfg, bool autoStart) {
        cfg_ = newCfg;
        SaveConfig(cfg_);
        SetAutoStartEnabled(autoStart);
        ApplyHotkeys(true);
        toast_.Show(L"设置已保存", L"新快捷键与录屏参数已立即生效");
    });
}

void TrayApp::PruneCacheDir() {
    std::wstring dir = GetCacheDir();
    std::wstring pattern = dir + L"\\QuickSnap_*.gif";

    struct Entry {
        std::wstring path;
        FILETIME mtime{};
    };
    std::vector<Entry> files;

    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            files.push_back({ dir + L"\\" + fd.cFileName, fd.ftLastWriteTime });
        }
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);

    if (static_cast<int>(files.size()) <= cfg_.cacheMaxFiles) return;
    std::sort(files.begin(), files.end(), [](const Entry& a, const Entry& b) {
        return CompareFileTime(&a.mtime, &b.mtime) < 0;
    });
    size_t toDelete = files.size() - static_cast<size_t>(cfg_.cacheMaxFiles);
    for (size_t i = 0; i < toDelete; ++i) {
        DeleteFileW(files[i].path.c_str());
    }
}

LRESULT CALLBACK TrayApp::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    TrayApp* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<TrayApp*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<TrayApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT TrayApp::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
        AddTrayIcon();
        return 0;
    }
    if (notifyRunningMsg_ != 0 && msg == notifyRunningMsg_) {
        std::wstring sub = L"截屏 " + HotkeyToString(cfg_.hkScreenshot)
                         + L" / 录屏 " + HotkeyToString(cfg_.hkRecordGif);
        toast_.Show(L"QuickSnap 已在托盘运行", sub);
        return 0;
    }

    switch (msg) {
        case WM_TRAYICON:
            if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
                ShowContextMenu();
            } else if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) {
                TriggerScreenshot();
            }
            return 0;
        case WM_HOTKEY:
            switch (static_cast<int>(wp)) {
                case HK_SCREENSHOT: TriggerScreenshot(); break;
                case HK_RECORD_GIF: TriggerRecordGif(); break;
                case HK_FULLSCREEN: TriggerFullscreenCopy(); break;
            }
            return 0;
        case WM_APP_RECORD_FINISHED:
            recordOverlay_.CompleteFinishOnUiThread(reinterpret_cast<RecordOverlayResult*>(lp));
            return 0;
        case WM_APP_SHOW_TOAST:
            toast_.Show(pendingToastTitle_, pendingToastSub_, pendingToastPath_);
            return 0;
        case WM_APP_PAUSE_HOTKEYS:
            hotkeys_.UnregisterAll(hwnd_);
            return 0;
        case WM_APP_RESUME_HOTKEYS:
            ApplyHotkeys(false);
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDM_SCREENSHOT: TriggerScreenshot(); break;
                case IDM_RECORD_GIF: TriggerRecordGif(); break;
                case IDM_FULLSCREEN: TriggerFullscreenCopy(); break;
                case IDM_OPEN_DIR:   OpenOutputDir(); break;
                case IDM_SETTINGS:   OpenSettings(); break;
                case IDM_AUTOSTART: {
                    bool next = !IsAutoStartEnabled();
                    SetAutoStartEnabled(next);
                    toast_.Show(next ? L"已开启开机自启动" : L"已关闭开机自启动",
                                next ? L"下次登录 Windows 时将静默驻留托盘" : L"已从启动项移除");
                    break;
                }
                case IDM_EXIT:
                    PostQuitMessage(0);
                    break;
            }
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace qs
