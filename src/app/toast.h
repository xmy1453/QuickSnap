#pragma once

#include "common/types.h"
#include <string>

namespace qs {

class ToastWindow {
public:
    ToastWindow();
    ~ToastWindow();

    void Show(const std::wstring& title, const std::wstring& subtitle, const std::wstring& clickSelectPath = L"");
    void Hide();

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

private:
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    HWND hwnd_ = nullptr;
    HFONT titleFont_ = nullptr;
    HFONT subFont_ = nullptr;
    std::wstring title_;
    std::wstring subtitle_;
    std::wstring clickPath_;
    BYTE alpha_ = 240;
    float scale_ = 1.0f;
    bool fading_ = false;
};

} // namespace qs
