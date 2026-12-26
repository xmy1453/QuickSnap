#include "overlay/annotations.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <wincodec.h>

namespace qs {

namespace {

D2D1_COLOR_F SampleBlockColor(const ImageBGRA& img, int bx, int by, int blockSize) {
    int x0 = std::clamp(bx, 0, img.width - 1);
    int y0 = std::clamp(by, 0, img.height - 1);
    int x1 = std::min(img.width, x0 + blockSize);
    int y1 = std::min(img.height, y0 + blockSize);
    uint64_t sr = 0, sg = 0, sb = 0, cnt = 0;
    for (int y = y0; y < y1; ++y) {
        const uint8_t* row = img.pixels.data() + static_cast<size_t>(y) * img.stride();
        for (int x = x0; x < x1; ++x) {
            const uint8_t* px = row + static_cast<size_t>(x) * 4;
            sb += px[0];
            sg += px[1];
            sr += px[2];
            ++cnt;
        }
    }
    if (cnt == 0) return D2D1_COLOR_F{ 0.5f, 0.5f, 0.5f, 1.0f };
    return D2D1_COLOR_F{
        static_cast<float>(sr) / (cnt * 255.0f),
        static_cast<float>(sg) / (cnt * 255.0f),
        static_cast<float>(sb) / (cnt * 255.0f),
        1.0f
    };
}

void DrawMosaicBlock(
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* brush,
    const ImageBGRA& baseImg,
    int cx, int cy, int blockSize, int brushRadiusBlocks,
    float offsetX, float offsetY
) {
    if (baseImg.empty()) return;
    int gx = (cx / blockSize) * blockSize;
    int gy = (cy / blockSize) * blockSize;
    for (int dy = -brushRadiusBlocks; dy <= brushRadiusBlocks; ++dy) {
        for (int dx = -brushRadiusBlocks; dx <= brushRadiusBlocks; ++dx) {
            int bx = gx + dx * blockSize;
            int by = gy + dy * blockSize;
            if (bx >= baseImg.width || by >= baseImg.height || bx + blockSize <= 0 || by + blockSize <= 0) continue;
            D2D1_COLOR_F col = SampleBlockColor(baseImg, bx, by, blockSize);
            brush->SetColor(col);
            D2D1_RECT_F r{
                static_cast<float>(bx) + offsetX,
                static_cast<float>(by) + offsetY,
                static_cast<float>(bx + blockSize) + offsetX,
                static_cast<float>(by + blockSize) + offsetY
            };
            rt->FillRectangle(r, brush);
        }
    }
}

void DrawSingleAnnotation(
    ID2D1RenderTarget* rt,
    IDWriteFactory* dwrite,
    ID2D1Factory* factory,
    const ImageBGRA& baseImg,
    float offsetX,
    float offsetY,
    const AnnotationItem& item
) {
    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(rt->CreateSolidColorBrush(item.color, brush.ReleaseAndGetAddressOf()))) return;

    ComPtr<ID2D1StrokeStyle> roundStyle;
    if (factory) {
        D2D1_STROKE_STYLE_PROPERTIES props{};
        props.startCap = D2D1_CAP_STYLE_ROUND;
        props.endCap = D2D1_CAP_STYLE_ROUND;
        props.dashCap = D2D1_CAP_STYLE_ROUND;
        props.lineJoin = D2D1_LINE_JOIN_ROUND;
        factory->CreateStrokeStyle(props, nullptr, 0, roundStyle.ReleaseAndGetAddressOf());
    }

    D2D1_POINT_2F s{ item.startPt.x + offsetX, item.startPt.y + offsetY };
    D2D1_POINT_2F e{ item.endPt.x + offsetX, item.endPt.y + offsetY };

    switch (item.type) {
        case ToolType::Rect: {
            float l = std::min(s.x, e.x), r = std::max(s.x, e.x);
            float t = std::min(s.y, e.y), b = std::max(s.y, e.y);
            D2D1_ROUNDED_RECT rr{ D2D1_RECT_F{ l, t, r, b }, 3.0f, 3.0f };
            rt->DrawRoundedRectangle(rr, brush.Get(), item.strokeWidth, roundStyle.Get());
            break;
        }
        case ToolType::Ellipse: {
            float cx = (s.x + e.x) * 0.5f;
            float cy = (s.y + e.y) * 0.5f;
            float rx = std::fabs(e.x - s.x) * 0.5f;
            float ry = std::fabs(e.y - s.y) * 0.5f;
            D2D1_ELLIPSE el{ D2D1_POINT_2F{ cx, cy }, rx, ry };
            rt->DrawEllipse(el, brush.Get(), item.strokeWidth);
            break;
        }
        case ToolType::Arrow: {
            float dx = e.x - s.x;
            float dy = e.y - s.y;
            float len = std::sqrt(dx * dx + dy * dy);
            if (len < 2.0f) break;

            float headLen = std::max(14.0f, item.strokeWidth * 4.5f);
            float headW = headLen * 0.62f;
            float ux = dx / len;
            float uy = dy / len;
            float px = -uy;
            float py = ux;

            D2D1_POINT_2F lineEnd{ e.x - ux * headLen * 0.65f, e.y - uy * headLen * 0.65f };
            rt->DrawLine(s, lineEnd, brush.Get(), item.strokeWidth, roundStyle.Get());

            if (factory) {
                ComPtr<ID2D1PathGeometry> geo;
                if (SUCCEEDED(factory->CreatePathGeometry(geo.ReleaseAndGetAddressOf()))) {
                    ComPtr<ID2D1GeometrySink> sink;
                    if (SUCCEEDED(geo->Open(sink.ReleaseAndGetAddressOf()))) {
                        sink->BeginFigure(e, D2D1_FIGURE_BEGIN_FILLED);
                        sink->AddLine(D2D1_POINT_2F{ e.x - ux * headLen + px * headW * 0.5f, e.y - uy * headLen + py * headW * 0.5f });
                        sink->AddLine(D2D1_POINT_2F{ e.x - ux * headLen - px * headW * 0.5f, e.y - uy * headLen - py * headW * 0.5f });
                        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                        sink->Close();
                        rt->FillGeometry(geo.Get(), brush.Get());
                    }
                }
            }
            break;
        }
        case ToolType::Pen: {
            if (item.points.size() < 2) break;
            if (factory) {
                ComPtr<ID2D1PathGeometry> geo;
                if (SUCCEEDED(factory->CreatePathGeometry(geo.ReleaseAndGetAddressOf()))) {
                    ComPtr<ID2D1GeometrySink> sink;
                    if (SUCCEEDED(geo->Open(sink.ReleaseAndGetAddressOf()))) {
                        sink->BeginFigure(D2D1_POINT_2F{ item.points[0].x + offsetX, item.points[0].y + offsetY }, D2D1_FIGURE_BEGIN_HOLLOW);
                        for (size_t i = 1; i < item.points.size(); ++i) {
                            sink->AddLine(D2D1_POINT_2F{ item.points[i].x + offsetX, item.points[i].y + offsetY });
                        }
                        sink->EndFigure(D2D1_FIGURE_END_OPEN);
                        sink->Close();
                        rt->DrawGeometry(geo.Get(), brush.Get(), item.strokeWidth, roundStyle.Get());
                    }
                }
            } else {
                for (size_t i = 1; i < item.points.size(); ++i) {
                    D2D1_POINT_2F p0{ item.points[i - 1].x + offsetX, item.points[i - 1].y + offsetY };
                    D2D1_POINT_2F p1{ item.points[i].x + offsetX, item.points[i].y + offsetY };
                    rt->DrawLine(p0, p1, brush.Get(), item.strokeWidth);
                }
            }
            break;
        }
        case ToolType::Mosaic: {
            int blockSize = (item.strokeWidth >= 5.0f) ? 14 : (item.strokeWidth >= 3.0f ? 10 : 8);
            int radius = (item.strokeWidth >= 5.0f) ? 2 : 1;
            auto oldAA = rt->GetAntialiasMode();
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
            for (const auto& pt : item.points) {
                DrawMosaicBlock(rt, brush.Get(), baseImg,
                                static_cast<int>(pt.x), static_cast<int>(pt.y),
                                blockSize, radius, offsetX, offsetY);
            }
            rt->SetAntialiasMode(oldAA);
            break;
        }
        case ToolType::Text: {
            if (item.text.empty() || !dwrite) break;
            ComPtr<IDWriteTextFormat> fmt;
            if (SUCCEEDED(dwrite->CreateTextFormat(
                    L"Microsoft YaHei UI", nullptr,
                    DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                    item.fontSize, L"zh-CN", fmt.ReleaseAndGetAddressOf()))) {
                D2D1_RECT_F shadowRect{ s.x + 1.0f, s.y + 1.0f, s.x + 1200.0f, s.y + 600.0f };
                D2D1_RECT_F textRect{ s.x, s.y, s.x + 1200.0f, s.y + 600.0f };
                ComPtr<ID2D1SolidColorBrush> shadowBrush;
                if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1_COLOR_F{ 0.0f, 0.0f, 0.0f, 0.65f }, shadowBrush.ReleaseAndGetAddressOf()))) {
                    rt->DrawText(item.text.c_str(), static_cast<UINT32>(item.text.size()), fmt.Get(), shadowRect, shadowBrush.Get());
                }
                rt->DrawText(item.text.c_str(), static_cast<UINT32>(item.text.size()), fmt.Get(), textRect, brush.Get());
            }
            break;
        }
        default:
            break;
    }
}

} // namespace

void RenderAnnotationsD2D(
    ID2D1RenderTarget* rt,
    IDWriteFactory* dwrite,
    const ImageBGRA& baseImg,
    float offsetX,
    float offsetY,
    const AnnotationDocument& doc,
    const AnnotationItem* activePreview
) {
    if (!rt) return;
    ComPtr<ID2D1Factory> factory;
    rt->GetFactory(factory.ReleaseAndGetAddressOf());

    for (const auto& item : doc.items) {
        DrawSingleAnnotation(rt, dwrite, factory.Get(), baseImg, offsetX, offsetY, item);
    }
    if (activePreview && activePreview->type != ToolType::None) {
        DrawSingleAnnotation(rt, dwrite, factory.Get(), baseImg, offsetX, offsetY, *activePreview);
    }
}

bool FlattenAnnotatedCrop(
    const ImageBGRA& fullScreen,
    const RectI& selInImage,
    const AnnotationDocument& doc,
    ImageBGRA& outImg
) {
    if (fullScreen.empty()) return false;
    RectI bounds{ 0, 0, fullScreen.width, fullScreen.height };
    RectI r = selInImage.clamp(bounds);
    if (r.empty()) return false;

    outImg.resize(r.w, r.h);
    const size_t copyRow = static_cast<size_t>(r.w) * 4;
    for (int y = 0; y < r.h; ++y) {
        const uint8_t* srcRow = fullScreen.pixels.data() + static_cast<size_t>(r.y + y) * fullScreen.stride() + static_cast<size_t>(r.x) * 4;
        uint8_t* dstRow = outImg.pixels.data() + static_cast<size_t>(y) * copyRow;
        std::memcpy(dstRow, srcRow, copyRow);
        for (size_t x = 3; x < copyRow; x += 4) dstRow[x] = 255;
    }

    if (doc.items.empty()) {
        return true;
    }

    ComPtr<IWICImagingFactory> wicFactory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                __uuidof(IWICImagingFactory), reinterpret_cast<void**>(wicFactory.ReleaseAndGetAddressOf())))) {
        return false;
    }

    ComPtr<IWICBitmap> wicBmp;
    if (FAILED(wicFactory->CreateBitmapFromMemory(
            static_cast<UINT>(r.w), static_cast<UINT>(r.h),
            GUID_WICPixelFormat32bppPBGRA,
            static_cast<UINT>(copyRow),
            static_cast<UINT>(outImg.pixels.size()),
            outImg.pixels.data(),
            wicBmp.ReleaseAndGetAddressOf()))) {
        return false;
    }

    ComPtr<ID2D1Factory> d2dFactory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                                 reinterpret_cast<void**>(d2dFactory.ReleaseAndGetAddressOf())))) {
        return false;
    }

    ComPtr<IDWriteFactory> dwrite;
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(dwrite.ReleaseAndGetAddressOf()));

    D2D1_RENDER_TARGET_PROPERTIES props{};
    props.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
    props.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
    props.dpiX = 96.0f;
    props.dpiY = 96.0f;

    ComPtr<ID2D1RenderTarget> rt;
    if (FAILED(d2dFactory->CreateWicBitmapRenderTarget(wicBmp.Get(), props, rt.ReleaseAndGetAddressOf()))) {
        return false;
    }

    rt->BeginDraw();
    RenderAnnotationsD2D(rt.Get(), dwrite.Get(), fullScreen,
                         static_cast<float>(-r.x), static_cast<float>(-r.y), doc, nullptr);
    HRESULT hr = rt->EndDraw();
    if (FAILED(hr)) return false;

    // Copy pixels back from WIC bitmap
    WICRect wr{ 0, 0, r.w, r.h };
    hr = wicBmp->CopyPixels(&wr, static_cast<UINT>(copyRow), static_cast<UINT>(outImg.pixels.size()), outImg.pixels.data());
    if (FAILED(hr)) return false;
    for (size_t i = 3; i < outImg.pixels.size(); i += 4) {
        outImg.pixels[i] = 255;
    }
    return true;
}

} // namespace qs
