#pragma once

#include "yopp/core/color.hpp"
#include "yopp/core/geometry.hpp"
#include "yopp/graphics/bitmap.hpp"
#include "yopp/graphics/font.hpp"

#include <string>
#include <vector>

namespace yopp {

// Global text-rendering tuning. Applied by every Canvas::drawText.
struct TextRenderOptions {
    // Subpixel (ClearType/LCD) antialiasing: crisper on RGB-stripe LCDs but can
    // fringe on non-standard panels. false = grayscale AA (no color fringe).
    bool subpixel = true;
    // Gamma-correct compositing eliminates the "too thin on dark backgrounds"
    // look of naive sRGB blending. Keep on unless matching a legacy renderer.
    bool gammaCorrect = true;
    // >1 fattens glyph stems (ClearType-style contrast); 1.0 = physically exact.
    float contrast = 1.35f;
};
TextRenderOptions& textRenderOptions();

// Renderer selection for a window/app.
enum class Renderer {
    Auto,     // GPU when available, else Software
    Software, // CPU rasterizer (SoftwareCanvas)
    Gpu,      // hardware-accelerated (Direct2D on Windows)
};

// Abstract 2D renderer. All public coordinates are logical (DPI-independent);
// implementations multiply by `scale` internally so UI code never sees device
// pixels. Widgets draw against this interface, so the same UI runs on the
// software rasterizer or a GPU backend unchanged.
class Canvas {
public:
    virtual ~Canvas() = default;

    virtual float scale() const = 0;
    virtual Size logicalSize() const = 0;

    virtual void clear(Color color) = 0;
    virtual void fillRect(const Rect& rect, Color color) = 0;
    virtual void fillRoundedRect(const Rect& rect, float radius, Color color) = 0;
    virtual void strokeRoundedRect(const Rect& rect, float radius, float thickness,
                                   Color color) = 0;

    // `topLeft` is the top-left of the text's bounding box.
    virtual void drawText(const std::string& utf8, Point topLeft, const FontSpec& font,
                          Color color) = 0;

    // Bilinear-scaled blit of `srcRect` (source pixels) into `dstRect`
    // (logical), with optional rounded-corner masking and opacity.
    virtual void drawBitmap(const Bitmap& src, const Rect& srcRect, const Rect& dstRect,
                            float cornerRadius, float opacity) = 0;
    // Convenience overload: draw the whole bitmap.
    void drawBitmap(const Bitmap& src, const Rect& dstRect, float cornerRadius = 0,
                    float opacity = 1) {
        drawBitmap(src, {0, 0, float(src.width()), float(src.height())}, dstRect,
                   cornerRadius, opacity);
    }

    virtual Size measureText(const std::string& utf8, const FontSpec& font) = 0;
    virtual FontMetrics fontMetrics(const FontSpec& font) = 0;

    // Rectangular clip stack (logical coordinates). Nested clips intersect.
    virtual void pushClip(const Rect& rect) = 0;
    virtual void popClip() = 0;
};

// CPU rasterizer: antialiased SDF rounded rects, gamma-correct subpixel text,
// bilinear image blits, into a 32-bit ARGB Bitmap. The reference backend and
// the fallback when no GPU is available.
class SoftwareCanvas : public Canvas {
public:
    SoftwareCanvas(Bitmap& target, float scale, FontBackend& fonts);

    float scale() const override { return scale_; }
    Size logicalSize() const override;
    void clear(Color color) override;
    void fillRect(const Rect& rect, Color color) override;
    void fillRoundedRect(const Rect& rect, float radius, Color color) override;
    void strokeRoundedRect(const Rect& rect, float radius, float thickness,
                           Color color) override;
    void drawText(const std::string& utf8, Point topLeft, const FontSpec& font,
                  Color color) override;
    void drawBitmap(const Bitmap& src, const Rect& srcRect, const Rect& dstRect,
                    float cornerRadius, float opacity) override;
    using Canvas::drawBitmap;
    Size measureText(const std::string& utf8, const FontSpec& font) override;
    FontMetrics fontMetrics(const FontSpec& font) override;
    void pushClip(const Rect& rect) override;
    void popClip() override;

private:
    struct ClipRect {
        int x0, y0, x1, y1;
    };

    Bitmap& target_;
    float scale_;
    FontBackend& fonts_;
    ClipRect clip_;
    std::vector<ClipRect> clipStack_;
};

} // namespace yopp
