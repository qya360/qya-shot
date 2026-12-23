#pragma once

#include <memory>

#include "base/geometry.h"
#include "window/window_host.h"
#include "render/image.h"

namespace ui::ext {

// Always-on-top pinned screenshot window. The image is shown pixel-faithfully,
// the window can be dragged anywhere and closed with its close button or Esc.
class PinWindowHost : public platform::WindowHost {
public:
    PinWindowHost();
    ~PinWindowHost() override;
    PinWindowHost(const PinWindowHost&) = delete;
    PinWindowHost& operator=(const PinWindowHost&) = delete;

    bool showImage(std::shared_ptr<const Image> image, const Point& physicalTopLeft, float scale,
                   const Rect& physicalWorkArea);
    void closePinned();

private:
    class PinPage;
    std::unique_ptr<PinPage> page_;
};

} // namespace ui::ext