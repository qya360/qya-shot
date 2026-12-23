#pragma once

#include "base/geometry.h"
#include "window/window_host.h"

namespace ui::ext {

// Full virtual-screen desktop layer: a topmost borderless window covering every
// monitor, painted with the theme's dim overlay. Used as the base layer for capture
// overlays. It only handles presentation and geometry; the caller supplies the
// physical virtual-screen rectangle and DPI scale (no Win32 calls in this layer).
class DesktopLayerHost : public platform::WindowHost {
public:
    DesktopLayerHost();

    // `physicalVirtualRect` is the virtual screen in physical pixels; `scale` is the
    // DPI scale of the monitor that hosts the layer. Creates, places and shows the layer.
    bool cover(const Rect& physicalVirtualRect, float scale);
    void dismiss();

private:
    bool covered_ = false;
};

} // namespace ui::ext