#pragma once

#include "common/types.h"
#include <vector>

namespace qs {

// Enumerates visible top-level windows in Z-order (shadowless DWM bounds) plus monitor rects.
std::vector<RectI> EnumSnapRects(HWND excludeHwnd = nullptr);

// Finds the topmost rect containing screen point (x, y).
RectI HitTestSnapRect(const std::vector<RectI>& rects, int x, int y, const RectI& fallbackBounds);

} // namespace qs
