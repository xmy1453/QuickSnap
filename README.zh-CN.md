# QuickSnap

[English](README.md) | **简体中文**

![Platform](https://img.shields.io/badge/platform-Windows%2010%20%7C%2011-0078D6?style=flat-square)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square)
![License](https://img.shields.io/badge/license-MIT-green?style=flat-square)

一款基于 **C++20 原生 Win32 + DXGI Desktop Duplication + Direct2D/DirectWrite + WIC** 打造的超轻量、高性能 Windows 快速截屏与动态 GIF 录屏小工具。

> **快捷键秒唤起 → 选区截图/录屏 → 自动复制图片或动态 GIF 到剪贴板 → 直接 `Ctrl+V` 发送**

---

## 核心特性

- **极致轻量与零依赖**：静态链接运行库，单文件绿色 `.exe`（仅依赖系统原生 Windows DLL），静默驻留系统托盘，内存占用极低。
- **极速截屏 & 直接复制图片**：
  - 按下热键瞬间冻结整个虚拟桌面，完整适配**多显示器、负坐标副屏与 PerMonitorV2 异构 DPI**。
  - 悬停自动吸附可见窗口边界（无阴影 DWM 边框），支持自由拖拽、拖动平移、8 方向锚点缩放与方向键 `1px` 微调（`Shift + 方向键` 调整宽高）。
  - 内置 **11×11 像素放大镜**，实时显示坐标与 HEX 色值（按 `C` 一键复制色值）。
  - 轻量标注工具栏：**矩形、椭圆、箭头、画笔、像素马赛克、原生中文输入法文字输入、撤销/重做（`Ctrl+Z` / `Ctrl+Y`）**，支持 6 色色板与 3 档粗细。
  - 双击选区 / `Enter` / `Ctrl+C` 同时向剪贴板写入 `CF_DIB` 与 `PNG` 格式，兼容传统与现代应用；`Ctrl+S` 可另存为 PNG/JPG。
- **高性能录屏 & 直接复制动态 GIF**：
  - 优先使用 **DXGI Desktop Duplication** 硬件加速采集，跨屏或受限环境自动无缝回退 GDI。
  - 录制边框与悬浮控制条启用 `WDA_EXCLUDEFROMCAPTURE`，**绝不入镜**。
  - 后台多线程 GIF89a 编码器：**静止帧自动合并、脏矩形子帧裁剪、Median-Cut 255 色自适应调色板、可选 4×4 Bayer 抖动、扁平哈希表 LZW（零逐帧堆分配）**。
  - 录完免保存弹窗，仅向剪贴板写入 `CF_HDROP` + `DROPEFFECT_COPY`（刻意不写 `CF_DIB`），微信 / QQ / 飞书 / Discord / 浏览器直接 `Ctrl+V` 即可发送完整动图。
- **全局自定义快捷键 & 开机自启动**：
  - 设置面板支持实时按键录制、冲突检测与立即热生效，配置保存于 `%LOCALAPPDATA%\QuickSnap\config.json`。
  - 开机自启动写入当前用户注册表 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`（无需管理员权限）。
  - 支持可选“复制同时自动归档保存到目录”，以及缓存目录自动滚动清理。

---

## 默认快捷键

| 功能 | 默认快捷键 | 说明 |
| :--- | :--- | :--- |
| 区域截图 | `F1` | 选区 / 窗口吸附 / 标注后直接复制图片 |
| 区域录屏 (GIF) | `F2` | 首次按下框选录制；录制中再次按下**停止并复制 GIF** |
| 全屏截图并复制 | `Ctrl+Shift+A` | 一键捕获整个虚拟桌面并复制到剪贴板 |

所有快捷键均可在系统托盘右键 → **偏好设置...** 中自由修改。

### 截图操作速查
- **单击**：选中悬停吸附的窗口
- **拖拽**：自由框选区域
- **方向键 / `Shift + 方向键`**：1px 微调位置 / 宽高
- **`C`（悬停时）**：复制当前像素 `#RRGGBB` 色值
- **双击 / `Enter` / `Ctrl+C`**：复制截图到剪贴板并退出
- **`Ctrl+S`**：另存为 PNG / JPG
- **`Ctrl+Z` / `Ctrl+Y`**：撤销 / 重做标注
- **`Esc` / 右键**：取消

---

## 项目结构

```text
QuickSnap/
├── assets/
│   ├── app.ico                 # 多尺寸应用图标 (16/32/48/256)
│   ├── app.manifest            # PerMonitorV2 DPI 与 Common Controls v6 清单
│   ├── app.rc                  # Win32 资源脚本
│   └── make_icon.ps1           # 图标生成脚本
├── src/
│   ├── app/                    # 主入口、系统托盘、设置窗口、Toast 通知
│   ├── capture/                # DXGI Desktop Duplication / GDI 采集与窗口吸附
│   ├── clipboard/              # 静态图 (CF_DIB + PNG) 与动态 GIF (CF_HDROP) 剪贴板封装
│   ├── common/                 # 公共类型、ComPtr、PerMonitorV2 DPI 工具
│   ├── config/                 # JSON 配置读写与开机自启动注册表管理
│   ├── encoder/                # GIF89a 编码器与多线程录制会话
│   ├── hotkey/                 # 全局热键解析、注册与冲突检测
│   └── overlay/                # Direct2D 截图选区/标注层与录屏边框/控制条
├── tests/
│   └── test_main.cpp           # 自动化核心单元测试（7 项）
├── build.ps1                   # MinGW-w64 一键构建脚本
├── LICENSE                     # MIT 开源协议
├── README.md                   # 英文自述文件（默认）
└── README.zh-CN.md             # 中文自述文件
```

---

## 本地构建与测试

### 环境要求
- Windows 10 / 11 (x64)
- MinGW-w64 `g++`（支持 C++20）与 `windres.exe`

### 编译
```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

生成产物：
- `build\QuickSnap.exe` — 单文件绿色版主程序（可加 `-Release` 去除符号减小体积）
- `build\quicksnap_tests.exe` — 自动化测试套件

### 运行测试与自检
```powershell
.\build\quicksnap_tests.exe
.\build\QuickSnap.exe --self-check
```

---

## 开源协议

本项目基于 [MIT License](LICENSE) 开源。
