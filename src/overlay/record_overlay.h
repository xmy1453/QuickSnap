#pragma once

#include "common/types.h"
#include "encoder/gif_encoder.h"
#include <d2d1.h>
#include <dwrite.h>
#include <functional>
#include <thread>
#include <vector>

namespace qs {

struct RecordOverlayResult {
    bool finished = false;
    bool copied = false;
    GifStats stats;
    RectI recordedRect{};
};

class RecordOverlay {
public:
    using Callback = std::function<void(const RecordOverlayResult&)>;

    RecordOverlay();
    ~RecordOverlay();

    bool StartRegionSelect(HWND appHwnd, const AppConfig& cfg, Callback onComplete);
    void TogglePause();
    void StopAndCopy();
    void Cancel();
    void CompleteFinishOnUiThread(RecordOverlayResult* res);

    bool IsSelecting() const noexcept { return pickerHwnd_ != nullptr; }
    bool IsRecording() const noexcept { return recording_; }
    bool IsActive() const noexcept { return IsSelecting() || IsRecording() || encoding_; }

    static LRESULT CALLBACK PickerWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK BorderWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK BarWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

private:
    LRESULT HandlePickerMessage(UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleBorderMessage(UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleBarMessage(UINT msg, WPARAM wp, LPARAM lp);

    bool CreatePickerResources();
    void DiscardPickerResources();
    void RenderPicker();
    void BeginRecording(const RectI& screenRect);
    void DestroyRecordingWindows();
    void FinishAsync();

    HWND appHwnd_ = nullptr;
    HWND pickerHwnd_ = nullptr;
    HWND borderHwnd_ = nullptr;
    HWND barHwnd_ = nullptr;
    HWND btnPause_ = nullptr;
    HWND btnStop_ = nullptr;
    HWND btnCancel_ = nullptr;
    HFONT barFont_ = nullptr;

    AppConfig cfg_;
    Callback onComplete_;

    ImageBGRA fullImg_;
    RectI virtualBounds_{};
    std::vector<RectI> snapRects_;

    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<ID2D1Bitmap> screenBmp_;
    ComPtr<IDWriteTextFormat> uiFont_;

    bool dragging_ = false;
    POINT dragStart_{ 0, 0 };
    RectI hoverRect_{};
    RectI selRect_{}; // overlay client coords
    D2D1_RECT_F startBtnRect_{};
    D2D1_RECT_F lastBtnRect_{};
    D2D1_RECT_F fpsBtnRect_{};
    D2D1_RECT_F cancelBtnRect_{};

    bool recording_ = false;
    bool encoding_ = false;
    float uiScale_ = 1.0f;
    float barScale_ = 1.0f;
    bool escHotkeyRegistered_ = false;
    RectI recordScreenRect_{};
    std::wstring currentOutputPath_;
    GifRecorderSession session_;
    std::thread finishThread_;
};

} // namespace qs
