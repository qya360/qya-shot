#include "pin_window_host.h"

#include <algorithm>

#include "base/event.h"
#include "base/page.h"
#include "render/painter.h"
#include "theme/tokens.h"

namespace ui::ext {

class PinWindowHost::PinPage : public Page {
public:
    explicit PinPage(std::function<void()> onClose) : onClose_(std::move(onClose)) {}

    void setImage(std::shared_ptr<const Image> image)
    {
        image_ = std::move(image);
        invalidate();
    }

    void paintSelf(Painter& painter) override
    {
        if (image_ && image_->valid()) {
            painter.drawImageRegion(
                image_,
                Rect{ 0.0f, 0.0f, static_cast<float>(image_->width()), static_cast<float>(image_->height()) },
                Rect{ 0.0f, 0.0f, width(), height() }, false);
        } else {
            painter.fillRect(Rect{ 0.0f, 0.0f, width(), height() }, Color::rgb(16, 24, 38));
        }

        const theme::Tokens& t = theme::tokens();
        const Rect button = closeRect();
        const Color bg = pressedClose_ ? t.accentPressed.withAlpha(235)
                                       : (hoverClose_ ? Color::rgba(18, 28, 44, 238)
                                                      : Color::rgba(18, 28, 44, 176));
        painter.fillEllipse(button, bg);
        painter.strokeEllipse(button, Color::rgb(255, 255, 255).withAlpha(hoverClose_ ? 120 : 70), 1.0f);
        const Rect icon = button.inset(6.0f, 6.0f);
        painter.drawIcon(L"M6 6 L18 18 M18 6 L6 18", icon, Color::rgb(245, 249, 255), 1.9f);
    }

    void onMouseDown(Event& event) override
    {
        if (event.button == MouseButton::Left && closeRect().contains(Point{ event.x, event.y })) {
            pressedClose_ = true;
            event.handled = true;
            invalidate();
        }
    }

    void onMouseUp(Event& event) override
    {
        if (!pressedClose_) {
            return;
        }
        const bool inside = closeRect().contains(Point{ event.x, event.y });
        pressedClose_ = false;
        event.handled = true;
        invalidate();
        if (inside && onClose_) {
            onClose_();
        }
    }

    void onMouseMove(Event& event) override
    {
        const bool hover = closeRect().contains(Point{ event.x, event.y });
        if (hover != hoverClose_) {
            hoverClose_ = hover;
            invalidate();
        }
    }

    void onMouseLeave() override
    {
        if (hoverClose_ || pressedClose_) {
            hoverClose_ = false;
            pressedClose_ = false;
            invalidate();
        }
    }

    CursorShape cursorAt(const Point& point) const override
    {
        return closeRect().contains(point) ? CursorShape::Hand : CursorShape::SizeAll;
    }

private:
    Rect closeRect() const { return Rect{ std::max(0.0f, width() - 32.0f), 8.0f, 24.0f, 24.0f }; }

    std::shared_ptr<const Image> image_;
    std::function<void()> onClose_;
    bool hoverClose_ = false;
    bool pressedClose_ = false;
};

PinWindowHost::PinWindowHost()
    : platform::WindowHost([] {
          platform::WindowDesc desc;
          desc.width = 1.0f;
          desc.height = 1.0f;
          desc.margin = 0.0f;
          desc.topMost = true;
          desc.stayOnBottom = false;
          desc.noActivate = false;
          desc.toolWindow = true;
          desc.draggable = true;
          desc.snapToWorkArea = false;
          desc.quitOnDestroy = false;
          desc.dismissOnDeactivate = false;
          desc.title = L"青芽贴图";
          return desc;
      }())
    , page_(std::make_unique<PinPage>([this]() { close(); }))
{
    setRoot(page_.get());
    setBackdrop([](Painter& painter, const Rect& rect) { painter.clipRect(rect); });
}

PinWindowHost::~PinWindowHost()
{
    setRoot(nullptr);
}

bool PinWindowHost::showImage(std::shared_ptr<const Image> image, const Point& physicalTopLeft, float scale,
                              const Rect& physicalWorkArea)
{
    if (!image || !image->valid()) {
        return false;
    }
    const float s = scale > 0.0f ? scale : 1.0f;
    if (nativeHandle() == nullptr && !create()) {
        return false;
    }
    page_->setImage(image);

    float logicalW = static_cast<float>(image->width()) / s;
    float logicalH = static_cast<float>(image->height()) / s;
    const float workLogicalW = physicalWorkArea.width / s;
    const float workLogicalH = physicalWorkArea.height / s;
    const float maxW = std::max(80.0f, workLogicalW * 0.94f);
    const float maxH = std::max(80.0f, workLogicalH * 0.94f);
    if (logicalW > maxW || logicalH > maxH) {
        const float ratio = std::min(maxW / logicalW, maxH / logicalH);
        logicalW *= ratio;
        logicalH *= ratio;
    }
    resize(logicalW, logicalH);

    float x = physicalTopLeft.x;
    float y = physicalTopLeft.y;
    const float physicalW = logicalW * s;
    const float physicalH = logicalH * s;
    const float maxX = physicalWorkArea.x + physicalWorkArea.width - physicalW - 16.0f;
    const float maxY = physicalWorkArea.y + physicalWorkArea.height - physicalH - 16.0f;
    x = std::clamp(x, physicalWorkArea.x + 16.0f, std::max(physicalWorkArea.x + 16.0f, maxX));
    y = std::clamp(y, physicalWorkArea.y + 16.0f, std::max(physicalWorkArea.y + 16.0f, maxY));
    moveTo(x, y);
    show();
    return true;
}

void PinWindowHost::closePinned()
{
    if (nativeHandle() != nullptr) {
        close();
    }
}

} // namespace ui::ext