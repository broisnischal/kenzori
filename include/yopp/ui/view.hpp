#pragma once

#include "yopp/core/color.hpp"
#include "yopp/core/event.hpp"
#include "yopp/core/geometry.hpp"
#include "yopp/graphics/canvas.hpp"
#include "yopp/graphics/font.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace yopp::ui {

inline constexpr float kUnbounded = 1e9f;
inline constexpr bool isBounded(float v) { return v < kUnbounded * 0.5f; }

// Flutter-style box constraints: parents pass constraints down, children
// return their size up, parents then position children.
struct Constraints {
    float minW = 0, minH = 0;
    float maxW = kUnbounded, maxH = kUnbounded;

    static constexpr Constraints tight(Size s) { return {s.w, s.h, s.w, s.h}; }
    static constexpr Constraints loose(Size s) { return {0, 0, s.w, s.h}; }

    constexpr Size clampSize(Size s) const {
        return {std::clamp(s.w, minW, maxW), std::clamp(s.h, minH, maxH)};
    }
};

// Services available during layout (DPI scale, text measurement).
class LayoutContext {
public:
    explicit LayoutContext(float scale) : scale_(scale) {}

    float scale() const { return scale_; }
    Size measureText(const std::string& utf8, const FontSpec& font) const;
    FontMetrics fontMetrics(const FontSpec& font) const;

private:
    float scale_;
};

// What a hit test is looking for.
enum class HitKind {
    Interactive, // hover / press / click targets
    Focusable,   // keyboard focus targets (text fields, buttons, ...)
    Wheel,       // scroll-wheel consumers
    Context,     // right-click context-menu handlers
    Tooltip,     // views with hover tooltips
};

// A node in the laid-out view tree. Concrete widgets (Text, Button, stacks,
// modifier wrappers) subclass this. The tree is rebuilt from App::body() on
// every invalidate() — nodes are cheap descriptions plus layout results.
// Widget state that must survive rebuilds (focus, caret, scroll offsets)
// lives in the StateRegistry, keyed by stable widget keys.
class ViewNode {
public:
    virtual ~ViewNode() = default;

    Size size() const { return size_; }

    Size performLayout(const Constraints& c, const LayoutContext& ctx) {
        size_ = c.clampSize(layout(c, ctx));
        return size_;
    }

    // `origin` is the node's absolute position in logical coordinates.
    virtual void paint(Canvas& canvas, Point origin) = 0;

    // Flex factor within a stack (0 = fixed size). See View::flexible().
    virtual float flex() const { return 0; }

    // Interaction protocol -------------------------------------------------
    virtual bool interactive() const { return false; }
    virtual bool focusable() const { return false; }
    virtual bool wantsWheel() const { return false; }

    virtual void setHovered(bool) {}
    virtual void setPressed(bool) {}
    virtual void activate() {} // click (fires on mouse-up over the pressed node)

    // Raw pointer events with absolute logical coordinates; interactive nodes
    // that track position (sliders, text carets) implement this. Delivered on
    // Down, and on Move while this node is the pressed/active one (drag).
    virtual void onPointer(const MouseEvent&) {}

    // Scroll-wheel delta (+1 per notch up). Only called if wantsWheel().
    virtual void onWheel(float) {}

    // Keyboard input; only the focused node receives these. Return true if
    // consumed. Focused nodes are identified by focusKey().
    virtual bool onKey(const KeyEvent&) { return false; }
    virtual std::string focusKey() const { return {}; }

    // Context menus and tooltips (see View::onContextMenu / View::tooltip).
    virtual bool hasContextMenu() const { return false; }
    virtual void contextMenu(Point) {}
    virtual std::string tooltip() const { return {}; }

    bool matches(HitKind kind) const {
        switch (kind) {
        case HitKind::Interactive: return interactive();
        case HitKind::Focusable: return focusable();
        case HitKind::Wheel: return wantsWheel();
        case HitKind::Context: return hasContextMenu();
        case HitKind::Tooltip: return !tooltip().empty();
        }
        return false;
    }

    // `local` is relative to this node's origin. Returns the deepest node
    // matching `kind` under the point, or nullptr.
    virtual ViewNode* hitTest(Point local, HitKind kind = HitKind::Interactive) {
        if (!inBounds(local)) return nullptr;
        return matches(kind) ? this : nullptr;
    }

protected:
    virtual Size layout(const Constraints& c, const LayoutContext& ctx) = 0;

    bool inBounds(Point local) const {
        return local.x >= 0 && local.y >= 0 && local.x < size_.w && local.y < size_.h;
    }

    Size size_{};
};

// Value-semantics handle to a ViewNode. Widgets are Views; modifiers wrap the
// node and return a new View, so UI is described as an expression tree:
//
//   VStack{ Text("hi"), Button("go", fn) }.spacing(8).padding(24)
class View {
public:
    View() = default;
    explicit View(std::shared_ptr<ViewNode> node) : node_(std::move(node)) {}

    const std::shared_ptr<ViewNode>& node() const { return node_; }
    explicit operator bool() const { return node_ != nullptr; }

    // Shared modifiers (each wraps this view in a decorator node) -----------
    View padding(float all) const;
    View padding(float horizontal, float vertical) const;
    View padding(EdgeInsets insets) const;
    View background(Color color, float cornerRadius = 0) const;
    View border(Color color, float thickness = 1, float cornerRadius = 0) const;
    View frame(std::optional<float> width, std::optional<float> height = {}) const;
    View minSize(std::optional<float> width, std::optional<float> height = {}) const;
    View maxSize(std::optional<float> width, std::optional<float> height = {}) const;
    View offset(float dx, float dy) const; // paint translation, no layout impact
    View flexible(float factor = 1) const; // let stacks stretch this view
    // Make any view clickable (links, list rows, icons). Nested interactive
    // children (e.g. a delete button inside a tappable row) win the hit test.
    View onTap(std::function<void()> handler) const;
    // Right-click handler; typically calls App::showPopup(pos, menu).
    View onContextMenu(std::function<void(Point)> handler) const;
    // Hover tooltip shown after a short delay.
    View tooltip(std::string text) const;

protected:
    std::shared_ptr<ViewNode> node_;
};

} // namespace yopp::ui
