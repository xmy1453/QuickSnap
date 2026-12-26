#include "app/settings_window.h"
#include "app/toast.h"
#include "capture/screen_capture.h"
#include "clipboard/clipboard.h"
#include "common/dpi.h"
#include "common/types.h"
#include "config/config.h"
#include "encoder/gif_encoder.h"
#include "hotkey/hotkey_manager.h"
#include "overlay/annotations.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <wincodec.h>

using namespace qs;

namespace {

int gPassed = 0;
int gFailed = 0;

void Report(const char* name, bool ok, const char* detail = "") {
    if (ok) {
        ++gPassed;
        std::printf("[PASS] %s %s\n", name, detail);
    } else {
        ++gFailed;
        std::printf("[FAIL] %s %s\n", name, detail);
    }
}

std::wstring TempFile(const wchar_t* name) {
    wchar_t dir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, dir);
    return std::wstring(dir) + name;
}

ImageBGRA MakeTestFrame(int w, int h, uint8_t bgR, uint8_t bgG, uint8_t bgB, int boxX, int boxY) {
    ImageBGRA img;
    img.resize(w, h);
    for (int y = 0; y < h; ++y) {
        uint8_t* row = img.pixels.data() + static_cast<size_t>(y) * img.stride();
        for (int x = 0; x < w; ++x) {
            uint8_t r = bgR, g = bgG, b = bgB;
            if (x >= boxX && x < boxX + 60 && y >= boxY && y < boxY + 45) {
                r = 244; g = 63; b = 94;
            }
            if ((x / 20 + y / 20) % 2 == 0 && x < 80 && y < 60) {
                r = 56; g = 189; b = 248;
            }
            row[x * 4 + 0] = b;
            row[x * 4 + 1] = g;
            row[x * 4 + 2] = r;
            row[x * 4 + 3] = 255;
        }
    }
    return img;
}

void TestConfigRoundTrip() {
    std::wstring path = TempFile(L"quicksnap_test_cfg.json");
    AppConfig orig;
    orig.hkScreenshot = { MOD_ALT, 'A', true };
    orig.hkRecordGif  = { MOD_ALT, 'R', true };
    orig.hkFullscreen = { MOD_CONTROL | MOD_SHIFT, 'S', false };
    orig.gifFps = 24;
    orig.gifQuality = 2;
    orig.gifScalePercent = 75;
    orig.gifMaxDurationSec = 120;
    orig.captureCursor = false;
    orig.autoSaveCopy = true;
    orig.saveDir = L"C:\\Captures\\QuickSnap";
    orig.cacheMaxFiles = 33;
    orig.lastRecordRect = { -100, 50, 800, 600 };

    bool saved = SaveConfig(orig, path);
    AppConfig loaded = LoadConfig(path);
    DeleteFileW(path.c_str());

    bool ok = saved &&
              loaded.hkScreenshot == orig.hkScreenshot &&
              loaded.hkRecordGif == orig.hkRecordGif &&
              loaded.hkFullscreen == orig.hkFullscreen &&
              loaded.gifFps == orig.gifFps &&
              loaded.gifQuality == orig.gifQuality &&
              loaded.gifScalePercent == orig.gifScalePercent &&
              loaded.gifMaxDurationSec == orig.gifMaxDurationSec &&
              loaded.captureCursor == orig.captureCursor &&
              loaded.autoSaveCopy == orig.autoSaveCopy &&
              loaded.saveDir == orig.saveDir &&
              loaded.cacheMaxFiles == orig.cacheMaxFiles &&
              loaded.lastRecordRect == orig.lastRecordRect;
    Report("Config JSON round-trip", ok);
}

void TestHotkeyStrings() {
    std::vector<std::pair<HotkeyBinding, std::wstring>> cases = {
        { { 0, VK_F1, true }, L"F1" },
        { { MOD_ALT, 'R', true }, L"Alt+R" },
        { { MOD_CONTROL | MOD_SHIFT, 'A', true }, L"Ctrl+Shift+A" },
        { { MOD_CONTROL | MOD_ALT, VK_SNAPSHOT, true }, L"Ctrl+Alt+PrintScreen" }
    };
    bool ok = true;
    for (const auto& [hk, expected] : cases) {
        std::wstring s = HotkeyToString(hk);
        HotkeyBinding parsed{};
        if (s != expected || !StringToHotkey(s, parsed) || parsed != hk) {
            ok = false;
            std::printf("  Mismatch: got=%ls expected=%ls\n", s.c_str(), expected.c_str());
        }
    }
    Report("Hotkey string parse/format", ok);
}

void TestGifEncoderAndWicDecode() {
    std::wstring path = TempFile(L"quicksnap_test_anim.gif");
    const int W = 320, H = 240;

    GifEncoder enc;
    bool ok = enc.Begin(path, W, H, 1);
    for (int i = 0; i < 6; ++i) {
        enc.AddFrame(MakeTestFrame(W, H, 20, 28, 45, 20 + i * 25, 80), 80);
    }
    // 4 duplicate static frames (should merge into previous frame)
    ImageBGRA dup = MakeTestFrame(W, H, 20, 28, 45, 20 + 5 * 25, 80);
    for (int i = 0; i < 4; ++i) {
        enc.AddFrame(dup, 80);
    }
    // Scene color change (tests adaptive local palette)
    for (int i = 0; i < 5; ++i) {
        enc.AddFrame(MakeTestFrame(W, H, 235, 240, 245, 180 - i * 20, 120), 80);
    }
    GifStats stats = enc.Finish();

    // Check GIF89a header & 0x3B trailer
    std::vector<uint8_t> raw;
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER sz{};
        GetFileSizeEx(hf, &sz);
        raw.resize(static_cast<size_t>(sz.QuadPart));
        DWORD rd = 0;
        ReadFile(hf, raw.data(), static_cast<DWORD>(raw.size()), &rd, nullptr);
        CloseHandle(hf);
    }
    bool hdrOk = raw.size() > 20 && std::memcmp(raw.data(), "GIF89a", 6) == 0 && raw.back() == 0x3B;
    bool mergedOk = stats.frameCount < stats.rawFrames && stats.totalDurationMs >= 1100;

    // Decode back via Windows WIC
    UINT wicFrames = 0;
    bool wicOk = false;
    ComPtr<IWICImagingFactory> factory;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                   __uuidof(IWICImagingFactory), reinterpret_cast<void**>(factory.ReleaseAndGetAddressOf())))) {
        ComPtr<IWICBitmapDecoder> dec;
        if (SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                         WICDecodeMetadataCacheOnLoad, dec.ReleaseAndGetAddressOf()))) {
            dec->GetFrameCount(&wicFrames);
            wicOk = (wicFrames == static_cast<UINT>(stats.frameCount));
            for (UINT i = 0; i < wicFrames && wicOk; ++i) {
                ComPtr<IWICBitmapFrameDecode> f;
                if (FAILED(dec->GetFrame(i, f.ReleaseAndGetAddressOf()))) { wicOk = false; break; }
                UINT fw = 0, fh = 0;
                f->GetSize(&fw, &fh);
                if (fw == 0 || fh == 0) { wicOk = false; break; }
                ComPtr<IWICFormatConverter> conv;
                factory->CreateFormatConverter(conv.ReleaseAndGetAddressOf());
                if (FAILED(conv->Initialize(f.Get(), GUID_WICPixelFormat32bppBGRA,
                                            WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                    wicOk = false;
                    break;
                }
                std::vector<uint8_t> buf(static_cast<size_t>(fw) * fh * 4);
                if (FAILED(conv->CopyPixels(nullptr, fw * 4, static_cast<UINT>(buf.size()), buf.data()))) {
                    wicOk = false;
                    break;
                }
            }
        }
    }

    char detail[160];
    std::snprintf(detail, sizeof(detail), "(raw=%d -> merged=%d, wic=%u, dur=%llums, size=%lluB)",
                  stats.rawFrames, stats.frameCount, wicFrames,
                  static_cast<unsigned long long>(stats.totalDurationMs),
                  static_cast<unsigned long long>(stats.fileSizeBytes));
    Report("GIF89a encode + WIC decode", ok && stats.success && hdrOk && mergedOk && wicOk, detail);
    DeleteFileW(path.c_str());
}

void TestScreenCapture() {
    ImageBGRA full;
    RectI bounds;
    bool fullOk = CaptureVirtualScreen(full, bounds);

    RectI probe{ bounds.x, bounds.y, std::min(320, bounds.w), std::min(240, bounds.h) };
    FastRegionCapturer cap;
    auto t0 = std::chrono::steady_clock::now();
    bool initOk = cap.Init(probe, true);
    ImageBGRA frame;
    bool changed = false;
    bool capOk = initOk && cap.CaptureFrame(frame, true, changed, 40);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();

    char detail[160];
    std::snprintf(detail, sizeof(detail), "(vscreen=%dx%d, mode=%s, frame=%dx%d, %lldms)",
                  full.width, full.height, cap.IsUsingDxgi() ? "DXGI" : "GDI-Fallback",
                  frame.width, frame.height, static_cast<long long>(ms));
    Report("Screen capture & latency", fullOk && capOk && !frame.empty(), detail);
}

void TestClipboardRoundTrip() {
    ImageBGRA img = MakeTestFrame(64, 48, 30, 40, 60, 10, 10);
    bool imgCopied = CopyImageToClipboard(nullptr, img);
    UINT cfPng = RegisterClipboardFormatW(L"PNG");
    bool hasDib = IsClipboardFormatAvailable(CF_DIB) != FALSE;
    bool hasPng = cfPng != 0 && IsClipboardFormatAvailable(cfPng) != FALSE;

    std::wstring gifPath = TempFile(L"quicksnap_cb_test.gif");
    GifEncoder enc;
    enc.Begin(gifPath, 64, 48, 0);
    enc.AddFrame(img, 100);
    enc.Finish();

    bool gifCopied = CopyGifFileToClipboard(nullptr, gifPath);
    bool hasHdrop = IsClipboardFormatAvailable(CF_HDROP) != FALSE;
    bool noDibForGif = IsClipboardFormatAvailable(CF_DIB) == FALSE;

    DeleteFileW(gifPath.c_str());

    char detail[160];
    std::snprintf(detail, sizeof(detail), "(img:DIB=%d PNG=%d | gif:HDROP=%d noDIB=%d)",
                  hasDib, hasPng, hasHdrop, noDibForGif);
    Report("Clipboard image & GIF formats", imgCopied && hasDib && hasPng && gifCopied && hasHdrop && noDibForGif, detail);
}

void TestAnnotationFlattenAndPng() {
    ImageBGRA base = MakeTestFrame(320, 240, 24, 32, 48, 100, 80);
    AnnotationDocument doc;

    AnnotationItem rect;
    rect.type = ToolType::Rect;
    rect.startPt = { 20, 20 };
    rect.endPt = { 120, 90 };
    rect.strokeWidth = 4.0f;
    doc.Add(rect);

    AnnotationItem el;
    el.type = ToolType::Ellipse;
    el.color = { 0.22f, 0.74f, 0.97f, 1.0f };
    el.startPt = { 140, 20 };
    el.endPt = { 240, 90 };
    doc.Add(el);

    AnnotationItem arr;
    arr.type = ToolType::Arrow;
    arr.startPt = { 40, 150 };
    arr.endPt = { 180, 120 };
    doc.Add(arr);

    AnnotationItem pen;
    pen.type = ToolType::Pen;
    pen.points = { { 10, 200 }, { 50, 180 }, { 90, 210 } };
    doc.Add(pen);

    AnnotationItem mosaic;
    mosaic.type = ToolType::Mosaic;
    mosaic.points = { { 110, 95 }, { 125, 95 }, { 140, 95 } };
    doc.Add(mosaic);

    AnnotationItem txt;
    txt.type = ToolType::Text;
    txt.startPt = { 150, 170 };
    txt.text = L"QuickSnap 测试标注";
    doc.Add(txt);

    ImageBGRA flattened;
    bool flatOk = FlattenAnnotatedCrop(base, { 0, 0, 320, 240 }, doc, flattened);
    bool diff = flatOk && std::memcmp(base.pixels.data(), flattened.pixels.data(), base.pixels.size()) != 0;

    std::wstring pngPath = TempFile(L"quicksnap_test_flat.png");
    bool saved = diff && SaveImageToFile(flattened, pngPath);
    UINT fw = 0, fh = 0;
    ComPtr<IWICImagingFactory> factory;
    if (saved && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                            __uuidof(IWICImagingFactory), reinterpret_cast<void**>(factory.ReleaseAndGetAddressOf())))) {
        ComPtr<IWICBitmapDecoder> dec;
        if (SUCCEEDED(factory->CreateDecoderFromFilename(pngPath.c_str(), nullptr, GENERIC_READ,
                                                         WICDecodeMetadataCacheOnLoad, dec.ReleaseAndGetAddressOf()))) {
            ComPtr<IWICBitmapFrameDecode> f;
            if (SUCCEEDED(dec->GetFrame(0, f.ReleaseAndGetAddressOf()))) {
                f->GetSize(&fw, &fh);
            }
        }
    }
    DeleteFileW(pngPath.c_str());

    Report("Annotation flatten & PNG export", flatOk && diff && saved && fw == 320 && fh == 240);
}

void PumpMessages() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void TestSettingsAndToastWindows() {
    AppConfig cfg;
    SettingsWindow sw;
    sw.Show(nullptr, cfg, [](const AppConfig&, bool) {});
    bool opened = sw.IsOpen();
    PumpMessages();
    sw.Close();
    PumpMessages();
    bool closed = !sw.IsOpen();

    ToastWindow toast;
    toast.Show(L"测试通知", L"子标题");
    PumpMessages();
    toast.Hide();
    PumpMessages();

    Report("Settings & Toast window creation", opened && closed);
}

void TestResizeBGRA() {
    ImageBGRA src = MakeTestFrame(320, 240, 20, 40, 80, 100, 80);
    ImageBGRA dst;
    ResizeBGRA(src, 160, 120, dst);
    bool ok = !dst.empty() && dst.width == 160 && dst.height == 120;
    // Check center of resized red box (src x=100..160 -> dst x=50..80, y=40..62)
    if (ok) {
        const uint8_t* p = dst.pixels.data() + static_cast<size_t>(50) * dst.stride() + static_cast<size_t>(65) * 4;
        ok = (p[2] > 200 && p[1] < 100 && p[0] < 120 && p[3] == 255);
    }
    Report("ResizeBGRA downscale", ok);
}

} // namespace

int wmain() {
    EnablePerMonitorDpiV2();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    std::printf("=== QuickSnap Automated Test Suite ===\n");
    TestConfigRoundTrip();
    TestHotkeyStrings();
    TestGifEncoderAndWicDecode();
    TestScreenCapture();
    TestClipboardRoundTrip();
    TestAnnotationFlattenAndPng();
    TestSettingsAndToastWindows();
    TestResizeBGRA();
    std::printf("=== Summary: %d passed, %d failed ===\n", gPassed, gFailed);

    CoUninitialize();
    return gFailed == 0 ? 0 : 1;
}
