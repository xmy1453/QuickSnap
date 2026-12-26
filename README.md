# QuickSnap

**English** | [简体中文](README.zh-CN.md)

![Platform](https://img.shields.io/badge/platform-Windows%2010%20%7C%2011-0078D6?style=flat-square)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square)
![License](https://img.shields.io/badge/license-MIT-green?style=flat-square)

An ultra-lightweight, high-performance Windows screenshot and animated GIF screen recorder built with **native C++20, Win32, DXGI Desktop Duplication, Direct2D/DirectWrite, and WIC**.

> **Global hotkey → select region → instant clipboard copy (image or animated GIF) → `Ctrl+V` anywhere**

---

## Key Features

- **Ultra-Lightweight & Zero Runtime Dependencies**: Statically linked into a single portable `.exe` that depends only on built-in Windows system DLLs. Runs silently in the system tray with minimal memory footprint.
- **Fast Screenshot & Instant Image Copy**:
  - Freezes the entire virtual desktop immediately on hotkey press, with full support for **multi-monitor setups, negative-coordinate secondary displays, and PerMonitorV2 mixed DPI**.
  - Automatic window boundary snapping (shadowless DWM frame bounds), freehand dragging, move, 8-handle resize, and `1px` arrow-key nudging (`Shift + Arrow` resizes).
  - Built-in **11×11 pixel magnifier** showing live coordinates and HEX color (press `C` to copy `#RRGGBB`).
  - Lightweight annotation toolbar: **Rectangle, Ellipse, Arrow, Pen, Pixel Mosaic, inline Text (with native IME support), Undo/Redo (`Ctrl+Z` / `Ctrl+Y`)**, 6 color swatches, and 3 stroke widths.
  - Double-click / `Enter` / `Ctrl+C` copies both `CF_DIB` and `PNG` formats to the clipboard for maximum compatibility; `Ctrl+S` saves as PNG or JPG.
- **High-Performance Screen Recording & Direct GIF Copy**:
  - Uses **DXGI Desktop Duplication** for GPU-accelerated capture, with seamless automatic fallback to GDI when spanning monitors or restricted.
  - Recording border and floating mini control bar use `WDA_EXCLUDEFROMCAPTURE` so they **never appear in the recording**.
  - Multi-threaded background GIF89a encoder featuring **duplicate/static frame merging, dirty-rectangle sub-frame cropping, Median-Cut 255-color adaptive palette, optional 4×4 Bayer dithering, and a flat hash-table LZW encoder (zero per-frame heap allocations)**.
  - Copies only `CF_HDROP` + `DROPEFFECT_COPY` (intentionally omitting `CF_DIB`) so apps like WeChat, QQ, Feishu, Discord, and browsers paste the animated GIF directly on `Ctrl+V`.
- **Customizable Global Hotkeys & Auto-Start**:
  - Settings dialog with live key-combo recording, conflict detection, and instant hot-reload. Config is stored at `%LOCALAPPDATA%\QuickSnap\config.json`.
  - Optional Windows startup registration via `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` (no admin rights required).
  - Optional auto-archive copy to a chosen directory and automatic cache pruning.

---

## Default Hotkeys

| Action | Default Hotkey | Description |
| :--- | :--- | :--- |
| Region Screenshot | `F1` | Capture, snap, annotate, and copy image to clipboard |
| Region Record (GIF) | `F2` | Press once to select and record; press again while recording to **stop & copy GIF** |
| Fullscreen Copy | `Ctrl+Shift+A` | Capture the entire virtual desktop and copy directly |

All hotkeys can be customized from the system tray menu → **Settings...**.

### Screenshot Controls
- **Click**: Select hovered snapped window
- **Drag**: Select custom region
- **Arrow keys / `Shift + Arrow`**: Nudge position / resize by `1px`
- **`C` (while hovering)**: Copy center pixel `#RRGGBB` color
- **Double-click / `Enter` / `Ctrl+C`**: Copy screenshot to clipboard and exit
- **`Ctrl+S`**: Save as PNG / JPG
- **`Ctrl+Z` / `Ctrl+Y`**: Undo / Redo annotation
- **`Esc` / Right-click**: Cancel

---

## Project Structure

```text
QuickSnap/
├── assets/
│   ├── app.ico                 # Multi-size application icon (16/32/48/256)
│   ├── app.manifest            # PerMonitorV2 DPI & Common Controls v6 manifest
│   ├── app.rc                  # Win32 resource script
│   └── make_icon.ps1           # Icon generator script
├── src/
│   ├── app/                    # Entry point, tray icon, settings dialog, toast notifications
│   ├── capture/                # DXGI Desktop Duplication / GDI fallback & window snapping
│   ├── clipboard/              # Static image (CF_DIB + PNG) & animated GIF (CF_HDROP) clipboard
│   ├── common/                 # Core types, ComPtr, PerMonitorV2 DPI helpers
│   ├── config/                 # JSON config persistence & Windows auto-start registry helper
│   ├── encoder/                # GIF89a encoder & multi-threaded recording session
│   ├── hotkey/                 # Global hotkey parsing, registration & conflict detection
│   └── overlay/                # Direct2D screenshot/annotation overlay & recording HUD
├── tests/
│   └── test_main.cpp           # Automated unit test suite (7 tests)
├── build.ps1                   # MinGW-w64 one-step build script
├── LICENSE                     # MIT License
├── README.md                   # English README (default)
└── README.zh-CN.md             # Chinese README
```

---

## Build & Test

### Requirements
- Windows 10 / 11 (x64)
- MinGW-w64 `g++` (C++20 support) and `windres.exe`

### Compile
```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

Outputs:
- `build\QuickSnap.exe` — Standalone portable executable (pass `-Release` to strip symbols)
- `build\quicksnap_tests.exe` — Automated test suite

### Run Tests & Self-Check
```powershell
.\build\quicksnap_tests.exe
.\build\QuickSnap.exe --self-check
```

---

## License

Released under the [MIT License](LICENSE).
