#include "capture_overlay.h"

#include <windows.h>
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <utility>

#include "window/clipboard.h"
#include "render/font_cache.h"
#include "render/painter.h"
#include "theme/tokens.h"

namespace ui::ext {
namespace {

constexpr float kMinSelection = 4.0f;
constexpr float kToolbarButton = 32.0f;
constexpr float kToolbarGap = 2.0f;
constexpr float kToolbarGroupGap = 10.0f;
constexpr float kToolbarPadding = 7.0f;
constexpr float kToolbarHeight = 46.0f;
constexpr float kPropHeight = 38.0f;
constexpr float kToolbarGapY = 10.0f;
constexpr float kPropGapY = 6.0f;
constexpr float kEdgeMargin = 4.0f;
constexpr float kHandleSize = 7.0f;
constexpr float kHandleHit = 7.0f;
constexpr float kDragThreshold = 4.0f;
constexpr float kColorButton = 24.0f;
constexpr float kSizeButton = 26.0f;
constexpr float kPropPadding = 10.0f;
constexpr float kPropGap = 2.0f;

constexpr Color kPalette[6] = {
    Color::rgb(255, 82, 82),   Color::rgb(255, 200, 70),  Color::rgb(70, 214, 144),
    Color::rgb(86, 162, 255),  Color::rgb(246, 248, 252), Color::rgb(20, 24, 32),
};

const unsigned kWindowKey = 0x5B; // left Windows key, captured during selection.

Rect normalizedRect(const Point& a, const Point& b)
{
    return Rect::fromLTRB(std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y));
}

Point clampPoint(const Point& p, float width, float height)
{
    return Point{ std::clamp(p.x, 0.0f, std::max(0.0f, width)), std::clamp(p.y, 0.0f, std::max(0.0f, height)) };
}

Rect clampRect(const Rect& r, float width, float height)
{
    const float left = std::clamp(r.x, 0.0f, std::max(0.0f, width));
    const float top = std::clamp(r.y, 0.0f, std::max(0.0f, height));
    const float right = std::clamp(r.right(), 0.0f, std::max(0.0f, width));
    const float bottom = std::clamp(r.bottom(), 0.0f, std::max(0.0f, height));
    return Rect::fromLTRB(std::min(left, right), std::min(top, bottom), std::max(left, right), std::max(top, bottom));
}

float distance(const Point& a, const Point& b)
{
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

void translateAnnotation(CaptureAnnotation& item, float dx, float dy)
{
    item.bounds.x += dx;
    item.bounds.y += dy;
    for (Point& point : item.points) {
        point.x += dx;
        point.y += dy;
    }
}

CaptureTool toolForAnnotationKind(CaptureAnnotationKind kind)
{
    switch (kind) {
    case CaptureAnnotationKind::Rect: return CaptureTool::Rect;
    case CaptureAnnotationKind::Ellipse: return CaptureTool::Ellipse;
    case CaptureAnnotationKind::Arrow: return CaptureTool::Arrow;
    case CaptureAnnotationKind::Pen: return CaptureTool::Pen;
    case CaptureAnnotationKind::Highlighter: return CaptureTool::Highlighter;
    case CaptureAnnotationKind::Text: return CaptureTool::Text;
    case CaptureAnnotationKind::Mosaic: return CaptureTool::Mosaic;
    case CaptureAnnotationKind::Step: return CaptureTool::Step;
    }
    return CaptureTool::Rect;
}

float draftStrokeWidth(CaptureTool tool, int sizeIndex)
{
    const int index = std::clamp(sizeIndex, 0, 2);
    switch (tool) {
    case CaptureTool::Rect:
    case CaptureTool::Ellipse:
    case CaptureTool::Arrow: {
        const float widths[3] = { 2.0f, 3.5f, 5.0f };
        return widths[index];
    }
    case CaptureTool::Pen: {
        const float widths[3] = { 2.0f, 4.0f, 6.0f };
        return widths[index];
    }
    case CaptureTool::Highlighter: {
        const float widths[3] = { 10.0f, 16.0f, 22.0f };
        return widths[index];
    }
    case CaptureTool::Mosaic: {
        const float widths[3] = { 10.0f, 14.0f, 20.0f };
        return widths[index];
    }
    case CaptureTool::Step: {
        const float diameters[3] = { 22.0f, 28.0f, 36.0f };
        return diameters[index];
    }
    case CaptureTool::Text:
    case CaptureTool::Select:
        break;
    }
    return 3.5f;
}

CaptureAnnotation makeDraft(CaptureTool tool, const Point& start, const Color& color, int sizeIndex, int step)
{
    CaptureAnnotation item;
    item.color = color;
    item.strokeWidth = draftStrokeWidth(tool, sizeIndex);
    switch (tool) {
    case CaptureTool::Rect: item.kind = CaptureAnnotationKind::Rect; break;
    case CaptureTool::Ellipse: item.kind = CaptureAnnotationKind::Ellipse; break;
    case CaptureTool::Arrow: item.kind = CaptureAnnotationKind::Arrow; break;
    case CaptureTool::Pen: item.kind = CaptureAnnotationKind::Pen; break;
    case CaptureTool::Highlighter: item.kind = CaptureAnnotationKind::Highlighter; break;
    case CaptureTool::Text: item.kind = CaptureAnnotationKind::Text; break;
    case CaptureTool::Mosaic: item.kind = CaptureAnnotationKind::Mosaic; break;
    case CaptureTool::Step: item.kind = CaptureAnnotationKind::Step; break;
    case CaptureTool::Select: item.kind = CaptureAnnotationKind::Rect; break;
    }
    if (tool == CaptureTool::Step) {
        const float sizes[3] = { 22.0f, 28.0f, 36.0f };
        const float diameter = sizes[std::clamp(sizeIndex, 0, 2)];
        item.bounds = Rect{ start.x - diameter * 0.5f, start.y - diameter * 0.5f, diameter, diameter };
        item.strokeWidth = 2.0f;
        item.step = step;
        return item;
    }
    if (tool == CaptureTool::Text) {
        const float sizes[3] = { 18.0f, 24.0f, 32.0f };
        const float fontSize = sizes[std::clamp(sizeIndex, 0, 2)];
        item.fontSize = fontSize;
        item.bounds = Rect{ start.x, start.y, fontSize, fontSize * 1.35f };
        return item;
    }
    switch (tool) {
    case CaptureTool::Rect:
    case CaptureTool::Ellipse:
    case CaptureTool::Mosaic:
        item.bounds = Rect{ start.x, start.y, 0.0f, 0.0f };
        break;
    case CaptureTool::Arrow:
        item.points = { start, start };
        break;
    case CaptureTool::Pen:
    case CaptureTool::Highlighter:
        item.points = { start };
        break;
    default:
        break;
    }
    return item;
}

void updateDraftShape(CaptureAnnotation& item, CaptureTool tool, const Point& start, const Point& current)
{
    switch (tool) {
    case CaptureTool::Rect:
    case CaptureTool::Ellipse:
    case CaptureTool::Mosaic: {
        const Rect bounds = normalizedRect(start, current);
        item.bounds = bounds;
        break;
    }
    case CaptureTool::Arrow:
        if (item.points.size() < 2) {
            item.points = { start, current };
        } else {
            item.points[1] = current;
        }
        break;
    case CaptureTool::Pen:
    case CaptureTool::Highlighter:
        if (item.points.empty() || distance(item.points.back(), current) >= 1.5f) {
            item.points.push_back(current);
        }
        break;
    default:
        break;
    }
}

bool draftIsValid(const CaptureAnnotation& item)
{
    if (item.kind == CaptureAnnotationKind::Step) {
        return item.bounds.width >= 4.0f;
    }
    if (item.kind == CaptureAnnotationKind::Pen || item.kind == CaptureAnnotationKind::Highlighter) {
        if (item.points.size() < 2) {
            return false;
        }
        float total = 0.0f;
        for (size_t i = 1; i < item.points.size(); ++i) {
            total += distance(item.points[i - 1], item.points[i]);
        }
        return total >= 4.0f;
    }
    if (item.kind == CaptureAnnotationKind::Arrow) {
        return item.points.size() == 2 && distance(item.points[0], item.points[1]) >= 6.0f;
    }
    return item.bounds.width >= 4.0f && item.bounds.height >= 4.0f;
}

const wchar_t* toolSvg(CaptureTool tool)
{
    switch (tool) {
    case CaptureTool::Select: return L"M5 3 L5 20 L9.5 16 L12.5 22 L15 20.8 L12 15 L18 14.6 Z";
    case CaptureTool::Rect: return L"M5 5 H19 V19 H5 Z";
    case CaptureTool::Ellipse: return L"M4 12 A8 6.5 0 1 1 20 12 A8 6.5 0 1 1 4 12 Z";
    case CaptureTool::Arrow: return L"M5 19 L19 5 M12 5 H19 V12";
    case CaptureTool::Pen: return L"M4 20 L6 14 L16 4 L20 8 L10 18 Z M14 6 L18 10";
    case CaptureTool::Highlighter: return L"M5 17 L14 4 L19 7 L10 20 L5 20 Z M11 5 L17 12";
    case CaptureTool::Text: return L"M5 6 H19 M12 6 V19 M9 19 H15";
    case CaptureTool::Mosaic: return L"M4 4 H10 V10 H4 Z M14 4 H20 V10 H14 Z M4 14 H10 V20 H4 Z M14 14 H20 V20 H14 Z M9 9 H15 V15 H9 Z";
    case CaptureTool::Step: return L"M4 12 A8 8 0 1 1 20 12 A8 8 0 1 1 4 12 Z";
    }
    return L"M5 5 H19 V19 H5 Z";
}

const wchar_t* undoRedoSvg(bool redo)
{
    if (redo) {
        return L"M15 7 L19 11 L15 15 M19 11 H10 C6.5 11 5 13.5 5 16.5 C5 19 7 20 9.5 20";
    }
    return L"M9 7 L5 11 L9 15 M5 11 H14 C17.5 11 19 13.5 19 16.5 C19 19 17 20 14.5 20";
}

const wchar_t* pinSvg()
{
    return L"M9 4 H15 L14 9 L18 13 V15 H13 L12 21 L11 15 H6 V13 L10 9 Z";
}

const wchar_t* saveSvg()
{
    return L"M5 4 H16 L20 8 V20 H5 Z M8 4 V10 H15 V4 M8 15 H17";
}

const wchar_t* ocrSvg()
{
    return L"M4 8 V5 H7 M17 5 H20 V8 M20 16 V19 H17 M7 19 H4 V16 M8 9 H16 M8 12 H16 M8 15 H13";
}

const wchar_t* privacySvg()
{
    return L"M12 3 L19 6 V11 C19 15.6 16 19 12 21 C8 19 5 15.6 5 11 V6 Z M9 11.5 H15 M9 15 H15";
}

const wchar_t* longSvg()
{
    return L"M7 4 H17 V20 H7 Z M9.5 8 H14.5 M12 9.5 V15.5 M9.5 13 L12 15.5 L14.5 13";
}

const wchar_t* cancelSvg()
{
    return L"M6 6 L18 18 M18 6 L6 18";
}

const wchar_t* confirmSvg()
{
    return L"M5 12.5 L10 17.5 L19.5 7";
}

struct ToolButtonDef {
    CaptureTool tool;
    int group;
};

constexpr ToolButtonDef kToolDefs[] = {
    { CaptureTool::Select, 0 },     { CaptureTool::Rect, 0 },      { CaptureTool::Ellipse, 0 },
    { CaptureTool::Arrow, 0 },      { CaptureTool::Pen, 0 },       { CaptureTool::Highlighter, 0 },
    { CaptureTool::Text, 0 },       { CaptureTool::Mosaic, 0 },    { CaptureTool::Step, 0 },
};

} // namespace

CaptureOverlay::CaptureOverlay()
{
    setFocusable(true);
    currentColor_ = kPalette[0];
}

void CaptureOverlay::setWatermark(bool enabled, const std::wstring& text)
{
    watermarkEnabled_ = enabled;
    watermarkText_ = text.empty() ? L"青芽桌面助手" : text;
}

void CaptureOverlay::setSaveEnabled(bool enabled)
{
    if (saveEnabled_ != enabled) {
        saveEnabled_ = enabled;
        invalidate();
    }
}

void CaptureOverlay::setOnPrivacyRequest(std::function<void(std::shared_ptr<const Image>)> callback)
{
    onPrivacyRequest_ = std::move(callback);
}

void CaptureOverlay::reset()
{
    background_.reset();
    imageScale_ = 1.0f;
    screenOriginX_ = 0;
    screenOriginY_ = 0;
    scene_.clear();
    colorCopiedText_.clear();
    colorCopiedTimer_.stop();
    watermarkEnabled_ = false;
    watermarkText_ = L"青芽桌面助手";
    privacyBusy_ = false;
    privacySelection_ = Rect{};
    privacyNotice_.clear();
    privacyNoticeTimer_.stop();
    activeTool_ = CaptureTool::Select;
    currentColorIndex_ = 0;
    currentColor_ = kPalette[0];
    currentSizeIndex_ = 1;
    hasSelection_ = false;
    selection_ = Rect{};
    dragOriginRect_ = Rect{};
    previousSelection_ = Rect{};
    hadPreviousSelection_ = false;
    dragMode_ = DragMode::None;
    activeSelectionHandle_ = -1;
    activeAnnotationHost_ = -1;
    activeAnnotationCorner_ = -1;
    selectedAnnotation_ = -1;
    annotationStartBounds_ = Rect{};
    dragOriginalAnnotation_ = CaptureAnnotation{};
    dragMoved_ = false;
    dragChanged_ = false;
    pressPoint_ = Point{};
    currentPoint_ = Point{};
    cursor_ = Point{};
    pointerInside_ = false;
    draft_ = CaptureAnnotation{};
    hasDraft_ = false;
    textEditing_ = false;
    editingIndex_ = -1;
    imeComposition_.clear();
    autoTargets_.clear();
    autoTargetIndex_ = 0;
    hasAutoQuery_ = false;
    pendingRightCancel_ = false;
    pendingAutoTarget_ = Rect{};
    pendingAutoTargetValid_ = false;
    hoveredHit_ = ToolbarHit{};
    pressedHit_ = ToolbarHit{};
    pressOnToolbar_ = false;
    finished_ = false;
    invalidate();
}

void CaptureOverlay::setBackground(std::shared_ptr<const Image> image, float imageScale, int screenOriginX,
                                   int screenOriginY)
{
    reset();
    background_ = std::move(image);
    imageScale_ = imageScale > 0.0f ? imageScale : 1.0f;
    screenOriginX_ = screenOriginX;
    screenOriginY_ = screenOriginY;
    invalidate();
}

void CaptureOverlay::setAutoTargetProvider(std::function<std::vector<Rect>(const Point&)> provider)
{
    autoTargetProvider_ = std::move(provider);
}

void CaptureOverlay::setOnFinish(std::function<void(std::shared_ptr<const Image>, CaptureAction)> callback)
{
    onFinish_ = std::move(callback);
}

void CaptureOverlay::setOnCancel(std::function<void()> callback)
{
    onCancel_ = std::move(callback);
}

void CaptureOverlay::onMouseEnter()
{
    pointerInside_ = true;
    refreshAutoTargets();
    invalidate();
}

void CaptureOverlay::onMouseLeave()
{
    pointerInside_ = false;
    hoveredHit_ = ToolbarHit{};
    autoTargets_.clear();
    autoTargetIndex_ = 0;
    hasAutoQuery_ = false;
    invalidate();
}

void CaptureOverlay::refreshAutoTargets()
{
    if (hasSelection_ || dragMode_ == DragMode::SelectDrag || !pointerInside_ || !autoTargetProvider_) {
        if (hasSelection_) {
            autoTargets_.clear();
            autoTargetIndex_ = 0;
            hasAutoQuery_ = false;
        }
        return;
    }
    // While the cursor stays inside the current target, avoid re-querying on every
    // pixel. This keeps the highlighted region stable instead of flashing between
    // empty and detected states during rapid pointer movement.
    if (hasAutoQuery_ && !autoTargets_.empty()) {
        const Rect current = currentAutoTarget();
        if (current.contains(cursor_) && std::fabs(cursor_.x - lastAutoQuery_.x) < 14.0f &&
            std::fabs(cursor_.y - lastAutoQuery_.y) < 14.0f) {
            return;
        }
    }
    const std::vector<Rect> found = autoTargetProvider_(cursor_);
    const Rect bounds{ 0.0f, 0.0f, width(), height() };
    std::vector<Rect> next;
    next.reserve(std::min<std::size_t>(found.size(), 8));
    for (const Rect& rect : found) {
        if (rect.empty() || rect.width < 4.0f || rect.height < 4.0f) {
            continue;
        }
        const Rect clipped = rect.intersected(bounds);
        if (!clipped.empty() && clipped.width >= 4.0f && clipped.height >= 4.0f) {
            next.push_back(clipped);
        }
        if (next.size() >= 8) {
            break;
        }
    }
    autoTargets_ = std::move(next);
    lastAutoQuery_ = cursor_;
    hasAutoQuery_ = true;
    if (autoTargets_.empty()) {
        autoTargetIndex_ = 0;
    } else {
        autoTargetIndex_ = std::clamp(autoTargetIndex_, 0, static_cast<int>(autoTargets_.size()) - 1);
    }
}

Rect CaptureOverlay::currentAutoTarget() const
{
    if (autoTargets_.empty()) {
        return Rect{};
    }
    const int index = ((autoTargetIndex_ % static_cast<int>(autoTargets_.size())) +
                       static_cast<int>(autoTargets_.size())) %
                      static_cast<int>(autoTargets_.size());
    return autoTargets_[static_cast<size_t>(index)];
}

bool CaptureOverlay::cycleAutoTarget()
{
    if (hasSelection_ || autoTargets_.size() < 2) {
        return false;
    }
    autoTargetIndex_ = (autoTargetIndex_ + 1) % static_cast<int>(autoTargets_.size());
    invalidate();
    return true;
}

void CaptureOverlay::onMouseMove(Event& event)
{
    if (finished_) {
        return;
    }
    const Point point{ event.x, event.y };
    cursor_ = point;
    currentPoint_ = point;
    pointerInside_ = true;

    if (dragMode_ == DragMode::SelectPending) {
        if (distance(pressPoint_, point) >= kDragThreshold) {
            dragMode_ = DragMode::SelectDrag;
            dragMoved_ = true;
            hasSelection_ = false;
            hasDraft_ = false;
            selectedAnnotation_ = -1;
            hoveredHit_ = ToolbarHit{};
            autoTargets_.clear();
            selection_ = normalizedRect(pressPoint_, clampPoint(point, width(), height()));
        }
    } else if (dragMode_ == DragMode::SelectDrag) {
        dragMoved_ = true;
        selection_ = normalizedRect(pressPoint_, clampPoint(point, width(), height()));
    } else if (dragMode_ == DragMode::MoveSelection) {
        const float dx = point.x - pressPoint_.x;
        const float dy = point.y - pressPoint_.y;
        Rect moved = dragOriginRect_;
        moved.x = std::clamp(moved.x + dx, 0.0f, std::max(0.0f, width() - moved.width));
        moved.y = std::clamp(moved.y + dy, 0.0f, std::max(0.0f, height() - moved.height));
        selection_ = moved;
        if (std::fabs(dx) >= 0.5f || std::fabs(dy) >= 0.5f) {
            dragChanged_ = true;
        }
    } else if (dragMode_ == DragMode::ResizeSelection) {
        updateSelectionFromHandle(point);
        if (std::fabs(point.x - pressPoint_.x) >= 0.5f || std::fabs(point.y - pressPoint_.y) >= 0.5f) {
            dragChanged_ = true;
        }
    } else if (dragMode_ == DragMode::DrawAnnotation) {
        updateDraftShape(draft_, activeTool_, pressPoint_, clampPoint(point, width(), height()));
        hasDraft_ = true;
        dragMoved_ = distance(pressPoint_, point) >= kDragThreshold;
    } else if (dragMode_ == DragMode::MoveAnnotation && activeAnnotationHost_ >= 0) {
        CaptureAnnotation* item = scene_.itemAt(activeAnnotationHost_);
        if (item != nullptr) {
            float dx = point.x - pressPoint_.x;
            float dy = point.y - pressPoint_.y;
            dx = std::clamp(dx, -dragOriginalAnnotation_.bounds.x, width() - dragOriginalAnnotation_.bounds.right());
            dy = std::clamp(dy, -dragOriginalAnnotation_.bounds.y, height() - dragOriginalAnnotation_.bounds.bottom());
            CaptureAnnotation moved = dragOriginalAnnotation_;
            translateAnnotation(moved, dx, dy);
            *item = std::move(moved);
            if (std::fabs(dx) >= 0.5f || std::fabs(dy) >= 0.5f) {
                dragChanged_ = true;
            }
        }
    } else if (dragMode_ == DragMode::ResizeAnnotation && activeAnnotationHost_ >= 0) {
        CaptureAnnotation* item = scene_.itemAt(activeAnnotationHost_);
        if (item != nullptr) {
            const float dx = point.x - pressPoint_.x;
            const float dy = point.y - pressPoint_.y;
            float left = annotationStartBounds_.x;
            float top = annotationStartBounds_.y;
            float right = annotationStartBounds_.right();
            float bottom = annotationStartBounds_.bottom();
            if (activeAnnotationCorner_ == 0 || activeAnnotationCorner_ == 3) {
                left = std::clamp(left + dx, 0.0f, right - 8.0f);
            }
            if (activeAnnotationCorner_ == 1 || activeAnnotationCorner_ == 2) {
                right = std::clamp(right + dx, left + 8.0f, width());
            }
            if (activeAnnotationCorner_ == 0 || activeAnnotationCorner_ == 1) {
                top = std::clamp(top + dy, 0.0f, bottom - 8.0f);
            }
            if (activeAnnotationCorner_ == 2 || activeAnnotationCorner_ == 3) {
                bottom = std::clamp(bottom + dy, top + 8.0f, height());
            }
            const Rect newBounds = Rect::fromLTRB(left, top, right, bottom);
            CaptureAnnotation resized = dragOriginalAnnotation_;
            CaptureScene::resize(resized, annotationStartBounds_, newBounds);
            *item = std::move(resized);
            if (std::fabs(dx) >= 0.5f || std::fabs(dy) >= 0.5f) {
                dragChanged_ = true;
            }
        }
    } else {
        if (hasSelection_) {
            ToolbarLayout layout = computeToolbar();
            if (layout.mainRect.contains(point) || (layout.hasProps && layout.propRect.contains(point))) {
                const auto& items = layout.mainRect.contains(point) ? layout.items : layout.propItems;
                hoveredHit_ = hitToolbarItems(items, point);
            } else {
                hoveredHit_ = ToolbarHit{};
            }
        } else {
            hoveredHit_ = ToolbarHit{};
            refreshAutoTargets();
        }
    }
    invalidate();
}

void CaptureOverlay::applySelection(const Rect& rect)
{
    const Rect clipped = clampRect(rect, width(), height());
    if (clipped.width < kMinSelection || clipped.height < kMinSelection) {
        return;
    }
    selection_ = clipped;
    hasSelection_ = true;
    selectedAnnotation_ = -1;
    editingIndex_ = -1;
    textEditing_ = false;
    imeComposition_.clear();
    hasDraft_ = false;
    scene_.clear();
    colorCopiedText_.clear();
    colorCopiedTimer_.stop();
    activeTool_ = CaptureTool::Select;
    autoTargets_.clear();
    autoTargetIndex_ = 0;
    hoveredHit_ = ToolbarHit{};
    invalidate();
}

int CaptureOverlay::hitSelectionHandle(const Point& point) const
{
    if (!hasSelection_) {
        return -1;
    }
    const Point handles[8] = {
        { selection_.x, selection_.y },
        { selection_.x + selection_.width * 0.5f, selection_.y },
        { selection_.right(), selection_.y },
        { selection_.right(), selection_.y + selection_.height * 0.5f },
        { selection_.right(), selection_.bottom() },
        { selection_.x + selection_.width * 0.5f, selection_.bottom() },
        { selection_.x, selection_.bottom() },
        { selection_.x, selection_.y + selection_.height * 0.5f },
    };
    int best = -1;
    float bestDistance = kHandleHit;
    for (int i = 0; i < 8; ++i) {
        const float d = distance(point, handles[i]);
        if (d <= bestDistance) {
            bestDistance = d;
            best = i;
        }
    }
    return best;
}

void CaptureOverlay::updateSelectionFromHandle(const Point& rawPoint)
{
    const Point point = clampPoint(rawPoint, width(), height());
    float left = dragOriginRect_.x;
    float top = dragOriginRect_.y;
    float right = dragOriginRect_.right();
    float bottom = dragOriginRect_.bottom();
    const float minSize = kMinSelection;
    switch (activeSelectionHandle_) {
    case 0:
        left = std::clamp(point.x, 0.0f, right - minSize);
        top = std::clamp(point.y, 0.0f, bottom - minSize);
        break;
    case 1:
        top = std::clamp(point.y, 0.0f, bottom - minSize);
        break;
    case 2:
        right = std::clamp(point.x, left + minSize, width());
        top = std::clamp(point.y, 0.0f, bottom - minSize);
        break;
    case 3:
        right = std::clamp(point.x, left + minSize, width());
        break;
    case 4:
        right = std::clamp(point.x, left + minSize, width());
        bottom = std::clamp(point.y, top + minSize, height());
        break;
    case 5:
        bottom = std::clamp(point.y, top + minSize, height());
        break;
    case 6:
        left = std::clamp(point.x, 0.0f, right - minSize);
        bottom = std::clamp(point.y, top + minSize, height());
        break;
    case 7:
        left = std::clamp(point.x, 0.0f, right - minSize);
        break;
    default:
        return;
    }
    selection_ = Rect::fromLTRB(left, top, right, bottom);
}

int CaptureOverlay::nextStepNumber() const
{
    int maxStep = 0;
    for (const CaptureAnnotation& item : scene_.items()) {
        if (item.kind == CaptureAnnotationKind::Step) {
            maxStep = std::max(maxStep, item.step);
        }
    }
    return maxStep + 1;
}

float CaptureOverlay::strokeWidthForSize(CaptureTool tool, int sizeIndex) const
{
    return draftStrokeWidth(tool, sizeIndex);
}

float CaptureOverlay::fontSizeForSize(int sizeIndex) const
{
    const float sizes[3] = { 18.0f, 24.0f, 32.0f };
    return sizes[std::clamp(sizeIndex, 0, 2)];
}

int CaptureOverlay::sizeIndexForAnnotation(const CaptureAnnotation& item) const
{
    switch (item.kind) {
    case CaptureAnnotationKind::Text: {
        if (item.fontSize < 21.0f) {
            return 0;
        }
        if (item.fontSize < 28.0f) {
            return 1;
        }
        return 2;
    }
    case CaptureAnnotationKind::Step: {
        if (item.bounds.width < 25.0f) {
            return 0;
        }
        if (item.bounds.width < 32.0f) {
            return 1;
        }
        return 2;
    }
    case CaptureAnnotationKind::Highlighter: {
        if (item.strokeWidth < 13.0f) {
            return 0;
        }
        if (item.strokeWidth < 19.0f) {
            return 1;
        }
        return 2;
    }
    case CaptureAnnotationKind::Mosaic: {
        if (item.strokeWidth < 12.0f) {
            return 0;
        }
        if (item.strokeWidth < 17.0f) {
            return 1;
        }
        return 2;
    }
    default: {
        if (item.strokeWidth < 2.75f) {
            return 0;
        }
        if (item.strokeWidth < 4.25f) {
            return 1;
        }
        return 2;
    }
    }
}

void CaptureOverlay::applySizeToAnnotation(CaptureAnnotation& item, int sizeIndex) const
{
    const int index = std::clamp(sizeIndex, 0, 2);
    if (item.kind == CaptureAnnotationKind::Text) {
        item.fontSize = fontSizeForSize(index);
        item.bounds.height = std::max(item.bounds.height, item.fontSize * 1.35f);
        return;
    }
    if (item.kind == CaptureAnnotationKind::Step) {
        const float diameter = strokeWidthForSize(CaptureTool::Step, index);
        const float cx = item.bounds.x + item.bounds.width * 0.5f;
        const float cy = item.bounds.y + item.bounds.height * 0.5f;
        item.bounds = Rect{ cx - diameter * 0.5f, cy - diameter * 0.5f, diameter, diameter };
        item.strokeWidth = 2.0f;
        return;
    }
    item.strokeWidth = strokeWidthForSize(toolForAnnotationKind(item.kind), index);
}

void CaptureOverlay::syncStyleFromAnnotation(const CaptureAnnotation& item)
{
    for (int i = 0; i < 6; ++i) {
        if (kPalette[i].r == item.color.r && kPalette[i].g == item.color.g && kPalette[i].b == item.color.b) {
            currentColorIndex_ = i;
            currentColor_ = kPalette[i];
            break;
        }
    }
    currentSizeIndex_ = sizeIndexForAnnotation(item);
}

void CaptureOverlay::applyStyleToSelection()
{
    if (selectedAnnotation_ < 0) {
        return;
    }
    CaptureAnnotation* item = scene_.itemAt(selectedAnnotation_);
    if (item == nullptr) {
        return;
    }
    scene_.beginEdit();
    item->color = currentColor_;
    applySizeToAnnotation(*item, currentSizeIndex_);
    scene_.commitEdit();
}

void CaptureOverlay::startTextEditing(const Point& point)
{
    scene_.beginEdit();
    CaptureAnnotation item = makeDraft(CaptureTool::Text, point, currentColor_, currentSizeIndex_, 0);
    scene_.normalize(item);
    scene_.addItem(item);
    editingIndex_ = scene_.count() - 1;
    selectedAnnotation_ = editingIndex_;
    textEditing_ = true;
    imeComposition_.clear();
    if (onTextEditingChanged_) {
        onTextEditingChanged_(true);
    }
    updateEditingTextBounds();
    invalidate();
}

void CaptureOverlay::updateEditingTextBounds()
{
    if (!textEditing_ || editingIndex_ < 0) {
        return;
    }
    CaptureAnnotation* item = scene_.itemAt(editingIndex_);
    if (item == nullptr) {
        return;
    }
    const theme::Tokens& t = theme::tokens();
    const Size measured = render::measureText(t.fontFamily, item->fontSize, true, item->text + imeComposition_);
    item->bounds.width = std::max(item->fontSize * 0.7f, measured.width + 4.0f);
    item->bounds.height = std::max(item->fontSize * 1.35f, measured.height + 2.0f);
}

void CaptureOverlay::finishTextEditing(bool commit)
{
    if (!textEditing_) {
        return;
    }
    const int index = editingIndex_;
    CaptureAnnotation* item = scene_.itemAt(index);
    const bool keep = commit && item != nullptr && !item->text.empty();
    if (keep) {
        updateEditingTextBounds();
        scene_.normalize(*item);
        scene_.commitEdit();
        selectedAnnotation_ = index;
    } else {
        scene_.cancelEdit();
        selectedAnnotation_ = -1;
    }
    editingIndex_ = -1;
    textEditing_ = false;
    imeComposition_.clear();
    if (onTextEditingChanged_) {
        onTextEditingChanged_(false);
    }
    invalidate();
}

void CaptureOverlay::chooseTool(CaptureTool tool)
{
    if (textEditing_) {
        finishTextEditing(true);
    }
    activeTool_ = tool;
    if (tool != CaptureTool::Select) {
        selectedAnnotation_ = -1;
    }
    hasDraft_ = false;
    dragMode_ = DragMode::None;
    invalidate();
}

void CaptureOverlay::selectAnnotation(int index)
{
    selectedAnnotation_ = index;
    if (const CaptureAnnotation* item = scene_.itemAt(index)) {
        syncStyleFromAnnotation(*item);
    }
    invalidate();
}

void CaptureOverlay::finishWithAction(CaptureAction action)
{
    if (finished_ || !hasSelection_) {
        return;
    }
    if (textEditing_) {
        finishTextEditing(true);
    }
    std::shared_ptr<const Image> output = composeOutput();
    if (!output) {
        return;
    }
    finished_ = true;
    if (onFinish_) {
        onFinish_(std::move(output), action);
    }
}

void CaptureOverlay::requestPrivacyMask()
{
    if (finished_ || !hasSelection_ || privacyBusy_ || !onPrivacyRequest_) {
        return;
    }
    if (textEditing_) {
        finishTextEditing(true);
    }
    std::shared_ptr<const Image> output = composeOutput();
    if (!output) {
        showPrivacyNotice(L"无法读取截图区域", 2200);
        return;
    }
    privacySelection_ = selection_;
    privacyBusy_ = true;
    privacyNoticeTimer_.stop();
    privacyNotice_ = L"正在识别敏感信息…";
    invalidate();
    onPrivacyRequest_(std::move(output));
}

void CaptureOverlay::showPrivacyNotice(const std::wstring& text, int durationMs)
{
    privacyNotice_ = text;
    privacyNoticeTimer_.stop();
    if (durationMs > 0) {
        privacyNoticeTimer_.start(durationMs, [this]() {
            privacyNotice_.clear();
            invalidate();
        });
    }
    invalidate();
}

void CaptureOverlay::completePrivacyScan(const std::vector<Rect>& imageRects, int imageWidth, int imageHeight,
                                         const std::wstring& error)
{
    privacyBusy_ = false;
    if (!error.empty()) {
        showPrivacyNotice(L"识别失败：" + error, 3200);
        return;
    }
    if (!hasSelection_) {
        privacyBusy_ = false;
        privacyNotice_.clear();
        privacyNoticeTimer_.stop();
        invalidate();
        return;
    }
    const bool selectionUnchanged =
        std::abs(selection_.x - privacySelection_.x) < 0.5f &&
        std::abs(selection_.y - privacySelection_.y) < 0.5f &&
        std::abs(selection_.width - privacySelection_.width) < 0.5f &&
        std::abs(selection_.height - privacySelection_.height) < 0.5f;
    if (!selectionUnchanged) {
        showPrivacyNotice(L"选区已变化，已取消自动打码", 2400);
        return;
    }
    const Rect clipped = clampRect(privacySelection_, width(), height());
    if (imageWidth <= 0 || imageHeight <= 0 || clipped.width <= 0.0f || clipped.height <= 0.0f) {
        showPrivacyNotice(L"未发现可打码的敏感信息", 2400);
        return;
    }
    const float sx = clipped.width / static_cast<float>(imageWidth);
    const float sy = clipped.height / static_cast<float>(imageHeight);
    std::vector<Rect> logicalRects;
    for (const Rect& r : imageRects) {
        const float l = std::clamp(r.x, 0.0f, static_cast<float>(imageWidth));
        const float t = std::clamp(r.y, 0.0f, static_cast<float>(imageHeight));
        const float rr = std::clamp(r.right(), 0.0f, static_cast<float>(imageWidth));
        const float b = std::clamp(r.bottom(), 0.0f, static_cast<float>(imageHeight));
        if (rr - l < 2.0f || b - t < 2.0f) {
            continue;
        }
        const float logL = std::clamp(clipped.x + l * sx - 2.0f, clipped.x, clipped.right());
        const float logT = std::clamp(clipped.y + t * sy - 2.0f, clipped.y, clipped.bottom());
        const float logR = std::clamp(clipped.x + rr * sx + 2.0f, clipped.x, clipped.right());
        const float logB = std::clamp(clipped.y + b * sy + 2.0f, clipped.y, clipped.bottom());
        Rect logical{ logL, logT, std::max(0.0f, logR - logL), std::max(0.0f, logB - logT) };
        if (logical.width < 4.0f || logical.height < 4.0f) {
            continue;
        }
        logicalRects.push_back(logical);
    }
    if (logicalRects.empty()) {
        showPrivacyNotice(L"未发现可打码的敏感信息", 2400);
        return;
    }
    scene_.beginEdit();
    const float mosaicSize = std::max(16.0f, draftStrokeWidth(CaptureTool::Mosaic, currentSizeIndex_));
    for (const Rect& logical : logicalRects) {
        CaptureAnnotation item;
        item.kind = CaptureAnnotationKind::Mosaic;
        item.bounds = logical;
        item.strokeWidth = mosaicSize;
        scene_.addItem(item);
    }
    scene_.commitEdit();
    selectedAnnotation_ = -1;
    showPrivacyNotice(L"已自动打码 " + std::to_wstring(logicalRects.size()) + L" 处敏感信息（可撤销）", 2600);
}

void CaptureOverlay::cancelCurrentDrag()
{
    if (dragMode_ == DragMode::MoveAnnotation || dragMode_ == DragMode::ResizeAnnotation) {
        scene_.cancelEdit();
    } else if (dragMode_ == DragMode::SelectDrag && hadPreviousSelection_) {
        selection_ = previousSelection_;
        hasSelection_ = true;
    } else if (dragMode_ == DragMode::MoveSelection || dragMode_ == DragMode::ResizeSelection) {
        selection_ = dragOriginRect_;
    }
    dragMode_ = DragMode::None;
    dragMoved_ = false;
    dragChanged_ = false;
    activeSelectionHandle_ = -1;
    activeAnnotationHost_ = -1;
    activeAnnotationCorner_ = -1;
    hasDraft_ = false;
    draft_ = CaptureAnnotation{};
    invalidate();
}

void CaptureOverlay::removeSelectedAnnotation()
{
    if (selectedAnnotation_ < 0 || selectedAnnotation_ >= scene_.count()) {
        return;
    }
    scene_.beginEdit();
    std::vector<CaptureAnnotation> items = scene_.items();
    items.erase(items.begin() + selectedAnnotation_);
    scene_.setItems(std::move(items));
    scene_.commitEdit();
    selectedAnnotation_ = -1;
    invalidate();
}

void CaptureOverlay::nudgeAnnotation(float dx, float dy)
{
    if (selectedAnnotation_ < 0) {
        return;
    }
    CaptureAnnotation* item = scene_.itemAt(selectedAnnotation_);
    if (item == nullptr) {
        return;
    }
    const Rect bounds = CaptureScene::boundsOf(*item);
    dx = std::clamp(dx, -bounds.x, std::max(0.0f, width() - bounds.right()));
    dy = std::clamp(dy, -bounds.y, std::max(0.0f, height() - bounds.bottom()));
    if (dx == 0.0f && dy == 0.0f) {
        return;
    }
    scene_.beginEdit();
    translateAnnotation(*item, dx, dy);
    scene_.commitEdit();
    invalidate();
}

void CaptureOverlay::onMouseDown(Event& event)
{
    if (finished_) {
        return;
    }
    if (event.button != MouseButton::Left) {
        event.handled = true;
        if (event.button == MouseButton::Right) {
            // Defer cancellation until the right button is released so the overlay
            // still owns the input when Windows dispatches the matching mouse-up.
            pendingRightCancel_ = true;
            return;
        }
        if (dragMode_ != DragMode::None) {
            cancelCurrentDrag();
        }
        if (textEditing_) {
            finishTextEditing(false);
        }
        if (onCancel_) {
            finished_ = true;
            onCancel_();
        }
        return;
    }
    event.handled = true;
    const Point point{ event.x, event.y };
    pressPoint_ = point;
    currentPoint_ = point;
    cursor_ = point;
    pointerInside_ = true;
    dragMoved_ = false;
    dragChanged_ = false;
    pressedHit_ = ToolbarHit{};
    pressOnToolbar_ = false;

    if (textEditing_) {
        const CaptureAnnotation* editing = scene_.itemAt(editingIndex_);
        if (editing == nullptr || !editing->bounds.contains(point)) {
            finishTextEditing(true);
        }
    }

    if (hasSelection_) {
        ToolbarLayout layout = computeToolbar();
        const bool inMain = layout.mainRect.contains(point);
        const bool inProps = layout.hasProps && layout.propRect.contains(point);
        if (inMain || inProps) {
            pressOnToolbar_ = true;
            pressedHit_ = hitToolbarItems(inMain ? layout.items : layout.propItems, point);
            hoveredHit_ = pressedHit_;
            invalidate();
            return;
        }
        if (textEditing_) {
            return;
        }
        if (selection_.contains(point)) {
            if (activeTool_ == CaptureTool::Select) {
                // Screenshot markup is append-only: existing selection and annotations are not
                // edited or resized; mistakes are handled with undo/redo.
                selectedAnnotation_ = -1;
                hoveredHit_ = ToolbarHit{};
                return;
            }
            if (activeTool_ == CaptureTool::Text) {
                startTextEditing(point);
                return;
            }
            draft_ = makeDraft(activeTool_, point, currentColor_, currentSizeIndex_, nextStepNumber());
            if (activeTool_ == CaptureTool::Step) {
                scene_.normalize(draft_);
            }
            hasDraft_ = true;
            dragMode_ = DragMode::DrawAnnotation;
            return;
        }
        hadPreviousSelection_ = true;
        previousSelection_ = selection_;
        pendingAutoTargetValid_ = false;
        dragMode_ = DragMode::SelectPending;
        return;
    }

    pendingAutoTarget_ = currentAutoTarget();
    pendingAutoTargetValid_ = !pendingAutoTarget_.empty();
    hadPreviousSelection_ = false;
    dragMode_ = DragMode::SelectPending;
    autoTargets_.clear();
    invalidate();
}

void CaptureOverlay::onMouseUp(Event& event)
{
    if (finished_) {
        return;
    }
    if (event.button != MouseButton::Left) {
        event.handled = true;
        if (event.button == MouseButton::Right && pendingRightCancel_) {
            pendingRightCancel_ = false;
            finishTextEditing(false);
            if (onCancel_) {
                finished_ = true;
                onCancel_();
            }
        }
        return;
    }
    event.handled = true;
    const Point point{ event.x, event.y };
    cursor_ = point;
    currentPoint_ = point;

    if (pressOnToolbar_) {
        const ToolbarLayout layout = computeToolbar();
        const ToolbarHit hit = hitToolbar(point);
        if (hit.valid && hit.kind == pressedHit_.kind && hit.value == pressedHit_.value) {
            switch (hit.kind) {
            case ToolbarItemKind::Tool:
                chooseTool(static_cast<CaptureTool>(hit.value));
                break;
            case ToolbarItemKind::Undo:
                if (scene_.undo()) {
                    selectedAnnotation_ = -1;
                }
                break;
            case ToolbarItemKind::Redo:
                if (scene_.redo()) {
                    selectedAnnotation_ = -1;
                }
                break;
            case ToolbarItemKind::Privacy:
                requestPrivacyMask();
                break;
            case ToolbarItemKind::Long:
                finishWithAction(CaptureAction::Long);
                break;
            case ToolbarItemKind::Ocr:
                finishWithAction(CaptureAction::Ocr);
                break;
            case ToolbarItemKind::Pin:
                finishWithAction(CaptureAction::Pin);
                break;
            case ToolbarItemKind::Save:
                finishWithAction(CaptureAction::Save);
                break;
            case ToolbarItemKind::Cancel:
                if (onCancel_) {
                    finished_ = true;
                    onCancel_();
                }
                break;
            case ToolbarItemKind::Confirm:
                finishWithAction(CaptureAction::Copy);
                break;
            case ToolbarItemKind::Color:
                currentColorIndex_ = std::clamp(hit.value, 0, 5);
                currentColor_ = kPalette[currentColorIndex_];
                applyStyleToSelection();
                break;
            case ToolbarItemKind::Size:
                currentSizeIndex_ = std::clamp(hit.value, 0, 2);
                applyStyleToSelection();
                break;
            }
        }
        pressOnToolbar_ = false;
        pressedHit_ = ToolbarHit{};
        hoveredHit_ = layout.mainRect.contains(point) || (layout.hasProps && layout.propRect.contains(point))
                          ? hitToolbar(point)
                          : ToolbarHit{};
        invalidate();
        return;
    }

    const DragMode mode = dragMode_;
    dragMode_ = DragMode::None;
    if (mode == DragMode::SelectPending) {
        if (!hadPreviousSelection_ && pendingAutoTargetValid_ && !pendingAutoTarget_.empty()) {
            applySelection(pendingAutoTarget_);
        } else if (hadPreviousSelection_) {
            selection_ = previousSelection_;
            hasSelection_ = true;
        }
        pendingAutoTargetValid_ = false;
    } else if (mode == DragMode::SelectDrag) {
        const Rect rect = normalizedRect(pressPoint_, clampPoint(currentPoint_, width(), height()));
        if (rect.width >= kMinSelection && rect.height >= kMinSelection) {
            applySelection(rect);
        } else if (hadPreviousSelection_) {
            selection_ = previousSelection_;
            hasSelection_ = true;
        }
        pendingAutoTargetValid_ = false;
    } else if (mode == DragMode::MoveSelection) {
        selection_ = clampRect(selection_, width(), height());
    } else if (mode == DragMode::ResizeSelection) {
        // Selection already updated during movement.
    } else if (mode == DragMode::DrawAnnotation) {
        if (hasDraft_) {
            if (activeTool_ == CaptureTool::Step) {
                scene_.normalize(draft_);
            }
            if (draftIsValid(draft_)) {
                scene_.beginEdit();
                scene_.addItem(draft_);
                scene_.commitEdit();
                selectedAnnotation_ = -1;
            }
        }
        hasDraft_ = false;
        draft_ = CaptureAnnotation{};
    } else if (mode == DragMode::MoveAnnotation || mode == DragMode::ResizeAnnotation) {
        if (dragChanged_) {
            scene_.commitEdit();
        } else {
            scene_.cancelEdit();
        }
    }

    dragMoved_ = false;
    dragChanged_ = false;
    activeSelectionHandle_ = -1;
    activeAnnotationHost_ = -1;
    activeAnnotationCorner_ = -1;
    hasDraft_ = false;
    draft_ = CaptureAnnotation{};
    if (!hasSelection_) {
        refreshAutoTargets();
    }
    invalidate();
}

void CaptureOverlay::onDoubleClick(Event& event)
{
    if (finished_ || event.button != MouseButton::Left) {
        return;
    }
    const Point point{ event.x, event.y };
    if (!hasSelection_ || textEditing_ || !selection_.contains(point)) {
        return;
    }
    const ToolbarLayout layout = computeToolbar();
    if (layout.mainRect.contains(point) || (layout.hasProps && layout.propRect.contains(point))) {
        return;
    }
    if (scene_.hitTest(point) >= 0) {
        return;
    }
    event.handled = true;
    finishWithAction(CaptureAction::Copy);
}

void CaptureOverlay::onKeyChar(Event& event)
{
    if (finished_ || !textEditing_) {
        return;
    }
    const wchar_t ch = event.ch;
    if (ch < 32 || ch == 127) {
        return;
    }
    CaptureAnnotation* item = scene_.itemAt(editingIndex_);
    if (item == nullptr) {
        return;
    }
    item->text.push_back(ch);
    imeComposition_.clear();
    updateEditingTextBounds();
    invalidate();
    event.handled = true;
}

void CaptureOverlay::onImeComposition(const std::wstring& text)
{
    if (!textEditing_) {
        return;
    }
    imeComposition_ = text;
    updateEditingTextBounds();
    invalidate();
}

void CaptureOverlay::onImeCommit(const std::wstring& text)
{
    if (!textEditing_) {
        return;
    }
    if (!text.empty()) {
        if (CaptureAnnotation* item = scene_.itemAt(editingIndex_)) {
            item->text += text;
        }
    }
    imeComposition_.clear();
    updateEditingTextBounds();
    invalidate();
}

void CaptureOverlay::onImeEnd()
{
    if (!textEditing_) {
        return;
    }
    imeComposition_.clear();
    updateEditingTextBounds();
    invalidate();
}

bool CaptureOverlay::caretRect(Rect& pageRect) const
{
    if (!textEditing_) {
        return false;
    }
    const CaptureAnnotation* item = scene_.itemAt(editingIndex_);
    if (item == nullptr) {
        return false;
    }
    pageRect = item->bounds;
    return true;
}

CursorShape CaptureOverlay::cursorAt(const Point& point) const
{
    if (finished_) {
        return CursorShape::Arrow;
    }
    if (hasSelection_) {
        const ToolbarLayout layout = computeToolbar();
        if (layout.mainRect.contains(point) || (layout.hasProps && layout.propRect.contains(point))) {
            return hitToolbar(point).valid ? CursorShape::Hand : CursorShape::Arrow;
        }
        if (textEditing_) {
            return CursorShape::IBeam;
        }
        if (selection_.contains(point)) {
            if (activeTool_ == CaptureTool::Select) {
                return CursorShape::Arrow;
            }
            if (activeTool_ == CaptureTool::Text) {
                return CursorShape::IBeam;
            }
        }
    }
    return CursorShape::BigCrosshair;
}

void CaptureOverlay::onKeyDown(Event& event)
{
    if (finished_) {
        return;
    }
    const unsigned key = event.key;
    if (textEditing_) {
        event.handled = true;
        if (key == Key::Escape) {
            finishTextEditing(false);
        } else if (key == Key::Enter) {
            finishTextEditing(true);
        } else if (key == Key::Backspace) {
            if (CaptureAnnotation* item = scene_.itemAt(editingIndex_)) {
                if (!item->text.empty()) {
                    item->text.pop_back();
                    updateEditingTextBounds();
                    invalidate();
                }
            }
        }
        return;
    }

    if (event.ctrl) {
        if (key == Key::Z) {
            event.handled = true;
            if (event.shift) {
                if (scene_.redo()) {
                    selectedAnnotation_ = -1;
                }
            } else if (scene_.undo()) {
                selectedAnnotation_ = -1;
            }
            invalidate();
            return;
        }
        if (key == Key::Y) {
            event.handled = true;
            if (scene_.redo()) {
                selectedAnnotation_ = -1;
            }
            invalidate();
            return;
        }
        if (key == Key::C) {
            event.handled = true;
            finishWithAction(CaptureAction::Copy);
            return;
        }
        if (key == Key::S) {
            event.handled = true;
            if (saveEnabled_) {
                finishWithAction(CaptureAction::Save);
            }
            return;
        }
        return;
    }
    if (event.alt) {
        return;
    }

    if (key == Key::Escape) {
        event.handled = true;
        if (dragMode_ != DragMode::None) {
            cancelCurrentDrag();
        } else if (selectedAnnotation_ >= 0) {
            selectedAnnotation_ = -1;
            invalidate();
        } else if (activeTool_ != CaptureTool::Select) {
            chooseTool(CaptureTool::Select);
        } else if (hasSelection_) {
            hasSelection_ = false;
            selection_ = Rect{};
            scene_.clear();
            hoveredHit_ = ToolbarHit{};
            pressedHit_ = ToolbarHit{};
            autoTargets_.clear();
            privacyBusy_ = false;
            privacyNotice_.clear();
            privacyNoticeTimer_.stop();
            invalidate();
        } else if (onCancel_) {
            finished_ = true;
            onCancel_();
        }
        return;
    }
    if (key == Key::Enter) {
        if (hasSelection_) {
            event.handled = true;
            finishWithAction(CaptureAction::Copy);
        }
        return;
    }
    if (key == Key::Delete) {
        if (selectedAnnotation_ >= 0) {
            event.handled = true;
            removeSelectedAnnotation();
        }
        return;
    }
    if (key == Key::Tab && !hasSelection_) {
        if (!autoTargets_.empty()) {
            event.handled = true;
            autoTargetIndex_ = (autoTargetIndex_ + 1) % static_cast<int>(autoTargets_.size());
            invalidate();
        }
        return;
    }
    if (key == Key::C && !hasSelection_ && pointerInside_ && background_ && background_->valid()) {
        const int bgW = background_->width();
        const int bgH = background_->height();
        const int px = std::clamp(static_cast<int>(std::lround(cursor_.x * imageScale_)), 0, bgW - 1);
        const int py = std::clamp(static_cast<int>(std::lround(cursor_.y * imageScale_)), 0, bgH - 1);
        Color pixel;
        if (background_->pixelAt(px, py, pixel)) {
            wchar_t hex[16]{};
            swprintf(hex, 16, L"#%02X%02X%02X", pixel.r, pixel.g, pixel.b);
            colorCopiedText_ = std::wstring(L"已复制颜色  ") + hex;
            platform::setClipboardText(hex);
            colorCopiedTimer_.start(1600, [this]() {
                colorCopiedText_.clear();
                invalidate();
            });
            event.handled = true;
            invalidate();
        }
        return;
    }
    if (key == Key::Left || key == Key::Right || key == Key::Up || key == Key::Down) {
        const float step = event.shift ? 10.0f : 1.0f;
        float dx = 0.0f;
        float dy = 0.0f;
        if (key == Key::Left) {
            dx = -step;
        } else if (key == Key::Right) {
            dx = step;
        } else if (key == Key::Up) {
            dy = -step;
        } else {
            dy = step;
        }
        (void)dx;
        (void)dy;
        return;
    }

    switch (key) {
    case Key::V: chooseTool(CaptureTool::Select); break;
    case Key::R: chooseTool(CaptureTool::Rect); break;
    case Key::E: chooseTool(CaptureTool::Ellipse); break;
    case Key::A: chooseTool(CaptureTool::Arrow); break;
    case Key::B: chooseTool(CaptureTool::Pen); break;
    case Key::H: chooseTool(CaptureTool::Highlighter); break;
    case Key::T: chooseTool(CaptureTool::Text); break;
    case Key::M: chooseTool(CaptureTool::Mosaic); break;
    case Key::N: chooseTool(CaptureTool::Step); break;
    case Key::P:
        if (hasSelection_) {
            finishWithAction(CaptureAction::Pin);
        }
        break;
    case Key::O:
        if (hasSelection_) {
            finishWithAction(CaptureAction::Ocr);
        }
        break;
    case Key::D:
        if (hasSelection_) {
            requestPrivacyMask();
        }
        break;
    case Key::L:
        if (hasSelection_) {
            finishWithAction(CaptureAction::Long);
        }
        break;
    default: return;
    }
    event.handled = true;
}

// ---------------------------------------------------------------------------
// Toolbar layout and painting
// ---------------------------------------------------------------------------

CaptureOverlay::ToolbarHit CaptureOverlay::hitToolbarItems(const std::vector<ToolbarItemLayout>& items,
                                                          const Point& point)
{
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
        if (it->rect.contains(point)) {
            return it->hit;
        }
    }
    return ToolbarHit{};
}

CaptureOverlay::ToolbarLayout CaptureOverlay::computeToolbar() const
{
    ToolbarLayout layout;
    if (!hasSelection_ || selection_.empty() || width() <= 0.0f || height() <= 0.0f) {
        return layout;
    }

    // Main row relative layout.
    float cursorX = kToolbarPadding;
    int previousGroup = -1;
    struct Entry {
        ToolbarHit hit;
        int group;
    };
    std::vector<Entry> entries;
    for (const ToolButtonDef& def : kToolDefs) {
        entries.push_back(Entry{ ToolbarHit{ true, ToolbarItemKind::Tool, static_cast<int>(def.tool) }, def.group });
    }
    const Entry actionEntries[] = {
        { ToolbarHit{ true, ToolbarItemKind::Undo, 0 }, 1 },
        { ToolbarHit{ true, ToolbarItemKind::Redo, 0 }, 1 },
        { ToolbarHit{ true, ToolbarItemKind::Privacy, 0 }, 2 },
        { ToolbarHit{ true, ToolbarItemKind::Long, 0 }, 2 },
        { ToolbarHit{ true, ToolbarItemKind::Ocr, 0 }, 2 },
        { ToolbarHit{ true, ToolbarItemKind::Pin, 0 }, 2 },
        { ToolbarHit{ true, ToolbarItemKind::Save, 0 }, 2 },
        { ToolbarHit{ true, ToolbarItemKind::Cancel, 0 }, 3 },
        { ToolbarHit{ true, ToolbarItemKind::Confirm, 0 }, 3 },
    };
    for (const Entry& entry : actionEntries) {
        if (entry.hit.kind == ToolbarItemKind::Save && !saveEnabled_) {
            continue;
        }
        entries.push_back(entry);
    }
    for (size_t i = 0; i < entries.size(); ++i) {
        const Entry& entry = entries[i];
        if (previousGroup >= 0 && entry.group != previousGroup) {
            cursorX += kToolbarGroupGap;
        }
        ToolbarItemLayout item;
        item.hit = entry.hit;
        item.rect = Rect{ cursorX, (kToolbarHeight - kToolbarButton) * 0.5f, kToolbarButton, kToolbarButton };
        const bool lastOfGroup = (i + 1 == entries.size()) || entries[i + 1].group != entry.group;
        item.separatorAfter = lastOfGroup && i + 1 != entries.size();
        layout.items.push_back(item);
        cursorX += kToolbarButton + kToolbarGap;
        previousGroup = entry.group;
    }
    const float mainWidth = cursorX - kToolbarGap + kToolbarPadding;
    const float mainHeight = kToolbarHeight;

    layout.hasProps = isDrawingTool(activeTool_) || selectedAnnotation_ >= 0 || textEditing_;
    float propWidth = 0.0f;
    if (layout.hasProps) {
        float px = kPropPadding;
        for (int i = 0; i < 6; ++i) {
            ToolbarItemLayout item;
            item.hit = ToolbarHit{ true, ToolbarItemKind::Color, i };
            item.rect = Rect{ px, (kPropHeight - kColorButton) * 0.5f, kColorButton, kColorButton };
            layout.propItems.push_back(item);
            px += kColorButton + kPropGap;
        }
        px -=
            kPropGap; // remove trailing gap before divider
        const float dividerGap = 8.0f;
        px += dividerGap * 2.0f;
        for (int i = 0; i < 3; ++i) {
            ToolbarItemLayout item;
            item.hit = ToolbarHit{ true, ToolbarItemKind::Size, i };
            item.rect = Rect{ px, (kPropHeight - kSizeButton) * 0.5f, kSizeButton, kSizeButton };
            layout.propItems.push_back(item);
            px += kSizeButton + kPropGap;
        }
        propWidth = px - kPropGap + kPropPadding;
    }

    const float propTotal = layout.hasProps ? (kPropGapY + kPropHeight) : 0.0f;
    const float totalHeight = mainHeight + propTotal;
    const float gap = kToolbarGapY;
    const float spaceBelow = height() - selection_.bottom() - gap - kEdgeMargin;
    const float spaceAbove = selection_.y - gap - kEdgeMargin;

    float mainY = 0.0f;
    float propY = 0.0f;
    bool placePropsAfter = true;
    bool below = true;
    bool inside = false;

    if (spaceBelow >= totalHeight) {
        below = true;
        mainY = selection_.bottom() + gap;
        propY = mainY + mainHeight + kPropGapY;
        placePropsAfter = true;
    } else if (spaceAbove >= totalHeight) {
        below = false;
        placePropsAfter = false;
        mainY = selection_.y - gap - mainHeight;
        propY = mainY - kPropGapY - kPropHeight;
    } else if (selection_.height >= totalHeight + 20.0f) {
        inside = true;
        below = true;
        placePropsAfter = false;
        mainY = selection_.bottom() - 10.0f - mainHeight;
        propY = mainY - kPropGapY - kPropHeight;
    } else {
        inside = true;
        below = false;
        placePropsAfter = true;
        mainY = selection_.y + 10.0f;
        propY = mainY + mainHeight + kPropGapY;
    }

    const float mainX = std::clamp(selection_.x + (selection_.width - mainWidth) * 0.5f, kEdgeMargin,
                                   std::max(kEdgeMargin, width() - mainWidth - kEdgeMargin));
    const float propX = std::clamp(mainX + (mainWidth - propWidth) * 0.5f, kEdgeMargin,
                                   std::max(kEdgeMargin, width() - propWidth - kEdgeMargin));
    const float topClamp = std::max(kEdgeMargin, height() - totalHeight - kEdgeMargin);
    mainY = std::clamp(mainY, kEdgeMargin, topClamp);
    if (layout.hasProps) {
        propY = std::clamp(propY, kEdgeMargin, std::max(kEdgeMargin, height() - kPropHeight - kEdgeMargin));
    }

    layout.mainRect = Rect{ mainX, mainY, mainWidth, mainHeight };
    for (ToolbarItemLayout& item : layout.items) {
        item.rect.x += mainX;
        item.rect.y += mainY;
    }
    if (layout.hasProps) {
        layout.propRect = Rect{ propX, propY, propWidth, kPropHeight };
        for (ToolbarItemLayout& item : layout.propItems) {
            item.rect.x += propX;
            item.rect.y += propY;
        }
    }
    layout.propsAfterMain = placePropsAfter;
    layout.belowSelection = below;
    layout.insideSelection = inside;
    return layout;
}

CaptureOverlay::ToolbarHit CaptureOverlay::hitToolbar(const Point& point) const
{
    const ToolbarLayout layout = computeToolbar();
    if (layout.mainRect.contains(point)) {
        return hitToolbarItems(layout.items, point);
    }
    if (layout.hasProps && layout.propRect.contains(point)) {
        return hitToolbarItems(layout.propItems, point);
    }
    return ToolbarHit{};
}

std::wstring CaptureOverlay::tooltipText(const ToolbarHit& hit) const
{
    switch (hit.kind) {
    case ToolbarItemKind::Tool: {
        const CaptureTool tool = static_cast<CaptureTool>(hit.value);
        switch (tool) {
        case CaptureTool::Select: return L"选择  V";
        case CaptureTool::Rect: return L"矩形  R";
        case CaptureTool::Ellipse: return L"椭圆  E";
        case CaptureTool::Arrow: return L"箭头  A";
        case CaptureTool::Pen: return L"画笔  B";
        case CaptureTool::Highlighter: return L"荧光笔  H";
        case CaptureTool::Text: return L"文字  T";
        case CaptureTool::Mosaic: return L"马赛克  M";
        case CaptureTool::Step: return L"序号  N";
        }
        break;
    }
    case ToolbarItemKind::Undo: return L"撤销  Ctrl+Z";
    case ToolbarItemKind::Redo: return L"重做  Ctrl+Y";
    case ToolbarItemKind::Privacy: return privacyBusy_ ? L"正在识别敏感信息…" : L"自动隐私打码  D";
    case ToolbarItemKind::Long: return L"滚动长截图  L";
    case ToolbarItemKind::Ocr: return L"识别文字并复制  O";
    case ToolbarItemKind::Pin: return L"钉到最前  P";
    case ToolbarItemKind::Save: return L"保存  Ctrl+S";
    case ToolbarItemKind::Cancel: return L"取消  Esc";
    case ToolbarItemKind::Confirm: return L"复制并退出  Enter";
    case ToolbarItemKind::Color: return L"颜色";
    case ToolbarItemKind::Size: {
        CaptureAnnotationKind kind = CaptureAnnotationKind::Rect;
        bool hasKind = false;
        if (selectedAnnotation_ >= 0) {
            if (const CaptureAnnotation* item = scene_.itemAt(selectedAnnotation_)) {
                kind = item->kind;
                hasKind = true;
            }
        }
        if (!hasKind) {
            kind = draft_.kind;
            if (activeTool_ == CaptureTool::Text) {
                return L"字号";
            }
            if (activeTool_ == CaptureTool::Step) {
                return L"序号大小";
            }
            if (activeTool_ == CaptureTool::Mosaic) {
                return L"马赛克大小";
            }
            if (activeTool_ == CaptureTool::Highlighter) {
                return L"荧光笔粗细";
            }
            return L"线条粗细";
        }
        if (kind == CaptureAnnotationKind::Text) {
            return L"字号";
        }
        if (kind == CaptureAnnotationKind::Mosaic) {
            return L"马赛克大小";
        }
        if (kind == CaptureAnnotationKind::Step) {
            return L"序号大小";
        }
        return L"线条粗细";
    }
    }
    return L"";
}

void CaptureOverlay::paintTooltipText(Painter& painter, const Rect& anchor, const std::wstring& text, bool preferBelow) const
{
    if (text.empty()) {
        return;
    }
    const theme::Tokens& t = theme::tokens();
    const Size measured = painter.measureText(text, 11.0f, FontWeight::Medium);
    const float w = measured.width + 18.0f;
    const float h = 26.0f;
    float x = anchor.x + (anchor.width - w) * 0.5f;
    float y = preferBelow ? anchor.bottom() + 8.0f : anchor.y - h - 8.0f;
    if (y + h > height() - kEdgeMargin) {
        y = anchor.y - h - 8.0f;
    }
    if (y < kEdgeMargin) {
        y = anchor.bottom() + 8.0f;
    }
    x = std::clamp(x, kEdgeMargin, std::max(kEdgeMargin, width() - w - kEdgeMargin));
    y = std::clamp(y, kEdgeMargin, std::max(kEdgeMargin, height() - h - kEdgeMargin));
    const Rect rect{ x, y, w, h };
    painter.fillRoundRect(rect, 7.0f, t.tooltipBg.withAlpha(246));
    painter.strokeRoundRect(rect, 7.0f, t.tooltipBorder, 1.0f);
    painter.drawText(text, rect, t.textPrimary, 11.0f, FontWeight::Medium, TextAlign::Center, TextVAlign::Middle,
                     false);
}

void CaptureOverlay::paintTooltip(Painter& painter, const ToolbarHit& hit) const
{
    if (!hit.valid) {
        return;
    }
    const ToolbarLayout layout = computeToolbar();
    Rect anchor;
    bool found = false;
    bool preferBelow = false;
    for (const ToolbarItemLayout& item : layout.items) {
        if (item.hit.kind == hit.kind && item.hit.value == hit.value) {
            anchor = item.rect;
            found = true;
            break;
        }
    }
    if (!found) {
        for (const ToolbarItemLayout& item : layout.propItems) {
            if (item.hit.kind == hit.kind && item.hit.value == hit.value) {
                anchor = item.rect;
                found = true;
                preferBelow = layout.propsAfterMain;
                break;
            }
        }
    }
    if (found) {
        paintTooltipText(painter, anchor, tooltipText(hit), preferBelow);
    }
}

void CaptureOverlay::paintToolbarItem(Painter& painter, const ToolbarItemLayout& item, bool primary) const
{
    const theme::Tokens& t = theme::tokens();
    const bool hovered =
        hoveredHit_.valid && hoveredHit_.kind == item.hit.kind && hoveredHit_.value == item.hit.value;
    const bool pressed = pressOnToolbar_ && pressedHit_.valid && pressedHit_.kind == item.hit.kind &&
                         pressedHit_.value == item.hit.value;
    bool active = false;
    bool disabled = false;
    if (item.hit.kind == ToolbarItemKind::Tool) {
        active = activeTool_ == static_cast<CaptureTool>(item.hit.value);
    } else if (item.hit.kind == ToolbarItemKind::Undo) {
        disabled = !scene_.canUndo();
    } else if (item.hit.kind == ToolbarItemKind::Redo) {
        disabled = !scene_.canRedo();
    } else if (item.hit.kind == ToolbarItemKind::Privacy) {
        active = privacyBusy_;
        disabled = !hasSelection_ || privacyBusy_;
    } else if (item.hit.kind == ToolbarItemKind::Long) {
        disabled = !hasSelection_ || privacyBusy_;
    } else if (item.hit.kind == ToolbarItemKind::Ocr) {
        disabled = !hasSelection_ || privacyBusy_;
    } else if (item.hit.kind == ToolbarItemKind::Pin) {
        disabled = !hasSelection_;
    } else if (item.hit.kind == ToolbarItemKind::Save) {
        disabled = !hasSelection_;
    }

    const Rect r = item.rect;
    if (primary) {
        const Color bg = pressed ? t.accentPressed : (hovered ? t.accentHover : t.accent);
        painter.fillRoundRect(r, 9.0f, bg);
        painter.strokeRoundRect(r, 9.0f, Color::rgb(255, 255, 255).withAlpha(48), 1.0f);
    } else if (active) {
        painter.fillRoundRect(r, 9.0f, t.accent.withAlpha(76));
        painter.strokeRoundRect(r, 9.0f, t.accent.withAlpha(205), 1.0f);
    } else if (pressed) {
        painter.fillRoundRect(r, 9.0f, Color::rgb(255, 255, 255).withAlpha(34));
    } else if (hovered) {
        painter.fillRoundRect(r, 9.0f, Color::rgb(255, 255, 255).withAlpha(18));
    }

    Color fg = t.textSecondary;
    if (disabled) {
        fg = t.textDisabled.withAlpha(125);
    } else if (primary) {
        fg = t.textOnAccent;
    } else if (active || hovered) {
        fg = Color::rgb(255, 255, 255);
    }

    const float iconSize = 18.0f;
    const Rect iconRect{ r.x + (r.width - iconSize) * 0.5f, r.y + (r.height - iconSize) * 0.5f, iconSize,
                         iconSize };
    const wchar_t* svg = nullptr;
    switch (item.hit.kind) {
    case ToolbarItemKind::Tool: {
        const CaptureTool tool = static_cast<CaptureTool>(item.hit.value);
        svg = toolSvg(tool);
        if (tool == CaptureTool::Step) {
            painter.drawIcon(svg, iconRect, fg, 1.5f);
            painter.drawText(L"1", iconRect, fg, 10.0f, FontWeight::Bold, TextAlign::Center, TextVAlign::Middle,
                             false);
            return;
        }
        break;
    }
    case ToolbarItemKind::Undo: svg = undoRedoSvg(false); break;
    case ToolbarItemKind::Redo: svg = undoRedoSvg(true); break;
    case ToolbarItemKind::Privacy: svg = privacySvg(); break;
    case ToolbarItemKind::Long: svg = longSvg(); break;
    case ToolbarItemKind::Ocr: svg = ocrSvg(); break;
    case ToolbarItemKind::Pin: svg = pinSvg(); break;
    case ToolbarItemKind::Save: svg = saveSvg(); break;
    case ToolbarItemKind::Cancel: svg = cancelSvg(); break;
    case ToolbarItemKind::Confirm: svg = confirmSvg(); break;
    default: break;
    }
    if (svg != nullptr) {
        painter.drawIcon(svg, iconRect, fg, primary ? 2.0f : 1.7f);
    }
}

void CaptureOverlay::paintPropertyRow(Painter& painter) const
{
    const theme::Tokens& t = theme::tokens();
    const ToolbarLayout layout = computeToolbar();
    if (!layout.hasProps) {
        return;
    }
    for (const ToolbarItemLayout& item : layout.propItems) {
        const bool hovered =
            hoveredHit_.valid && hoveredHit_.kind == item.hit.kind && hoveredHit_.value == item.hit.value;
        if (item.hit.kind == ToolbarItemKind::Color) {
            const int index = std::clamp(item.hit.value, 0, 5);
            const bool selected = index == currentColorIndex_;
            const Rect dot{ item.rect.x + (item.rect.width - 15.0f) * 0.5f,
                            item.rect.y + (item.rect.height - 15.0f) * 0.5f, 15.0f, 15.0f };
            if (selected) {
                const Rect ring = dot.inset(-3.0f, -3.0f);
                painter.strokeEllipse(ring, t.accent.withAlpha(235), 1.6f);
            }
            painter.fillEllipse(dot, kPalette[index]);
            painter.strokeEllipse(dot, Color::rgb(255, 255, 255).withAlpha(selected ? 210 : 135), 1.0f);
            if (hovered && !selected) {
                painter.strokeEllipse(dot.inset(-2.0f, -2.0f), Color::rgb(255, 255, 255).withAlpha(120), 1.0f);
            }
        } else if (item.hit.kind == ToolbarItemKind::Size) {
            const int index = std::clamp(item.hit.value, 0, 2);
            const bool selected = index == currentSizeIndex_;
            if (selected) {
                painter.fillRoundRect(item.rect, 7.0f, t.accent.withAlpha(76));
                painter.strokeRoundRect(item.rect, 7.0f, t.accent.withAlpha(195), 1.0f);
            } else if (hovered) {
                painter.fillRoundRect(item.rect, 7.0f, Color::rgb(255, 255, 255).withAlpha(18));
            }
            const float diameters[3] = { 6.0f, 9.0f, 13.0f };
            const float diameter = diameters[index];
            const Rect dot{ item.rect.x + (item.rect.width - diameter) * 0.5f,
                            item.rect.y + (item.rect.height - diameter) * 0.5f, diameter, diameter };
            const Color dotColor = selected ? Color::rgb(255, 255, 255) : Color::rgb(210, 222, 238);
            painter.fillEllipse(dot, dotColor);
        }
    }
    // Separator between the palette and the size group.
    Rect lastColor;
    Rect firstSize;
    bool hasColor = false;
    bool hasSize = false;
    for (const ToolbarItemLayout& item : layout.propItems) {
        if (item.hit.kind == ToolbarItemKind::Color) {
            lastColor = item.rect;
            hasColor = true;
        } else if (item.hit.kind == ToolbarItemKind::Size && !hasSize) {
            firstSize = item.rect;
            hasSize = true;
        }
    }
    if (hasColor && hasSize) {
        const float x = (lastColor.right() + firstSize.x) * 0.5f;
        painter.strokeLine(Point{ x, layout.propRect.y + 11.0f }, Point{ x, layout.propRect.bottom() - 11.0f },
                           Color::rgb(255, 255, 255).withAlpha(36), 1.0f);
    }
}

void CaptureOverlay::paintToolbar(Painter& painter) const
{
    const theme::Tokens& t = theme::tokens();
    const ToolbarLayout layout = computeToolbar();
    if (layout.mainRect.empty()) {
        return;
    }

    const Color toolbarTop = Color::rgba(31, 46, 72, 246);
    const Color toolbarBottom = Color::rgba(17, 27, 45, 250);
    for (int i = 3; i >= 1; --i) {
        const float spread = static_cast<float>(i) * 2.0f;
        painter.fillRoundRect(layout.mainRect.inset(-spread, -spread), 14.0f + spread,
                              Color::rgb(0, 0, 0).withAlpha(static_cast<uint8_t>(10 + i * 5)));
    }
    painter.fillRoundRectGradient(layout.mainRect, 14.0f, toolbarTop, toolbarBottom);
    painter.strokeRoundRect(layout.mainRect, 14.0f, Color::rgb(255, 255, 255).withAlpha(42), 1.0f);
    painter.strokeRoundRect(layout.mainRect.inset(1.0f, 1.0f), 13.0f,
                            Color::rgb(255, 255, 255).withAlpha(18), 1.0f);

    for (const ToolbarItemLayout& item : layout.items) {
        paintToolbarItem(painter, item, item.hit.kind == ToolbarItemKind::Confirm);
        if (item.separatorAfter) {
            const float x = item.rect.right() + kToolbarGroupGap * 0.5f;
            painter.strokeLine(Point{ x, layout.mainRect.y + 13.0f }, Point{ x, layout.mainRect.bottom() - 13.0f },
                               Color::rgb(255, 255, 255).withAlpha(30), 1.0f);
        }
    }

    if (layout.hasProps) {
        for (int i = 2; i >= 1; --i) {
            const float spread = static_cast<float>(i) * 1.5f;
            painter.fillRoundRect(layout.propRect.inset(-spread, -spread), 12.0f + spread,
                                  Color::rgb(0, 0, 0).withAlpha(static_cast<uint8_t>(8 + i * 5)));
        }
        painter.fillRoundRectGradient(layout.propRect, 12.0f, Color::rgba(27, 41, 65, 246),
                                      Color::rgba(18, 29, 47, 249));
        painter.strokeRoundRect(layout.propRect, 12.0f, Color::rgb(255, 255, 255).withAlpha(38), 1.0f);
        paintPropertyRow(painter);
    }

    if (hoveredHit_.valid) {
        paintTooltip(painter, hoveredHit_);
    }
    (void)t;
}

void CaptureOverlay::paintSelectionChrome(Painter& painter, const Rect& rect, bool handles, bool autoTarget) const
{
    (void)handles;
    (void)autoTarget;
    if (rect.empty()) {
        return;
    }
    // Auto-detected and manually dragged regions are the same screenshot pre-selection:
    // one clear 4px theme-colored solid frame, no outlines, glow, handles or labels.
    const Color border = theme::tokens().accent;
    painter.strokeRoundRect(rect, 0.0f, border, 4.0f);
}

void CaptureOverlay::paintSelectionBadge(Painter& painter) const
{
    if (!hasSelection_ || selection_.empty()) {
        return;
    }
    const theme::Tokens& t = theme::tokens();
    const int pw = std::max(0, static_cast<int>(std::lround(selection_.width * imageScale_)));
    const int ph = std::max(0, static_cast<int>(std::lround(selection_.height * imageScale_)));
    std::wstring text = std::to_wstring(pw) + L" × " + std::to_wstring(ph);
    Color pixelColor;
    bool hasColor = false;
    if (pointerInside_ && background_ && background_->valid()) {
        const int px = std::clamp(static_cast<int>(std::lround(cursor_.x * imageScale_)), 0,
                                  background_->width() - 1);
        const int py = std::clamp(static_cast<int>(std::lround(cursor_.y * imageScale_)), 0,
                                  background_->height() - 1);
        hasColor = background_->pixelAt(px, py, pixelColor);
    }
    if (hasColor) {
        wchar_t hex[16]{};
        swprintf(hex, 16, L"#%02X%02X%02X", pixelColor.r, pixelColor.g, pixelColor.b);
        text += L"  ·  ";
        text += hex;
    }
    const Size measured = painter.measureText(text, 11.0f, FontWeight::Medium);
    const float dotSpace = hasColor ? 16.0f : 0.0f;
    const float badgeW = measured.width + 20.0f + dotSpace;
    const float badgeH = 24.0f;
    float x = selection_.x;
    float y = selection_.y - badgeH - 8.0f;
    if (y < kEdgeMargin) {
        y = selection_.y + 8.0f;
    }
    x = std::clamp(x, kEdgeMargin, std::max(kEdgeMargin, width() - badgeW - kEdgeMargin));
    y = std::clamp(y, kEdgeMargin, std::max(kEdgeMargin, height() - badgeH - kEdgeMargin));
    const Rect badge{ x, y, badgeW, badgeH };
    painter.fillRoundRect(badge, 7.0f, Color::rgba(16, 25, 39, 232));
    painter.strokeRoundRect(badge, 7.0f, Color::rgb(255, 255, 255).withAlpha(44), 1.0f);
    float textX = badge.x + 10.0f;
    if (hasColor) {
        const Rect dot{ badge.x + 10.0f, badge.y + (badgeH - 10.0f) * 0.5f, 10.0f, 10.0f };
        painter.fillEllipse(dot, pixelColor);
        painter.strokeEllipse(dot, Color::rgb(255, 255, 255).withAlpha(170), 1.0f);
        textX += dotSpace;
    }
    painter.drawText(text, Rect{ textX, badge.y, badge.right() - textX - 10.0f, badgeH },
                     Color::rgb(236, 242, 252), 11.0f, FontWeight::Medium, TextAlign::Left, TextVAlign::Middle,
                     false);
    (void)t;
}

void CaptureOverlay::paintSelectionBadgeIdleTag(Painter& painter, const Rect& rect, bool autoTarget) const
{
    if (rect.empty()) {
        return;
    }
    const int pw = std::max(0, static_cast<int>(std::lround(rect.width * imageScale_)));
    const int ph = std::max(0, static_cast<int>(std::lround(rect.height * imageScale_)));
    std::wstring text = std::to_wstring(pw) + L" × " + std::to_wstring(ph);
    if (autoTarget) {
        text = L"识别区域  " + text;
    }
    const Size measured = painter.measureText(text, autoTarget ? 11.5f : 11.0f, FontWeight::SemiBold);
    const float leading = autoTarget ? 22.0f : 0.0f;
    const float badgeW = measured.width + 20.0f + leading;
    const float badgeH = autoTarget ? 26.0f : 24.0f;
    float x = rect.x;
    float y = rect.y - badgeH - 9.0f;
    if (y < kEdgeMargin) {
        y = rect.y + 9.0f;
    }
    x = std::clamp(x, kEdgeMargin, std::max(kEdgeMargin, width() - badgeW - kEdgeMargin));
    y = std::clamp(y, kEdgeMargin, std::max(kEdgeMargin, height() - badgeH - kEdgeMargin));
    const Rect badge{ x, y, badgeW, badgeH };
    if (autoTarget) {
        painter.fillRoundRect(badge.inset(-1.5f, -1.5f), 9.0f, Color::rgb(0, 0, 0).withAlpha(70));
        painter.fillRoundRectGradient(badge, 8.0f, Color::rgba(46, 126, 246, 248), Color::rgba(26, 88, 205, 250));
        painter.strokeRoundRect(badge, 8.0f, Color::rgb(255, 255, 255).withAlpha(95), 1.0f);
        const Point center{ badge.x + 12.0f, badge.y + badgeH * 0.5f };
        painter.fillEllipse(Rect{ center.x - 4.0f, center.y - 4.0f, 8.0f, 8.0f },
                            Color::rgb(255, 255, 255).withAlpha(245));
        painter.fillEllipse(Rect{ center.x - 1.8f, center.y - 1.8f, 3.6f, 3.6f },
                            Color::rgba(32, 104, 228, 255));
        painter.drawText(text, Rect{ badge.x + 22.0f, badge.y, badgeW - 32.0f, badgeH },
                         Color::rgb(255, 255, 255), 11.5f, FontWeight::SemiBold, TextAlign::Left,
                         TextVAlign::Middle, false);
        return;
    }
    painter.fillRoundRect(badge, 7.0f, Color::rgba(16, 25, 39, 232));
    painter.strokeRoundRect(badge, 7.0f, Color::rgb(255, 255, 255).withAlpha(44), 1.0f);
    painter.drawText(text, badge, Color::rgb(236, 242, 252), 11.0f, FontWeight::Medium, TextAlign::Center,
                     TextVAlign::Middle, false);
}

void CaptureOverlay::paintMagnifier(Painter& painter) const
{
    if (!pointerInside_ || !background_ || !background_->valid()) {
        return;
    }
    if (hasSelection_ && dragMode_ != DragMode::SelectDrag && dragMode_ != DragMode::SelectPending &&
        dragMode_ != DragMode::ResizeSelection) {
        return;
    }
    const int bgW = background_->width();
    const int bgH = background_->height();
    if (bgW <= 0 || bgH <= 0) {
        return;
    }
    const int pxInt = std::clamp(static_cast<int>(std::lround(cursor_.x * imageScale_)), 0, bgW - 1);
    const int pyInt = std::clamp(static_cast<int>(std::lround(cursor_.y * imageScale_)), 0, bgH - 1);
    Color pixel;
    const bool hasColor = background_->pixelAt(pxInt, pyInt, pixel);

    const int sample = 15;
    const int sampleW = std::min(sample, bgW);
    const int sampleH = std::min(sample, bgH);
    const int srcX = std::clamp(pxInt - sampleW / 2, 0, bgW - sampleW);
    const int srcY = std::clamp(pyInt - sampleH / 2, 0, bgH - sampleH);

    const float pad = 10.0f;
    const float lensSize = 132.0f;
    const float gap = 12.0f;
    const float infoW = 146.0f;
    const float cardW = pad + lensSize + gap + infoW + pad;
    const float cardH = pad + lensSize + pad;
    float x = cursor_.x + 26.0f;
    float y = cursor_.y + 24.0f;
    if (x + cardW > width() - 8.0f) {
        x = cursor_.x - cardW - 26.0f;
    }
    if (y + cardH > height() - 8.0f) {
        y = cursor_.y - cardH - 24.0f;
    }
    x = std::clamp(x, 8.0f, std::max(8.0f, width() - cardW - 8.0f));
    y = std::clamp(y, 8.0f, std::max(8.0f, height() - cardH - 8.0f));
    const Rect card{ x, y, cardW, cardH };

    // Card shell: layered soft shadow + deep navy glass with a bright rim.
    for (int i = 3; i >= 1; --i) {
        const float spread = static_cast<float>(i) * 2.2f;
        painter.fillRoundRect(card.inset(-spread, -spread), 18.0f + spread,
                              Color::rgb(0, 0, 0).withAlpha(static_cast<uint8_t>(10 + i * 8)));
    }
    painter.fillRoundRectGradient(card, 18.0f, Color::rgba(28, 44, 70, 250), Color::rgba(12, 21, 36, 252));
    painter.strokeRoundRect(card, 18.0f, Color::rgb(255, 255, 255).withAlpha(70), 1.2f);
    painter.strokeRoundRect(card.inset(1.5f, 1.5f), 16.5f, Color::rgb(124, 184, 255).withAlpha(28), 1.0f);

    const Rect lens{ card.x + pad, card.y + pad, lensSize, lensSize };
    painter.save();
    painter.clipEllipse(lens);
    painter.drawImageRegion(background_, Rect{ static_cast<float>(srcX), static_cast<float>(srcY),
                                               static_cast<float>(sampleW), static_cast<float>(sampleH) },
                            lens, false);
    const float cellW = lensSize / static_cast<float>(sampleW);
    const float cellH = lensSize / static_cast<float>(sampleH);
    // Pixel grid: thin dark lines keep individual source pixels legible on bright content.
    for (int i = 1; i < sampleW; ++i) {
        const float gx = lens.x + static_cast<float>(i) * cellW;
        painter.strokeLine(Point{ gx, lens.y }, Point{ gx, lens.bottom() },
                           Color::rgb(0, 0, 0).withAlpha(58), 1.0f);
    }
    for (int i = 1; i < sampleH; ++i) {
        const float gy = lens.y + static_cast<float>(i) * cellH;
        painter.strokeLine(Point{ lens.x, gy }, Point{ lens.right(), gy },
                           Color::rgb(0, 0, 0).withAlpha(58), 1.0f);
    }
    const float centerX = lens.x + (static_cast<float>(pxInt - srcX) + 0.5f) * cellW;
    const float centerY = lens.y + (static_cast<float>(pyInt - srcY) + 0.5f) * cellH;
    const Rect centerCell{ centerX - cellW * 0.5f, centerY - cellH * 0.5f, cellW, cellH };
    // Crosshair arms stop at the highlighted pixel cell instead of crossing it.
    const Color armShadow = Color::rgb(0, 0, 0).withAlpha(135);
    const Color armLight = Color::rgb(235, 246, 255);
    painter.strokeLine(Point{ lens.x, centerY }, Point{ centerCell.x, centerY }, armShadow, 3.0f);
    painter.strokeLine(Point{ centerCell.right(), centerY }, Point{ lens.right(), centerY }, armShadow, 3.0f);
    painter.strokeLine(Point{ centerX, lens.y }, Point{ centerX, centerCell.y }, armShadow, 3.0f);
    painter.strokeLine(Point{ centerX, centerCell.bottom() }, Point{ centerX, lens.bottom() }, armShadow, 3.0f);
    painter.strokeLine(Point{ lens.x, centerY }, Point{ centerCell.x, centerY }, armLight, 1.2f);
    painter.strokeLine(Point{ centerCell.right(), centerY }, Point{ lens.right(), centerY }, armLight, 1.2f);
    painter.strokeLine(Point{ centerX, lens.y }, Point{ centerX, centerCell.y }, armLight, 1.2f);
    painter.strokeLine(Point{ centerX, centerCell.bottom() }, Point{ centerX, lens.bottom() }, armLight, 1.2f);
    painter.fillRect(centerCell.inset(1.0f, 1.0f), Color::rgb(255, 255, 255).withAlpha(34));
    painter.strokeRoundRect(centerCell.inset(-1.8f, -1.8f), 3.0f, Color::rgb(0, 0, 0).withAlpha(170), 4.0f);
    painter.strokeRoundRect(centerCell.inset(-1.0f, -1.0f), 2.4f, Color::rgb(84, 168, 255), 2.6f);
    painter.strokeRoundRect(centerCell.inset(0.0f, 0.0f), 1.2f, Color::rgb(255, 255, 255), 1.4f);
    // Subtle glass sheen across the top-left of the lens.
    painter.strokeArc(lens.inset(6.0f, 6.0f), 196.0f, 86.0f, Color::rgb(255, 255, 255).withAlpha(40), 2.0f);
    painter.restore();

    // Lens rim: outer dark bezel + accent ring + crisp inner highlight.
    painter.strokeEllipse(lens.inset(-5.0f, -5.0f), Color::rgb(0, 0, 0).withAlpha(90), 8.0f);
    painter.strokeEllipse(lens.inset(-1.0f, -1.0f), Color::rgb(10, 19, 33), 5.4f);
    painter.strokeEllipse(lens.inset(0.8f, 0.8f), Color::rgb(92, 170, 255), 2.0f);
    painter.strokeEllipse(lens.inset(2.6f, 2.6f), Color::rgb(255, 255, 255).withAlpha(150), 1.0f);
    painter.strokeArc(lens.inset(5.0f, 5.0f), 202.0f, 68.0f, Color::rgb(255, 255, 255).withAlpha(150), 1.6f);

    const int screenX = screenOriginX_ + static_cast<int>(std::lround(cursor_.x * imageScale_));
    const int screenY = screenOriginY_ + static_cast<int>(std::lround(cursor_.y * imageScale_));
    const float infoX = lens.right() + gap;
    const float infoTop = card.y + pad + 3.0f;
    painter.drawText(L"放大镜  ·  8×", Rect{ infoX, infoTop, infoW, 18.0f },
                     Color::rgb(140, 194, 255), 11.0f, FontWeight::SemiBold, TextAlign::Left,
                     TextVAlign::Middle, false);
    painter.strokeLine(Point{ infoX, infoTop + 22.0f }, Point{ infoX + infoW, infoTop + 22.0f },
                       Color::rgb(255, 255, 255).withAlpha(26), 1.0f);
    const std::wstring coords = L"X " + std::to_wstring(screenX) + L"   Y " + std::to_wstring(screenY);
    painter.drawText(coords, Rect{ infoX, infoTop + 28.0f, infoW, 24.0f }, Color::rgb(244, 248, 255), 13.0f,
                     FontWeight::SemiBold, TextAlign::Left, TextVAlign::Middle, false);

    const float colorTop = infoTop + 60.0f;
    painter.drawText(L"光标颜色 · C 复制", Rect{ infoX, colorTop, infoW, 16.0f }, Color::rgb(154, 174, 202), 10.5f,
                     FontWeight::Regular, TextAlign::Left, TextVAlign::Middle, false);
    std::wstring hex = L"------";
    std::wstring rgb = L"RGB --, --, --";
    if (hasColor) {
        wchar_t hexBuf[16]{};
        swprintf(hexBuf, 16, L"#%02X%02X%02X", pixel.r, pixel.g, pixel.b);
        hex = hexBuf;
        rgb = L"RGB " + std::to_wstring(pixel.r) + L", " + std::to_wstring(pixel.g) + L", " +
              std::to_wstring(pixel.b);
    }
    const Rect swatch{ infoX, colorTop + 22.0f, 20.0f, 20.0f };
    painter.fillRoundRect(swatch.inset(-1.0f, -1.0f), 6.0f, Color::rgb(0, 0, 0).withAlpha(120));
    if (hasColor) {
        painter.fillRoundRect(swatch, 5.0f, pixel);
    } else {
        painter.fillRoundRect(swatch, 5.0f, Color::rgba(60, 76, 100, 255));
    }
    painter.strokeRoundRect(swatch, 5.0f, Color::rgb(255, 255, 255).withAlpha(200), 1.0f);
    painter.drawText(hex, Rect{ swatch.right() + 8.0f, colorTop + 20.0f, infoW - 28.0f, 22.0f },
                     Color::rgb(244, 248, 255), 13.0f, FontWeight::Bold, TextAlign::Left, TextVAlign::Middle,
                     false);
    painter.drawText(rgb, Rect{ infoX, colorTop + 47.0f, infoW, 18.0f }, Color::rgb(172, 192, 218), 10.5f,
                     FontWeight::Regular, TextAlign::Left, TextVAlign::Middle, false);
    if (!colorCopiedText_.empty()) {
        const Size measured = painter.measureText(colorCopiedText_, 11.5f, FontWeight::SemiBold);
        const float toastW = measured.width + 28.0f;
        const float toastH = 28.0f;
        float toastX = card.x + (card.width - toastW) * 0.5f;
        float toastY = card.bottom() + 10.0f;
        if (toastY + toastH > height() - 8.0f) {
            toastY = card.y - toastH - 10.0f;
        }
        toastX = std::clamp(toastX, 8.0f, std::max(8.0f, width() - toastW - 8.0f));
        toastY = std::clamp(toastY, 8.0f, std::max(8.0f, height() - toastH - 8.0f));
        const Rect toast{ toastX, toastY, toastW, toastH };
        painter.fillRoundRect(toast.inset(-1.5f, -1.5f), 11.0f, Color::rgb(0, 0, 0).withAlpha(80));
        painter.fillRoundRectGradient(toast, 9.5f, Color::rgba(46, 126, 246, 248),
                                      Color::rgba(26, 88, 205, 250));
        painter.strokeRoundRect(toast, 9.5f, Color::rgb(255, 255, 255).withAlpha(85), 1.0f);
        painter.drawText(colorCopiedText_, toast, Color::rgb(255, 255, 255), 11.5f, FontWeight::SemiBold,
                         TextAlign::Center, TextVAlign::Middle, false);
    }
}

void CaptureOverlay::paintSelf(Painter& painter)
{
    const float w = width();
    const float h = height();
    if (background_ && background_->valid()) {
        painter.drawImageRegion(background_,
                                Rect{ 0.0f, 0.0f, static_cast<float>(background_->width()),
                                      static_cast<float>(background_->height()) },
                                Rect{ 0.0f, 0.0f, w, h }, true);
    } else {
        painter.fillRect(Rect{ 0.0f, 0.0f, w, h }, Color::rgb(12, 18, 28));
    }

    Rect activeRect;
    bool isAutoPreview = false;
    if (hasSelection_) {
        activeRect = selection_;
    } else if (dragMode_ == DragMode::SelectDrag) {
        activeRect = selection_;
    } else if (!hasDraft_) {
        const Rect autoTarget = currentAutoTarget();
        if (!autoTarget.empty()) {
            activeRect = autoTarget;
            isAutoPreview = true;
        }
    }

    const Color dim = Color::rgba(7, 11, 18, 128);
    // The initial capture surface stays at full brightness so region recognition
    // can be read clearly. Dimming appears only after an actual selection exists.
    if (hasSelection_ || dragMode_ == DragMode::SelectDrag) {
        const Rect a = clampRect(activeRect, w, h);
        painter.fillRect(Rect{ 0.0f, 0.0f, w, std::max(0.0f, a.y) }, dim);
        painter.fillRect(Rect{ 0.0f, a.bottom(), w, std::max(0.0f, h - a.bottom()) }, dim);
        painter.fillRect(Rect{ 0.0f, a.y, std::max(0.0f, a.x), a.height }, dim);
        painter.fillRect(Rect{ a.right(), a.y, std::max(0.0f, w - a.right()), a.height }, dim);
    }

    if (hasSelection_) {
        CaptureScenePaintContext ctx{ background_, imageScale_ };
        scene_.paint(painter, ctx, textEditing_ ? -1 : selectedAnnotation_);
        if (hasDraft_) {
            CaptureScene::paintAnnotation(painter, draft_, ctx);
        }
        paintWatermark(painter, selection_, selection_);
        if (textEditing_) {
            if (const CaptureAnnotation* item = scene_.itemAt(editingIndex_)) {
                const theme::Tokens& t = theme::tokens();
                const Size typed = painter.measureText(item->text, item->fontSize, FontWeight::Bold);
                if (!imeComposition_.empty()) {
                    const float compX = item->bounds.x + typed.width + 1.0f;
                    painter.drawText(imeComposition_, Rect{ compX, item->bounds.y, 320.0f, item->bounds.height },
                                     Color::rgb(154, 202, 255), item->fontSize, FontWeight::Bold, TextAlign::Left,
                                     TextVAlign::Top, false, t.fontFamily);
                    painter.strokeLine(Point{ compX, item->bounds.y + item->bounds.height - 2.0f },
                                       Point{ compX + painter.measureText(imeComposition_, item->fontSize,
                                                                           FontWeight::Bold)
                                                      .width,
                                              item->bounds.y + item->bounds.height - 2.0f },
                                       Color::rgb(154, 202, 255), 1.0f);
                }
                const Size composed =
                    imeComposition_.empty()
                        ? Size{ 0.0f, 0.0f }
                        : painter.measureText(imeComposition_, item->fontSize, FontWeight::Bold);
                const float caretX = item->bounds.x + typed.width + composed.width + 1.5f;
                painter.strokeLine(Point{ caretX, item->bounds.y + 2.0f },
                                   Point{ caretX, item->bounds.y + item->bounds.height - 2.0f },
                                   Color::rgb(235, 243, 255), 1.6f);
            }
        }
        paintSelectionChrome(painter, selection_, false, false);
        paintToolbar(painter);
    } else if (dragMode_ == DragMode::SelectDrag) {
        paintSelectionChrome(painter, selection_, false, false);
    } else if (isAutoPreview) {
        paintSelectionChrome(painter, activeRect, false, true);
    }

    if (!colorCopiedText_.empty()) {
        const Size measured = painter.measureText(colorCopiedText_, 12.0f, FontWeight::SemiBold);
        const Rect pill{ std::clamp((w - measured.width - 36.0f) * 0.5f, 12.0f, std::max(12.0f, w - 180.0f)),
                         std::max(12.0f, h - 54.0f), measured.width + 36.0f, 32.0f };
        painter.fillRoundRect(pill, 16.0f, Color::rgba(17, 27, 44, 236));
        painter.strokeRoundRect(pill, 16.0f, theme::tokens().accent.withAlpha(210), 1.2f);
        painter.drawText(colorCopiedText_, pill, Color::rgb(236, 243, 255), 12.0f, FontWeight::SemiBold,
                         TextAlign::Center, TextVAlign::Middle, false);
    }
    if (!privacyNotice_.empty()) {
        const theme::Tokens& t = theme::tokens();
        const Size measured = painter.measureText(privacyNotice_, 12.5f, FontWeight::SemiBold);
        const Rect pill{ std::clamp((w - measured.width - 44.0f) * 0.5f, 12.0f, std::max(12.0f, w - 220.0f)),
                         24.0f, measured.width + 44.0f, 36.0f };
        painter.fillRoundRect(pill, 18.0f, Color::rgba(17, 27, 44, 240));
        painter.strokeRoundRect(pill, 18.0f,
                                privacyBusy_ ? t.accent.withAlpha(190) : Color::rgb(255, 255, 255).withAlpha(46),
                                privacyBusy_ ? 1.4f : 1.0f);
        const float dotR = 5.0f;
        painter.fillEllipse(Rect{ pill.x + 15.0f, pill.y + (pill.height - dotR * 2.0f) * 0.5f, dotR * 2.0f,
                                  dotR * 2.0f },
                            privacyBusy_ ? t.accent : Color::rgb(86, 214, 154));
        painter.drawText(privacyNotice_, Rect{ pill.x + 26.0f, pill.y, pill.width - 32.0f, pill.height },
                         Color::rgb(234, 241, 252), 12.5f, FontWeight::SemiBold, TextAlign::Center,
                         TextVAlign::Middle, false);
    }
    (void)kWindowKey;
}

void CaptureOverlay::paintWatermark(Painter& painter, const Rect& target, const Rect& logicalSelection) const
{
    if (!watermarkEnabled_ || watermarkText_.empty() || target.width < 72.0f || target.height < 36.0f) {
        return;
    }
    const float s = imageScale_ > 0.0f ? imageScale_ : 1.0f;
    int luminanceSum = 0;
    int samples = 0;
    if (background_ && background_->valid()) {
        const int bgW = background_->width();
        const int bgH = background_->height();
        const float sampleL = (logicalSelection.x + logicalSelection.width * 0.54f) * s;
        const float sampleT = (logicalSelection.y + logicalSelection.height * 0.74f) * s;
        const float sampleR = logicalSelection.right() * s;
        const float sampleB = logicalSelection.bottom() * s;
        const int left = std::clamp(static_cast<int>(std::lround(sampleL)), 0, bgW - 1);
        const int top = std::clamp(static_cast<int>(std::lround(sampleT)), 0, bgH - 1);
        const int right = std::clamp(static_cast<int>(std::lround(sampleR)), left + 1, bgW);
        const int bottom = std::clamp(static_cast<int>(std::lround(sampleB)), top + 1, bgH);
        for (int gy = 0; gy < 4; ++gy) {
            const int py = top + (bottom - top) * gy / 3;
            for (int gx = 0; gx < 10; ++gx) {
                const int px = left + (right - left) * gx / 9;
                Color pixel;
                if (background_->pixelAt(std::clamp(px, 0, bgW - 1), std::clamp(py, 0, bgH - 1), pixel)) {
                    luminanceSum += pixel.r * 299 + pixel.g * 587 + pixel.b * 114;
                    ++samples;
                }
            }
        }
    }
    const bool lightBackground = samples > 0 && (luminanceSum / samples) / 1000 > 150;
    const Color ink = lightBackground ? Color::rgba(16, 30, 54, 170) : Color::rgba(255, 255, 255, 190);
    const float fontSize = std::clamp(std::min(target.width, target.height) * 0.03f, 12.0f, 26.0f);
    const Size measured = painter.measureText(watermarkText_, fontSize, FontWeight::SemiBold);
    const float margin = std::clamp(std::min(target.width, target.height) * 0.024f, 8.0f, 22.0f);
    Rect box{ target.right() - margin - measured.width - 4.0f, target.bottom() - margin - measured.height - 2.0f,
              measured.width + 8.0f, measured.height + 4.0f };
    if (box.x < target.x || box.y < target.y) {
        return;
    }
    if (!lightBackground) {
        const float shadowOffset = std::max(1.0f, fontSize * 0.055f);
        painter.drawText(watermarkText_, Rect{ box.x + shadowOffset, box.y + shadowOffset, box.width, box.height },
                         Color::rgba(0, 0, 0, 110), fontSize, FontWeight::SemiBold, TextAlign::Center,
                         TextVAlign::Middle, false);
    }
    painter.drawText(watermarkText_, box, ink, fontSize, FontWeight::SemiBold, TextAlign::Center,
                     TextVAlign::Middle, false);
}

std::shared_ptr<const Image> CaptureOverlay::composeOutput() const
{
    if (!hasSelection_ || selection_.empty() || !background_ || !background_->valid()) {
        return nullptr;
    }
    const float s = imageScale_ > 0.0f ? imageScale_ : 1.0f;
    const int bgW = background_->width();
    const int bgH = background_->height();
    const Rect clipped = clampRect(selection_, width(), height());
    const int srcL = std::clamp(static_cast<int>(std::lround(clipped.x * s)), 0, bgW);
    const int srcT = std::clamp(static_cast<int>(std::lround(clipped.y * s)), 0, bgH);
    const int srcR = std::clamp(static_cast<int>(std::lround(clipped.right() * s)), 0, bgW);
    const int srcB = std::clamp(static_cast<int>(std::lround(clipped.bottom() * s)), 0, bgH);
    const int outW = srcR - srcL;
    const int outH = srcB - srcT;
    if (outW <= 0 || outH <= 0) {
        return nullptr;
    }

    Gdiplus::Bitmap bitmap(outW, outH, PixelFormat32bppARGB);
    if (bitmap.GetLastStatus() != Gdiplus::Ok) {
        return nullptr;
    }
    {
        Gdiplus::Graphics graphics(&bitmap);
        graphics.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
        Painter painter(&graphics, 1.0f);
        painter.drawImageRegion(background_,
                                Rect{ static_cast<float>(srcL), static_cast<float>(srcT),
                                      static_cast<float>(outW), static_cast<float>(outH) },
                                Rect{ 0.0f, 0.0f, static_cast<float>(outW), static_cast<float>(outH) }, false);
        graphics.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
        painter.save();
        painter.scale(s, s);
        painter.translate(-clipped.x, -clipped.y);
        CaptureScenePaintContext ctx{ background_, s };
        scene_.paint(painter, ctx, -1);
        paintWatermark(painter, clipped, clipped);
        painter.restore();
        graphics.Flush();
    }

    Gdiplus::Rect lockRect(0, 0, outW, outH);
    Gdiplus::BitmapData data{};
    if (bitmap.LockBits(&lockRect, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &data) != Gdiplus::Ok) {
        return nullptr;
    }
    std::vector<unsigned char> pixels(static_cast<size_t>(outW) * static_cast<size_t>(outH) * 4u);
    const auto* base = static_cast<const unsigned char*>(data.Scan0);
    for (int y = 0; y < outH; ++y) {
        std::memcpy(pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(outW) * 4u,
                    base + static_cast<ptrdiff_t>(y) * data.Stride, static_cast<size_t>(outW) * 4u);
    }
    bitmap.UnlockBits(&data);
    return Image::fromBgra(pixels.data(), outW, outH, true);
}

} // namespace ui::ext