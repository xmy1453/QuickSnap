#include "app/settings_window.h"
#include "common/dpi.h"
#include "config/autostart.h"
#include "hotkey/hotkey_manager.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <algorithm>

namespace qs {

namespace {

constexpr const wchar_t* kSettingsClass = L"QuickSnap_SettingsWindow";

constexpr int ID_HK_SHOT     = 6001;
constexpr int ID_HK_REC      = 6002;
constexpr int ID_HK_FULL     = 6003;
constexpr int ID_CB_FPS      = 6004;
constexpr int ID_CB_QUALITY  = 6005;
constexpr int ID_CB_SCALE    = 6006;
constexpr int ID_CHK_CURSOR  = 6007;
constexpr int ID_EDIT_MAXDUR = 6008;
constexpr int ID_CHK_START   = 6009;
constexpr int ID_CHK_SAVE    = 6010;
constexpr int ID_EDIT_DIR    = 6011;
constexpr int ID_BTN_BROWSE  = 6012;
constexpr int ID_BTN_SAVE    = 6013;
constexpr int ID_BTN_CANCEL  = 6014;
constexpr int ID_BTN_RESET   = 6015;

const int kFpsOptions[] = { 10, 15, 20, 24, 30 };
const int kScaleOptions[] = { 100, 75, 50 };

void RegisterSettingsClass() {
    static bool done = false;
    if (done) return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = SettingsWindow::WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kSettingsClass;
    RegisterClassExW(&wc);
    done = true;
}

bool IsModifierKey(UINT vk) {
    return vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
           vk == VK_MENU    || vk == VK_LMENU    || vk == VK_RMENU    ||
           vk == VK_SHIFT   || vk == VK_LSHIFT   || vk == VK_RSHIFT   ||
           vk == VK_LWIN    || vk == VK_RWIN;
}

bool IsStandaloneAllowed(UINT vk) {
    return (vk >= VK_F1 && vk <= VK_F24) || vk == VK_SNAPSHOT || vk == VK_PAUSE || vk == VK_SCROLL;
}

} // namespace

SettingsWindow::SettingsWindow() = default;
SettingsWindow::~SettingsWindow() { Close(); }

void SettingsWindow::Show(HWND ownerHwnd, const AppConfig& cfg, SaveCallback onSave) {
    ownerHwnd_ = ownerHwnd;
    editingCfg_ = cfg;
    onSave_ = std::move(onSave);

    if (hwnd_) {
        SetForegroundWindow(hwnd_);
        return;
    }

    RegisterSettingsClass();
    float s = GetWindowDpiScale(nullptr);
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT adj{ 0, 0, ScalePx(460, s), ScalePx(464, s) };
    AdjustWindowRectEx(&adj, style, FALSE, 0);
    int w = adj.right - adj.left;
    int h = adj.bottom - adj.top;

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int x = (work.left + work.right - w) / 2;
    int y = (work.top + work.bottom - h) / 2;

    hwnd_ = CreateWindowExW(
        0, kSettingsClass, L"QuickSnap 设置",
        style,
        x, y, w, h,
        nullptr, nullptr, GetModuleHandleW(nullptr), this
    );
    if (!hwnd_) return;

    // Optional dark titlebar if system uses dark mode
    BOOL useDark = FALSE;
    DWORD dataSize = sizeof(useDark);
    DWORD lightVal = 1;
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &lightVal, &dataSize) == ERROR_SUCCESS) {
        useDark = (lightVal == 0) ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd_, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &useDark, sizeof(useDark));
    }

    BuildControls();
    ShowWindow(hwnd_, SW_SHOW);
    ForceForegroundWindow(hwnd_);
}

void SettingsWindow::Close() {
    if (hwnd_) {
        if (ownerHwnd_) PostMessageW(ownerHwnd_, WM_APP_RESUME_HOTKEYS, 0, 0);
        HWND w = hwnd_;
        hwnd_ = nullptr;
        DestroyWindow(w);
    }
    if (font_) {
        DeleteObject(font_);
        font_ = nullptr;
    }
}

void SettingsWindow::BuildControls() {
    float s = GetWindowDpiScale(hwnd_);
    auto S = [s](int px) { return ScalePx(px, s); };
    HINSTANCE hInst = GetModuleHandleW(nullptr);

    font_ = CreateFontW(S(15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");

    auto MakeLabel = [&](const wchar_t* text, int x, int y, int w, int h) {
        HWND lbl = CreateWindowW(L"STATIC", text, WS_CHILD | WS_VISIBLE,
                                 S(x), S(y), S(w), S(h), hwnd_, nullptr, hInst, nullptr);
        SendMessageW(lbl, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        return lbl;
    };
    auto MakeHkEdit = [&](int id, const HotkeyBinding& hk, int y) {
        HWND ed = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", HotkeyToString(hk).c_str(),
                                  WS_CHILD | WS_VISIBLE | ES_READONLY | ES_CENTER,
                                  S(190), S(y), S(240), S(28), hwnd_,
                                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        SendMessageW(ed, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        SetWindowSubclass(ed, SettingsWindow::HotkeyEditProc, id, reinterpret_cast<DWORD_PTR>(this));
        return ed;
    };

    MakeLabel(L"全局快捷键（点击输入框后按下新组合键，Backspace 清除）", 24, 14, 420, 22);
    MakeLabel(L"区域截图：", 28, 48, 150, 24);
    hkEditShot_ = MakeHkEdit(ID_HK_SHOT, editingCfg_.hkScreenshot, 44);
    MakeLabel(L"区域录屏 (GIF)：", 28, 86, 150, 24);
    hkEditRec_ = MakeHkEdit(ID_HK_REC, editingCfg_.hkRecordGif, 82);
    MakeLabel(L"全屏截图并复制：", 28, 124, 150, 24);
    hkEditFull_ = MakeHkEdit(ID_HK_FULL, editingCfg_.hkFullscreen, 120);

    MakeLabel(L"录屏帧率 (FPS)：", 28, 174, 150, 24);
    cbFps_ = CreateWindowW(L"COMBOBOX", nullptr, WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                           S(190), S(170), S(240), S(160), hwnd_,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CB_FPS)), hInst, nullptr);
    SendMessageW(cbFps_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    int fpsSel = 1;
    for (int i = 0; i < 5; ++i) {
        std::wstring lbl = std::to_wstring(kFpsOptions[i]) + L" FPS";
        SendMessageW(cbFps_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lbl.c_str()));
        if (kFpsOptions[i] == editingCfg_.gifFps) fpsSel = i;
    }
    SendMessageW(cbFps_, CB_SETCURSEL, fpsSel, 0);

    MakeLabel(L"GIF 画质档位：", 28, 212, 150, 24);
    cbQuality_ = CreateWindowW(L"COMBOBOX", nullptr, WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                               S(190), S(208), S(240), S(120), hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CB_QUALITY)), hInst, nullptr);
    SendMessageW(cbQuality_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    SendMessageW(cbQuality_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"小体积 (快速)"));
    SendMessageW(cbQuality_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"均衡 (推荐)"));
    SendMessageW(cbQuality_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"高画质 (抖动优化)"));
    SendMessageW(cbQuality_, CB_SETCURSEL, std::clamp(editingCfg_.gifQuality, 0, 2), 0);

    MakeLabel(L"录屏尺寸缩放：", 28, 250, 150, 24);
    cbScale_ = CreateWindowW(L"COMBOBOX", nullptr, WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                             S(190), S(246), S(240), S(120), hwnd_,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CB_SCALE)), hInst, nullptr);
    SendMessageW(cbScale_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    SendMessageW(cbScale_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"100% 原尺寸"));
    SendMessageW(cbScale_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"75%"));
    SendMessageW(cbScale_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"50%"));
    int scaleSel = 0;
    for (int i = 0; i < 3; ++i) {
        if (kScaleOptions[i] == editingCfg_.gifScalePercent) scaleSel = i;
    }
    SendMessageW(cbScale_, CB_SETCURSEL, scaleSel, 0);

    MakeLabel(L"最长录制秒数：", 28, 288, 150, 24);
    editMaxDur_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", std::to_wstring(editingCfg_.gifMaxDurationSec).c_str(),
                                  WS_CHILD | WS_VISIBLE | ES_NUMBER,
                                  S(190), S(284), S(90), S(26), hwnd_,
                                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EDIT_MAXDUR)), hInst, nullptr);
    SendMessageW(editMaxDur_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);

    chkCursor_ = CreateWindowW(L"BUTTON", L"录屏包含鼠标指针", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                               S(294), S(286), S(150), S(24), hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CHK_CURSOR)), hInst, nullptr);
    SendMessageW(chkCursor_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    SendMessageW(chkCursor_, BM_SETCHECK, editingCfg_.captureCursor ? BST_CHECKED : BST_UNCHECKED, 0);

    chkAutoStart_ = CreateWindowW(L"BUTTON", L"开机自动启动（静默驻留托盘）", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                  S(28), S(326), S(320), S(24), hwnd_,
                                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CHK_START)), hInst, nullptr);
    SendMessageW(chkAutoStart_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    SendMessageW(chkAutoStart_, BM_SETCHECK, IsAutoStartEnabled() ? BST_CHECKED : BST_UNCHECKED, 0);

    chkAutoSave_ = CreateWindowW(L"BUTTON", L"复制同时自动保存副本到目录：", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                 S(28), S(356), S(320), S(24), hwnd_,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CHK_SAVE)), hInst, nullptr);
    SendMessageW(chkAutoSave_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    SendMessageW(chkAutoSave_, BM_SETCHECK, editingCfg_.autoSaveCopy ? BST_CHECKED : BST_UNCHECKED, 0);

    editSaveDir_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", editingCfg_.saveDir.c_str(),
                                   WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                   S(28), S(384), S(330), S(26), hwnd_,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EDIT_DIR)), hInst, nullptr);
    SendMessageW(editSaveDir_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);

    btnBrowse_ = CreateWindowW(L"BUTTON", L"浏览...", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                               S(366), S(383), S(68), S(28), hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_BROWSE)), hInst, nullptr);
    SendMessageW(btnBrowse_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);

    btnReset_ = CreateWindowW(L"BUTTON", L"恢复默认", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                              S(28), S(416), S(92), S(30), hwnd_,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_RESET)), hInst, nullptr);
    SendMessageW(btnReset_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);

    btnSave_ = CreateWindowW(L"BUTTON", L"保存并生效", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                             S(230), S(416), S(110), S(30), hwnd_,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_SAVE)), hInst, nullptr);
    SendMessageW(btnSave_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);

    btnCancel_ = CreateWindowW(L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                               S(350), S(416), S(84), S(30), hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_CANCEL)), hInst, nullptr);
    SendMessageW(btnCancel_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
}

LRESULT CALLBACK SettingsWindow::HotkeyEditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                                UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    auto* self = reinterpret_cast<SettingsWindow*>(dwRefData);
    HotkeyBinding* target = nullptr;
    if (uIdSubclass == ID_HK_SHOT) target = &self->editingCfg_.hkScreenshot;
    else if (uIdSubclass == ID_HK_REC) target = &self->editingCfg_.hkRecordGif;
    else if (uIdSubclass == ID_HK_FULL) target = &self->editingCfg_.hkFullscreen;

    switch (msg) {
        case WM_SETFOCUS:
            if (self->ownerHwnd_) PostMessageW(self->ownerHwnd_, WM_APP_PAUSE_HOTKEYS, 0, 0);
            SetWindowTextW(hwnd, L"请按下新快捷键...");
            break;
        case WM_KILLFOCUS:
            if (target) SetWindowTextW(hwnd, HotkeyToString(*target).c_str());
            if (self->ownerHwnd_) PostMessageW(self->ownerHwnd_, WM_APP_RESUME_HOTKEYS, 0, 0);
            break;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            UINT vk = static_cast<UINT>(wp);
            if (vk == VK_ESCAPE) {
                if (target) SetWindowTextW(hwnd, HotkeyToString(*target).c_str());
                SetFocus(self->hwnd_);
                return 0;
            }
            if (vk == VK_BACK || vk == VK_DELETE) {
                if (target) {
                    *target = HotkeyBinding{ 0, 0, false };
                    SetWindowTextW(hwnd, HotkeyToString(*target).c_str());
                }
                return 0;
            }
            if (IsModifierKey(vk)) return 0;

            UINT mods = 0;
            if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
            if (GetKeyState(VK_MENU) & 0x8000)    mods |= MOD_ALT;
            if (GetKeyState(VK_SHIFT) & 0x8000)   mods |= MOD_SHIFT;
            if ((GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000)) mods |= MOD_WIN;

            if (mods == 0 && !IsStandaloneAllowed(vk)) {
                return 0; // Require modifier for normal letter/digit keys
            }
            if (target) {
                *target = HotkeyBinding{ mods, vk, true };
                SetWindowTextW(hwnd, HotkeyToString(*target).c_str());
            }
            return 0;
        }
        case WM_CHAR:
        case WM_SYSCHAR:
            return 0;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void SettingsWindow::BrowseSaveDir() {
    BROWSEINFOW bi{};
    bi.hwndOwner = hwnd_;
    bi.lpszTitle = L"选择截图与录屏自动保存目录";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t path[MAX_PATH] = {};
        if (SHGetPathFromIDListW(pidl, path)) {
            SetWindowTextW(editSaveDir_, path);
        }
        CoTaskMemFree(pidl);
    }
}

void SettingsWindow::ResetDefaults() {
    AppConfig def;
    def.saveDir = GetDefaultSaveDir();
    editingCfg_.hkScreenshot = def.hkScreenshot;
    editingCfg_.hkRecordGif = def.hkRecordGif;
    editingCfg_.hkFullscreen = def.hkFullscreen;
    editingCfg_.gifFps = def.gifFps;
    editingCfg_.gifQuality = def.gifQuality;
    editingCfg_.gifScalePercent = def.gifScalePercent;
    editingCfg_.gifMaxDurationSec = def.gifMaxDurationSec;
    editingCfg_.captureCursor = def.captureCursor;
    editingCfg_.autoSaveCopy = def.autoSaveCopy;
    editingCfg_.saveDir = def.saveDir;

    SetWindowTextW(hkEditShot_, HotkeyToString(editingCfg_.hkScreenshot).c_str());
    SetWindowTextW(hkEditRec_, HotkeyToString(editingCfg_.hkRecordGif).c_str());
    SetWindowTextW(hkEditFull_, HotkeyToString(editingCfg_.hkFullscreen).c_str());
    SendMessageW(cbFps_, CB_SETCURSEL, 1, 0);
    SendMessageW(cbQuality_, CB_SETCURSEL, 1, 0);
    SendMessageW(cbScale_, CB_SETCURSEL, 0, 0);
    SetWindowTextW(editMaxDur_, std::to_wstring(editingCfg_.gifMaxDurationSec).c_str());
    SendMessageW(chkCursor_, BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(chkAutoSave_, BM_SETCHECK, BST_UNCHECKED, 0);
    SetWindowTextW(editSaveDir_, editingCfg_.saveDir.c_str());
}

void SettingsWindow::ApplyAndSave() {
    int fpsIdx = static_cast<int>(SendMessageW(cbFps_, CB_GETCURSEL, 0, 0));
    if (fpsIdx >= 0 && fpsIdx < 5) editingCfg_.gifFps = kFpsOptions[fpsIdx];

    int qIdx = static_cast<int>(SendMessageW(cbQuality_, CB_GETCURSEL, 0, 0));
    editingCfg_.gifQuality = std::clamp(qIdx, 0, 2);

    int scIdx = static_cast<int>(SendMessageW(cbScale_, CB_GETCURSEL, 0, 0));
    if (scIdx >= 0 && scIdx < 3) editingCfg_.gifScalePercent = kScaleOptions[scIdx];

    wchar_t durBuf[32] = {};
    GetWindowTextW(editMaxDur_, durBuf, 32);
    editingCfg_.gifMaxDurationSec = std::clamp(_wtoi(durBuf), 5, 600);

    editingCfg_.captureCursor = (SendMessageW(chkCursor_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    editingCfg_.autoSaveCopy = (SendMessageW(chkAutoSave_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool autoStart = (SendMessageW(chkAutoStart_, BM_GETCHECK, 0, 0) == BST_CHECKED);

    wchar_t dirBuf[MAX_PATH] = {};
    GetWindowTextW(editSaveDir_, dirBuf, MAX_PATH);
    if (dirBuf[0] != L'\0') editingCfg_.saveDir = dirBuf;

    auto cb = std::move(onSave_);
    AppConfig saved = editingCfg_;
    Close();
    if (cb) cb(saved, autoStart);
}

LRESULT CALLBACK SettingsWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    SettingsWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT SettingsWindow::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case ID_BTN_BROWSE: BrowseSaveDir(); return 0;
                case ID_BTN_RESET:  ResetDefaults(); return 0;
                case ID_BTN_SAVE:   ApplyAndSave(); return 0;
                case ID_BTN_CANCEL: Close(); return 0;
            }
            break;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                Close();
                return 0;
            }
            break;
        case WM_CLOSE:
            Close();
            return 0;
        case WM_NCDESTROY:
            hwnd_ = nullptr;
            break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace qs
