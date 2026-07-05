#pragma once

#include "yopp/core/color.hpp"
#include "yopp/core/geometry.hpp"
#include "yopp/ui/view.hpp"
#include "yopp/ui/widgets.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace yopp {

class UiHost;

struct AppConfig {
    std::string title = "Yopp App";
    Size size{800, 600};
    Color background = ui::theme::windowBackground;
    bool resizable = true;
    // Software is the default (pixel-identical everywhere). Gpu/Auto use the
    // hardware-accelerated Direct2D backend when available.
    Renderer renderer = Renderer::Software;
};

// Subclass, implement body(), and call run<YourApp>().
//
// body() is re-invoked after every invalidate(), so it should read your app
// state and describe the whole UI; the framework lays out and repaints.
class App {
public:
    virtual ~App() = default;

    virtual ui::View body() = 0;
    virtual void onStart() {}

    // Call after mutating state that body() depends on.
    void invalidate();
    void quit(int exitCode = 0);

    // Navigation ------------------------------------------------------------
    // Screens are builder functions; the top of the stack is shown instead of
    // body(). Back is triggered by pop() (wire it to a back button), Alt+Left,
    // or the mouse back button.
    void push(std::function<ui::View()> screen);
    void pop();
    bool canPop() const { return !screens_.empty(); }

    // Overlays ---------------------------------------------------------------
    // Shows `overlay` centered above a dimmed scrim; input goes to the overlay
    // only. Escape or clicking the scrim dismisses it. Select's popup uses this
    // too. Compose any View — e.g. a dialog:
    //   showOverlay([this]{ return VStack{ Text("Saved!"),
    //       Button("OK", [this]{ dismissOverlay(); }) }.spacing(12)
    //       .padding(24).background(ui::theme::surface, 14); });
    void showOverlay(std::function<ui::View()> overlay);
    void dismissOverlay();
    bool hasOverlay() const { return overlay_ != nullptr; }

    // Anchored popup (context menus, dropdowns): positioned at `anchor`
    // (flipped/clamped to stay on screen), no dim scrim, click-away closes.
    // Combine with ui::Menu:  showPopup(pos, [ ]{ return ui::Menu({...}); });
    void showPopup(Point anchor, std::function<ui::View()> content);

    // Transient bottom-center notification.
    void showToast(std::string message,
                   std::chrono::milliseconds duration = std::chrono::milliseconds(2500));

    // Files dragged from Explorer and dropped on the window.
    virtual void onFilesDropped(const std::vector<std::string>& /*paths*/, Point /*pos*/) {}

private:
    friend class UiHost;
    UiHost* host_ = nullptr;
    std::vector<std::function<ui::View()>> screens_;
    std::function<ui::View()> overlay_;
    std::optional<Point> overlayAnchor_;
};

// Open an additional top-level window running its own App instance (the
// window owns the app; it's destroyed when the window closes). The process
// exits when the last window closes.
void openWindow(std::unique_ptr<App> app, const AppConfig& config = {});

int runApp(App& app, const AppConfig& config = {});

template <typename TApp>
int run(const AppConfig& config = {}) {
    TApp app;
    return runApp(app, config);
}

} // namespace yopp
