#pragma once

#include "common/types.h"
#include <d2d1.h>
#include <dwrite.h>
#include <string>
#include <vector>

namespace qs {

enum class ToolType {
    None = 0,
    Rect,
    Ellipse,
    Arrow,
    Pen,
    Mosaic,
    Text
};

struct AnnotationItem {
    ToolType type = ToolType::None;
    D2D1_COLOR_F color{ 0.96f, 0.25f, 0.37f, 1.0f }; // default coral red
    float strokeWidth = 3.0f;
    D2D1_POINT_2F startPt{ 0.0f, 0.0f };
    D2D1_POINT_2F endPt{ 0.0f, 0.0f };
    std::vector<D2D1_POINT_2F> points; // Pen / Mosaic brush stroke (in full-screen image pixel coords)
    std::wstring text;
    float fontSize = 20.0f;
};

struct AnnotationDocument {
    std::vector<AnnotationItem> items;
    std::vector<AnnotationItem> redoStack;

    void Add(AnnotationItem item) {
        items.push_back(std::move(item));
        redoStack.clear();
    }

    bool Undo() {
        if (items.empty()) return false;
        redoStack.push_back(std::move(items.back()));
        items.pop_back();
        return true;
    }

    bool Redo() {
        if (redoStack.empty()) return false;
        items.push_back(std::move(redoStack.back()));
        redoStack.pop_back();
        return true;
    }

    void Clear() {
        items.clear();
        redoStack.clear();
    }
};

// Renders all annotations onto a Direct2D render target.
// Coordinates inside AnnotationItem are in baseImg pixel coordinates; offsetX/offsetY
// shifts them into the render target's coordinate space (0,0 for overlay; -sel.x,-sel.y for cropped flatten).
void RenderAnnotationsD2D(
    ID2D1RenderTarget* rt,
    IDWriteFactory* dwrite,
    const ImageBGRA& baseImg,
    float offsetX,
    float offsetY,
    const AnnotationDocument& doc,
    const AnnotationItem* activePreview = nullptr
);

// Crops fullScreen to selInImage and flattens all annotations using Direct2D + WIC bitmap target.
bool FlattenAnnotatedCrop(
    const ImageBGRA& fullScreen,
    const RectI& selInImage,
    const AnnotationDocument& doc,
    ImageBGRA& outImg
);

} // namespace qs
