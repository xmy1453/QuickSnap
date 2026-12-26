#include "app/tray_app.h"
#include "capture/screen_capture.h"
#include "common/dpi.h"
#include "config/config.h"

#include <commctrl.h>
#include <d2d1.h>
#include <dwrite.h>
#include <psapi.h>
#include <wincodec.h>
#include <cstdio>
#include <cstring>

namespace {

int RunSelfCheck() {
    auto Print = [](const char* msg) {
        DWORD w = 0;
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        if (h && h != INVALID_HANDLE_VALUE) {
            WriteFile(h, msg, static_cast<DWORD>(std::strlen(msg)), &w, nullptr);
        }
    };

    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* fp = nullptr;
        freopen_s(&fp, "CONOUT$", "w", stdout);
    }

    qs::ComPtr<ID2D1Factory> d2d;
    HRESULT hrD2d = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                                      reinterpret_cast<void**>(d2d.ReleaseAndGetAddressOf()));

    qs::ComPtr<IDWriteFactory> dwrite;
    HRESULT hrDw = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(dwrite.ReleaseAndGetAddressOf()));

    qs::ComPtr<IWICImagingFactory> wic;
    HRESULT hrWic = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                     __uuidof(IWICImagingFactory), reinterpret_cast<void**>(wic.ReleaseAndGetAddressOf()));

    qs::AppConfig cfg = qs::LoadConfig();
    qs::RectI vrect = qs::GetVirtualScreenRect();

    qs::FastRegionCapturer cap;
    qs::RectI probe{ vrect.x, vrect.y, std::min(64, vrect.w), std::min(64, vrect.h) };
    bool capInit = cap.Init(probe, true);
    qs::ImageBGRA img;
    bool changed = false;
    bool capOk = capInit && cap.CaptureFrame(img, false, changed, 30);

    PROCESS_MEMORY_COUNTERS pmc{};
    GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc));

    char buf[512];
    snprintf(buf, sizeof(buf),
             "QuickSnap self-check:\n"
             "  D2D1   : %s\n"
             "  DWrite : %s\n"
             "  WIC    : %s\n"
             "  Screen : %dx%d at (%d,%d)\n"
             "  Capture: %s (mode=%s, img=%dx%d)\n"
             "  Config : fps=%d, quality=%d, scale=%d%%\n"
             "  Memory : %.2f MB working set\n",
             SUCCEEDED(hrD2d) ? "OK" : "FAIL",
             SUCCEEDED(hrDw) ? "OK" : "FAIL",
             SUCCEEDED(hrWic) ? "OK" : "FAIL",
             vrect.w, vrect.h, vrect.x, vrect.y,
             capOk ? "OK" : "FAIL",
             cap.IsUsingDxgi() ? "DXGI" : "GDI-Fallback",
             img.width, img.height,
             cfg.gifFps, cfg.gifQuality, cfg.gifScalePercent,
             pmc.WorkingSetSize / (1024.0 * 1024.0));
    Print(buf);

    return (SUCCEEDED(hrD2d) && SUCCEEDED(hrDw) && SUCCEEDED(hrWic) && capOk) ? 0 : 1;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR lpCmdLine, int) {
    qs::EnablePerMonitorDpiV2();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_WIN95_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    bool selfCheck = (lpCmdLine && wcsstr(lpCmdLine, L"--self-check") != nullptr);
    if (selfCheck) {
        int code = RunSelfCheck();
        CoUninitialize();
        return code;
    }

    bool minimized = (lpCmdLine && wcsstr(lpCmdLine, L"--minimized") != nullptr);
    qs::TrayApp app;
    int code = app.Run(hInst, minimized);
    CoUninitialize();
    return code;
}
