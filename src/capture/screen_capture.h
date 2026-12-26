#pragma once

#include "common/types.h"
#include <d3d11.h>
#include <dxgi1_2.h>

namespace qs {

// Captures the entire virtual desktop into BGRA pixels.
bool CaptureVirtualScreen(ImageBGRA& outImg, RectI& outBounds);

// Quick single-region capture via GDI BitBlt.
bool CaptureRegionGdi(const RectI& rect, bool includeCursor, ImageBGRA& outImg);

// Composites the current system cursor onto a captured BGRA image whose top-left is (originX, originY).
void DrawCursorOntoBGRA(ImageBGRA& img, int originX, int originY);

// Reusable high-FPS region capturer with DXGI Desktop Duplication + automatic GDI fallback.
class FastRegionCapturer {
public:
    FastRegionCapturer();
    ~FastRegionCapturer();

    FastRegionCapturer(const FastRegionCapturer&) = delete;
    FastRegionCapturer& operator=(const FastRegionCapturer&) = delete;

    bool Init(const RectI& screenRect, bool preferDxgi = true);
    void Shutdown();

    // Captures a frame. In DXGI mode, returns true with outChanged=false on WAIT_TIMEOUT.
    bool CaptureFrame(ImageBGRA& outImg, bool includeCursor, bool& outChanged, UINT timeoutMs = 40);

    bool IsUsingDxgi() const noexcept { return usingDxgi_; }
    RectI GetRect() const noexcept { return rect_; }

private:
    bool InitDxgi();
    void ShutdownDxgi();
    bool CaptureDxgi(ImageBGRA& outImg, bool& outChanged, UINT timeoutMs);

    bool InitGdi();
    void ShutdownGdi();
    bool CaptureGdi(ImageBGRA& outImg, bool& outChanged);

    RectI rect_{};
    bool usingDxgi_ = false;
    bool dxgiHasFrame_ = false;
    int dxgiReinitAttempts_ = 0;

    // DXGI / D3D11 resources
    ComPtr<ID3D11Device> d3dDevice_;
    ComPtr<ID3D11DeviceContext> d3dContext_;
    ComPtr<IDXGIOutputDuplication> duplication_;
    ComPtr<ID3D11Texture2D> stagingTex_;
    RectI outputDesktopRect_{};

    // GDI fallback reusable resources
    HDC screenDc_ = nullptr;
    HDC memDc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldObj_ = nullptr;
    void* dibBits_ = nullptr;
};

} // namespace qs
