#pragma once

#include "app/settings_window.h"
#include "app/toast.h"
#include "common/types.h"
#include "hotkey/hotkey_manager.h"
#include "overlay/record_overlay.h"
#include "overlay/screenshot_overlay.h"

namespace qs {

class TrayApp {
public:
    TrayApp();
    ~TrayApp();

    int Run(HINSTANCE hInst, bool minimizedStart);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    void AddTrayIcon();
    void UpdateTrayTooltip();
    void RemoveTrayIcon();
    void ShowContextMenu();
    void ApplyHotkeys(bool showWarning);
    void PruneCacheDir();

    void TriggerScreenshot();
    void TriggerFullscreenCopy();
    void TriggerRecordGif();
    void OpenOutputDir();
    void OpenSettings();

    HANDLE singleInstanceMutex_ = nullptr;
    HWND hwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;
    UINT notifyRunningMsg_ = 0;

    AppConfig cfg_;
    HotkeyManager hotkeys_;
    ScreenshotOverlay screenshotOverlay_;
    RecordOverlay recordOverlay_;
    SettingsWindow settingsWindow_;
    ToastWindow toast_;

    // Thread-safe pending notification data
    std::wstring pendingToastTitle_;
    std::wstring pendingToastSub_;
    std::wstring pendingToastPath_;
};

} // namespace qs
