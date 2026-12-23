#include "capture_scene.h"

#include <algorithm>
#include <cmath>

#include "render/image.h"
#include "render/painter.h"
#include "theme/tokens.h"

namespace ui::ext {

namespace {

float distanceToSegment(const Point& point, const Point& a, const Point& b)
{
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float lengthSq = dx * dx + dy * dy;
    if (lengthSq <= 0.0001f) {
        return std::hypot(point.x - a.x, point.y - a.y);
    }
    float t = ((point.x - a.x) * dx + (point.y - a.y) * dy) / lengthSq;
    t = std::clamp(t, 0.0f, 1.0f);
    const float px = a.x + t * dx;
    const float py = a.y + t * dy;
    return std::hypot(point.x - px, point.y - py);
}

float distanceToPolyline(const Point& point, const std::vector<Point>& points)
{
    if (points.empty()) {
        return 1.0e9f;
    }
    if (points.size() == 1) {
        return std::hypot(point.x - points[0].x, point.y - points[0].y);
    }
    float best = 1.0e9f;
    for (std::size_t i = 1; i < points.size(); ++i) {
        best = std::min(best, distanceToSegment(point, points[i - 1], points[i]));
    }
    return best;
}

Point mapPoint(const Point& point, const Rect& from, const Rect& to)
{
    const float fx = (point.x - from.x) / std::max(1.0f, from.width);
    const float fy = (point.y - from.y) / std::max(1.0f, from.height);
    return Point{ to.x + fx * to.width, to.y + fy * to.height };
}

Rect normalizedRect(const Point& a, const Point& b)
{
    return Rect{ std::min(a.x, b.x), std::min(a.y, b.y), std::fabs(b.x - a.x), std::fabs(b.y - a.y) };
}

Rect pointsBounds(const std::vector<Point>& points)
{
    if (points.empty()) {
        return Rect{};
    }
    float left = points.front().x;
    float right = points.front().x;
    float top = points.front().y;
    float bottom = points.front().y;
    for (const Point& point : points) {
        left = std::min(left, point.x);
        right = std::max(right, point.x);
        top = std::min(top, point.y);
        bottom = std::max(bottom, point.y);
    }
    return Rect{ left, top, std::max(1.0f, right - left), std::max(1.0f, bottom - top) };
}

bool usesPoints(CaptureAnnotationKind kind)
{
    return kind == CaptureAnnotationKind::Arrow || kind == CaptureAnnotationKind::Pen ||
           kind == CaptureAnnotationKind::Highlighter;
}

} // namespace

bool isDrawingTool(CaptureTool tool)
{
    return tool != CaptureTool::Select;
}

const wchar_t* captureToolName(CaptureTool tool)
{
    switch (tool) {
    case CaptureTool::Select:
        return L"选择";
    case CaptureTool::Rect:
        return L"矩形";
    case CaptureTool::Ellipse:
        return L"椭圆";
    case CaptureTool::Arrow:
        return L"箭头";
    case CaptureTool::Pen:
        return L"画笔";
    case CaptureTool::Highlighter:
        return L"荧光笔";
    case CaptureTool::Text:
        return L"文字";
    case CaptureTool::Mosaic:
        return L"马赛克";
    case CaptureTool::Step:
        return L"序号";
    }
    return L"";
}

CaptureAnnotation* CaptureScene::itemAt(int index)
{
    if (index < 0 || index >= static_cast<int>(items_.size())) {
        return nullptr;
    }
    return &items_[static_cast<std::size_t>(index)];
}

const CaptureAnnotation* CaptureScene::itemAt(int index) const
{
    if (index < 0 || index >= static_cast<int>(items_.size())) {
        return nullptr;
    }
    return &items_[static_cast<std::size_t>(index)];
}

void CaptureScene::clear()
{
    items_.clear();
    undo_.clear();
    redo_.clear();
    pending_.clear();
    hasPending_ = false;
}

void CaptureScene::addItem(CaptureAnnotation item)
{
    normalize(item);
    items_.push_back(std::move(item));
}

void CaptureScene::setItems(std::vector<CaptureAnnotation> items)
{
    for (CaptureAnnotation& item : items) {
        normalize(item);
    }
    items_ = std::move(items);
}

void CaptureScene::beginEdit()
{
    pending_ = items_;
    hasPending_ = true;
}

void CaptureScene::commitEdit()
{
    if (!hasPending_) {
        return;
    }
    undo_.push_back(std::move(pending_));
    redo_.clear();
    pending_.clear();
    hasPending_ = false;
}

void CaptureScene::cancelEdit()
{
    if (!hasPending_) {
        return;
    }
    items_ = std::move(pending_);
    pending_.clear();
    hasPending_ = false;
}

bool CaptureScene::undo()
{
    if (undo_.empty()) {
        return false;
    }
    redo_.push_back(items_);
    items_ = undo_.back();
    undo_.pop_back();
    return true;
}

bool CaptureScene::redo()
{
    if (redo_.empty()) {
        return false;
    }
    undo_.push_back(items_);
    items_ = redo_.back();
    redo_.pop_back();
    return true;
}

Rect CaptureScene::boundsOf(const CaptureAnnotation& item)
{
    if (usesPoints(item.kind)) {
        return pointsBounds(item.points);
    }
    return item.bounds;
}

void CaptureScene::normalize(CaptureAnnotation& item)
{
    if (usesPoints(item.kind)) {
        item.bounds = pointsBounds(item.points);
        return;
    }
    if (item.bounds.width < 1.0f || item.bounds.height < 1.0f) {
        if (item.kind == CaptureAnnotationKind::Text) {
            item.fontSize = std::max(8.0f, item.fontSize);
            item.bounds.width = std::max(4.0f, item.bounds.width);
            item.bounds.height = std::max(item.fontSize * 1.4f, item.bounds.height);
        } else if (item.kind == CaptureAnnotationKind::Step) {
            const float side = std::max(item.bounds.width, item.bounds.height);
            item.bounds.width = std::max(20.0f, side);
            item.bounds.height = item.bounds.width;
        } else {
            item.bounds.width = std::max(1.0f, item.bounds.width);
            item.bounds.height = std::max(1.0f, item.bounds.height);
        }
    }
}

void CaptureScene::resize(CaptureAnnotation& item, const Rect& oldBounds, const Rect& newBounds)
{
    const Rect target{ newBounds.x, newBounds.y, std::max(1.0f, newBounds.width),
                       std::max(1.0f, newBounds.height) };
    if (usesPoints(item.kind)) {
        for (Point& point : item.points) {
            point = mapPoint(point, oldBounds, target);
        }
        item.bounds = pointsBounds(item.points);
    } else if (item.kind == CaptureAnnotationKind::Text) {
        const float scaleY = target.height / std::max(1.0f, oldBounds.height);
        item.fontSize = std::max(8.0f, item.fontSize * scaleY);
        item.bounds = target;
    } else if (item.kind == CaptureAnnotationKind::Step) {
        const float side = std::max(16.0f, std::min(target.width, target.height));
        const float cx = target.x + target.width * 0.5f;
        const float cy = target.y + target.height * 0.5f;
        item.bounds = Rect{ cx - side * 0.5f, cy - side * 0.5f, side, side };
    } else {
        item.bounds = target;
    }
}

int CaptureScene::hitTest(const Point& point) const
{
    for (int index = count() - 1; index >= 0; --index) {
        const CaptureAnnotation& item = items_[static_cast<std::size_t>(index)];
        if (usesPoints(item.kind)) {
            const float tolerance = std::max(7.0f, item.strokeWidth * 0.5f + 4.0f);
            if (distanceToPolyline(point, item.points) <= tolerance) {
                return index;
            }
            continue;
        }
        Rect bounds = boundsOf(item);
        const float pad = item.kind == CaptureAnnotationKind::Text ? 4.0f : 5.0f;
        bounds = Rect{ bounds.x - pad, bounds.y - pad, bounds.width + pad * 2.0f, bounds.height + pad * 2.0f };
        if (bounds.contains(point)) {
            return index;
        }
    }
    return -1;
}

bool CaptureScene::hitHandle(const Point& point, int itemIndex, int tolerance, int& corner) const
{
    const CaptureAnnotation* item = itemAt(itemIndex);
    if (item == nullptr) {
        return false;
    }
    const Rect bounds = boundsOf(*item);
    const Point handles[4] = { Point{ bounds.x, bounds.y }, Point{ bounds.x + bounds.width, bounds.y },
                               Point{ bounds.x + bounds.width, bounds.y + bounds.height },
                               Point{ bounds.x, bounds.y + bounds.height } };
    const float limit = static_cast<float>(std::max(4, tolerance));
    for (int i = 0; i < 4; ++i) {
        if (std::fabs(point.x - handles[i].x) <= limit && std::fabs(point.y - handles[i].y) <= limit) {
            corner = i;
            return true;
        }
    }
    return false;
}

void CaptureScene::paintAnnotation(Painter& painter, const CaptureAnnotation& item,
                                   const CaptureScenePaintContext& context)
{
    const Color color = item.color.a == 0 ? Color::rgb(255, 82, 82) : item.color;
    switch (item.kind) {
    case CaptureAnnotationKind::Rect:
        painter.strokeRoundRect(item.bounds, 0.0f, color, std::max(1.0f, item.strokeWidth));
        break;
    case CaptureAnnotationKind::Ellipse:
        painter.strokeEllipse(item.bounds, color, std::max(1.0f, item.strokeWidth));
        break;
    case CaptureAnnotationKind::Arrow: {
        if (item.points.size() < 2) {
            break;
        }
        const Point a = item.points.front();
        const Point b = item.points.back();
        const float width = std::max(1.0f, item.strokeWidth);
        painter.strokePolyline(item.points, color, width, true);
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float length = std::hypot(dx, dy);
        if (length > 2.0f) {
            const float ux = dx / length;
            const float uy = dy / length;
            const float headLength = std::clamp(length * 0.32f, 11.0f, width * 6.0f + 8.0f);
            const float headWidth = headLength * 0.52f;
            const Point base{ b.x - ux * headLength, b.y - uy * headLength };
            const Point left{ base.x - uy * headWidth, base.y + ux * headWidth };
            const Point right{ base.x + uy * headWidth, base.y - ux * headWidth };
            painter.fillPolygon({ b, left, right }, color);
        }
        break;
    }
    case CaptureAnnotationKind::Pen:
        painter.strokePolyline(item.points, color, std::max(1.0f, item.strokeWidth), true);
        break;
    case CaptureAnnotationKind::Highlighter:
        painter.strokePolyline(item.points, color.withAlpha(108), std::max(4.0f, item.strokeWidth), true);
        break;
    case CaptureAnnotationKind::Text:
        painter.drawText(item.text, Rect{ item.bounds.x, item.bounds.y, item.bounds.width + 2.0f, item.bounds.height },
                         color, std::max(8.0f, item.fontSize), FontWeight::SemiBold, TextAlign::Left,
                         TextVAlign::Top, false);
        break;
    case CaptureAnnotationKind::Mosaic:
        if (context.background && context.background->valid() && !item.bounds.empty()) {
            const Rect source{ item.bounds.x * context.imageScale, item.bounds.y * context.imageScale,
                               item.bounds.width * context.imageScale, item.bounds.height * context.imageScale };
            painter.drawImagePixelated(context.background, source, item.bounds,
                                       std::max(4, static_cast<int>(std::lround(item.strokeWidth))));
        }
        break;
    case CaptureAnnotationKind::Step: {
        const Rect bounds = boundsOf(item);
        painter.fillEllipse(bounds, color);
        painter.strokeEllipse(bounds, Color::rgba(255, 255, 255, 130), 1.0f);
        const std::wstring number = item.text.empty() ? std::to_wstring(item.step) : item.text;
        const float font = std::clamp(std::min(bounds.width, bounds.height) * 0.56f, 10.0f, 28.0f);
        painter.drawText(number, bounds, theme::tokens().textOnAccent, font, FontWeight::Bold, TextAlign::Center,
                         TextVAlign::Middle, false);
        break;
    }
    }
}

void CaptureScene::paintSelection(Painter& painter, const CaptureAnnotation& item) const
{
    const theme::Tokens& t = theme::tokens();
    Rect bounds = boundsOf(item);
    bounds = Rect{ bounds.x - 4.0f, bounds.y - 4.0f, bounds.width + 8.0f, bounds.height + 8.0f };
    painter.strokeRoundRect(bounds, 3.0f, Color::rgba(255, 255, 255, 170), 1.0f);
    painter.strokeRoundRect(Rect::fromLTRB(bounds.x + 0.5f, bounds.y + 0.5f, bounds.right() - 0.5f,
                                           bounds.bottom() - 0.5f),
                            3.0f, t.accent.withAlpha(210), 1.0f);
    const Point corners[4] = { Point{ bounds.x, bounds.y }, Point{ bounds.right(), bounds.y },
                               Point{ bounds.right(), bounds.bottom() }, Point{ bounds.x, bounds.bottom() } };
    for (const Point& corner : corners) {
        const Rect handle{ corner.x - 3.5f, corner.y - 3.5f, 7.0f, 7.0f };
        painter.fillRoundRect(handle, 2.0f, Color::rgb(255, 255, 255));
        painter.strokeRoundRect(handle, 2.0f, t.accent, 1.2f);
    }
}

void CaptureScene::paint(Painter& painter, const CaptureScenePaintContext& context, int selectedIndex) const
{
    for (const CaptureAnnotation& item : items_) {
        paintAnnotation(painter, item, context);
    }
    const CaptureAnnotation* selected = itemAt(selectedIndex);
    if (selected != nullptr) {
        paintSelection(painter, *selected);
    }
}

} // namespace ui::ext