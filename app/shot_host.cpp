#include "app/shot_host.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

#include "capture/screen_capture.h"
#include "capture_overlay.h"
#include "config/config_store.h"
#include "desktop_layer_host.h"
#include "ocr/ocr.h"
#include "pin_window_host.h"
#include "win32/clipboard_text.h"

namespace app {

namespace {

class FullFillLayout : public ui::Layout {
public:
    void apply(ui::Widget& host) const override
    {
        if (!host.children().empty()) {
            host.children().front()->setBounds(ui::Rect{ 0.0f, 0.0f, host.width(), host.height() });
        }
    }
    ui::Size measure(const ui::Widget& host) const override { return ui::Size{ host.width(), host.height() }; }
};

class ShotLauncherLayout : public ui::Layout {
public:
    void apply(ui::Widget& host) const override
    {
        const auto& kids = host.children();
        if (kids.size() < 5) {
            return;
        }
        const float w = host.width();
        kids[0]->setBounds(ui::Rect{ 24.0f, 20.0f, w - 48.0f, 28.0f });
        kids[1]->setBounds(ui::Rect{ 24.0f, 50.0f, w - 48.0f, 22.0f });
        kids[2]->setBounds(ui::Rect{ 24.0f, 86.0f, w - 48.0f, 40.0f });
        kids[3]->setBounds(ui::Rect{ 24.0f, 134.0f, w - 48.0f, 32.0f });
        kids[4]->setBounds(ui::Rect{ 24.0f, 178.0f, w - 48.0f, 24.0f });
    }
    ui::Size measure(const ui::Widget& host) const override { return ui::Size{ host.width(), host.height() }; }
};

} // namespace

ShotHost::ShotHost() = default;
ShotHost::~ShotHost() { shutdown(); }

bool ShotHost::start()
{
    settings_ = infra::ConfigStore::loadSettings();

    launcherPage_ = std::make_unique<ui::Page>();
    launcherPage_->setLayout(std::make_unique<ShotLauncherLayout>());
    launcherPage_->add<ui::Label>(L"青芽截图", ui::Label::TextType::Title);
    launcherPage_->add<ui::Label>(L"框选区域，支持标注、复制、贴图与文字识别", ui::Label::TextType::Caption);
    captureButton_ = launcherPage_->add<ui::Button>(L"开始截图", ui::Button::Kind::Primary);
    quitButton_ = launcherPage_->add<ui::Button>(L"退出", ui::Button::Kind::Ghost);
    status_ = launcherPage_->add<ui::Label>(L"就绪", ui::Label::TextType::Caption);
    captureButton_->setOnClicked([this] { startCapture(); });
    quitButton_->setOnClicked([] {
        if (HWND window = GetActiveWindow()) {
            PostMessageW(window, WM_CLOSE, 0, 0);
        }
    });

    const ui::theme::Tokens& t = ui::theme::tokens();
    ui::platform::WindowDesc desc;
    desc.width = 340.0f;
    desc.height = 218.0f;
    desc.margin = t.windowMargin;
    desc.topMost = true;
    desc.toolWindow = true;
    desc.draggable = true;
    desc.snapToWorkArea = true;
    desc.quitOnDestroy = true;
    desc.title = L"青芽截图";

    launcher_ = std::make_unique<ui::ext::GlassWindowHost>(desc);
    launcher_->usePageGlass(true);
    launcher_->setRoot(launcherPage_.get());
    if (!launcher_->create()) {
        launcher_.reset();
        launcherPage_.reset();
        return false;
    }

    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const float scale = launcher_->dpiScale();
    const float physicalW = (desc.width + desc.margin * 2.0f) * scale;
    const float physicalH = (desc.height + desc.margin * 2.0f) * scale;
    const float left = static_cast<float>(workArea.left);
    const float top = static_cast<float>(workArea.top);
    const float workW = static_cast<float>(workArea.right - workArea.left);
    const float workH = static_cast<float>(workArea.bottom - workArea.top);
    launcher_->moveTo(left + std::max(0.0f, (workW - physicalW) * 0.5f),
                      top + std::max(0.0f, (workH - physicalH) * 0.5f));
    launcher_->show();
    return true;
}

void ShotHost::shutdown()
{
    finishCapture();
    pins_.clear();
    launcher_.reset();
    launcherPage_.reset();
}

void ShotHost::setStatus(const std::wstring& text)
{
    if (status_ != nullptr) {
        status_->setText(text);
    }
}

bool ShotHost::startCapture()
{
    if (layer_) {
        return false;
    }
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw <= 0 || vh <= 0) {
        return false;
    }
    const float scale = launcher_ != nullptr ? launcher_->dpiScale() : 1.0f;
    originX_ = vx;
    originY_ = vy;
    scale_ = scale;

    infra::ScreenSnapshot snapshot;
    if (!snapshot.capture(vx, vy, vw, vh)) {
        setStatus(L"屏幕捕获失败");
        return false;
    }
    std::vector<unsigned char> pixels;
    int snapW = 0;
    int snapH = 0;
    if (!snapshot.copyBgra(pixels, snapW, snapH) || snapW <= 0 || snapH <= 0) {
        setStatus(L"无法读取屏幕图像");
        return false;
    }
    std::shared_ptr<const ui::Image> image = ui::Image::fromBgra(pixels.data(), snapW, snapH, true);
    if (!image) {
        setStatus(L"截图缓冲创建失败");
        return false;
    }

    capturePage_ = std::make_unique<ui::Page>();
    capturePage_->setLayout(std::make_unique<FullFillLayout>());
    overlay_ = capturePage_->add<ui::ext::CaptureOverlay>();
    overlay_->setBackground(image, scale, vx, vy);
    overlay_->setSaveEnabled(settings_.screenshotSaveEnabled);
    overlay_->setOnFinish([this](std::shared_ptr<const ui::Image> result, ui::ext::CaptureAction action) {
        handleCaptureFinish(std::move(result), action);
    });
    overlay_->setOnCancel([this] { finishCapture(); });
    capturePage_->setFocus(overlay_);

    layer_ = std::make_unique<ui::ext::DesktopLayerHost>();
    overlay_->setOnTextEditingChanged([this](bool editing) {
        if (layer_ != nullptr) {
            layer_->setImeEnabled(editing);
        }
    });
    layer_->setRoot(capturePage_.get());
    if (!layer_->cover(ui::Rect{ static_cast<float>(vx), static_cast<float>(vy), static_cast<float>(vw),
                                  static_cast<float>(vh) },
                       scale)) {
        finishCapture();
        setStatus(L"无法创建截图覆盖层");
        return false;
    }
    layer_->setImeEnabled(false);
    setStatus(L"请框选截图区域（Esc 取消）");
    return true;
}

void ShotHost::finishCapture()
{
    layer_.reset();
    capturePage_.reset();
    overlay_ = nullptr;
}

void ShotHost::handleCaptureFinish(std::shared_ptr<const ui::Image> image, ui::ext::CaptureAction action)
{
    ui::Point physicalTopLeft{};
    if (overlay_ != nullptr) {
        const ui::Rect selection = overlay_->selection();
        physicalTopLeft = ui::Point{ static_cast<float>(originX_) + selection.x * scale_,
                                     static_cast<float>(originY_) + selection.y * scale_ };
    }
    const float pinScale = scale_;
    finishCapture();

    if (action == ui::ext::CaptureAction::Long) {
        setStatus(L"当前版本暂未包含滚动长截图");
        return;
    }
    if (!image) {
        setStatus(L"截图生成失败");
        return;
    }

    std::vector<unsigned char> pixels;
    int width = 0;
    int height = 0;
    if (!image->copyBgra(pixels, width, height) || width <= 0 || height <= 0) {
        setStatus(L"截图处理失败");
        return;
    }

    if (action == ui::ext::CaptureAction::Ocr) {
        const infra::OcrOutcome outcome = infra::recognizeTextBgra(pixels.data(), width, height);
        if (!outcome.ok) {
            setStatus(L"文字识别失败：" + outcome.error);
        } else if (outcome.text.empty()) {
            setStatus(L"未识别到文字");
        } else if (infra::setSystemClipboardText(outcome.text)) {
            setStatus(L"已识别并复制文字（" + std::to_wstring(outcome.lines.size()) + L" 行）");
        } else {
            setStatus(L"文字识别成功，但写入剪贴板失败");
        }
        return;
    }

    if (action == ui::ext::CaptureAction::Pin) {
        RECT workArea{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        pins_.erase(std::remove_if(pins_.begin(), pins_.end(),
                                   [](const std::unique_ptr<ui::ext::PinWindowHost>& pin) {
                                       return pin == nullptr || pin->nativeHandle() == nullptr;
                                   }),
                    pins_.end());
        auto pin = std::make_unique<ui::ext::PinWindowHost>();
        const ui::Rect workRect{ static_cast<float>(workArea.left), static_cast<float>(workArea.top),
                                 static_cast<float>(workArea.right - workArea.left),
                                 static_cast<float>(workArea.bottom - workArea.top) };
        if (pin->showImage(image, physicalTopLeft, pinScale, workRect)) {
            pins_.push_back(std::move(pin));
            setStatus(L"已贴到最前，可拖动或 Esc 关闭");
        } else {
            setStatus(L"贴图窗口创建失败");
        }
        return;
    }

    if (action == ui::ext::CaptureAction::Copy) {
        setStatus(infra::copyBgraImageToClipboard(pixels.data(), width, height) ? L"已复制到剪贴板"
                                                                               : L"复制到剪贴板失败");
        return;
    }

    const infra::CaptureResult result =
        infra::saveBgraImage(pixels.data(), width, height, settings_.screenshotDir, 0, true);
    if (result.saved) {
        setStatus(L"截图已保存");
    } else {
        setStatus(result.copied ? L"已复制到剪贴板，但保存失败" : L"截图保存失败，请检查保存位置");
    }
}

} // namespace app