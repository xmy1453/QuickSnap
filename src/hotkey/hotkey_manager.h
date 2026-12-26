#pragma once

#include "common/types.h"
#include <string>
#include <vector>

namespace qs {

enum HotkeyId : int {
    HK_SCREENSHOT = 1,
    HK_RECORD_GIF = 2,
    HK_FULLSCREEN = 3
};

std::wstring HotkeyToString(const HotkeyBinding& hk);
bool StringToHotkey(const std::wstring& str, HotkeyBinding& out);

class HotkeyManager {
public:
    HotkeyManager() = default;
    ~HotkeyManager() = default;

    bool Apply(HWND hwnd, const AppConfig& cfg, std::vector<std::wstring>& failedNames);
    void UnregisterAll(HWND hwnd);

private:
    bool RegisterOne(HWND hwnd, int id, const HotkeyBinding& hk);
};

} // namespace qs
