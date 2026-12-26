#include "capture/screen_capture.h"
#include "common/dpi.h"

#include <cstring>
#include <vector>

namespace qs {

namespace {

bool CopyDibSectionToBGRA(void* dibBits, int w, int h, ImageBGRA& outImg) {
    if (!dibBits || w <= 0 || h <= 0) return false;
    outImg.resize(w, h);
    const size_t bytes = static_cast<size_t>(w) * h * 4;
    std::memcpy(outImg.pixels.data(), dibBits, bytes);
    // Ensure opaque alpha channel (GDI BitBlt can leave alpha 0 on some windows)
    uint8_t* p = outImg.pixels.data();
    for (size_t i = 3; i < bytes; i += 4) {
        p[i] = 255;
    }
    return true;
}

} // namespace

void DrawCursorOntoBGRA(ImageBGRA& img, int originX, int originY) {
    if (img.empty()) return;

    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return;

    ICONINFO ii{};
    if (!GetIconInfo(ci.hCursor, &ii)) return;

    int drawX = ci.ptScreenPos.x - static_cast<int>(ii.xHotspot) - originX;
    int drawY = ci.ptScreenPos.y - static_cast<int>(ii.yHotspot) - originY;

    BITMAP bm{};
    int cw = 32, ch = 32;
    if (ii.hbmColor && GetObjectW(ii.hbmColor, sizeof(bm), &bm)) {
        cw = bm.bmWidth;
        ch = bm.bmHeight;
    } else if (ii.hbmMask && GetObjectW(ii.hbmMask, sizeof(bm), &bm)) {
        cw = bm.bmWidth;
        ch = bm.bmHeight / 2;
    }

    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);

    if (cw <= 0 || ch <= 0 || drawX + cw <= 0 || drawY + ch <= 0 || drawX >= img.width || drawY >= img.height) {
        return;
    }

    // Clip to image bounds
    int dstX = std::max(0, drawX);
    int dstY = std::max(0, drawY);
    int dstR = std::min(img.width, drawX + cw);
    int dstB = std::min(img.height, drawY + ch);
    int copyW = dstR - dstX;
    int copyH = dstB - dstY;
    if (copyW <= 0 || copyH <= 0) return;

    HDC hdc = CreateCompatibleDC(nullptr);
    if (!hdc) return;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = copyW;
    bmi.bmiHeader.biHeight = -copyH; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hBmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (hBmp && bits) {
        HGDIOBJ old = SelectObject(hdc, hBmp);
        // Copy background patch into DIB so XOR/masked cursors blend accurately
        uint8_t* dstBits = static_cast<uint8_t*>(bits);
        for (int y = 0; y < copyH; ++y) {
            const uint8_t* srcRow = img.pixels.data() + static_cast<size_t>(dstY + y) * img.stride() + static_cast<size_t>(dstX) * 4;
            std::memcpy(dstBits + static_cast<size_t>(y) * copyW * 4, srcRow, static_cast<size_t>(copyW) * 4);
        }

        DrawIconEx(hdc, drawX - dstX, drawY - dstY, ci.hCursor, cw, ch, 0, nullptr, DI_NORMAL);
        GdiFlush();

        for (int y = 0; y < copyH; ++y) {
            uint8_t* dstRow = img.pixels.data() + static_cast<size_t>(dstY + y) * img.stride() + static_cast<size_t>(dstX) * 4;
            const uint8_t* srcRow = dstBits + static_cast<size_t>(y) * copyW * 4;
            std::memcpy(dstRow, srcRow, static_cast<size_t>(copyW) * 4);
            for (int x = 0; x < copyW; ++x) {
                dstRow[x * 4 + 3] = 255;
            }
        }
        SelectObject(hdc, old);
        DeleteObject(hBmp);
    }
    DeleteDC(hdc);
}

bool CaptureVirtualScreen(ImageBGRA& outImg, RectI& outBounds) {
    outBounds = GetVirtualScreenRect();
    return CaptureRegionGdi(outBounds, false, outImg);
}

bool CaptureRegionGdi(const RectI& rect, bool includeCursor, ImageBGRA& outImg) {
    RectI r = rect.normalized();
    if (r.empty()) return false;

    HDC screenDc = GetDC(nullptr);
    if (!screenDc) return false;

    HDC memDc = CreateCompatibleDC(screenDc);
    if (!memDc) {
        ReleaseDC(nullptr, screenDc);
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = r.w;
    bmi.bmiHeader.biHeight = -r.h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hBmp = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hBmp || !bits) {
        if (hBmp) DeleteObject(hBmp);
        DeleteDC(memDc);
        ReleaseDC(nullptr, screenDc);
        return false;
    }

    HGDIOBJ old = SelectObject(memDc, hBmp);
    BOOL ok = BitBlt(memDc, 0, 0, r.w, r.h, screenDc, r.x, r.y, SRCCOPY | CAPTUREBLT);
    GdiFlush();

    bool copied = false;
    if (ok) {
        copied = CopyDibSectionToBGRA(bits, r.w, r.h, outImg);
        if (copied && includeCursor) {
            DrawCursorOntoBGRA(outImg, r.x, r.y);
        }
    }

    SelectObject(memDc, old);
    DeleteObject(hBmp);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
    return copied;
}

FastRegionCapturer::FastRegionCapturer() = default;
FastRegionCapturer::~FastRegionCapturer() { Shutdown(); }

bool FastRegionCapturer::Init(const RectI& screenRect, bool preferDxgi) {
    Shutdown();
    rect_ = screenRect.normalized();
    if (rect_.empty()) return false;

    dxgiReinitAttempts_ = 0;
    dxgiHasFrame_ = false;

    if (preferDxgi && InitDxgi()) {
        usingDxgi_ = true;
        return true;
    }
    ShutdownDxgi();
    usingDxgi_ = false;
    return InitGdi();
}

void FastRegionCapturer::Shutdown() {
    ShutdownDxgi();
    ShutdownGdi();
    usingDxgi_ = false;
    dxgiHasFrame_ = false;
}

bool FastRegionCapturer::InitDxgi() {
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL featureLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };
    D3D_FEATURE_LEVEL outLevel{};
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        featureLevels, static_cast<UINT>(sizeof(featureLevels) / sizeof(featureLevels[0])),
        D3D11_SDK_VERSION, d3dDevice_.ReleaseAndGetAddressOf(),
        &outLevel, d3dContext_.ReleaseAndGetAddressOf()
    );
    if (FAILED(hr)) return false;

    ComPtr<IDXGIDevice> dxgiDevice;
    hr = d3dDevice_->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(dxgiDevice.ReleaseAndGetAddressOf()));
    if (FAILED(hr)) return false;

    ComPtr<IDXGIAdapter> adapter;
    hr = dxgiDevice->GetAdapter(adapter.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return false;

    ComPtr<IDXGIOutput> targetOutput;
    DXGI_OUTPUT_DESC targetDesc{};
    for (UINT i = 0; ; ++i) {
        ComPtr<IDXGIOutput> out;
        if (adapter->EnumOutputs(i, out.ReleaseAndGetAddressOf()) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_OUTPUT_DESC desc{};
        if (FAILED(out->GetDesc(&desc))) continue;
        RectI monRect = RectI::fromRECT(desc.DesktopCoordinates);
        if (rect_.x >= monRect.x && rect_.y >= monRect.y &&
            rect_.right() <= monRect.right() && rect_.bottom() <= monRect.bottom()) {
            targetOutput = out;
            targetDesc = desc;
            break;
        }
    }
    // If rect spans multiple monitors or wasn't found inside one output, fall back to GDI.
    if (!targetOutput) return false;

    outputDesktopRect_ = RectI::fromRECT(targetDesc.DesktopCoordinates);

    ComPtr<IDXGIOutput1> output1;
    hr = targetOutput->QueryInterface(__uuidof(IDXGIOutput1), reinterpret_cast<void**>(output1.ReleaseAndGetAddressOf()));
    if (FAILED(hr)) return false;

    hr = output1->DuplicateOutput(d3dDevice_.Get(), duplication_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return false;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(rect_.w);
    td.Height = static_cast<UINT>(rect_.h);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    hr = d3dDevice_->CreateTexture2D(&td, nullptr, stagingTex_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return false;

    return true;
}

void FastRegionCapturer::ShutdownDxgi() {
    stagingTex_.Reset();
    duplication_.Reset();
    d3dContext_.Reset();
    d3dDevice_.Reset();
}

bool FastRegionCapturer::CaptureDxgi(ImageBGRA& outImg, bool& outChanged, UINT timeoutMs) {
    outChanged = false;
    if (!duplication_ || !d3dContext_ || !stagingTex_) return false;

    DXGI_OUTDUPL_FRAME_INFO frameInfo{};
    ComPtr<IDXGIResource> desktopRes;
    HRESULT hr = duplication_->AcquireNextFrame(timeoutMs, &frameInfo, desktopRes.ReleaseAndGetAddressOf());

    if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
        if (!dxgiHasFrame_) {
            // Very first call timed out before any desktop change: capture one GDI frame so output isn't blank.
            return false;
        }
        outChanged = false;
        return true;
    }

    if (FAILED(hr)) {
        return false;
    }

    ComPtr<ID3D11Texture2D> desktopTex;
    hr = desktopRes->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(desktopTex.ReleaseAndGetAddressOf()));
    if (FAILED(hr)) {
        duplication_->ReleaseFrame();
        return false;
    }

    D3D11_BOX box{};
    box.left = static_cast<UINT>(rect_.x - outputDesktopRect_.x);
    box.top = static_cast<UINT>(rect_.y - outputDesktopRect_.y);
    box.front = 0;
    box.right = box.left + static_cast<UINT>(rect_.w);
    box.bottom = box.top + static_cast<UINT>(rect_.h);
    box.back = 1;

    d3dContext_->CopySubresourceRegion(stagingTex_.Get(), 0, 0, 0, 0, desktopTex.Get(), 0, &box);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = d3dContext_->Map(stagingTex_.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        duplication_->ReleaseFrame();
        return false;
    }

    outImg.resize(rect_.w, rect_.h);
    const size_t rowBytes = static_cast<size_t>(rect_.w) * 4;
    const uint8_t* src = static_cast<const uint8_t*>(mapped.pData);
    uint8_t* dst = outImg.pixels.data();
    for (int y = 0; y < rect_.h; ++y) {
        std::memcpy(dst + y * rowBytes, src + y * mapped.RowPitch, rowBytes);
        uint8_t* row = dst + y * rowBytes;
        for (int x = 0; x < rect_.w; ++x) {
            row[x * 4 + 3] = 255;
        }
    }

    d3dContext_->Unmap(stagingTex_.Get(), 0);
    duplication_->ReleaseFrame();

    dxgiHasFrame_ = true;
    outChanged = true;
    return true;
}

bool FastRegionCapturer::InitGdi() {
    ShutdownGdi();
    screenDc_ = GetDC(nullptr);
    if (!screenDc_) return false;

    memDc_ = CreateCompatibleDC(screenDc_);
    if (!memDc_) {
        ReleaseDC(nullptr, screenDc_);
        screenDc_ = nullptr;
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = rect_.w;
    bmi.bmiHeader.biHeight = -rect_.h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    dib_ = CreateDIBSection(screenDc_, &bmi, DIB_RGB_COLORS, &dibBits_, nullptr, 0);
    if (!dib_ || !dibBits_) {
        ShutdownGdi();
        return false;
    }
    oldObj_ = SelectObject(memDc_, dib_);
    return true;
}

void FastRegionCapturer::ShutdownGdi() {
    if (memDc_) {
        if (oldObj_) SelectObject(memDc_, oldObj_);
        oldObj_ = nullptr;
        DeleteDC(memDc_);
        memDc_ = nullptr;
    }
    if (dib_) {
        DeleteObject(dib_);
        dib_ = nullptr;
    }
    dibBits_ = nullptr;
    if (screenDc_) {
        ReleaseDC(nullptr, screenDc_);
        screenDc_ = nullptr;
    }
}

bool FastRegionCapturer::CaptureGdi(ImageBGRA& outImg, bool& outChanged) {
    if (!memDc_ || !screenDc_ || !dibBits_) return false;
    BOOL ok = BitBlt(memDc_, 0, 0, rect_.w, rect_.h, screenDc_, rect_.x, rect_.y, SRCCOPY | CAPTUREBLT);
    GdiFlush();
    if (!ok) return false;
    outChanged = true;
    return CopyDibSectionToBGRA(dibBits_, rect_.w, rect_.h, outImg);
}

bool FastRegionCapturer::CaptureFrame(ImageBGRA& outImg, bool includeCursor, bool& outChanged, UINT timeoutMs) {
    if (usingDxgi_) {
        if (CaptureDxgi(outImg, outChanged, timeoutMs)) {
            if (outChanged && includeCursor) {
                DrawCursorOntoBGRA(outImg, rect_.x, rect_.y);
            }
            return true;
        }
        // Try one re-init if desktop duplication was lost/timed out initially
        if (dxgiReinitAttempts_ < 1 && dxgiHasFrame_) {
            ++dxgiReinitAttempts_;
            ShutdownDxgi();
            if (InitDxgi() && CaptureDxgi(outImg, outChanged, timeoutMs)) {
                if (outChanged && includeCursor) {
                    DrawCursorOntoBGRA(outImg, rect_.x, rect_.y);
                }
                return true;
            }
        }
        // Fallback seamlessly to GDI
        if (CaptureRegionGdi(rect_, includeCursor, outImg)) {
            dxgiHasFrame_ = true;
            outChanged = true;
            return true;
        }
        ShutdownDxgi();
        usingDxgi_ = false;
        if (!InitGdi()) return false;
    }

    if (CaptureGdi(outImg, outChanged)) {
        if (outChanged && includeCursor) {
            DrawCursorOntoBGRA(outImg, rect_.x, rect_.y);
        }
        return true;
    }
    return false;
}

} // namespace qs
