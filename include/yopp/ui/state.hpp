#pragma once

#include "yopp/ui/view.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

// The view tree is rebuilt from scratch on every invalidate(), so state that
// must outlive a rebuild — keyboard focus, text carets, scroll offsets —
// lives here, keyed by stable widget keys. Keys are auto-assigned in build
// order ("textfield#0", ...); pass an explicit .key() when widgets appear
// conditionally and build order isn't stable.

namespace yopp::ui {

class ViewNode;

struct TextFieldState {
    std::size_t caret = std::size_t(-1);  // size_t(-1) = end of text
    std::size_t anchor = std::size_t(-1); // selection anchor; == caret when none
    float scrollX = 0;
    float scrollY = 0; // used by TextArea
};

struct ScrollState {
    float y = 0;
};

class StateRegistry {
public:
    // Called at the start of every rebuild: key bindings are re-created,
    // persistent state maps are kept.
    void beginBuild() {
        bindings_.clear();
        focusOrder.clear();
        counter_ = 0;
    }

    std::string autoKey(const char* type) {
        return std::string(type) + '#' + std::to_string(counter_++);
    }

    void bind(const std::string& key, ViewNode* node) {
        bindings_[key] = node;
        focusOrder.push_back(key);
    }
    void unbind(const std::string& key) { bindings_.erase(key); }

    ViewNode* find(const std::string& key) const {
        auto it = bindings_.find(key);
        return it == bindings_.end() ? nullptr : it->second;
    }

    TextFieldState& textField(const std::string& key) { return textFields_[key]; }
    ScrollState& scroll(const std::string& key) { return scrolls_[key]; }

    std::string focusedKey;
    bool caretVisible = true;
    // True when focus was set via keyboard (Tab) — controls focus-ring paint.
    bool focusVisible = false;

    // Keys in build order; UiHost filters to focusable() nodes for Tab traversal.
    std::vector<std::string> focusOrder;

    // Per-widget hover fade progress (implicit hover animations).
    std::unordered_map<std::string, float> hoverAmounts;

    // Wired by UiHost so widgets (e.g. Select) can open/close app overlays.
    std::function<void(std::function<View()>)> openOverlay;
    std::function<void()> closeOverlay;
    // Schedule one more repaint (widgets converging hover fades call this).
    std::function<void()> requestFrame;

private:
    std::unordered_map<std::string, ViewNode*> bindings_;
    std::unordered_map<std::string, TextFieldState> textFields_;
    std::unordered_map<std::string, ScrollState> scrolls_;
    unsigned counter_ = 0;
};

namespace detail {
// The registry of the tree currently being built (set by UiHost around
// App::body(); widget constructors read it to claim keys).
inline StateRegistry*& buildRegistrySlot() {
    static thread_local StateRegistry* registry = nullptr;
    return registry;
}
inline StateRegistry* buildRegistry() { return buildRegistrySlot(); }
inline void setBuildRegistry(StateRegistry* r) { buildRegistrySlot() = r; }
} // namespace detail

} // namespace yopp::ui
