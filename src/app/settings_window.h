#pragma once

#include "common/types.h"
#include <functional>

namespace qs {

class SettingsWindow {
public:
    using SaveCallback = std::function<void(const AppConfig&, bool autoStart)>;

    SettingsWindow();
    ~SettingsWindow();

    void Show(HWND ownerHwnd, const AppConfig& cfg, SaveCallback onSave);
    void Close();
    bool IsOpen() const noexcept { return hwnd_ != nullptr; }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

private:
    static LRESULT CALLBACK HotkeyEditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);

    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);
    void BuildControls();
    void ResetDefaults();
    void ApplyAndSave();
    void BrowseSaveDir();

    HWND hwnd_ = nullptr;
    HWND ownerHwnd_ = nullptr;
    HFONT font_ = nullptr;

    AppConfig editingCfg_;
    SaveCallback onSave_;

    HWND hkEditShot_ = nullptr;
    HWND hkEditRec_ = nullptr;
    HWND hkEditFull_ = nullptr;
    HWND cbFps_ = nullptr;
    HWND cbQuality_ = nullptr;
    HWND cbScale_ = nullptr;
    HWND chkCursor_ = nullptr;
    HWND editMaxDur_ = nullptr;
    HWND chkAutoStart_ = nullptr;
    HWND chkAutoSave_ = nullptr;
    HWND editSaveDir_ = nullptr;
    HWND btnBrowse_ = nullptr;
    HWND btnReset_ = nullptr;
    HWND btnSave_ = nullptr;
    HWND btnCancel_ = nullptr;
};

} // namespace qs
