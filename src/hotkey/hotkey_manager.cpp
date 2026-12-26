#include "hotkey/hotkey_manager.h"

#include <cwctype>
#include <sstream>

namespace qs {

namespace {

std::wstring VkToName(UINT vk) {
    if (vk == 0) return {};
    if (vk >= 'A' && vk <= 'Z') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= '0' && vk <= '9') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) {
        return L"F" + std::to_wstring(vk - VK_F1 + 1);
    }
    switch (vk) {
        case VK_SNAPSHOT: return L"PrintScreen";
        case VK_SPACE:    return L"Space";
        case VK_TAB:      return L"Tab";
        case VK_RETURN:   return L"Enter";
        case VK_BACK:     return L"Backspace";
        case VK_INSERT:   return L"Insert";
        case VK_DELETE:   return L"Delete";
        case VK_HOME:     return L"Home";
        case VK_END:      return L"End";
        case VK_PRIOR:    return L"PageUp";
        case VK_NEXT:     return L"PageDown";
        case VK_PAUSE:    return L"Pause";
        case VK_SCROLL:   return L"ScrollLock";
        case VK_OEM_3:    return L"`";
        case VK_OEM_MINUS: return L"-";
        case VK_OEM_PLUS:  return L"=";
        case VK_OEM_4:    return L"[";
        case VK_OEM_6:    return L"]";
        case VK_OEM_5:    return L"\\";
        case VK_OEM_1:    return L";";
        case VK_OEM_7:    return L"'";
        case VK_OEM_COMMA:  return L",";
        case VK_OEM_PERIOD: return L".";
        case VK_OEM_2:    return L"/";
        default: break;
    }
    UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    if (scan != 0) {
        wchar_t name[64] = {};
        if (GetKeyNameTextW(static_cast<LONG>(scan << 16), name, 64) > 0) {
            return name;
        }
    }
    wchar_t buf[32];
    swprintf_s(buf, L"VK_%u", vk);
    return buf;
}

UINT NameToVk(const std::wstring& token) {
    if (token.empty()) return 0;
    std::wstring lower = token;
    for (auto& ch : lower) ch = static_cast<wchar_t>(std::towlower(ch));

    if (lower.size() == 1) {
        wchar_t c = lower[0];
        if (c >= L'a' && c <= L'z') return static_cast<UINT>(c - L'a' + 'A');
        if (c >= L'0' && c <= L'9') return static_cast<UINT>(c);
        switch (c) {
            case L'`': return VK_OEM_3;
            case L'-': return VK_OEM_MINUS;
            case L'=': return VK_OEM_PLUS;
            case L'[': return VK_OEM_4;
            case L']': return VK_OEM_6;
            case L'\\': return VK_OEM_5;
            case L';': return VK_OEM_1;
            case L'\'': return VK_OEM_7;
            case L',': return VK_OEM_COMMA;
            case L'.': return VK_OEM_PERIOD;
            case L'/': return VK_OEM_2;
            default: return 0;
        }
    }

    if (lower[0] == L'f' && lower.size() >= 2 && lower.size() <= 3) {
        int num = _wtoi(lower.c_str() + 1);
        if (num >= 1 && num <= 24) return static_cast<UINT>(VK_F1 + num - 1);
    }

    if (lower == L"printscreen" || lower == L"prtsc" || lower == L"snapshot") return VK_SNAPSHOT;
    if (lower == L"space") return VK_SPACE;
    if (lower == L"tab") return VK_TAB;
    if (lower == L"enter" || lower == L"return") return VK_RETURN;
    if (lower == L"backspace" || lower == L"back") return VK_BACK;
    if (lower == L"insert" || lower == L"ins") return VK_INSERT;
    if (lower == L"delete" || lower == L"del") return VK_DELETE;
    if (lower == L"home") return VK_HOME;
    if (lower == L"end") return VK_END;
    if (lower == L"pageup" || lower == L"pgup") return VK_PRIOR;
    if (lower == L"pagedown" || lower == L"pgdn") return VK_NEXT;
    if (lower == L"pause") return VK_PAUSE;
    if (lower == L"scrolllock") return VK_SCROLL;
    if (lower.rfind(L"vk_", 0) == 0) {
        return static_cast<UINT>(_wtoi(lower.c_str() + 3));
    }
    return 0;
}

std::wstring Trim(const std::wstring& s) {
    size_t a = 0;
    while (a < s.size() && std::iswspace(s[a])) ++a;
    size_t b = s.size();
    while (b > a && std::iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

} // namespace

std::wstring HotkeyToString(const HotkeyBinding& hk) {
    if (!hk.enabled || hk.vk == 0) return L"未启用";
    std::wstring s;
    if (hk.modifiers & MOD_CONTROL) s += L"Ctrl+";
    if (hk.modifiers & MOD_ALT)     s += L"Alt+";
    if (hk.modifiers & MOD_SHIFT)   s += L"Shift+";
    if (hk.modifiers & MOD_WIN)     s += L"Win+";
    s += VkToName(hk.vk);
    return s;
}

bool StringToHotkey(const std::wstring& str, HotkeyBinding& out) {
    HotkeyBinding hk{ 0, 0, true };
    std::wstring trimmed = Trim(str);
    if (trimmed.empty() || trimmed == L"未启用" || trimmed == L"None") {
        hk.enabled = false;
        out = hk;
        return true;
    }

    size_t start = 0;
    while (start <= trimmed.size()) {
        size_t plus = trimmed.find(L'+', start);
        std::wstring tok = Trim(plus == std::wstring::npos ? trimmed.substr(start) : trimmed.substr(start, plus - start));
        if (!tok.empty()) {
            std::wstring lower = tok;
            for (auto& ch : lower) ch = static_cast<wchar_t>(std::towlower(ch));
            if (lower == L"ctrl" || lower == L"control") hk.modifiers |= MOD_CONTROL;
            else if (lower == L"alt") hk.modifiers |= MOD_ALT;
            else if (lower == L"shift") hk.modifiers |= MOD_SHIFT;
            else if (lower == L"win" || lower == L"meta" || lower == L"super") hk.modifiers |= MOD_WIN;
            else {
                UINT vk = NameToVk(tok);
                if (vk == 0) return false;
                hk.vk = vk;
            }
        }
        if (plus == std::wstring::npos) break;
        start = plus + 1;
    }

    if (hk.vk == 0) return false;
    out = hk;
    return true;
}

bool HotkeyManager::RegisterOne(HWND hwnd, int id, const HotkeyBinding& hk) {
    if (!hk.enabled || hk.vk == 0) return true;
    UINT mods = hk.modifiers | MOD_NOREPEAT;
    return RegisterHotKey(hwnd, id, mods, hk.vk) != FALSE;
}

bool HotkeyManager::Apply(HWND hwnd, const AppConfig& cfg, std::vector<std::wstring>& failedNames) {
    failedNames.clear();
    UnregisterAll(hwnd);
    if (!hwnd) return false;

    if (!RegisterOne(hwnd, HK_SCREENSHOT, cfg.hkScreenshot)) {
        failedNames.push_back(L"区域截图 (" + HotkeyToString(cfg.hkScreenshot) + L")");
    }
    if (!RegisterOne(hwnd, HK_RECORD_GIF, cfg.hkRecordGif)) {
        failedNames.push_back(L"区域录屏 (" + HotkeyToString(cfg.hkRecordGif) + L")");
    }
    if (!RegisterOne(hwnd, HK_FULLSCREEN, cfg.hkFullscreen)) {
        failedNames.push_back(L"全屏截图 (" + HotkeyToString(cfg.hkFullscreen) + L")");
    }
    return failedNames.empty();
}

void HotkeyManager::UnregisterAll(HWND hwnd) {
    if (!hwnd) return;
    UnregisterHotKey(hwnd, HK_SCREENSHOT);
    UnregisterHotKey(hwnd, HK_RECORD_GIF);
    UnregisterHotKey(hwnd, HK_FULLSCREEN);
}

} // namespace qs
