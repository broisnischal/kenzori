#include "yopp/app/app.hpp"

#include "yopp/async/dispatch.hpp"
#include "yopp/graphics/canvas.hpp"
#include "yopp/graphics/gpu_canvas.hpp"
#include "yopp/platform/platform.hpp"
#include "yopp/ui/animation.hpp"
#include "yopp/ui/state.hpp"
#include "yopp/ui/widgets.hpp"

#include <algorithm>
#include <memory>

namespace yopp {

class UiHost;

namespace {
std::vector<std::unique_ptr<UiHost>>& extraHosts();
} // namespace

// Runtime glue between the platform window and the declarative view tree:
// owns the current tree, rebuilds it lazily after invalidate(), lays it out,
// paints it (with screen transitions, overlays, popups, toasts, tooltips),
// and routes input to nodes.
class UiHost : public platform::WindowListener {
public:
    UiHost(App& app, const AppConfig& config) : app_(app), config_(config) {}

    ~UiHost() override {
        if (blinkTimer_) async::clearTimer(blinkTimer_);
        if (toastTimer_) async::clearTimer(toastTimer_);
        if (tooltipTimer_) async::clearTimer(tooltipTimer_);
        anim::detail::setFrameCallback(nullptr);
        app_.host_ = nullptr;
    }

    void adoptApp(std::unique_ptr<App> app) { ownedApp_ = std::move(app); }

    void start() {
        app_.host_ = this;
        registry_.openOverlay = [this](std::function<ui::View()> overlay) {
            app_.showOverlay(std::move(overlay));
        };
        registry_.closeOverlay = [this] { app_.dismissOverlay(); };
        registry_.requestFrame = [this] { redraw(); };
        anim::detail::setFrameCallback([this] { markDirty(); });
        const bool wantGpu =
            config_.renderer == Renderer::Gpu || config_.renderer == Renderer::Auto;
        gpuActive_ = wantGpu && gpuCanvasAvailable();
        window_ = platform::createWindow({config_.title, config_.size, config_.resizable}, this);
        app_.onStart();
    }

    void markDirty() {
        needsRebuild_ = true;
        if (window_) window_->requestRedraw();
    }

    void beginNav(bool /*pushing*/, bool pop) {
        prevRoot_ = root_;
        transDir_ = pop ? -1 : 1;
        transition_.set(0);
        transition_.animateTo(1, std::chrono::milliseconds(220), anim::Easing::EaseOut);
    }

    void onOverlayShown() {
        overlayIn_.set(0);
        overlayIn_.animateTo(1, std::chrono::milliseconds(150), anim::Easing::EaseOut);
    }

    void showToast(std::string message, std::chrono::milliseconds duration) {
        toast_ = std::move(message);
        if (toastTimer_) async::clearTimer(toastTimer_);
        toastTimer_ = async::setTimeout(duration, [this] {
            toast_.clear();
            toastTimer_ = 0;
            redraw();
        });
        redraw();
    }

    // -- WindowListener -----------------------------------------------------

    bool usesGpu() override { return gpuActive_; }

    void onPaint(Bitmap& target, float scale) override {
        prepare({target.width() / scale, target.height() / scale}, scale);
        SoftwareCanvas canvas(target, scale, platform::fontBackend());
        paintFrame(canvas);
    }

    void onPaintGpu(void* dc, int wpx, int hpx, float scale) override {
        prepare({wpx / scale, hpx / scale}, scale);
        auto canvas = createGpuCanvas(dc, wpx, hpx, scale, platform::fontBackend());
        if (canvas) paintFrame(*canvas);
    }

    void prepare(Size logical, float scale) {
        if (scale != scale_ || logical.w != logicalSize_.w || logical.h != logicalSize_.h) {
            needsLayout_ = true;
        }
        scale_ = scale;
        logicalSize_ = logical;
        ensureTree();
    }

    void paintFrame(Canvas& canvas) {
        canvas.clear(config_.background);

        const float t = transition_.get();
        if (prevRoot_ && t < 1) {
            const float w = logicalSize_.w;
            const float prevX = transDir_ > 0 ? -w * 0.25f * t : w * t;
            const float newX = transDir_ > 0 ? w * (1 - t) : -w * 0.25f * (1 - t);
            prevRoot_->paint(canvas, {prevX, 0});
            if (root_) root_->paint(canvas, {newX, 0});
        } else {
            prevRoot_.reset();
            if (root_) root_->paint(canvas, {0, 0});
        }

        if (overlayRoot_) {
            const float ot = overlayIn_.get();
            if (!overlayAnchored_) {
                canvas.fillRect({0, 0, logicalSize_.w, logicalSize_.h},
                                Color{0, 0, 0, std::uint8_t(150 * ot)});
            }
            overlayRoot_->paint(canvas, overlayOrigin_ + Point{0, (1 - ot) * 8});
        }

        if (!toast_.empty()) {
            FontSpec f;
            f.size = 13.5f;
            const Size ts = canvas.measureText(toast_, f);
            const float w = ts.w + 32, h = ts.h + 16;
            const Rect pill{(logicalSize_.w - w) / 2, logicalSize_.h - h - 28, w, h};
            canvas.fillRoundedRect(pill, h / 2, Color::rgb(0x26262C));
            canvas.strokeRoundedRect(pill, h / 2, 1, Color::rgb(0x3A3A42));
            canvas.drawText(toast_, {pill.x + 16, pill.y + 8}, f, ui::theme::text);
        }

        if (!tooltipText_.empty()) {
            FontSpec f;
            f.size = 12.5f;
            const Size ts = canvas.measureText(tooltipText_, f);
            Rect bubble{tooltipPos_.x + 12, tooltipPos_.y + 20, ts.w + 16, ts.h + 10};
            bubble.x = std::clamp(bubble.x, 4.0f, std::max(4.0f, logicalSize_.w - bubble.w - 4));
            if (bubble.bottom() > logicalSize_.h - 4) bubble.y = tooltipPos_.y - bubble.h - 6;
            canvas.fillRoundedRect(bubble, 6, Color::rgb(0x2A2A31));
            canvas.strokeRoundedRect(bubble, 6, 1, Color::rgb(0x3C3C45));
            canvas.drawText(tooltipText_, {bubble.x + 8, bubble.y + 5}, f, ui::theme::text);
        }
    }

    void onResize(Size logicalSize, float scale) override {
        scale_ = scale;
        logicalSize_ = logicalSize;
        needsLayout_ = true;
    }

    void onMouseEvent(const MouseEvent& e) override {
        if (e.type == MouseEventType::Leave) {
            mouseInside_ = false;
            setHovered(nullptr);
            clearTooltip(true);
            return;
        }
        mouseInside_ = true;
        lastMouse_ = e.pos;
        if (!root_) return;

        // The mouse back button navigates.
        if (e.type == MouseEventType::Down &&
            (e.button == MouseButton::X1 || e.button == MouseButton::X2)) {
            if (e.button == MouseButton::X1) app_.pop();
            return;
        }
        // Right-click: context menus.
        if (e.type == MouseEventType::Down && e.button == MouseButton::Right) {
            clearTooltip(true);
            if (ui::ViewNode* ctx = hitAt(e.pos, ui::HitKind::Context)) {
                ctx->contextMenu(e.pos);
            }
            return;
        }
        if (e.type == MouseEventType::Down && e.button != MouseButton::Left) return;

        ui::ViewNode* target = hitAt(e.pos, ui::HitKind::Interactive);
        switch (e.type) {
        case MouseEventType::Move:
            setHovered(target);
            trackTooltip(e.pos);
            if (active_) {
                active_->onPointer(e); // drag (sliders, caret/selection drags, ...)
                redraw();
            }
            break;
        case MouseEventType::Down: {
            clearTooltip(true);
            // Click on the scrim (outside the overlay) dismisses the overlay.
            if (overlayRoot_ &&
                !Rect{overlayOrigin_, overlayRoot_->size()}.contains(e.pos)) {
                app_.dismissOverlay();
                return;
            }
            setHovered(target);
            registry_.focusVisible = false; // mouse focus: no ring
            updateFocus(hitAt(e.pos, ui::HitKind::Focusable));
            active_ = target;
            if (active_) {
                active_->setPressed(true);
                active_->onPointer(e);
            }
            redraw();
            break;
        }
        case MouseEventType::Up:
            if (active_) {
                active_->setPressed(false);
                if (target == active_) active_->activate(); // may call invalidate()
                active_ = nullptr;
                redraw();
            }
            break;
        case MouseEventType::Wheel:
            if (ui::ViewNode* scroller = hitAt(e.pos, ui::HitKind::Wheel)) {
                scroller->onWheel(e.wheelDelta);
                redraw();
            }
            break;
        default:
            break;
        }
    }

    void onKeyEvent(const KeyEvent& e) override {
        if (ui::ViewNode* focused = registry_.find(registry_.focusedKey)) {
            if (focused->onKey(e)) {
                registry_.caretVisible = true;
                redraw();
                return;
            }
        }
        if (!e.down) return;
        if (e.keyCode == keys::Tab) {
            cycleFocus(!e.shift);
            return;
        }
        if (e.keyCode == keys::Escape) {
            if (app_.hasOverlay()) {
                app_.dismissOverlay();
            } else if (!registry_.focusedKey.empty()) {
                updateFocus(nullptr);
                redraw();
            }
            return;
        }
        if (e.alt && e.keyCode == keys::Left) {
            app_.pop();
            return;
        }
        if (e.keyCode == keys::PageUp || e.keyCode == keys::PageDown) {
            if (ui::ViewNode* scroller = hitAt(lastMouse_, ui::HitKind::Wheel)) {
                scroller->onWheel(e.keyCode == keys::PageUp ? 6.0f : -6.0f);
                redraw();
            }
        }
    }

    void onFilesDropped(const std::vector<std::string>& paths, Point pos) override {
        app_.onFilesDropped(paths, pos);
    }

    void onWindowDestroyed() override {
        if (!ownedApp_) return; // primary window: runApp's scope owns this host
        UiHost* self = this;
        async::postToMainThread([self] {
            auto& hosts = extraHosts();
            std::erase_if(hosts, [self](const std::unique_ptr<UiHost>& h) {
                return h.get() == self;
            });
        });
    }

    bool useHandCursor() override { return hovered_ != nullptr; }

private:
    void ensureTree() {
        if (!root_ || needsRebuild_) {
            // The old trees (and any pointers into them) die here.
            hovered_ = nullptr;
            active_ = nullptr;
            tooltipNode_ = nullptr;
            registry_.beginBuild();
            ui::detail::setBuildRegistry(&registry_);
            root_ = (app_.screens_.empty() ? app_.body() : app_.screens_.back()()).node();
            overlayRoot_ = app_.overlay_ ? app_.overlay_().node() : nullptr;
            overlayAnchored_ = app_.overlayAnchor_.has_value();
            ui::detail::setBuildRegistry(nullptr);
            needsRebuild_ = false;
            needsLayout_ = true;
        }
        if (needsLayout_ && root_) {
            const ui::LayoutContext ctx(scale_);
            root_->performLayout(ui::Constraints::tight(logicalSize_), ctx);
            if (overlayRoot_) {
                const Size s = overlayRoot_->performLayout(
                    {0, 0, std::max(0.0f, logicalSize_.w - 32),
                     std::max(0.0f, logicalSize_.h - 32)},
                    ctx);
                if (app_.overlayAnchor_) {
                    const Point a = *app_.overlayAnchor_;
                    float x = std::clamp(a.x, 8.0f,
                                         std::max(8.0f, logicalSize_.w - s.w - 8));
                    float y = (a.y + s.h > logicalSize_.h - 8)
                                  ? std::max(8.0f, a.y - s.h)
                                  : a.y;
                    overlayOrigin_ = {x, y};
                } else {
                    overlayOrigin_ = {(logicalSize_.w - s.w) / 2, (logicalSize_.h - s.h) / 2};
                }
            }
            needsLayout_ = false;
            // Restore hover onto the fresh tree so buttons don't lose their
            // highlight across a click-triggered rebuild.
            if (mouseInside_) setHovered(hitAt(lastMouse_, ui::HitKind::Interactive));
        }
    }

    // Overlays capture all input while present.
    ui::ViewNode* hitAt(Point p, ui::HitKind kind) {
        if (overlayRoot_) return overlayRoot_->hitTest(p - overlayOrigin_, kind);
        return root_ ? root_->hitTest(p, kind) : nullptr;
    }

    void cycleFocus(bool forward) {
        std::vector<std::string> order;
        for (const auto& key : registry_.focusOrder) {
            ui::ViewNode* node = registry_.find(key);
            if (node && node->focusable()) order.push_back(key);
        }
        if (order.empty()) return;
        int index = -1;
        for (int i = 0; i < int(order.size()); ++i) {
            if (order[std::size_t(i)] == registry_.focusedKey) index = i;
        }
        const int count = int(order.size());
        const int next = forward ? (index + 1) % count
                                 : (index <= 0 ? count - 1 : index - 1);
        registry_.focusedKey = order[std::size_t(next)];
        registry_.caretVisible = true;
        registry_.focusVisible = true; // keyboard focus: show the ring
        syncBlinkTimer();
        redraw();
    }

    void updateFocus(ui::ViewNode* node) {
        const std::string newKey = node ? node->focusKey() : std::string{};
        if (newKey == registry_.focusedKey) return;
        registry_.focusedKey = newKey;
        registry_.caretVisible = true;
        syncBlinkTimer();
    }

    void syncBlinkTimer() {
        const bool wantTimer = !registry_.focusedKey.empty();
        if (wantTimer && !blinkTimer_) {
            blinkTimer_ = async::setInterval(std::chrono::milliseconds(500), [this] {
                registry_.caretVisible = !registry_.caretVisible;
                redraw();
            });
        } else if (!wantTimer && blinkTimer_) {
            async::clearTimer(blinkTimer_);
            blinkTimer_ = 0;
        }
    }

    void setHovered(ui::ViewNode* node) {
        if (node == hovered_) return;
        if (hovered_) hovered_->setHovered(false);
        hovered_ = node;
        if (hovered_) hovered_->setHovered(true);
        redraw();
    }

    void trackTooltip(Point pos) {
        ui::ViewNode* tip = hitAt(pos, ui::HitKind::Tooltip);
        if (tip == tooltipNode_) return;
        tooltipNode_ = tip;
        clearTooltip(false);
        if (tooltipNode_) {
            tooltipTimer_ = async::setTimeout(std::chrono::milliseconds(600), [this] {
                tooltipTimer_ = 0;
                if (tooltipNode_) {
                    tooltipText_ = tooltipNode_->tooltip();
                    tooltipPos_ = lastMouse_;
                    redraw();
                }
            });
        }
    }

    void clearTooltip(bool alsoForgetNode) {
        if (alsoForgetNode) tooltipNode_ = nullptr;
        if (tooltipTimer_) {
            async::clearTimer(tooltipTimer_);
            tooltipTimer_ = 0;
        }
        if (!tooltipText_.empty()) {
            tooltipText_.clear();
            redraw();
        }
    }

    void redraw() {
        if (window_) window_->requestRedraw();
    }

    App& app_;
    std::unique_ptr<App> ownedApp_; // set for secondary windows only
    AppConfig config_;
    std::unique_ptr<platform::NativeWindow> window_;

    std::shared_ptr<ui::ViewNode> root_;
    std::shared_ptr<ui::ViewNode> prevRoot_; // during screen transitions
    std::shared_ptr<ui::ViewNode> overlayRoot_;
    Point overlayOrigin_{};
    bool overlayAnchored_ = false;
    ui::StateRegistry registry_;
    bool needsRebuild_ = true;
    bool needsLayout_ = true;

    bool gpuActive_ = false;
    int transDir_ = 1;
    anim::Value transition_{1};
    anim::Value overlayIn_{1};

    float scale_ = 1;
    Size logicalSize_{};

    ui::ViewNode* hovered_ = nullptr;
    ui::ViewNode* active_ = nullptr;
    Point lastMouse_{};
    bool mouseInside_ = false;
    std::uint64_t blinkTimer_ = 0;
    std::string toast_;
    std::uint64_t toastTimer_ = 0;

    ui::ViewNode* tooltipNode_ = nullptr;
    std::uint64_t tooltipTimer_ = 0;
    std::string tooltipText_;
    Point tooltipPos_{};
};

namespace {
std::vector<std::unique_ptr<UiHost>>& extraHosts() {
    static std::vector<std::unique_ptr<UiHost>> hosts;
    return hosts;
}
} // namespace

void App::invalidate() {
    if (host_) host_->markDirty();
}

void App::quit(int exitCode) {
    platform::quit(exitCode);
}

void App::push(std::function<ui::View()> screen) {
    if (host_) host_->beginNav(true, false);
    screens_.push_back(std::move(screen));
    invalidate();
}

void App::pop() {
    if (screens_.empty()) return;
    if (host_) host_->beginNav(false, true);
    screens_.pop_back();
    invalidate();
}

void App::showOverlay(std::function<ui::View()> overlay) {
    overlay_ = std::move(overlay);
    overlayAnchor_.reset();
    if (host_) host_->onOverlayShown();
    invalidate();
}

void App::showPopup(Point anchor, std::function<ui::View()> content) {
    overlay_ = std::move(content);
    overlayAnchor_ = anchor;
    if (host_) host_->onOverlayShown();
    invalidate();
}

void App::dismissOverlay() {
    overlay_ = nullptr;
    overlayAnchor_.reset();
    invalidate();
}

void App::showToast(std::string message, std::chrono::milliseconds duration) {
    if (host_) host_->showToast(std::move(message), duration);
}

int runApp(App& app, const AppConfig& config) {
    UiHost host(app, config);
    host.start();
    const int code = platform::runLoop();
    extraHosts().clear();
    return code;
}

void openWindow(std::unique_ptr<App> app, const AppConfig& config) {
    if (!app) return;
    App& ref = *app;
    auto host = std::make_unique<UiHost>(ref, config);
    host->adoptApp(std::move(app));
    host->start();
    extraHosts().push_back(std::move(host));
}

} // namespace yopp
