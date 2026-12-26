#pragma once

#include "common/types.h"
#include <string>
#include <vector>

namespace qs {

bool EncodePngToMemory(const ImageBGRA& img, std::vector<uint8_t>& outPng);
bool SaveImageToFile(const ImageBGRA& img, const std::wstring& path);

// Copies static image to clipboard using BOTH CF_DIB (32-bit bottom-up) and registered "PNG" format.
bool CopyImageToClipboard(HWND owner, const ImageBGRA& img);

// Copies animated GIF to clipboard using ONLY CF_HDROP + Preferred DropEffect (DROPEFFECT_COPY).
// Intentionally omits CF_DIB so WeChat/QQ/Feishu/Discord/browsers paste the animation instead of a static frame.
bool CopyGifFileToClipboard(HWND owner, const std::wstring& gifPath);

// Copies plain UTF-16 text to clipboard (e.g. HEX color from magnifier).
bool CopyTextToClipboard(HWND owner, const std::wstring& text);

} // namespace qs
