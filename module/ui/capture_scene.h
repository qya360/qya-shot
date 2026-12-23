#pragma once

#include <memory>
#include <string>
#include <vector>

#include "base/color.h"
#include "base/geometry.h"

namespace ui {
class Image;
class Painter;
}

namespace ui::ext {

enum class CaptureTool { Select, Rect, Ellipse, Arrow, Pen, Highlighter, Text, Mosaic, Step };

enum class CaptureAnnotationKind { Rect, Ellipse, Arrow, Pen, Highlighter, Text, Mosaic, Step };

struct CaptureAnnotation {
    CaptureAnnotationKind kind = CaptureAnnotationKind::Rect;
    Color color = Color::rgb(255, 82, 82);
    float strokeWidth = 3.0f;
    float fontSize = 20.0f;
    Rect bounds;
    std::vector<Point> points;
    std::wstring text;
    int step = 1;
};

struct CaptureScenePaintContext {
    std::shared_ptr<const Image> background;
    float imageScale = 1.0f;
};

// Generic annotation document used by the capture surface. It owns no window or
// product state; coordinates are logical pixels in the capture surface's space.
class CaptureScene {
public:
    const std::vector<CaptureAnnotation>& items() const { return items_; }
    bool empty() const { return items_.empty(); }
    int count() const { return static_cast<int>(items_.size()); }
    CaptureAnnotation* itemAt(int index);
    const CaptureAnnotation* itemAt(int index) const;

    void clear();
    void addItem(CaptureAnnotation item);
    void setItems(std::vector<CaptureAnnotation> items);

    void beginEdit();
    void commitEdit();
    void cancelEdit();
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    bool undo();
    bool redo();

    int hitTest(const Point& point) const;
    // Corner index: 0 top-left, 1 top-right, 2 bottom-right, 3 bottom-left.
    bool hitHandle(const Point& point, int itemIndex, int tolerance, int& corner) const;

    static Rect boundsOf(const CaptureAnnotation& item);
    static void normalize(CaptureAnnotation& item);
    static void resize(CaptureAnnotation& item, const Rect& oldBounds, const Rect& newBounds);
    static void paintAnnotation(Painter& painter, const CaptureAnnotation& item,
                                const CaptureScenePaintContext& context);
    void paint(Painter& painter, const CaptureScenePaintContext& context, int selectedIndex) const;

private:
    void paintSelection(Painter& painter, const CaptureAnnotation& item) const;

    std::vector<CaptureAnnotation> items_;
    std::vector<std::vector<CaptureAnnotation>> undo_;
    std::vector<std::vector<CaptureAnnotation>> redo_;
    std::vector<CaptureAnnotation> pending_;
    bool hasPending_ = false;
};

bool isDrawingTool(CaptureTool tool);
const wchar_t* captureToolName(CaptureTool tool);

} // namespace ui::ext