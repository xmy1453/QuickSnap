#pragma once

#include "common/types.h"
#include "overlay/annotations.h"
#include <d2d1.h>
#include <dwrite.h>
#include <functional>
#include <vector>

namespace qs {

struct ScreenshotResult {
    bool copied = false;
    bool saved = false;
    bool colorCopied = false;
    std::wstring savedPath;
    std::wstring copiedColor;
    int width = 0;
    int height = 0;
};

class ScreenshotOverlay {
public:
    using Callback = std::function<void(const ScreenshotResult&)>;

    ScreenshotOverlay();
    ~ScreenshotOverlay();

    bool Start(HWND appHwnd, const AppConfig& cfg, Callback onComplete);
    void Cancel();
    bool IsActive() const noexcept { return hwnd_ != nullptr; }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK TextEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);

private:
    enum class Mode {
        Hovering,
        DraggingSelection,
        Selected,
        MovingSelection,
        ResizingSelection,
        DrawingAnnotation,
        EditingText
    };

    enum class ActionId {
        None = 0,
        ToolRect,
        ToolEllipse,
        ToolArrow,
        ToolPen,
        ToolMosaic,
        ToolText,
        Undo,
        Redo,
        Save,
        Copy,
        Cancel
    };

    struct ToolbarBtn {
        ActionId id = ActionId::None;
        D2D1_RECT_F rect{};
        std::wstring label;
    };

    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    bool CreateRenderResources();
    void DiscardRenderResources();
    void Render();
    void DrawMagnifier(ID2D1RenderTarget* rt, int mx, int my);
    void DrawSelectionHandlesAndBadge(ID2D1RenderTarget* rt);
    void DrawToolbar(ID2D1RenderTarget* rt);
    void UpdateToolbarLayout();

    int HitTestResizeHandle(int x, int y) const;
    ActionId HitTestToolbar(int x, int y) const;
    int HitTestColorSwatch(int x, int y) const;
    int HitTestStrokeWidth(int x, int y) const;
    void HandleToolbarAction(ActionId id);
    void UpdateCursor(int x, int y);

    void StartTextEditor(int imgX, int imgY);
    void CommitTextEditor(bool accept);
    void FinishCopy();
    void FinishSaveAs();
    void CloseOverlay(const ScreenshotResult& result);

    HWND hwnd_ = nullptr;
    HWND appHwnd_ = nullptr;
    HWND textEdit_ = nullptr;
    HFONT textFont_ = nullptr;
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
    ComPtr<IDWriteTextFormat> smallFont_;

    Mode mode_ = Mode::Hovering;
    ToolType activeTool_ = ToolType::None;
    int colorIndex_ = 0;
    int strokeIndex_ = 1;

    POINT cursorPt_{ 0, 0 }; // overlay client coords
    POINT dragStart_{ 0, 0 };
    RectI hoverRect_{};     // overlay client coords
    RectI selRect_{};       // overlay client coords
    RectI selBeforeDrag_{};
    int resizeHandle_ = -1; // 0..7

    AnnotationDocument doc_;
    AnnotationItem previewItem_;
    POINT textOrigin_{ 0, 0 };

    std::vector<ToolbarBtn> toolbarBtns_;
    D2D1_RECT_F toolbarRect_{};
    D2D1_RECT_F subBarRect_{};
    std::vector<D2D1_RECT_F> swatchRects_;
    std::vector<D2D1_RECT_F> strokeRects_;
    ActionId hoveredBtn_ = ActionId::None;
    float uiScale_ = 1.0f;
    bool escHotkeyRegistered_ = false;
    bool closing_ = false;
};

} // namespace qs
