#include "yopp/ui/view.hpp"

#include "yopp/platform/platform.hpp"

#include <utility>

namespace yopp::ui {

// ---------------------------------------------------------------------------
// LayoutContext — measures text through the platform font backend at device
// resolution, reporting results in logical units.
// ---------------------------------------------------------------------------

Size LayoutContext::measureText(const std::string& utf8, const FontSpec& font) const {
    FontSpec deviceFont = font;
    deviceFont.size = font.size * scale_;
    const Size s = platform::fontBackend().measure(utf8, deviceFont);
    return {s.w / scale_, s.h / scale_};
}

FontMetrics LayoutContext::fontMetrics(const FontSpec& font) const {
    FontSpec deviceFont = font;
    deviceFont.size = font.size * scale_;
    const FontMetrics m = platform::fontBackend().metrics(deviceFont);
    return {m.ascent / scale_, m.descent / scale_, m.lineHeight / scale_};
}

// ---------------------------------------------------------------------------
// Modifier (decorator) nodes
// ---------------------------------------------------------------------------

namespace {

class DecoratorNode : public ViewNode {
public:
    explicit DecoratorNode(std::shared_ptr<ViewNode> child) : child_(std::move(child)) {}

    void paint(Canvas& canvas, Point origin) override {
        if (child_) child_->paint(canvas, origin + childOffset_);
    }

    ViewNode* hitTest(Point local, HitKind kind) override {
        if (!inBounds(local)) return nullptr;
        return child_ ? child_->hitTest(local - childOffset_, kind) : nullptr;
    }

protected:
    std::shared_ptr<ViewNode> child_;
    Point childOffset_{};
};

class PaddingNode : public DecoratorNode {
public:
    PaddingNode(std::shared_ptr<ViewNode> child, EdgeInsets insets)
        : DecoratorNode(std::move(child)), insets_(insets) {}

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        const float dw = insets_.horizontal(), dh = insets_.vertical();
        const Constraints inner{std::max(0.0f, c.minW - dw), std::max(0.0f, c.minH - dh),
                                std::max(0.0f, c.maxW - dw), std::max(0.0f, c.maxH - dh)};
        const Size cs = child_ ? child_->performLayout(inner, ctx) : Size{};
        childOffset_ = {insets_.left, insets_.top};
        return {cs.w + dw, cs.h + dh};
    }

private:
    EdgeInsets insets_;
};

class BackgroundNode : public DecoratorNode {
public:
    BackgroundNode(std::shared_ptr<ViewNode> child, Color color, float radius)
        : DecoratorNode(std::move(child)), color_(color), radius_(radius) {}

    void paint(Canvas& canvas, Point origin) override {
        canvas.fillRoundedRect({origin, size_}, radius_, color_);
        DecoratorNode::paint(canvas, origin);
    }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        return child_ ? child_->performLayout(c, ctx) : Size{c.minW, c.minH};
    }

private:
    Color color_;
    float radius_;
};

class BorderNode : public DecoratorNode {
public:
    BorderNode(std::shared_ptr<ViewNode> child, Color color, float thickness, float radius)
        : DecoratorNode(std::move(child)), color_(color), thickness_(thickness), radius_(radius) {}

    void paint(Canvas& canvas, Point origin) override {
        DecoratorNode::paint(canvas, origin);
        canvas.strokeRoundedRect({origin, size_}, radius_, thickness_, color_);
    }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        return child_ ? child_->performLayout(c, ctx) : Size{c.minW, c.minH};
    }

private:
    Color color_;
    float thickness_;
    float radius_;
};

class SizedNode : public DecoratorNode {
public:
    SizedNode(std::shared_ptr<ViewNode> child, std::optional<float> w, std::optional<float> h)
        : DecoratorNode(std::move(child)), width_(w), height_(h) {}

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        Constraints inner = c;
        if (width_) inner.minW = inner.maxW = std::clamp(*width_, c.minW, c.maxW);
        if (height_) inner.minH = inner.maxH = std::clamp(*height_, c.minH, c.maxH);
        return child_ ? child_->performLayout(inner, ctx) : Size{inner.minW, inner.minH};
    }

private:
    std::optional<float> width_, height_;
};

class TapNode : public DecoratorNode {
public:
    TapNode(std::shared_ptr<ViewNode> child, std::function<void()> handler)
        : DecoratorNode(std::move(child)), handler_(std::move(handler)) {}

    bool interactive() const override { return true; }
    void activate() override {
        if (handler_) handler_();
    }

    ViewNode* hitTest(Point local, HitKind kind) override {
        if (!inBounds(local)) return nullptr;
        // Interactive descendants (e.g. a button inside a tappable row) win.
        if (child_) {
            if (ViewNode* hit = child_->hitTest(local - childOffset_, kind)) return hit;
        }
        return matches(kind) ? this : nullptr;
    }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        return child_ ? child_->performLayout(c, ctx) : Size{c.minW, c.minH};
    }

private:
    std::function<void()> handler_;
};

class ContextMenuNode : public DecoratorNode {
public:
    ContextMenuNode(std::shared_ptr<ViewNode> child, std::function<void(Point)> handler)
        : DecoratorNode(std::move(child)), handler_(std::move(handler)) {}

    bool hasContextMenu() const override { return true; }
    void contextMenu(Point pos) override {
        if (handler_) handler_(pos);
    }

    ViewNode* hitTest(Point local, HitKind kind) override {
        if (!inBounds(local)) return nullptr;
        if (child_) {
            if (ViewNode* hit = child_->hitTest(local - childOffset_, kind)) return hit;
        }
        return matches(kind) ? this : nullptr;
    }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        return child_ ? child_->performLayout(c, ctx) : Size{c.minW, c.minH};
    }

private:
    std::function<void(Point)> handler_;
};

class TooltipNode : public DecoratorNode {
public:
    TooltipNode(std::shared_ptr<ViewNode> child, std::string text)
        : DecoratorNode(std::move(child)), text_(std::move(text)) {}

    std::string tooltip() const override { return text_; }

    ViewNode* hitTest(Point local, HitKind kind) override {
        if (!inBounds(local)) return nullptr;
        if (child_) {
            if (ViewNode* hit = child_->hitTest(local - childOffset_, kind)) return hit;
        }
        return matches(kind) ? this : nullptr;
    }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        return child_ ? child_->performLayout(c, ctx) : Size{c.minW, c.minH};
    }

private:
    std::string text_;
};

class OffsetNode : public DecoratorNode {
public:
    OffsetNode(std::shared_ptr<ViewNode> child, float dx, float dy)
        : DecoratorNode(std::move(child)) {
        childOffset_ = {dx, dy};
    }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        return child_ ? child_->performLayout(c, ctx) : Size{c.minW, c.minH};
    }
};

class SizeLimitNode : public DecoratorNode {
public:
    SizeLimitNode(std::shared_ptr<ViewNode> child, std::optional<float> minW,
                  std::optional<float> minH, std::optional<float> maxW,
                  std::optional<float> maxH)
        : DecoratorNode(std::move(child)), minW_(minW), minH_(minH), maxW_(maxW),
          maxH_(maxH) {}

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        Constraints inner = c;
        if (minW_) inner.minW = std::clamp(*minW_, c.minW, c.maxW);
        if (minH_) inner.minH = std::clamp(*minH_, c.minH, c.maxH);
        if (maxW_) inner.maxW = std::clamp(*maxW_, inner.minW, c.maxW);
        if (maxH_) inner.maxH = std::clamp(*maxH_, inner.minH, c.maxH);
        return child_ ? child_->performLayout(inner, ctx) : Size{inner.minW, inner.minH};
    }

private:
    std::optional<float> minW_, minH_, maxW_, maxH_;
};

class FlexNode : public DecoratorNode {
public:
    FlexNode(std::shared_ptr<ViewNode> child, float factor)
        : DecoratorNode(std::move(child)), factor_(factor) {}

    float flex() const override { return factor_; }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        return child_ ? child_->performLayout(c, ctx) : Size{c.minW, c.minH};
    }

private:
    float factor_;
};

} // namespace

View View::padding(float all) const { return padding(EdgeInsets::all(all)); }

View View::padding(float horizontal, float vertical) const {
    return padding(EdgeInsets::symmetric(horizontal, vertical));
}

View View::padding(EdgeInsets insets) const {
    return View(std::make_shared<PaddingNode>(node_, insets));
}

View View::background(Color color, float cornerRadius) const {
    return View(std::make_shared<BackgroundNode>(node_, color, cornerRadius));
}

View View::border(Color color, float thickness, float cornerRadius) const {
    return View(std::make_shared<BorderNode>(node_, color, thickness, cornerRadius));
}

View View::frame(std::optional<float> width, std::optional<float> height) const {
    return View(std::make_shared<SizedNode>(node_, width, height));
}

View View::minSize(std::optional<float> width, std::optional<float> height) const {
    return View(std::make_shared<SizeLimitNode>(node_, width, height, std::nullopt,
                                                std::nullopt));
}

View View::maxSize(std::optional<float> width, std::optional<float> height) const {
    return View(std::make_shared<SizeLimitNode>(node_, std::nullopt, std::nullopt, width,
                                                height));
}

View View::offset(float dx, float dy) const {
    return View(std::make_shared<OffsetNode>(node_, dx, dy));
}

View View::flexible(float factor) const {
    return View(std::make_shared<FlexNode>(node_, factor));
}

View View::onTap(std::function<void()> handler) const {
    return View(std::make_shared<TapNode>(node_, std::move(handler)));
}

View View::onContextMenu(std::function<void(Point)> handler) const {
    return View(std::make_shared<ContextMenuNode>(node_, std::move(handler)));
}

View View::tooltip(std::string text) const {
    return View(std::make_shared<TooltipNode>(node_, std::move(text)));
}

} // namespace yopp::ui
