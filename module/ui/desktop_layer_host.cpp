#include "desktop_layer_host.h"

#include <algorithm>

#include "render/painter.h"
#include "theme/tokens.h"

namespace ui::ext {

DesktopLayerHost::DesktopLayerHost()
    : platform::WindowHost([] {
          platform::WindowDesc desc;
          desc.width = 1.0f;
          desc.height = 1.0f;
          desc.margin = 0.0f;
          desc.topMost = true;
          desc.noActivate = false;
          desc.toolWindow = true;
          desc.draggable = false;
          desc.quitOnDestroy = false;
          desc.title = L"Desktop Layer";
          return desc;
      }())
{
    setBackdrop([](Painter& painter, const Rect& rect) {
        const theme::Tokens& t = theme::tokens();
        painter.fillRect(rect, t.overlayDim);
    });
}

bool DesktopLayerHost::cover(const Rect& physicalVirtualRect, float scale)
{
    if (physicalVirtualRect.width <= 0.0f || physicalVirtualRect.height <= 0.0f || scale <= 0.0f) {
        return false;
    }
    if (nativeHandle() == nullptr && !create()) {
        return false;
    }
    resize(physicalVirtualRect.width / scale, physicalVirtualRect.height / scale);
    moveTo(physicalVirtualRect.x, physicalVirtualRect.y);
    show();
    covered_ = true;
    return true;
}

void DesktopLayerHost::dismiss()
{
    if (!covered_) {
        return;
    }
    covered_ = false;
    hide();
}

} // namespace ui::ext