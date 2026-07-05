#include "yopp/ui/widgets.hpp"

#include "yopp/device/device.hpp"
#include "yopp/platform/platform.hpp"
#include "yopp/ui/icons.hpp"
#include "yopp/ui/state.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace yopp::ui {

namespace {

// --------------------------------------------------------------------------
// UTF-8 helpers (single-codepoint editing operations)
// --------------------------------------------------------------------------

std::size_t prevBoundary(const std::string& s, std::size_t i) {
    if (i == 0) return 0;
    --i;
    while (i > 0 && (std::uint8_t(s[i]) & 0xC0) == 0x80) --i;
    return i;
}

std::size_t nextBoundary(const std::string& s, std::size_t i) {
    if (i >= s.size()) return s.size();
    ++i;
    while (i < s.size() && (std::uint8_t(s[i]) & 0xC0) == 0x80) ++i;
    return i;
}

void appendUtf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out += char(cp);
    } else if (cp < 0x800) {
        out += char(0xC0 | (cp >> 6));
        out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    } else {
        out += char(0xF0 | (cp >> 18));
        out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    }
}

// Logical-unit text width via the platform backend (for event-time hit math,
// where no LayoutContext is in scope).
float textWidth(const std::string& utf8, const FontSpec& font, float scale) {
    if (utf8.empty()) return 0;
    FontSpec device = font;
    device.size = font.size * scale;
    return platform::fontBackend().measure(utf8, device).w / scale;
}

// --------------------------------------------------------------------------
// Text
// --------------------------------------------------------------------------

class TextNode : public ViewNode {
public:
    explicit TextNode(std::string content) : text(std::move(content)) {}

    std::string text;
    FontSpec fontSpec;
    Color textColor = theme::text;
    bool wrap = false;

    void paint(Canvas& canvas, Point origin) override {
        if (lines_.empty()) {
            canvas.drawText(text, origin, fontSpec, textColor);
            return;
        }
        float y = origin.y;
        for (const auto& line : lines_) {
            canvas.drawText(line, {origin.x, y}, fontSpec, textColor);
            y += lineHeight_;
        }
    }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        lines_.clear();
        if (!wrap || !isBounded(c.maxW)) return ctx.measureText(text, fontSpec);

        lineHeight_ = ctx.fontMetrics(fontSpec).lineHeight;
        float maxLineW = 0;
        std::string current;
        auto flush = [&] {
            maxLineW = std::max(maxLineW, ctx.measureText(current, fontSpec).w);
            lines_.push_back(current);
            current.clear();
        };
        // Greedy word wrap; '\n' forces a break.
        std::size_t i = 0;
        while (i <= text.size()) {
            std::size_t brk = text.find_first_of(" \n", i);
            if (brk == std::string::npos) brk = text.size();
            const std::string word = text.substr(i, brk - i);
            const std::string candidate = current.empty() ? word : current + ' ' + word;
            if (!current.empty() && ctx.measureText(candidate, fontSpec).w > c.maxW) {
                flush();
                current = word;
            } else {
                current = candidate;
            }
            if (brk < text.size() && text[brk] == '\n') flush();
            if (brk >= text.size()) break;
            i = brk + 1;
        }
        flush();
        return {maxLineW, float(lines_.size()) * lineHeight_};
    }

private:
    std::vector<std::string> lines_;
    float lineHeight_ = 0;
};

// --------------------------------------------------------------------------
// Focusable base: registry key + Tab focus + keyboard activation + focus ring
// --------------------------------------------------------------------------

class FocusableNode : public ViewNode {
public:
    explicit FocusableNode(const char* type) {
        registry_ = detail::buildRegistry();
        if (registry_) {
            key_ = registry_->autoKey(type);
            registry_->bind(key_, this);
        }
    }

    bool interactive() const override { return true; }
    bool focusable() const override { return true; }
    std::string focusKey() const override { return key_; }
    void setHovered(bool h) override { hovered_ = h; }
    void setPressed(bool p) override { pressed_ = p; }

    // Enter/Space activates the focused control.
    bool onKey(const KeyEvent& e) override {
        if (e.character == U'\r' || e.character == U' ') {
            activate();
            return true;
        }
        return false;
    }

protected:
    bool isFocused() const { return registry_ && registry_->focusedKey == key_; }

    // Ring only for keyboard-driven focus (like CSS :focus-visible).
    bool showFocusRing() const {
        return isFocused() && registry_ && registry_->focusVisible;
    }

    void paintFocusRing(Canvas& canvas, Point origin, float radius) const {
        if (!showFocusRing()) return;
        canvas.strokeRoundedRect({origin.x - 3, origin.y - 3, size_.w + 6, size_.h + 6},
                                 radius + 3, 1.5f, theme::accent.withAlpha(200));
    }

    // Frame-based hover fade (0..1), persisted per key across rebuilds.
    float hoverFade() {
        if (!registry_) return hovered_ ? 1.0f : 0.0f;
        float& amount = registry_->hoverAmounts[key_];
        const float target = hovered_ ? 1.0f : 0.0f;
        amount += (target - amount) * 0.28f;
        if (std::abs(target - amount) > 0.02f) {
            if (registry_->requestFrame) registry_->requestFrame();
        } else {
            amount = target;
        }
        return amount;
    }

    StateRegistry* registry_ = nullptr;
    std::string key_;
    bool hovered_ = false;
    bool pressed_ = false;
};

// --------------------------------------------------------------------------
// Button
// --------------------------------------------------------------------------

class ButtonNode : public FocusableNode {
public:
    ButtonNode(std::string label, std::function<void()> onClick)
        : FocusableNode("button"), label_(std::move(label)), onClick_(std::move(onClick)) {}

    Color background = theme::accent;
    Color foreground = colors::white;
    float labelSize = 15;
    float radius = 8;

    void activate() override {
        if (onClick_) onClick_();
    }

    void paint(Canvas& canvas, Point origin) override {
        Color fill = background.lerp(background.lighten(0.12f), hoverFade());
        if (pressed_) fill = background.darken(0.25f);
        canvas.fillRoundedRect({origin, size_}, radius, fill);
        paintFocusRing(canvas, origin, radius);
        const Point textPos = origin + Point{(size_.w - measuredLabel_.w) / 2,
                                             (size_.h - measuredLabel_.h) / 2};
        canvas.drawText(label_, textPos, font(), foreground);
    }

protected:
    Size layout(const Constraints&, const LayoutContext& ctx) override {
        measuredLabel_ = ctx.measureText(label_, font());
        return {measuredLabel_.w + 40, measuredLabel_.h + 18};
    }

private:
    FontSpec font() const {
        FontSpec f;
        f.size = labelSize;
        f.weight = 600;
        return f;
    }

    std::string label_;
    std::function<void()> onClick_;
    Size measuredLabel_{};
};

// --------------------------------------------------------------------------
// TextField
// --------------------------------------------------------------------------

class TextFieldNode : public ViewNode {
public:
    TextFieldNode(std::string value, std::function<void(std::string)> onChange)
        : value_(std::move(value)), onChange_(std::move(onChange)) {
        registry_ = detail::buildRegistry();
        if (registry_) {
            key_ = registry_->autoKey("textfield");
            registry_->bind(key_, this);
        }
    }

    std::string placeholder;
    float width = 240;
    float fontSize = 15;
    bool password = false;
    std::function<void(std::string)> onSubmit;

    // What gets rendered/measured for value_[0..byteEnd): the raw text, or
    // one bullet per codepoint in password mode. Editing always operates on
    // the real value; only presentation is masked.
    std::string display(std::size_t byteEnd) const {
        if (!password) return value_.substr(0, byteEnd);
        std::string out;
        for (std::size_t i = 0; i < byteEnd;) {
            i = nextBoundary(value_, i);
            out += "\xE2\x80\xA2"; // U+2022 bullet
        }
        return out;
    }

    void rebindKey(const std::string& stableKey) {
        if (!registry_) return;
        registry_->unbind(key_);
        key_ = stableKey;
        registry_->bind(key_, this);
    }

    bool interactive() const override { return true; }
    bool focusable() const override { return true; }
    std::string focusKey() const override { return key_; }
    void setHovered(bool h) override { hovered_ = h; }

    void paint(Canvas& canvas, Point origin) override {
        origin_ = origin;
        const bool focused = isFocused();

        canvas.fillRoundedRect({origin, size_}, 6, theme::surface);
        Color borderColor = focused ? theme::accent
                                    : (hovered_ ? theme::outline.lighten(0.25f) : theme::outline);
        canvas.strokeRoundedRect({origin, size_}, 6, focused ? 1.5f : 1.0f, borderColor);

        const Rect inner = Rect{origin, size_}.inset(EdgeInsets::symmetric(10, 0));
        auto& st = state();
        const std::size_t caret = clampedCaret();
        const std::size_t anchor = clampedAnchor(caret);

        // Keep the caret inside the viewport by adjusting horizontal scroll.
        const float caretX = textWidth(display(caret), font(), scale_);
        if (caretX - st.scrollX > inner.w - 2) st.scrollX = caretX - (inner.w - 2);
        if (caretX - st.scrollX < 0) st.scrollX = caretX;
        st.scrollX = std::max(0.0f, st.scrollX);

        canvas.pushClip(inner);
        const float textY = origin.y + (size_.h - textHeight_) / 2;
        if (focused && anchor != caret) {
            const float x0 = textWidth(display(std::min(caret, anchor)), font(), scale_);
            const float x1 = textWidth(display(std::max(caret, anchor)), font(), scale_);
            canvas.fillRect({inner.x - st.scrollX + x0, textY, x1 - x0, textHeight_},
                            theme::accent.withAlpha(90));
        }
        if (value_.empty() && !placeholder.empty()) {
            canvas.drawText(placeholder, {inner.x, textY}, font(), theme::textDim);
        } else {
            canvas.drawText(display(value_.size()), {inner.x - st.scrollX, textY}, font(),
                            theme::text);
        }
        if (focused && (!registry_ || registry_->caretVisible)) {
            canvas.fillRect({inner.x - st.scrollX + caretX, textY, 1.5f, textHeight_},
                            theme::text);
        }
        canvas.popClip();
    }

    void onPointer(const MouseEvent& e) override {
        auto& st = state();
        if (e.type == MouseEventType::Down) {
            st.caret = caretFromX(e.pos.x);
            st.anchor = st.caret; // start a fresh (empty) selection
        } else if (e.type == MouseEventType::Move) {
            st.caret = caretFromX(e.pos.x); // drag extends from the anchor
        } else {
            return;
        }
        if (registry_) registry_->caretVisible = true;
    }

    bool onKey(const KeyEvent& e) override {
        auto& st = state();
        std::size_t caret = clampedCaret();
        std::size_t anchor = clampedAnchor(caret);
        const std::size_t selLo = std::min(caret, anchor);
        const std::size_t selHi = std::max(caret, anchor);
        const bool hasSel = selLo != selHi;
        bool changed = false;

        auto eraseSelection = [&] {
            value_.erase(selLo, selHi - selLo);
            caret = anchor = selLo;
            changed = true;
        };

        if (e.down && e.ctrl && e.keyCode != 0) {
            switch (e.keyCode) {
            case 'A':
                anchor = 0;
                caret = value_.size();
                break;
            case 'C':
                if (hasSel) device::setClipboardText(value_.substr(selLo, selHi - selLo));
                break;
            case 'X':
                if (hasSel) {
                    device::setClipboardText(value_.substr(selLo, selHi - selLo));
                    eraseSelection();
                }
                break;
            case 'V': {
                std::string paste = device::clipboardText();
                if (const auto nl = paste.find_first_of("\r\n"); nl != std::string::npos) {
                    paste.resize(nl); // single-line field
                }
                if (!paste.empty()) {
                    if (hasSel) eraseSelection();
                    value_.insert(caret, paste);
                    caret += paste.size();
                    anchor = caret;
                    changed = true;
                }
                break;
            }
            default:
                return false;
            }
        } else if (e.character != 0) {
            const char32_t ch = e.character;
            if (ch == U'\b') {
                if (hasSel) {
                    eraseSelection();
                } else if (caret > 0) {
                    const std::size_t prev = prevBoundary(value_, caret);
                    value_.erase(prev, caret - prev);
                    caret = prev;
                    changed = true;
                }
                anchor = caret;
            } else if (ch == U'\r' || ch == U'\n') {
                if (onSubmit) onSubmit(value_);
                return true;
            } else if (ch >= 32 && ch != 127 && (ch < 0xD800 || ch > 0xDFFF)) {
                if (hasSel) eraseSelection();
                std::string encoded;
                appendUtf8(encoded, ch);
                value_.insert(caret, encoded);
                caret += encoded.size();
                anchor = caret;
                changed = true;
            } else {
                return false;
            }
        } else if (e.down && e.keyCode == keys::Delete) {
            if (hasSel) {
                eraseSelection();
            } else if (caret < value_.size()) {
                value_.erase(caret, nextBoundary(value_, caret) - caret);
                changed = true;
            }
            anchor = caret;
        } else if (e.down) {
            switch (e.keyCode) {
            case keys::Left:
                caret = (hasSel && !e.shift) ? selLo : prevBoundary(value_, caret);
                break;
            case keys::Right:
                caret = (hasSel && !e.shift) ? selHi : nextBoundary(value_, caret);
                break;
            case keys::Home: caret = 0; break;
            case keys::End: caret = value_.size(); break;
            default:
                return false;
            }
            if (!e.shift) anchor = caret; // plain arrows collapse the selection
        } else {
            return false;
        }

        st.caret = caret;
        st.anchor = anchor;
        if (changed && onChange_) onChange_(value_);
        return true;
    }

protected:
    Size layout(const Constraints&, const LayoutContext& ctx) override {
        scale_ = ctx.scale();
        textHeight_ = ctx.fontMetrics(font()).lineHeight;
        return {width, textHeight_ + 14};
    }

private:
    FontSpec font() const {
        FontSpec f;
        f.size = fontSize;
        return f;
    }

    bool isFocused() const { return registry_ && registry_->focusedKey == key_; }

    TextFieldState& state() {
        if (registry_) return registry_->textField(key_);
        static TextFieldState fallback;
        return fallback;
    }

    std::size_t clampedCaret() {
        auto& st = state();
        return std::min(st.caret, value_.size());
    }

    std::size_t clampedAnchor(std::size_t caret) {
        auto& st = state();
        return st.anchor == std::size_t(-1) ? caret : std::min(st.anchor, value_.size());
    }

    // Closest character boundary to a pointer x position (absolute logical).
    std::size_t caretFromX(float absX) {
        const float clickX = (absX - origin_.x) - 10 + state().scrollX;
        std::size_t best = 0;
        float bestDist = std::abs(clickX);
        for (std::size_t i = 0; i < value_.size();) {
            i = nextBoundary(value_, i);
            const float w = textWidth(display(i), font(), scale_);
            const float dist = std::abs(clickX - w);
            if (dist < bestDist) {
                bestDist = dist;
                best = i;
            }
        }
        return best;
    }

    std::string value_;
    std::function<void(std::string)> onChange_;
    StateRegistry* registry_ = nullptr;
    std::string key_;
    Point origin_{};
    float scale_ = 1;
    float textHeight_ = 0;
    bool hovered_ = false;
};

// --------------------------------------------------------------------------
// Checkbox
// --------------------------------------------------------------------------

class CheckboxNode : public FocusableNode {
public:
    CheckboxNode(std::string label, bool checked, std::function<void(bool)> onChange)
        : FocusableNode("checkbox"), label_(std::move(label)), checked_(checked),
          onChange_(std::move(onChange)) {}

    void activate() override {
        if (onChange_) onChange_(!checked_);
    }

    void paint(Canvas& canvas, Point origin) override {
        constexpr float box = 18;
        const Rect boxRect{origin.x, origin.y + (size_.h - box) / 2, box, box};
        paintFocusRing(canvas, origin, 4);
        if (checked_) {
            canvas.fillRoundedRect(boxRect, 4, hovered_ ? theme::accent.lighten(0.12f)
                                                        : theme::accent);
            FontSpec check;
            check.size = 13;
            check.weight = 700;
            const Size cs{9, 15}; // approximate glyph box; centered is enough
            canvas.drawText("✓",
                            {boxRect.x + (box - cs.w) / 2, boxRect.y + (box - cs.h) / 2},
                            check, colors::white);
        } else {
            canvas.fillRoundedRect(boxRect, 4, theme::surface);
            canvas.strokeRoundedRect(boxRect, 4, 1,
                                     hovered_ ? theme::outline.lighten(0.3f) : theme::outline);
        }
        canvas.drawText(label_, {origin.x + box + 8, origin.y + (size_.h - labelSize_.h) / 2},
                        font(), theme::text);
    }

protected:
    Size layout(const Constraints&, const LayoutContext& ctx) override {
        labelSize_ = ctx.measureText(label_, font());
        return {18 + 8 + labelSize_.w, std::max(18.0f, labelSize_.h)};
    }

private:
    static FontSpec font() {
        FontSpec f;
        f.size = 15;
        return f;
    }

    std::string label_;
    bool checked_;
    std::function<void(bool)> onChange_;
    Size labelSize_{};
};

// --------------------------------------------------------------------------
// Image
// --------------------------------------------------------------------------

std::shared_ptr<Bitmap> loadImageCached(const std::string& path) {
    static std::unordered_map<std::string, std::shared_ptr<Bitmap>> cache;
    if (auto it = cache.find(path); it != cache.end()) return it->second;
    auto decoded = platform::loadImage(path);
    auto bmp = decoded ? std::make_shared<Bitmap>(std::move(*decoded)) : nullptr;
    cache.emplace(path, bmp);
    return bmp;
}

class ImageNode : public ViewNode {
public:
    explicit ImageNode(std::string path) : bitmap_(loadImageCached(path)) {}

    std::optional<float> width, height;
    float radius = 0;
    ImageFit fitMode = ImageFit::Cover;
    float alpha = 1;

    void paint(Canvas& canvas, Point origin) override {
        const Rect bounds{origin, size_};
        if (!bitmap_) {
            canvas.fillRoundedRect(bounds, radius, theme::surface);
            canvas.strokeRoundedRect(bounds, radius, 1, theme::outline);
            return;
        }
        const float srcW = float(bitmap_->width()), srcH = float(bitmap_->height());
        switch (fitMode) {
        case ImageFit::Fill:
            canvas.drawBitmap(*bitmap_, bounds, radius, alpha);
            break;
        case ImageFit::Contain: {
            const float s = std::min(bounds.w / srcW, bounds.h / srcH);
            const Rect dst{origin.x + (bounds.w - srcW * s) / 2,
                           origin.y + (bounds.h - srcH * s) / 2, srcW * s, srcH * s};
            canvas.drawBitmap(*bitmap_, dst, radius, alpha);
            break;
        }
        case ImageFit::Cover: {
            const float s = std::max(bounds.w / srcW, bounds.h / srcH);
            const float visW = bounds.w / s, visH = bounds.h / s;
            const Rect srcRect{(srcW - visW) / 2, (srcH - visH) / 2, visW, visH};
            canvas.drawBitmap(*bitmap_, srcRect, bounds, radius, alpha);
            break;
        }
        }
    }

protected:
    Size layout(const Constraints& c, const LayoutContext&) override {
        const float natW = bitmap_ ? float(bitmap_->width()) : 96;
        const float natH = bitmap_ ? float(bitmap_->height()) : 64;
        float w = width.value_or(natW), h = height.value_or(natH);
        if (width && !height) h = *width * natH / natW;   // preserve aspect
        if (height && !width) w = *height * natW / natH;
        if (!width && !height && isBounded(c.maxW) && w > c.maxW) {
            h *= c.maxW / w;
            w = c.maxW;
        }
        return {w, h};
    }

private:
    std::shared_ptr<Bitmap> bitmap_;
};

// --------------------------------------------------------------------------
// TextArea (multi-line editor with hard newlines)
// --------------------------------------------------------------------------

class TextAreaNode : public ViewNode {
public:
    TextAreaNode(std::string value, std::function<void(std::string)> onChange)
        : value_(std::move(value)), onChange_(std::move(onChange)) {
        registry_ = detail::buildRegistry();
        if (registry_) {
            key_ = registry_->autoKey("textarea");
            registry_->bind(key_, this);
        }
    }

    std::string placeholder;
    float width = 320;
    int rows = 4;

    void rebindKey(const std::string& stableKey) {
        if (!registry_) return;
        registry_->unbind(key_);
        key_ = stableKey;
        registry_->bind(key_, this);
    }

    bool interactive() const override { return true; }
    bool focusable() const override { return true; }
    std::string focusKey() const override { return key_; }
    void setHovered(bool h) override { hovered_ = h; }

    bool wantsWheel() const override { return contentHeight() > innerHeight() + 0.5f; }
    void onWheel(float delta) override {
        auto& st = state();
        st.scrollY = std::clamp(st.scrollY - delta * 24, 0.0f, maxScroll());
    }

    void paint(Canvas& canvas, Point origin) override {
        origin_ = origin;
        const bool focused = isFocused();
        canvas.fillRoundedRect({origin, size_}, 6, theme::surface);
        canvas.strokeRoundedRect({origin, size_}, 6, focused ? 1.5f : 1.0f,
                                 focused ? theme::accent
                                         : (hovered_ ? theme::outline.lighten(0.25f)
                                                     : theme::outline));

        const Rect inner = Rect{origin, size_}.inset({10, 7, 10, 7});
        const auto ls = lines();
        auto& st = state();
        const std::size_t caret = std::min(st.caret, value_.size());
        const std::size_t anchor =
            st.anchor == std::size_t(-1) ? caret : std::min(st.anchor, value_.size());
        const std::size_t selLo = std::min(caret, anchor);
        const std::size_t selHi = std::max(caret, anchor);

        // Keep the caret's line visible.
        const std::size_t caretLine = lineOf(caret, ls);
        const float caretY = float(caretLine) * lineHeight_;
        if (caretY - st.scrollY < 0) st.scrollY = caretY;
        if (caretY + lineHeight_ - st.scrollY > inner.h) {
            st.scrollY = caretY + lineHeight_ - inner.h;
        }
        st.scrollY = std::clamp(st.scrollY, 0.0f, maxScroll());

        canvas.pushClip(inner);
        if (value_.empty() && !placeholder.empty()) {
            canvas.drawText(placeholder, {inner.x, inner.y}, font(), theme::textDim);
        }
        for (std::size_t i = 0; i < ls.size(); ++i) {
            const float y = inner.y + float(i) * lineHeight_ - st.scrollY;
            if (y + lineHeight_ < inner.y || y > inner.bottom()) continue;
            const std::string lineText =
                value_.substr(ls[i].begin, ls[i].end - ls[i].begin);
            if (focused && selLo < selHi) {
                const std::size_t segLo = std::max(selLo, ls[i].begin);
                const std::size_t segHi = std::min(selHi, ls[i].end);
                if (segLo < segHi || (selLo <= ls[i].end && selHi > ls[i].end)) {
                    const float x0 = textWidth(
                        value_.substr(ls[i].begin, std::max(segLo, ls[i].begin) - ls[i].begin),
                        font(), scale_);
                    float x1 = textWidth(
                        value_.substr(ls[i].begin, std::max(segHi, ls[i].begin) - ls[i].begin),
                        font(), scale_);
                    if (selHi > ls[i].end && ls[i].end < value_.size() &&
                        value_[ls[i].end] == '\n') {
                        x1 += 5; // show the selected newline
                    }
                    canvas.fillRect({inner.x + x0, y, std::max(x1 - x0, 0.0f), lineHeight_},
                                    theme::accent.withAlpha(90));
                }
            }
            canvas.drawText(lineText, {inner.x, y}, font(), theme::text);
            if (focused && i == caretLine && (!registry_ || registry_->caretVisible)) {
                const float cx =
                    textWidth(value_.substr(ls[i].begin, caret - ls[i].begin), font(), scale_);
                canvas.fillRect({inner.x + cx, y, 1.5f, lineHeight_}, theme::text);
            }
        }
        canvas.popClip();
    }

    void onPointer(const MouseEvent& e) override {
        if (e.type != MouseEventType::Down && e.type != MouseEventType::Move) return;
        auto& st = state();
        const auto ls = lines();
        const float relY = e.pos.y - origin_.y - 7 + st.scrollY;
        const std::size_t li = std::size_t(
            std::clamp(int(relY / std::max(lineHeight_, 1.0f)), 0, int(ls.size()) - 1));
        const std::size_t pos = caretInLineAtX(ls[li], e.pos.x - origin_.x - 10);
        st.caret = pos;
        if (e.type == MouseEventType::Down) st.anchor = pos;
        if (registry_) registry_->caretVisible = true;
    }

    bool onKey(const KeyEvent& e) override {
        auto& st = state();
        std::size_t caret = std::min(st.caret, value_.size());
        std::size_t anchor =
            st.anchor == std::size_t(-1) ? caret : std::min(st.anchor, value_.size());
        const std::size_t selLo = std::min(caret, anchor);
        const std::size_t selHi = std::max(caret, anchor);
        const bool hasSel = selLo != selHi;
        bool changed = false;

        auto eraseSelection = [&] {
            value_.erase(selLo, selHi - selLo);
            caret = anchor = selLo;
            changed = true;
        };

        if (e.down && e.ctrl && e.keyCode != 0) {
            switch (e.keyCode) {
            case 'A': anchor = 0; caret = value_.size(); break;
            case 'C':
                if (hasSel) device::setClipboardText(value_.substr(selLo, selHi - selLo));
                break;
            case 'X':
                if (hasSel) {
                    device::setClipboardText(value_.substr(selLo, selHi - selLo));
                    eraseSelection();
                }
                break;
            case 'V': {
                std::string paste = device::clipboardText();
                std::string cleaned;
                for (const char ch : paste) {
                    if (ch != '\r') cleaned += ch;
                }
                if (!cleaned.empty()) {
                    if (hasSel) eraseSelection();
                    value_.insert(caret, cleaned);
                    caret += cleaned.size();
                    anchor = caret;
                    changed = true;
                }
                break;
            }
            default: return false;
            }
        } else if (e.character != 0) {
            const char32_t ch = e.character;
            if (ch == U'\b') {
                if (hasSel) {
                    eraseSelection();
                } else if (caret > 0) {
                    const std::size_t prev = prevBoundary(value_, caret);
                    value_.erase(prev, caret - prev);
                    caret = prev;
                    changed = true;
                }
                anchor = caret;
            } else if (ch == U'\r' || ch == U'\n') {
                if (hasSel) eraseSelection();
                value_.insert(caret, 1, '\n');
                ++caret;
                anchor = caret;
                changed = true;
            } else if (ch >= 32 && ch != 127 && (ch < 0xD800 || ch > 0xDFFF)) {
                if (hasSel) eraseSelection();
                std::string encoded;
                appendUtf8(encoded, ch);
                value_.insert(caret, encoded);
                caret += encoded.size();
                anchor = caret;
                changed = true;
            } else {
                return false;
            }
        } else if (e.down && e.keyCode == keys::Delete) {
            if (hasSel) {
                eraseSelection();
            } else if (caret < value_.size()) {
                value_.erase(caret, nextBoundary(value_, caret) - caret);
                changed = true;
            }
            anchor = caret;
        } else if (e.down) {
            const auto ls = lines();
            const std::size_t li = lineOf(caret, ls);
            switch (e.keyCode) {
            case keys::Left:
                caret = (hasSel && !e.shift) ? selLo : prevBoundary(value_, caret);
                break;
            case keys::Right:
                caret = (hasSel && !e.shift) ? selHi : nextBoundary(value_, caret);
                break;
            case keys::Up:
            case keys::Down: {
                const float x = textWidth(
                    value_.substr(ls[li].begin, caret - ls[li].begin), font(), scale_);
                if (e.keyCode == keys::Up) {
                    caret = li == 0 ? 0 : caretInLineAtX(ls[li - 1], x);
                } else {
                    caret = li + 1 >= ls.size() ? value_.size()
                                                : caretInLineAtX(ls[li + 1], x);
                }
                break;
            }
            case keys::Home: caret = ls[li].begin; break;
            case keys::End: caret = ls[li].end; break;
            default: return false;
            }
            if (!e.shift) anchor = caret;
        } else {
            return false;
        }

        st.caret = caret;
        st.anchor = anchor;
        if (changed && onChange_) onChange_(value_);
        return true;
    }

protected:
    Size layout(const Constraints&, const LayoutContext& ctx) override {
        scale_ = ctx.scale();
        lineHeight_ = ctx.fontMetrics(font()).lineHeight;
        innerWidth_ = std::max(20.0f, width - 20);
        return {width, float(rows) * lineHeight_ + 14};
    }

private:
    struct Line {
        std::size_t begin, end; // [begin, end) excluding the '\n'
    };

    // Visual lines: hard lines split on '\n', then soft-wrapped to the inner
    // width (word-aware, falling back to character breaks for long words).
    std::vector<Line> lines() const {
        std::vector<Line> out;
        auto emitWrapped = [&](std::size_t begin, std::size_t end) {
            std::size_t segStart = begin;
            std::size_t lastSpace = std::string::npos;
            std::size_t i = begin;
            while (i < end) {
                const std::size_t next = nextBoundary(value_, i);
                const float w =
                    textWidth(value_.substr(segStart, next - segStart), font(), scale_);
                if (w > innerWidth_ && i > segStart) {
                    const std::size_t brk =
                        (lastSpace != std::string::npos && lastSpace >= segStart)
                            ? lastSpace + 1
                            : i;
                    out.push_back({segStart, brk});
                    segStart = brk;
                    lastSpace = std::string::npos;
                    i = brk;
                    continue;
                }
                if (value_[i] == ' ') lastSpace = i;
                i = next;
            }
            out.push_back({segStart, end});
        };
        std::size_t start = 0;
        for (std::size_t i = 0; i <= value_.size(); ++i) {
            if (i == value_.size() || value_[i] == '\n') {
                emitWrapped(start, i);
                start = i + 1;
            }
        }
        return out;
    }

    static std::size_t lineOf(std::size_t pos, const std::vector<Line>& ls) {
        for (std::size_t i = 0; i < ls.size(); ++i) {
            if (pos <= ls[i].end) return i;
        }
        return ls.size() - 1;
    }

    std::size_t caretInLineAtX(const Line& ln, float xTarget) {
        std::size_t best = ln.begin;
        float bestDist = std::abs(xTarget);
        for (std::size_t i = ln.begin; i < ln.end;) {
            i = nextBoundary(value_, i);
            const float w = textWidth(value_.substr(ln.begin, i - ln.begin), font(), scale_);
            const float dist = std::abs(xTarget - w);
            if (dist < bestDist) {
                bestDist = dist;
                best = i;
            }
        }
        return best;
    }

    FontSpec font() const {
        FontSpec f;
        f.size = 14.5f;
        return f;
    }

    bool isFocused() const { return registry_ && registry_->focusedKey == key_; }

    TextFieldState& state() {
        if (registry_) return registry_->textField(key_);
        static TextFieldState fallback;
        return fallback;
    }

    float innerHeight() const { return size_.h - 14; }
    float contentHeight() const {
        return float(lines().size()) * lineHeight_;
    }
    float maxScroll() const { return std::max(0.0f, contentHeight() - innerHeight()); }

    std::string value_;
    std::function<void(std::string)> onChange_;
    StateRegistry* registry_ = nullptr;
    std::string key_;
    Point origin_{};
    float scale_ = 1;
    float lineHeight_ = 16;
    float innerWidth_ = 300;
    bool hovered_ = false;
};

// --------------------------------------------------------------------------
// Switch / Radio
// --------------------------------------------------------------------------

class SwitchNode : public FocusableNode {
public:
    SwitchNode(bool on, std::function<void(bool)> onChange)
        : FocusableNode("switch"), on_(on), onChange_(std::move(onChange)) {}

    void activate() override {
        if (onChange_) onChange_(!on_);
    }

    void paint(Canvas& canvas, Point origin) override {
        const float h = size_.h, w = size_.w, knob = h - 4;
        Color track = on_ ? theme::accent : theme::outline;
        track = track.lerp(track.lighten(0.15f), hoverFade());
        canvas.fillRoundedRect({origin, size_}, h / 2, track);
        paintFocusRing(canvas, origin, h / 2);
        const float knobX = on_ ? origin.x + w - knob - 2 : origin.x + 2;
        canvas.fillRoundedRect({knobX, origin.y + 2, knob, knob}, knob / 2, colors::white);
    }

protected:
    Size layout(const Constraints&, const LayoutContext&) override { return {38, 20}; }

private:
    bool on_;
    std::function<void(bool)> onChange_;
};

class RadioNode : public FocusableNode {
public:
    RadioNode(std::string label, bool selected, std::function<void()> onSelect)
        : FocusableNode("radio"), label_(std::move(label)), selected_(selected),
          onSelect_(std::move(onSelect)) {}

    void activate() override {
        if (onSelect_) onSelect_();
    }

    void paint(Canvas& canvas, Point origin) override {
        constexpr float circle = 18;
        const Rect ring{origin.x, origin.y + (size_.h - circle) / 2, circle, circle};
        paintFocusRing(canvas, origin, circle / 2);
        if (selected_) {
            canvas.fillRoundedRect(ring, circle / 2, theme::accent);
            canvas.fillRoundedRect(ring.inset(EdgeInsets::all(6)), (circle - 12) / 2,
                                   colors::white);
        } else {
            canvas.fillRoundedRect(ring, circle / 2, theme::surface);
            canvas.strokeRoundedRect(ring, circle / 2, 1.2f,
                                     hovered_ ? theme::outline.lighten(0.3f) : theme::outline);
        }
        canvas.drawText(label_,
                        {origin.x + circle + 8, origin.y + (size_.h - labelSize_.h) / 2},
                        font(), theme::text);
    }

protected:
    Size layout(const Constraints&, const LayoutContext& ctx) override {
        labelSize_ = ctx.measureText(label_, font());
        return {18 + 8 + labelSize_.w, std::max(18.0f, labelSize_.h)};
    }

private:
    static FontSpec font() {
        FontSpec f;
        f.size = 15;
        return f;
    }

    std::string label_;
    bool selected_;
    std::function<void()> onSelect_;
    Size labelSize_{};
};

// --------------------------------------------------------------------------
// Icon
// --------------------------------------------------------------------------

class IconNode : public ViewNode {
public:
    explicit IconNode(char32_t glyph) : glyph_(glyph) {}

    float px = 16;
    Color tint = theme::text;

    void paint(Canvas& canvas, Point origin) override {
        std::string glyph;
        appendUtf8(glyph, glyph_);
        FontSpec f;
        f.family = platform::iconFontFamily();
        f.size = px;
        const Size s = canvas.measureText(glyph, f);
        canvas.drawText(glyph, origin + Point{(size_.w - s.w) / 2, (size_.h - s.h) / 2}, f,
                        tint);
    }

protected:
    Size layout(const Constraints&, const LayoutContext&) override { return {px, px}; }

private:
    char32_t glyph_;
};

// --------------------------------------------------------------------------
// Select (dropdown via overlay popup)
// --------------------------------------------------------------------------

class SelectNode : public FocusableNode {
public:
    SelectNode(std::vector<std::string> options, int selected,
               std::function<void(int)> onSelect)
        : FocusableNode("select"), options_(std::move(options)), selected_(selected),
          onSelect_(std::move(onSelect)) {}

    float width = 240;
    std::string placeholder = "Select…";

    void activate() override {
        if (!registry_ || !registry_->openOverlay) return;
        // Capture everything by value: the overlay builder outlives this node.
        auto options = options_;
        auto onSelect = onSelect_;
        auto close = registry_->closeOverlay;
        const int current = selected_;
        const float w = width;
        registry_->openOverlay([options, onSelect, close, current, w]() -> View {
            std::vector<View> rows;
            for (int i = 0; i < int(options.size()); ++i) {
                rows.push_back(Button(options[std::size_t(i)],
                                      [onSelect, close, i] {
                                          if (onSelect) onSelect(i);
                                          if (close) close();
                                      })
                                   .tint(i == current ? theme::accent : theme::surface)
                                   .cornerRadius(7)
                                   .frame(std::max(w, 180.0f)));
            }
            return View(VStack(rows).spacing(6))
                .padding(12)
                .background(theme::surface.lighten(0.04f), 12)
                .border(theme::outline, 1, 12);
        });
    }

    void paint(Canvas& canvas, Point origin) override {
        canvas.fillRoundedRect({origin, size_}, 6, theme::surface);
        canvas.strokeRoundedRect({origin, size_}, 6, 1,
                                 hovered_ ? theme::outline.lighten(0.25f) : theme::outline);
        paintFocusRing(canvas, origin, 6);
        const Rect inner = Rect{origin, size_}.inset(EdgeInsets::symmetric(10, 0));
        const bool hasValue = selected_ >= 0 && selected_ < int(options_.size());
        const std::string& label =
            hasValue ? options_[std::size_t(selected_)] : placeholder;
        canvas.drawText(label, {inner.x, origin.y + (size_.h - textHeight_) / 2}, font(),
                        hasValue ? theme::text : theme::textDim);

        std::string chevron;
        appendUtf8(chevron, char32_t(IconGlyph::ChevronDown));
        FontSpec iconFont;
        iconFont.family = platform::iconFontFamily();
        iconFont.size = 10;
        const Size cs = canvas.measureText(chevron, iconFont);
        canvas.drawText(chevron,
                        {inner.right() - cs.w, origin.y + (size_.h - cs.h) / 2}, iconFont,
                        theme::textDim);
    }

protected:
    Size layout(const Constraints&, const LayoutContext& ctx) override {
        textHeight_ = ctx.fontMetrics(font()).lineHeight;
        return {width, textHeight_ + 14};
    }

private:
    static FontSpec font() {
        FontSpec f;
        f.size = 15;
        return f;
    }

    std::vector<std::string> options_;
    int selected_;
    std::function<void(int)> onSelect_;
    float textHeight_ = 0;
};

// --------------------------------------------------------------------------
// Slider / ProgressBar
// --------------------------------------------------------------------------

class SliderNode : public FocusableNode {
public:
    SliderNode(float value, std::function<void(float)> onChange)
        : FocusableNode("slider"), value_(std::clamp(value, 0.0f, 1.0f)),
          onChange_(std::move(onChange)) {}

    float width = 200;

    bool onKey(const KeyEvent& e) override {
        if (!e.down) return false;
        float delta = 0;
        if (e.keyCode == keys::Left) delta = -0.05f;
        else if (e.keyCode == keys::Right) delta = 0.05f;
        else return false;
        value_ = std::clamp(value_ + delta, 0.0f, 1.0f);
        if (onChange_) onChange_(value_);
        return true;
    }

    void onPointer(const MouseEvent& e) override {
        if (e.type != MouseEventType::Down && e.type != MouseEventType::Move) return;
        constexpr float knob = 16;
        const float t =
            std::clamp((e.pos.x - origin_.x - knob / 2) / (size_.w - knob), 0.0f, 1.0f);
        value_ = t;
        if (onChange_) onChange_(t);
    }

    void paint(Canvas& canvas, Point origin) override {
        origin_ = origin;
        paintFocusRing(canvas, origin, 10);
        constexpr float knob = 16, track = 4;
        const float cy = origin.y + size_.h / 2;
        const float knobX = origin.x + value_ * (size_.w - knob);
        canvas.fillRoundedRect({origin.x, cy - track / 2, size_.w, track}, track / 2,
                               theme::outline);
        canvas.fillRoundedRect({origin.x, cy - track / 2, knobX - origin.x + knob / 2, track},
                               track / 2, theme::accent);
        Color knobColor = theme::accent;
        if (pressed_) knobColor = theme::accent.darken(0.2f);
        else if (hovered_) knobColor = theme::accent.lighten(0.15f);
        canvas.fillRoundedRect({knobX, cy - knob / 2, knob, knob}, knob / 2, knobColor);
    }

protected:
    Size layout(const Constraints&, const LayoutContext&) override { return {width, 20}; }

private:
    float value_;
    std::function<void(float)> onChange_;
    Point origin_{};
};

class ProgressBarNode : public ViewNode {
public:
    explicit ProgressBarNode(float value) : value_(std::clamp(value, 0.0f, 1.0f)) {}

    float width = 220;

    void paint(Canvas& canvas, Point origin) override {
        canvas.fillRoundedRect({origin, size_}, size_.h / 2, theme::outline);
        if (value_ > 0) {
            canvas.fillRoundedRect({origin.x, origin.y, std::max(size_.h, size_.w * value_),
                                    size_.h},
                                   size_.h / 2, theme::accent);
        }
    }

protected:
    Size layout(const Constraints&, const LayoutContext&) override { return {width, 6}; }

private:
    float value_;
};

// --------------------------------------------------------------------------
// ScrollView
// --------------------------------------------------------------------------

class ScrollViewNode : public ViewNode {
public:
    explicit ScrollViewNode(std::shared_ptr<ViewNode> child) : child_(std::move(child)) {
        registry_ = detail::buildRegistry();
        if (registry_) {
            key_ = registry_->autoKey("scroll");
            registry_->bind(key_, this);
        }
    }

    bool wantsWheel() const override { return childHeight_ > size_.h + 0.5f; }

    void onWheel(float delta) override {
        auto& st = state();
        st.y = std::clamp(st.y - delta * 48, 0.0f, std::max(0.0f, childHeight_ - size_.h));
    }

    void onPointer(const MouseEvent& e) override {
        // Scrollbar drag: map the pointer to a thumb-centered scroll position.
        if (e.type != MouseEventType::Down && e.type != MouseEventType::Move) return;
        if (childHeight_ <= size_.h) return;
        const float thumbH = std::max(24.0f, size_.h * size_.h / childHeight_);
        const float t = std::clamp((e.pos.y - origin_.y - thumbH / 2) / (size_.h - thumbH),
                                   0.0f, 1.0f);
        state().y = t * (childHeight_ - size_.h);
    }

    void paint(Canvas& canvas, Point origin) override {
        origin_ = origin;
        if (!child_) return;
        auto& st = state();
        st.y = std::clamp(st.y, 0.0f, std::max(0.0f, childHeight_ - size_.h));
        canvas.pushClip({origin, size_});
        child_->paint(canvas, {origin.x, origin.y - st.y});
        canvas.popClip();

        if (wantsWheel()) {
            const float thumbH = std::max(24.0f, size_.h * size_.h / childHeight_);
            const float range = childHeight_ - size_.h;
            const float thumbY = origin.y + (size_.h - thumbH) * (range > 0 ? st.y / range : 0);
            canvas.fillRoundedRect({origin.x + size_.w - 8, thumbY, 6, thumbH}, 3,
                                   Color::rgba(0xFFFFFF, 72));
        }
    }

    ViewNode* hitTest(Point local, HitKind kind) override {
        if (!inBounds(local)) return nullptr;
        // The scrollbar strip is grabbable when there's overflow.
        if (kind == HitKind::Interactive && childHeight_ > size_.h + 0.5f &&
            local.x >= size_.w - 14) {
            return this;
        }
        if (child_) {
            if (ViewNode* hit = child_->hitTest(local + Point{0, state().y}, kind)) return hit;
        }
        return matches(kind) ? this : nullptr;
    }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        Size cs{};
        if (child_) cs = child_->performLayout({0, 0, c.maxW, kUnbounded}, ctx);
        childHeight_ = cs.h;
        return {isBounded(c.maxW) ? c.maxW : cs.w, isBounded(c.maxH) ? c.maxH : cs.h};
    }

private:
    ScrollState& state() {
        if (registry_) return registry_->scroll(key_);
        static ScrollState fallback;
        return fallback;
    }

    std::shared_ptr<ViewNode> child_;
    StateRegistry* registry_ = nullptr;
    std::string key_;
    float childHeight_ = 0;
    Point origin_{};
};

// --------------------------------------------------------------------------
// ListView (virtualized fixed-height rows)
// --------------------------------------------------------------------------

class ListViewNode : public ViewNode {
public:
    ListViewNode(int count, std::function<View(int)> builder)
        : count_(std::max(0, count)), builder_(std::move(builder)) {
        registry_ = detail::buildRegistry();
        if (registry_) {
            key_ = registry_->autoKey("listview");
            registry_->bind(key_, this);
        }
    }

    float itemHeight = 36;

    bool wantsWheel() const override { return contentHeight() > size_.h + 0.5f; }
    void onWheel(float delta) override {
        auto& st = state();
        st.y = std::clamp(st.y - delta * 48, 0.0f, maxScroll());
    }

    void onPointer(const MouseEvent& e) override {
        if (e.type != MouseEventType::Down && e.type != MouseEventType::Move) return;
        if (!wantsWheel()) return;
        const float thumbH = std::max(24.0f, size_.h * size_.h / contentHeight());
        const float t = std::clamp((e.pos.y - origin_.y - thumbH / 2) / (size_.h - thumbH),
                                   0.0f, 1.0f);
        state().y = t * maxScroll();
    }

    void paint(Canvas& canvas, Point origin) override {
        origin_ = origin;
        auto& st = state();
        st.y = std::clamp(st.y, 0.0f, maxScroll());
        refreshVisible(canvas.scale());

        canvas.pushClip({origin, size_});
        for (auto& [index, entry] : visible_) {
            entry.second = {0, float(index) * itemHeight - st.y};
            entry.first->paint(canvas, origin + entry.second);
        }
        canvas.popClip();

        if (wantsWheel()) {
            const float thumbH = std::max(24.0f, size_.h * size_.h / contentHeight());
            const float thumbY =
                origin.y + (size_.h - thumbH) * (maxScroll() > 0 ? st.y / maxScroll() : 0);
            canvas.fillRoundedRect({origin.x + size_.w - 8, thumbY, 6, thumbH}, 3,
                                   Color::rgba(0xFFFFFF, 72));
        }
    }

    ViewNode* hitTest(Point local, HitKind kind) override {
        if (!inBounds(local)) return nullptr;
        if (kind == HitKind::Interactive && wantsWheel() && local.x >= size_.w - 14) {
            return this;
        }
        for (auto& [index, entry] : visible_) {
            if (ViewNode* hit = entry.first->hitTest(local - entry.second, kind)) return hit;
        }
        return matches(kind) ? this : nullptr;
    }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        scale_ = ctx.scale();
        const float w = isBounded(c.maxW) ? c.maxW : 360;
        const float h = isBounded(c.maxH) ? c.maxH : contentHeightFor(w);
        return {w, h};
    }

private:
    // Build/lay out only the rows intersecting the viewport; cache them so
    // hit testing between paints has live nodes.
    void refreshVisible(float scale) {
        if (!builder_ || count_ == 0 || itemHeight <= 0) return;
        const float y = state().y;
        const int first = std::max(0, int(y / itemHeight));
        const int last =
            std::min(count_ - 1, int((y + size_.h) / itemHeight) + 1);
        for (auto it = visible_.begin(); it != visible_.end();) {
            if (it->first < first || it->first > last) {
                // UiHost may still hold raw pointers (hover/active/tooltip)
                // into scrolled-out rows; keep them alive until the tree is
                // rebuilt — the framework invariant is that node pointers
                // never dangle before a rebuild.
                graveyard_.push_back(std::move(it->second.first));
                it = visible_.erase(it);
            } else {
                ++it;
            }
        }
        const LayoutContext ctx(scale);
        for (int i = first; i <= last; ++i) {
            auto& entry = visible_[i];
            if (!entry.first) entry.first = builder_(i).node();
            if (entry.first) {
                entry.first->performLayout({size_.w, itemHeight, size_.w, itemHeight}, ctx);
            } else {
                visible_.erase(i);
            }
        }
    }

    float contentHeight() const { return float(count_) * itemHeight; }
    float contentHeightFor(float) const { return contentHeight(); }
    float maxScroll() const { return std::max(0.0f, contentHeight() - size_.h); }

    ScrollState& state() {
        if (registry_) return registry_->scroll(key_);
        static ScrollState fallback;
        return fallback;
    }

    int count_;
    std::function<View(int)> builder_;
    StateRegistry* registry_ = nullptr;
    std::string key_;
    std::map<int, std::pair<std::shared_ptr<ViewNode>, Point>> visible_;
    std::vector<std::shared_ptr<ViewNode>> graveyard_; // see refreshVisible
    Point origin_{};
    float scale_ = 1;
};

// --------------------------------------------------------------------------
// Stacks
// --------------------------------------------------------------------------

enum class Axis { Vertical, Horizontal };

class StackNode : public ViewNode {
public:
    StackNode(Axis axis, std::vector<View> views) : axis_(axis) {
        children_.reserve(views.size());
        for (auto& v : views) {
            if (v) children_.push_back(v.node());
        }
    }

    float gap = 0;
    Alignment alignment = Alignment::Center;
    Justify justifyMode = Justify::Start;

    void paint(Canvas& canvas, Point origin) override {
        for (std::size_t i = 0; i < children_.size(); ++i) {
            children_[i]->paint(canvas, origin + offsets_[i]);
        }
    }

    ViewNode* hitTest(Point local, HitKind kind) override {
        if (!inBounds(local)) return nullptr;
        for (std::size_t i = children_.size(); i-- > 0;) {
            if (ViewNode* hit = children_[i]->hitTest(local - offsets_[i], kind)) return hit;
        }
        return nullptr;
    }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        const bool vertical = axis_ == Axis::Vertical;
        const float maxMain = vertical ? c.maxH : c.maxW;
        const float maxCross = vertical ? c.maxW : c.maxH;
        const float totalGap = children_.empty() ? 0 : gap * float(children_.size() - 1);
        const bool stretch = alignment == Alignment::Stretch && isBounded(maxCross);
        const float crossMin = stretch ? maxCross : 0;

        // Pass 1: fixed children get unbounded main-axis space.
        float fixedMain = 0, flexSum = 0, cross = stretch ? maxCross : 0;
        for (auto& child : children_) {
            if (child->flex() > 0) {
                flexSum += child->flex();
                continue;
            }
            const Constraints inner = vertical ? Constraints{crossMin, 0, maxCross, kUnbounded}
                                               : Constraints{0, crossMin, kUnbounded, maxCross};
            const Size s = child->performLayout(inner, ctx);
            fixedMain += vertical ? s.h : s.w;
            cross = std::max(cross, vertical ? s.w : s.h);
        }

        // Pass 2: flexible children split the remaining main-axis space.
        const bool bounded = isBounded(maxMain);
        const float remaining =
            (flexSum > 0 && bounded) ? std::max(0.0f, maxMain - totalGap - fixedMain) : 0;
        float flexMain = 0;
        for (auto& child : children_) {
            if (child->flex() <= 0) continue;
            const float share = flexSum > 0 ? remaining * child->flex() / flexSum : 0;
            const Constraints inner = vertical ? Constraints{crossMin, share, maxCross, share}
                                               : Constraints{share, crossMin, share, maxCross};
            const Size s = child->performLayout(inner, ctx);
            flexMain += vertical ? s.h : s.w;
            cross = std::max(cross, vertical ? s.w : s.h);
        }

        // Main size: flex consumes the bound; justify distributes any leftover
        // (which appears when incoming min constraints force extra space).
        const float used = fixedMain + flexMain + totalGap;
        float mainSize = (flexSum > 0 && bounded) ? maxMain : used;
        mainSize = std::max(mainSize, vertical ? c.minH : c.minW);
        const float leftover = std::max(0.0f, mainSize - used);

        const std::size_t n = children_.size();
        float cursor = 0, extraGap = 0;
        switch (justifyMode) {
        case Justify::Start: break;
        case Justify::Center: cursor = leftover / 2; break;
        case Justify::End: cursor = leftover; break;
        case Justify::SpaceBetween:
            if (n > 1) extraGap = leftover / float(n - 1);
            else cursor = leftover / 2;
            break;
        case Justify::SpaceAround:
            if (n > 0) {
                extraGap = leftover / float(n);
                cursor = extraGap / 2;
            }
            break;
        case Justify::SpaceEvenly:
            if (n > 0) {
                extraGap = leftover / float(n + 1);
                cursor = extraGap;
            }
            break;
        }

        // Pass 3: position children along the main axis, align on the cross axis.
        offsets_.assign(n, {});
        for (std::size_t i = 0; i < n; ++i) {
            const Size s = children_[i]->size();
            const float childCross = vertical ? s.w : s.h;
            float crossOffset = 0;
            if (alignment == Alignment::Center) crossOffset = (cross - childCross) / 2;
            else if (alignment == Alignment::End) crossOffset = cross - childCross;
            offsets_[i] = vertical ? Point{crossOffset, cursor} : Point{cursor, crossOffset};
            cursor += (vertical ? s.h : s.w) + gap + extraGap;
        }
        return vertical ? Size{cross, mainSize} : Size{mainSize, cross};
    }

private:
    Axis axis_;
    std::vector<std::shared_ptr<ViewNode>> children_;
    std::vector<Point> offsets_;
};

// --------------------------------------------------------------------------
// Grid / Wrap / ZStack
// --------------------------------------------------------------------------

class MultiChildNode : public ViewNode {
public:
    explicit MultiChildNode(std::vector<View> views) {
        children_.reserve(views.size());
        for (auto& v : views) {
            if (v) children_.push_back(v.node());
        }
    }

    void paint(Canvas& canvas, Point origin) override {
        for (std::size_t i = 0; i < children_.size(); ++i) {
            children_[i]->paint(canvas, origin + offsets_[i]);
        }
    }

    ViewNode* hitTest(Point local, HitKind kind) override {
        if (!inBounds(local)) return nullptr;
        for (std::size_t i = children_.size(); i-- > 0;) {
            if (ViewNode* hit = children_[i]->hitTest(local - offsets_[i], kind)) return hit;
        }
        return nullptr;
    }

protected:
    std::vector<std::shared_ptr<ViewNode>> children_;
    std::vector<Point> offsets_;
};

class GridNode : public MultiChildNode {
public:
    using MultiChildNode::MultiChildNode;

    std::vector<GridTrack> columns{GridTrack::fr(), GridTrack::fr()};
    float colGap = 8, rowGap = 8;
    Alignment cellAlign = Alignment::Start;

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        if (children_.empty() || columns.empty()) return {c.minW, c.minH};
        const std::size_t ncols = columns.size();
        const float gapsW = colGap * float(ncols - 1);
        const bool bounded = isBounded(c.maxW);

        // Intrinsic widths per column (for Auto tracks; Fr falls back to
        // intrinsic when the grid itself is unbounded).
        std::vector<float> intrinsic(ncols, 0);
        bool needIntrinsic = false;
        for (const auto& t : columns) {
            if (t.kind != GridTrack::Kind::Px) needIntrinsic = true;
        }
        if (needIntrinsic) {
            for (std::size_t i = 0; i < children_.size(); ++i) {
                const Size s =
                    children_[i]->performLayout({0, 0, kUnbounded, kUnbounded}, ctx);
                intrinsic[i % ncols] = std::max(intrinsic[i % ncols], s.w);
            }
        }

        std::vector<float> widths(ncols, 0);
        float fixed = 0, frSum = 0;
        for (std::size_t i = 0; i < ncols; ++i) {
            switch (columns[i].kind) {
            case GridTrack::Kind::Px: widths[i] = columns[i].value; fixed += widths[i]; break;
            case GridTrack::Kind::Auto: widths[i] = intrinsic[i]; fixed += widths[i]; break;
            case GridTrack::Kind::Fr: frSum += columns[i].value; break;
            }
        }
        if (frSum > 0) {
            const float remainder = bounded ? std::max(0.0f, c.maxW - gapsW - fixed) : 0;
            for (std::size_t i = 0; i < ncols; ++i) {
                if (columns[i].kind == GridTrack::Kind::Fr) {
                    widths[i] = bounded ? remainder * columns[i].value / frSum : intrinsic[i];
                }
            }
        }

        // Lay out cells with their column widths; rows grow to the tallest cell.
        const std::size_t nrows = (children_.size() + ncols - 1) / ncols;
        std::vector<float> rowHeights(nrows, 0);
        for (std::size_t i = 0; i < children_.size(); ++i) {
            const std::size_t col = i % ncols;
            const float minW = cellAlign == Alignment::Stretch ? widths[col] : 0;
            const Size s =
                children_[i]->performLayout({minW, 0, widths[col], kUnbounded}, ctx);
            rowHeights[i / ncols] = std::max(rowHeights[i / ncols], s.h);
        }

        offsets_.assign(children_.size(), {});
        float totalW = 0;
        std::vector<float> colX(ncols, 0);
        for (std::size_t i = 0; i < ncols; ++i) {
            colX[i] = totalW;
            totalW += widths[i] + (i + 1 < ncols ? colGap : 0);
        }
        float y = 0;
        for (std::size_t row = 0; row < nrows; ++row) {
            for (std::size_t col = 0; col < ncols; ++col) {
                const std::size_t i = row * ncols + col;
                if (i >= children_.size()) break;
                float x = colX[col];
                const float slack = widths[col] - children_[i]->size().w;
                if (cellAlign == Alignment::Center) x += slack / 2;
                else if (cellAlign == Alignment::End) x += slack;
                offsets_[i] = {x, y};
            }
            y += rowHeights[row] + (row + 1 < nrows ? rowGap : 0);
        }
        return {totalW, y};
    }
};

class WrapNode : public MultiChildNode {
public:
    using MultiChildNode::MultiChildNode;

    float gap = 8, runGap = 8;

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        const bool bounded = isBounded(c.maxW);
        offsets_.assign(children_.size(), {});
        float x = 0, y = 0, runHeight = 0, usedWidth = 0;
        for (std::size_t i = 0; i < children_.size(); ++i) {
            const Size s = children_[i]->performLayout({0, 0, kUnbounded, kUnbounded}, ctx);
            if (bounded && x > 0 && x + s.w > c.maxW) {
                x = 0;
                y += runHeight + runGap;
                runHeight = 0;
            }
            offsets_[i] = {x, y};
            runHeight = std::max(runHeight, s.h);
            usedWidth = std::max(usedWidth, x + s.w);
            x += s.w + gap;
        }
        return {usedWidth, y + runHeight};
    }
};

class ZStackNode : public MultiChildNode {
public:
    using MultiChildNode::MultiChildNode;

    Alignment alignH = Alignment::Center;
    Alignment alignV = Alignment::Center;

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        Size self{};
        for (auto& child : children_) {
            const Size s = child->performLayout({0, 0, c.maxW, c.maxH}, ctx);
            self.w = std::max(self.w, s.w);
            self.h = std::max(self.h, s.h);
        }
        offsets_.assign(children_.size(), {});
        for (std::size_t i = 0; i < children_.size(); ++i) {
            const Size s = children_[i]->size();
            float x = 0, y = 0;
            if (alignH == Alignment::Center) x = (self.w - s.w) / 2;
            else if (alignH == Alignment::End) x = self.w - s.w;
            if (alignV == Alignment::Center) y = (self.h - s.h) / 2;
            else if (alignV == Alignment::End) y = self.h - s.h;
            offsets_[i] = {x, y};
        }
        return self;
    }
};

// --------------------------------------------------------------------------
// Spacer / Center
// --------------------------------------------------------------------------

class SpacerNode : public ViewNode {
public:
    explicit SpacerNode(float factor) : factor_(factor) {}

    float flex() const override { return factor_; }
    void paint(Canvas&, Point) override {}

protected:
    Size layout(const Constraints& c, const LayoutContext&) override {
        return {c.minW, c.minH};
    }

private:
    float factor_;
};

class CenterNode : public ViewNode {
public:
    explicit CenterNode(std::shared_ptr<ViewNode> child) : child_(std::move(child)) {}

    void paint(Canvas& canvas, Point origin) override {
        if (child_) child_->paint(canvas, origin + childOffset_);
    }

    ViewNode* hitTest(Point local, HitKind kind) override {
        if (!inBounds(local)) return nullptr;
        return child_ ? child_->hitTest(local - childOffset_, kind) : nullptr;
    }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        const Size cs = child_ ? child_->performLayout({0, 0, c.maxW, c.maxH}, ctx) : Size{};
        const Size self{isBounded(c.maxW) ? c.maxW : cs.w,
                        isBounded(c.maxH) ? c.maxH : cs.h};
        childOffset_ = {(self.w - cs.w) / 2, (self.h - cs.h) / 2};
        return self;
    }

private:
    std::shared_ptr<ViewNode> child_;
    Point childOffset_{};
};

template <typename TNode>
TNode& as(const std::shared_ptr<ViewNode>& node) {
    return static_cast<TNode&>(*node);
}

} // namespace

// ---------------------------------------------------------------------------
// Public widget wrappers
// ---------------------------------------------------------------------------

Text::Text(std::string content) : View(std::make_shared<TextNode>(std::move(content))) {}

Text Text::fontSize(float size) const {
    as<TextNode>(node_).fontSpec.size = size;
    return *this;
}
Text Text::bold() const {
    as<TextNode>(node_).fontSpec.weight = 700;
    return *this;
}
Text Text::italic() const {
    as<TextNode>(node_).fontSpec.italic = true;
    return *this;
}
Text Text::font(const std::string& family) const {
    as<TextNode>(node_).fontSpec.family = family;
    return *this;
}
Text Text::color(Color c) const {
    as<TextNode>(node_).textColor = c;
    return *this;
}
Text Text::wrap() const {
    as<TextNode>(node_).wrap = true;
    return *this;
}

TextArea::TextArea(std::string value, std::function<void(std::string)> onChange)
    : View(std::make_shared<TextAreaNode>(std::move(value), std::move(onChange))) {}

TextArea TextArea::placeholder(std::string hint) const {
    as<TextAreaNode>(node_).placeholder = std::move(hint);
    return *this;
}
TextArea TextArea::width(float w) const {
    as<TextAreaNode>(node_).width = w;
    return *this;
}
TextArea TextArea::rows(int visibleRows) const {
    as<TextAreaNode>(node_).rows = visibleRows;
    return *this;
}
TextArea TextArea::key(const std::string& stableKey) const {
    as<TextAreaNode>(node_).rebindKey(stableKey);
    return *this;
}

Image::Image(std::string path) : View(std::make_shared<ImageNode>(std::move(path))) {}

Image Image::size(float w, float h) const {
    as<ImageNode>(node_).width = w;
    as<ImageNode>(node_).height = h;
    return *this;
}
Image Image::cornerRadius(float r) const {
    as<ImageNode>(node_).radius = r;
    return *this;
}
Image Image::fit(ImageFit f) const {
    as<ImageNode>(node_).fitMode = f;
    return *this;
}
Image Image::opacity(float o) const {
    as<ImageNode>(node_).alpha = o;
    return *this;
}

Button::Button(std::string label, std::function<void()> onClick)
    : View(std::make_shared<ButtonNode>(std::move(label), std::move(onClick))) {}

Button Button::tint(Color background) const {
    as<ButtonNode>(node_).background = background;
    return *this;
}
Button Button::textColor(Color c) const {
    as<ButtonNode>(node_).foreground = c;
    return *this;
}
Button Button::fontSize(float size) const {
    as<ButtonNode>(node_).labelSize = size;
    return *this;
}
Button Button::cornerRadius(float radius) const {
    as<ButtonNode>(node_).radius = radius;
    return *this;
}

TextField::TextField(std::string value, std::function<void(std::string)> onChange)
    : View(std::make_shared<TextFieldNode>(std::move(value), std::move(onChange))) {}

TextField TextField::placeholder(std::string hint) const {
    as<TextFieldNode>(node_).placeholder = std::move(hint);
    return *this;
}
TextField TextField::width(float w) const {
    as<TextFieldNode>(node_).width = w;
    return *this;
}
TextField TextField::fontSize(float size) const {
    as<TextFieldNode>(node_).fontSize = size;
    return *this;
}
TextField TextField::onSubmit(std::function<void(std::string)> fn) const {
    as<TextFieldNode>(node_).onSubmit = std::move(fn);
    return *this;
}
TextField TextField::key(const std::string& stableKey) const {
    as<TextFieldNode>(node_).rebindKey(stableKey);
    return *this;
}
TextField TextField::password(bool masked) const {
    as<TextFieldNode>(node_).password = masked;
    return *this;
}

Icon::Icon(IconGlyph glyph) : View(std::make_shared<IconNode>(char32_t(glyph))) {}

Icon Icon::size(float px) const {
    as<IconNode>(node_).px = px;
    return *this;
}
Icon Icon::color(Color c) const {
    as<IconNode>(node_).tint = c;
    return *this;
}

Checkbox::Checkbox(std::string label, bool checked, std::function<void(bool)> onChange)
    : View(std::make_shared<CheckboxNode>(std::move(label), checked, std::move(onChange))) {}

Switch::Switch(bool on, std::function<void(bool)> onChange)
    : View(std::make_shared<SwitchNode>(on, std::move(onChange))) {}

Radio::Radio(std::string label, bool selected, std::function<void()> onSelect)
    : View(std::make_shared<RadioNode>(std::move(label), selected, std::move(onSelect))) {}

Select::Select(std::vector<std::string> options, int selectedIndex,
               std::function<void(int)> onSelect)
    : View(std::make_shared<SelectNode>(std::move(options), selectedIndex,
                                        std::move(onSelect))) {}

Select Select::width(float w) const {
    as<SelectNode>(node_).width = w;
    return *this;
}
Select Select::placeholder(std::string hint) const {
    as<SelectNode>(node_).placeholder = std::move(hint);
    return *this;
}

Slider::Slider(float value, std::function<void(float)> onChange)
    : View(std::make_shared<SliderNode>(value, std::move(onChange))) {}

Slider Slider::width(float w) const {
    as<SliderNode>(node_).width = w;
    return *this;
}

ProgressBar::ProgressBar(float value) : View(std::make_shared<ProgressBarNode>(value)) {}

ProgressBar ProgressBar::width(float w) const {
    as<ProgressBarNode>(node_).width = w;
    return *this;
}

ScrollView::ScrollView(View child) : View(std::make_shared<ScrollViewNode>(child.node())) {}

ListView::ListView(int itemCount, std::function<View(int)> buildItem)
    : View(std::make_shared<ListViewNode>(itemCount, std::move(buildItem))) {}

ListView ListView::itemHeight(float h) const {
    as<ListViewNode>(node_).itemHeight = h;
    return *this;
}

View Menu(std::vector<MenuItem> items) {
    StateRegistry* reg = detail::buildRegistry();
    const std::function<void()> close = reg ? reg->closeOverlay : nullptr;
    std::vector<View> rows;
    rows.reserve(items.size());
    for (auto& item : items) {
        rows.push_back(Button(item.label,
                              [onSelect = std::move(item.onSelect), close] {
                                  if (close) close();
                                  if (onSelect) onSelect();
                              })
                           .tint(theme::surface.lighten(0.02f))
                           .cornerRadius(6)
                           .fontSize(13.5f)
                           .frame(180));
    }
    return View(VStack(rows).spacing(2))
        .padding(6)
        .background(theme::surface.lighten(0.05f), 10)
        .border(theme::outline, 1, 10);
}

VStack::VStack(std::initializer_list<View> children)
    : View(std::make_shared<StackNode>(Axis::Vertical, std::vector<View>(children))) {}
VStack::VStack(std::vector<View> children)
    : View(std::make_shared<StackNode>(Axis::Vertical, std::move(children))) {}

VStack VStack::spacing(float g) const {
    as<StackNode>(node_).gap = g;
    return *this;
}
VStack VStack::align(Alignment a) const {
    as<StackNode>(node_).alignment = a;
    return *this;
}
VStack VStack::justify(Justify j) const {
    as<StackNode>(node_).justifyMode = j;
    return *this;
}

HStack::HStack(std::initializer_list<View> children)
    : View(std::make_shared<StackNode>(Axis::Horizontal, std::vector<View>(children))) {}
HStack::HStack(std::vector<View> children)
    : View(std::make_shared<StackNode>(Axis::Horizontal, std::move(children))) {}

HStack HStack::spacing(float g) const {
    as<StackNode>(node_).gap = g;
    return *this;
}
HStack HStack::align(Alignment a) const {
    as<StackNode>(node_).alignment = a;
    return *this;
}
HStack HStack::justify(Justify j) const {
    as<StackNode>(node_).justifyMode = j;
    return *this;
}

Grid::Grid(std::initializer_list<View> children)
    : View(std::make_shared<GridNode>(std::vector<View>(children))) {}
Grid::Grid(std::vector<View> children)
    : View(std::make_shared<GridNode>(std::move(children))) {}

Grid Grid::columns(int equalColumns) const {
    as<GridNode>(node_).columns.assign(std::size_t(std::max(1, equalColumns)),
                                       GridTrack::fr());
    return *this;
}
Grid Grid::columns(std::vector<GridTrack> tracks) const {
    if (!tracks.empty()) as<GridNode>(node_).columns = std::move(tracks);
    return *this;
}
Grid Grid::gap(float both) const { return gap(both, both); }
Grid Grid::gap(float column, float row) const {
    as<GridNode>(node_).colGap = column;
    as<GridNode>(node_).rowGap = row;
    return *this;
}
Grid Grid::align(Alignment cellAlignment) const {
    as<GridNode>(node_).cellAlign = cellAlignment;
    return *this;
}

Wrap::Wrap(std::initializer_list<View> children)
    : View(std::make_shared<WrapNode>(std::vector<View>(children))) {}
Wrap::Wrap(std::vector<View> children)
    : View(std::make_shared<WrapNode>(std::move(children))) {}

Wrap Wrap::spacing(float g) const {
    as<WrapNode>(node_).gap = g;
    return *this;
}
Wrap Wrap::runSpacing(float g) const {
    as<WrapNode>(node_).runGap = g;
    return *this;
}

ZStack::ZStack(std::initializer_list<View> children)
    : View(std::make_shared<ZStackNode>(std::vector<View>(children))) {}
ZStack::ZStack(std::vector<View> children)
    : View(std::make_shared<ZStackNode>(std::move(children))) {}

ZStack ZStack::align(Alignment horizontal, Alignment vertical) const {
    as<ZStackNode>(node_).alignH = horizontal;
    as<ZStackNode>(node_).alignV = vertical;
    return *this;
}

Spacer::Spacer(float flexFactor) : View(std::make_shared<SpacerNode>(flexFactor)) {}

Center::Center(View child) : View(std::make_shared<CenterNode>(child.node())) {}

} // namespace yopp::ui
