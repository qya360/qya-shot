#pragma once

#include <memory>
#include <string>
#include <vector>

#include "qya/ui/ui.h"
#include "settings/app_settings.h"
#include "capture_overlay.h"
#include "desktop_layer_host.h"
#include "pin_window_host.h"

namespace app {

// 独立截图产品外壳：常驻启动面板 + 全屏选区捕获层。
class ShotHost {
public:
    ShotHost();
    ~ShotHost();

    ShotHost(const ShotHost&) = delete;
    ShotHost& operator=(const ShotHost&) = delete;

    bool start();
    void shutdown();

private:
    bool startCapture();
    void finishCapture();
    void handleCaptureFinish(std::shared_ptr<const ui::Image> image, ui::ext::CaptureAction action);
    void setStatus(const std::wstring& text);

    core::AppSettings settings_;
    std::unique_ptr<ui::ext::GlassWindowHost> launcher_;
    std::unique_ptr<ui::Page> launcherPage_;
    ui::Label* status_ = nullptr;
    ui::Button* captureButton_ = nullptr;
    ui::Button* quitButton_ = nullptr;

    std::unique_ptr<ui::ext::DesktopLayerHost> layer_;
    std::unique_ptr<ui::Page> capturePage_;
    ui::ext::CaptureOverlay* overlay_ = nullptr;
    int originX_ = 0;
    int originY_ = 0;
    float scale_ = 1.0f;
    std::vector<std::unique_ptr<ui::ext::PinWindowHost>> pins_;
};

} // namespace app