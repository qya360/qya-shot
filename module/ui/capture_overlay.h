#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "base/widget.h"
#include "capture_scene.h"
#include "window/timer.h"
#include "render/image.h"

namespace ui::ext {

enum class CaptureAction { Copy, Save, Pin, Ocr, Long };

// Full-virtual-screen capture surface: frozen snapshot, window/control auto target,
// editable selection, floating toolbar, non-destructive annotations and composed
// output. It owns no OS handles and reports finished images through callbacks.
class CaptureOverlay : public Widget {
public:
    CaptureOverlay();

    // `imageScale` is snapshot pixels per logical overlay unit; origin* are physical
    // virtual-screen coordinates used only for the coordinate readout.
    void setBackground(std::shared_ptr<const Image> image, float imageScale, int screenOriginX,
                       int screenOriginY);
    // Logical rectangles ordered from the most specific target to its outer window.
    void setAutoTargetProvider(std::function<std::vector<Rect>(const Point&)> provider);
    void setOnFinish(std::function<void(std::shared_ptr<const Image>, CaptureAction)> callback);
    void setOnCancel(std::function<void()> callback);
    void setWatermark(bool enabled, const std::wstring& text);
    void setSaveEnabled(bool enabled);
    void setOnPrivacyRequest(std::function<void(std::shared_ptr<const Image>)> callback);
    // Applies auto privacy masks; rects are in output-image pixels.
    void completePrivacyScan(const std::vector<Rect>& imageRects, int imageWidth, int imageHeight,
                             const std::wstring& error);

    bool hasSelection() const { return hasSelection_; }
    Rect selection() const { return selection_; }
    int annotationCount() const { return scene_.count(); }
    bool textEditing() const { return textEditing_; }
    void setOnTextEditingChanged(std::function<void(bool)> callback) { onTextEditingChanged_ = std::move(callback); }
    bool cycleAutoTarget();
    std::shared_ptr<const Image> composeOutput() const;
    void reset();

    void onMouseEnter() override;
    void onMouseLeave() override;
    void onMouseMove(Event& event) override;
    void onMouseDown(Event& event) override;
    void onMouseUp(Event& event) override;
    void onDoubleClick(Event& event) override;
    void onKeyDown(Event& event) override;
    void onKeyChar(Event& event) override;
    void onImeComposition(const std::wstring& text) override;
    void onImeCommit(const std::wstring& text) override;
    void onImeEnd() override;
    bool caretRect(Rect& pageRect) const override;
    CursorShape cursorAt(const Point& point) const override;

protected:
    void paintSelf(Painter& painter) override;

private:
    enum class DragMode {
        None,
        SelectPending,
        SelectDrag,
        MoveSelection,
        ResizeSelection,
        DrawAnnotation,
        MoveAnnotation,
        ResizeAnnotation
    };

    enum class ToolbarItemKind { Tool, Undo, Redo, Privacy, Long, Ocr, Pin, Save, Cancel, Confirm, Color, Size };

    struct ToolbarHit {
        bool valid = false;
        ToolbarItemKind kind = ToolbarItemKind::Tool;
        int value = 0;
    };

    struct ToolbarItemLayout {
        ToolbarHit hit;
        Rect rect;
        bool separatorAfter = false;
    };

    struct ToolbarLayout {
        Rect mainRect;
        Rect propRect;
        bool hasProps = false;
        bool propsAfterMain = false;
        bool belowSelection = false;
        bool insideSelection = false;
        std::vector<ToolbarItemLayout> items;
        std::vector<ToolbarItemLayout> propItems;
    };

    ToolbarLayout computeToolbar() const;
    ToolbarHit hitToolbar(const Point& point) const;
    static ToolbarHit hitToolbarItems(const std::vector<ToolbarItemLayout>& items, const Point& point);
    void paintToolbar(Painter& painter) const;
    void paintToolbarItem(Painter& painter, const ToolbarItemLayout& item, bool primary) const;
    void paintPropertyRow(Painter& painter) const;
    void paintTooltip(Painter& painter, const ToolbarHit& hit) const;
    void paintTooltipText(Painter& painter, const Rect& anchor, const std::wstring& text, bool preferBelow = false) const;
    std::wstring tooltipText(const ToolbarHit& hit) const;

    void paintMagnifier(Painter& painter) const;
    void paintSelectionChrome(Painter& painter, const Rect& rect, bool handles, bool autoTarget) const;
    void paintSelectionBadge(Painter& painter) const;
    void paintSelectionBadgeIdleTag(Painter& painter, const Rect& rect, bool autoTarget) const;
    void paintWatermark(Painter& painter, const Rect& target, const Rect& logicalSelection) const;

    void refreshAutoTargets();
    Rect currentAutoTarget() const;
    void applySelection(const Rect& rect);
    void chooseTool(CaptureTool tool);
    void selectAnnotation(int index);
    void finishWithAction(CaptureAction action);
    void requestPrivacyMask();
    void showPrivacyNotice(const std::wstring& text, int durationMs);
    void startTextEditing(const Point& point);
    void finishTextEditing(bool commit);
    void updateEditingTextBounds();
    void updateSelectionFromHandle(const Point& point);
    int hitSelectionHandle(const Point& point) const;
    void cancelCurrentDrag();
    void removeSelectedAnnotation();
    void nudgeAnnotation(float dx, float dy);
    void syncStyleFromAnnotation(const CaptureAnnotation& item);
    void applyStyleToSelection();

    int nextStepNumber() const;
    float strokeWidthForSize(CaptureTool tool, int sizeIndex) const;
    float fontSizeForSize(int sizeIndex) const;
    int sizeIndexForAnnotation(const CaptureAnnotation& item) const;
    void applySizeToAnnotation(CaptureAnnotation& item, int sizeIndex) const;

    std::shared_ptr<const Image> background_;
    float imageScale_ = 1.0f;
    int screenOriginX_ = 0;
    int screenOriginY_ = 0;

    CaptureScene scene_;
    CaptureTool activeTool_ = CaptureTool::Select;
    Color currentColor_ = Color::rgb(255, 82, 82);
    int currentColorIndex_ = 0;
    int currentSizeIndex_ = 1;

    bool hasSelection_ = false;
    Rect selection_;
    Rect dragOriginRect_;
    Rect previousSelection_;
    bool hadPreviousSelection_ = false;
    DragMode dragMode_ = DragMode::None;
    int activeSelectionHandle_ = -1;
    int activeAnnotationHost_ = -1;
    int activeAnnotationCorner_ = -1;
    int selectedAnnotation_ = -1;
    Rect annotationStartBounds_;
    CaptureAnnotation dragOriginalAnnotation_;
    bool dragMoved_ = false;
    bool dragChanged_ = false;

    Point pressPoint_;
    Point currentPoint_;
    Point cursor_{ 0.0f, 0.0f };
    bool pointerInside_ = false;

    CaptureAnnotation draft_;
    bool hasDraft_ = false;

    bool textEditing_ = false;
    int editingIndex_ = -1;
    std::wstring imeComposition_;
    std::wstring colorCopiedText_;
    platform::Timer colorCopiedTimer_;
    bool watermarkEnabled_ = false;
    std::wstring watermarkText_ = L"青芽桌面助手";
    bool saveEnabled_ = false;

    bool privacyBusy_ = false;
    Rect privacySelection_;
    std::wstring privacyNotice_;
    platform::Timer privacyNoticeTimer_;

    std::vector<Rect> autoTargets_;
    int autoTargetIndex_ = 0;
    Point lastAutoQuery_{ 0.0f, 0.0f };
    bool hasAutoQuery_ = false;
    bool pendingRightCancel_ = false;
    Rect pendingAutoTarget_;
    bool pendingAutoTargetValid_ = false;

    ToolbarHit hoveredHit_;
    ToolbarHit pressedHit_;
    bool pressOnToolbar_ = false;
    bool finished_ = false;

    std::function<std::vector<Rect>(const Point&)> autoTargetProvider_;
    std::function<void(std::shared_ptr<const Image>, CaptureAction)> onFinish_;
    std::function<void()> onCancel_;
    std::function<void(bool)> onTextEditingChanged_;
    std::function<void(std::shared_ptr<const Image>)> onPrivacyRequest_;
};

} // namespace ui::ext