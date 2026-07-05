#pragma once

#include <functional>
#include <string>
#include <vector>

// System tray (notification area) icon with a click action and a
// right-click menu, plus native balloon/toast notifications.

namespace yopp::tray {

struct MenuItem {
    std::string label;
    std::function<void()> onSelect;
};

// Show (or update) the app's tray icon. `onClick` fires on left click; the
// menu opens on right click.
bool show(const std::string& tooltip, std::function<void()> onClick = {},
          std::vector<MenuItem> menu = {});
void remove();

// Native notification ballon/toast (creates a hidden tray icon if needed).
bool notify(const std::string& title, const std::string& message);

} // namespace yopp::tray
