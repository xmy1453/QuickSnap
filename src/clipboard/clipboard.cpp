#include "clipboard/clipboard.h"

#include <cwctype>
#include <cstring>
#include <shlobj.h>
#include <wincodec.h>

namespace qs {

namespace {

bool OpenClipboardWithRetry(HWND owner) {
    for (int i = 0; i < 6; ++i) {
        if (OpenClipboard(owner)) return true;
        Sleep(10);
    }
    return false;
}

bool EncodeImageToStream(const ImageBGRA& img, const GUID& containerFormat, IStream* stream, int jpegQuality = 92) {
    if (img.empty() || !stream) return false;

    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        __uuidof(IWICImagingFactory), reinterpret_cast<void**>(factory.ReleaseAndGetAddressOf())
    );
    if (FAILED(hr)) return false;

    ComPtr<IWICBitmapEncoder> encoder;
    hr = factory->CreateEncoder(containerFormat, nullptr, encoder.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return false;

    hr = encoder->Initialize(stream, WICBitmapEncoderNoCache);
    if (FAILED(hr)) return false;

    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    hr = encoder->CreateNewFrame(frame.ReleaseAndGetAddressOf(), props.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return false;

    if (IsEqualGUID(containerFormat, GUID_ContainerFormatJpeg) && props) {
        PROPBAG2 option{};
        option.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT varValue;
        VariantInit(&varValue);
        varValue.vt = VT_R4;
        varValue.fltVal = static_cast<float>(jpegQuality) / 100.0f;
        props->Write(1, &option, &varValue);
    }

    hr = frame->Initialize(props.Get());
    if (FAILED(hr)) return false;

    hr = frame->SetSize(static_cast<UINT>(img.width), static_cast<UINT>(img.height));
    if (FAILED(hr)) return false;

    WICPixelFormatGUID targetFmt = IsEqualGUID(containerFormat, GUID_ContainerFormatJpeg)
        ? GUID_WICPixelFormat24bppBGR
        : GUID_WICPixelFormat32bppBGRA;
    hr = frame->SetPixelFormat(&targetFmt);
    if (FAILED(hr)) return false;

    if (IsEqualGUID(targetFmt, GUID_WICPixelFormat32bppBGRA)) {
        hr = frame->WritePixels(
            static_cast<UINT>(img.height),
            static_cast<UINT>(img.stride()),
            static_cast<UINT>(img.pixels.size()),
            const_cast<BYTE*>(img.pixels.data())
        );
    } else {
        // Convert via WIC bitmap + format converter
        ComPtr<IWICBitmap> wicBmp;
        hr = factory->CreateBitmapFromMemory(
            static_cast<UINT>(img.width), static_cast<UINT>(img.height),
            GUID_WICPixelFormat32bppBGRA,
            static_cast<UINT>(img.stride()),
            static_cast<UINT>(img.pixels.size()),
            const_cast<BYTE*>(img.pixels.data()),
            wicBmp.ReleaseAndGetAddressOf()
        );
        if (FAILED(hr)) return false;

        ComPtr<IWICFormatConverter> conv;
        hr = factory->CreateFormatConverter(conv.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return false;
        hr = conv->Initialize(wicBmp.Get(), targetFmt, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
        if (FAILED(hr)) return false;
        hr = frame->WriteSource(conv.Get(), nullptr);
    }

    if (FAILED(hr)) return false;
    hr = frame->Commit();
    if (FAILED(hr)) return false;
    hr = encoder->Commit();
    return SUCCEEDED(hr);
}

} // namespace

bool EncodePngToMemory(const ImageBGRA& img, std::vector<uint8_t>& outPng) {
    outPng.clear();
    if (img.empty()) return false;

    ComPtr<IStream> stream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.ReleaseAndGetAddressOf()))) {
        return false;
    }

    if (!EncodeImageToStream(img, GUID_ContainerFormatPng, stream.Get())) {
        return false;
    }

    HGLOBAL hMem = nullptr;
    if (FAILED(GetHGlobalFromStream(stream.Get(), &hMem)) || !hMem) {
        return false;
    }

    SIZE_T size = GlobalSize(hMem);
    void* ptr = GlobalLock(hMem);
    if (!ptr || size == 0) {
        if (ptr) GlobalUnlock(hMem);
        return false;
    }
    outPng.resize(size);
    std::memcpy(outPng.data(), ptr, size);
    GlobalUnlock(hMem);
    return true;
}

bool SaveImageToFile(const ImageBGRA& img, const std::wstring& path) {
    if (img.empty() || path.empty()) return false;

    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        EnsureDirectory(path.substr(0, slash));
    }

    std::wstring ext;
    size_t dot = path.find_last_of(L'.');
    if (dot != std::wstring::npos) {
        ext = path.substr(dot + 1);
        for (auto& c : ext) c = static_cast<wchar_t>(std::towlower(c));
    }

    GUID fmt = (ext == L"jpg" || ext == L"jpeg") ? GUID_ContainerFormatJpeg : GUID_ContainerFormatPng;

    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        __uuidof(IWICImagingFactory), reinterpret_cast<void**>(factory.ReleaseAndGetAddressOf())
    );
    if (FAILED(hr)) return false;

    ComPtr<IWICStream> stream;
    hr = factory->CreateStream(stream.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return false;
    hr = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
    if (FAILED(hr)) return false;

    return EncodeImageToStream(img, fmt, stream.Get());
}

bool CopyImageToClipboard(HWND owner, const ImageBGRA& img) {
    if (img.empty()) return false;

    // 1. Prepare CF_DIB (bottom-up 32-bit BGRA with opaque alpha)
    const size_t pixelBytes = static_cast<size_t>(img.width) * img.height * 4;
    const size_t dibBytes = sizeof(BITMAPINFOHEADER) + pixelBytes;
    HGLOBAL hDib = GlobalAlloc(GMEM_MOVEABLE, dibBytes);
    if (!hDib) return false;
    auto* dibPtr = static_cast<uint8_t*>(GlobalLock(hDib));
    if (!dibPtr) {
        GlobalFree(hDib);
        return false;
    }

    BITMAPINFOHEADER bih{};
    bih.biSize = sizeof(BITMAPINFOHEADER);
    bih.biWidth = img.width;
    bih.biHeight = img.height; // positive = bottom-up (maximum compatibility)
    bih.biPlanes = 1;
    bih.biBitCount = 32;
    bih.biCompression = BI_RGB;
    bih.biSizeImage = static_cast<DWORD>(pixelBytes);
    std::memcpy(dibPtr, &bih, sizeof(bih));

    uint8_t* dst = dibPtr + sizeof(bih);
    const size_t rowBytes = static_cast<size_t>(img.width) * 4;
    for (int y = 0; y < img.height; ++y) {
        const uint8_t* srcRow = img.pixels.data() + static_cast<size_t>(img.height - 1 - y) * rowBytes;
        uint8_t* dstRow = dst + static_cast<size_t>(y) * rowBytes;
        std::memcpy(dstRow, srcRow, rowBytes);
        for (size_t x = 3; x < rowBytes; x += 4) dstRow[x] = 255;
    }
    GlobalUnlock(hDib);

    // 2. Prepare PNG format (optional enhancement for modern apps)
    std::vector<uint8_t> pngData;
    HGLOBAL hPng = nullptr;
    UINT cfPng = RegisterClipboardFormatW(L"PNG");
    if (cfPng != 0 && EncodePngToMemory(img, pngData) && !pngData.empty()) {
        hPng = GlobalAlloc(GMEM_MOVEABLE, pngData.size());
        if (hPng) {
            void* p = GlobalLock(hPng);
            if (p) {
                std::memcpy(p, pngData.data(), pngData.size());
                GlobalUnlock(hPng);
            } else {
                GlobalFree(hPng);
                hPng = nullptr;
            }
        }
    }

    if (!OpenClipboardWithRetry(owner)) {
        GlobalFree(hDib);
        if (hPng) GlobalFree(hPng);
        return false;
    }

    EmptyClipboard();
    bool ok = (SetClipboardData(CF_DIB, hDib) != nullptr);
    if (!ok) GlobalFree(hDib);

    if (hPng) {
        if (!SetClipboardData(cfPng, hPng)) GlobalFree(hPng);
    }

    CloseClipboard();
    return ok;
}

bool CopyGifFileToClipboard(HWND owner, const std::wstring& gifPath) {
    if (gifPath.empty()) return false;

    const size_t pathBytes = (gifPath.size() + 2) * sizeof(wchar_t); // double null-terminated
    const size_t totalBytes = sizeof(DROPFILES) + pathBytes;

    HGLOBAL hDrop = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, totalBytes);
    if (!hDrop) return false;
    auto* df = static_cast<DROPFILES*>(GlobalLock(hDrop));
    if (!df) {
        GlobalFree(hDrop);
        return false;
    }
    df->pFiles = sizeof(DROPFILES);
    df->pt = { 0, 0 };
    df->fNC = FALSE;
    df->fWide = TRUE;
    auto* pathDst = reinterpret_cast<wchar_t*>(reinterpret_cast<uint8_t*>(df) + sizeof(DROPFILES));
    std::memcpy(pathDst, gifPath.c_str(), gifPath.size() * sizeof(wchar_t));
    pathDst[gifPath.size()] = L'\0';
    pathDst[gifPath.size() + 1] = L'\0';
    GlobalUnlock(hDrop);

    UINT cfDropEffect = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    HGLOBAL hEffect = nullptr;
    if (cfDropEffect != 0) {
        hEffect = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
        if (hEffect) {
            auto* effect = static_cast<DWORD*>(GlobalLock(hEffect));
            if (effect) {
                *effect = DROPEFFECT_COPY;
                GlobalUnlock(hEffect);
            } else {
                GlobalFree(hEffect);
                hEffect = nullptr;
            }
        }
    }

    if (!OpenClipboardWithRetry(owner)) {
        GlobalFree(hDrop);
        if (hEffect) GlobalFree(hEffect);
        return false;
    }

    EmptyClipboard();
    bool ok = (SetClipboardData(CF_HDROP, hDrop) != nullptr);
    if (!ok) GlobalFree(hDrop);

    if (hEffect) {
        if (!SetClipboardData(cfDropEffect, hEffect)) GlobalFree(hEffect);
    }

    CloseClipboard();
    return ok;
}

bool CopyTextToClipboard(HWND owner, const std::wstring& text) {
    if (text.empty()) return false;
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) return false;
    void* ptr = GlobalLock(hMem);
    if (!ptr) {
        GlobalFree(hMem);
        return false;
    }
    std::memcpy(ptr, text.c_str(), bytes);
    GlobalUnlock(hMem);

    if (!OpenClipboardWithRetry(owner)) {
        GlobalFree(hMem);
        return false;
    }
    EmptyClipboard();
    bool ok = (SetClipboardData(CF_UNICODETEXT, hMem) != nullptr);
    if (!ok) GlobalFree(hMem);
    CloseClipboard();
    return ok;
}

} // namespace qs
