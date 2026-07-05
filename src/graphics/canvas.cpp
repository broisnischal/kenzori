#include "yopp/graphics/canvas.hpp"

#include <algorithm>
#include <cmath>

namespace yopp {

TextRenderOptions& textRenderOptions() {
    static TextRenderOptions options;
    return options;
}

namespace {

constexpr std::uint32_t kOpaque = 0xFF000000u;

// sRGB <-> linear-light lookup tables for gamma-correct text compositing.
// Blending glyph coverage in linear light (not raw sRGB bytes) is what makes
// antialiased text keep the right visual weight on dark backgrounds instead of
// looking thin and ragged.
struct GammaTables {
    float toLinear[256];
    std::uint8_t toSrgb[4097];

    GammaTables() {
        for (int i = 0; i < 256; ++i) {
            const float c = i / 255.0f;
            toLinear[i] = c <= 0.04045f ? c / 12.92f
                                        : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }
        for (int i = 0; i <= 4096; ++i) {
            const float l = i / 4096.0f;
            const float c = l <= 0.0031308f ? l * 12.92f
                                            : 1.055f * std::pow(l, 1 / 2.4f) - 0.055f;
            toSrgb[i] = std::uint8_t(std::clamp(c * 255.0f + 0.5f, 0.0f, 255.0f));
        }
    }
};

const GammaTables& gamma() {
    static const GammaTables tables;
    return tables;
}

// Composite text color over a destination channel using per-subpixel coverage
// `cov` (0..255). Gamma-correct when enabled.
inline std::uint8_t blendChannel(std::uint8_t srcSrgb, std::uint8_t dstSrgb, float coverage,
                                 bool gammaCorrect) {
    if (coverage <= 0) return dstSrgb;
    if (coverage >= 1) coverage = 1;
    if (!gammaCorrect) {
        return std::uint8_t(srcSrgb * coverage + dstSrgb * (1 - coverage) + 0.5f);
    }
    const auto& g = gamma();
    const float lin = g.toLinear[srcSrgb] * coverage + g.toLinear[dstSrgb] * (1 - coverage);
    return g.toSrgb[int(std::clamp(lin, 0.0f, 1.0f) * 4096.0f + 0.5f)];
}

// Blend `color` over `dst` with total alpha `a` (color.a already folded in).
inline void blendPixel(std::uint32_t& dst, Color c, std::uint32_t a) {
    if (a == 0) return;
    if (a == 255) {
        dst = kOpaque | (std::uint32_t(c.r) << 16) | (std::uint32_t(c.g) << 8) | c.b;
        return;
    }
    const std::uint32_t inv = 255 - a;
    const std::uint32_t dr = (dst >> 16) & 0xFF;
    const std::uint32_t dg = (dst >> 8) & 0xFF;
    const std::uint32_t db = dst & 0xFF;
    const std::uint32_t r = (c.r * a + dr * inv + 127) / 255;
    const std::uint32_t g = (c.g * a + dg * inv + 127) / 255;
    const std::uint32_t b = (c.b * a + db * inv + 127) / 255;
    dst = kOpaque | (r << 16) | (g << 8) | b;
}

// Signed distance from point (px,py) to a rounded rect given by center,
// half-extents and corner radius. Negative inside.
inline float roundedRectDistance(float px, float py, float cx, float cy,
                                 float hw, float hh, float radius) {
    const float qx = std::abs(px - cx) - (hw - radius);
    const float qy = std::abs(py - cy) - (hh - radius);
    const float ox = std::max(qx, 0.0f);
    const float oy = std::max(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - radius;
}

} // namespace

SoftwareCanvas::SoftwareCanvas(Bitmap& target, float scale, FontBackend& fonts)
    : target_(target), scale_(scale), fonts_(fonts),
      clip_{0, 0, target.width(), target.height()} {}

Size SoftwareCanvas::logicalSize() const {
    return {target_.width() / scale_, target_.height() / scale_};
}

void SoftwareCanvas::pushClip(const Rect& rect) {
    clipStack_.push_back(clip_);
    const Rect r = rect.scaled(scale_);
    ClipRect next{std::max(clip_.x0, int(std::floor(r.x))),
                  std::max(clip_.y0, int(std::floor(r.y))),
                  std::min(clip_.x1, int(std::ceil(r.right()))),
                  std::min(clip_.y1, int(std::ceil(r.bottom())))};
    next.x1 = std::max(next.x1, next.x0);
    next.y1 = std::max(next.y1, next.y0);
    clip_ = next;
}

void SoftwareCanvas::popClip() {
    if (!clipStack_.empty()) {
        clip_ = clipStack_.back();
        clipStack_.pop_back();
    }
}

void SoftwareCanvas::clear(Color color) {
    const std::uint32_t packed =
        kOpaque | (std::uint32_t(color.r) << 16) | (std::uint32_t(color.g) << 8) | color.b;
    std::fill_n(target_.data(), std::size_t(target_.width()) * target_.height(), packed);
}

void SoftwareCanvas::fillRect(const Rect& rect, Color color) {
    if (color.a == 0) return;
    const Rect r = rect.scaled(scale_);
    const int x0 = std::max(clip_.x0, int(std::lround(r.x)));
    const int y0 = std::max(clip_.y0, int(std::lround(r.y)));
    const int x1 = std::min(clip_.x1, int(std::lround(r.right())));
    const int y1 = std::min(clip_.y1, int(std::lround(r.bottom())));
    for (int y = y0; y < y1; ++y) {
        std::uint32_t* row = target_.data() + std::size_t(y) * target_.width();
        for (int x = x0; x < x1; ++x) blendPixel(row[x], color, color.a);
    }
}

void SoftwareCanvas::fillRoundedRect(const Rect& rect, float radius, Color color) {
    if (color.a == 0) return;
    const Rect r = rect.scaled(scale_);
    const float rad = std::min({radius * scale_, r.w / 2, r.h / 2});
    if (rad < 0.5f) {
        fillRect(rect, color);
        return;
    }
    const int x0 = std::max(clip_.x0, int(std::floor(r.x)));
    const int y0 = std::max(clip_.y0, int(std::floor(r.y)));
    const int x1 = std::min(clip_.x1, int(std::ceil(r.right())));
    const int y1 = std::min(clip_.y1, int(std::ceil(r.bottom())));
    const float cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    const float hw = r.w / 2, hh = r.h / 2;
    for (int y = y0; y < y1; ++y) {
        std::uint32_t* row = target_.data() + std::size_t(y) * target_.width();
        const float py = y + 0.5f;
        for (int x = x0; x < x1; ++x) {
            const float d = roundedRectDistance(x + 0.5f, py, cx, cy, hw, hh, rad);
            const float coverage = std::clamp(0.5f - d, 0.0f, 1.0f);
            if (coverage <= 0) continue;
            blendPixel(row[x], color, std::uint32_t(color.a * coverage + 0.5f));
        }
    }
}

void SoftwareCanvas::strokeRoundedRect(const Rect& rect, float radius, float thickness, Color color) {
    if (color.a == 0 || thickness <= 0) return;
    const Rect r = rect.scaled(scale_);
    const float rad = std::min({radius * scale_, r.w / 2, r.h / 2});
    const float half = thickness * scale_ / 2;
    const int x0 = std::max(clip_.x0, int(std::floor(r.x - half)));
    const int y0 = std::max(clip_.y0, int(std::floor(r.y - half)));
    const int x1 = std::min(clip_.x1, int(std::ceil(r.right() + half)));
    const int y1 = std::min(clip_.y1, int(std::ceil(r.bottom() + half)));
    const float cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    const float hw = r.w / 2, hh = r.h / 2;
    for (int y = y0; y < y1; ++y) {
        std::uint32_t* row = target_.data() + std::size_t(y) * target_.width();
        const float py = y + 0.5f;
        for (int x = x0; x < x1; ++x) {
            const float d = roundedRectDistance(x + 0.5f, py, cx, cy, hw, hh, rad);
            const float coverage = std::clamp(0.5f - (std::abs(d) - half), 0.0f, 1.0f);
            if (coverage <= 0) continue;
            blendPixel(row[x], color, std::uint32_t(color.a * coverage + 0.5f));
        }
    }
}

void SoftwareCanvas::drawText(const std::string& utf8, Point topLeft, const FontSpec& font, Color color) {
    if (utf8.empty() || color.a == 0) return;
    FontSpec deviceFont = font;
    deviceFont.size = font.size * scale_;
    const TextRaster& raster = fonts_.rasterize(utf8, deviceFont);

    const TextRenderOptions& opts = textRenderOptions();
    const float alpha = color.a / 255.0f;
    // Contrast/gamma applied to coverage to control stem weight.
    const float invContrast = 1.0f / std::max(0.1f, opts.contrast);

    const int ox = int(std::lround(topLeft.x * scale_));
    const int oy = int(std::lround(topLeft.y * scale_));
    const int x0 = std::max(clip_.x0, ox), y0 = std::max(clip_.y0, oy);
    const int x1 = std::min(clip_.x1, ox + raster.width);
    const int y1 = std::min(clip_.y1, oy + raster.height);
    for (int y = y0; y < y1; ++y) {
        std::uint32_t* row = target_.data() + std::size_t(y) * target_.width();
        const std::uint32_t* src = raster.coverage.data() + std::size_t(y - oy) * raster.width;
        for (int x = x0; x < x1; ++x) {
            const std::uint32_t cov = src[x - ox];
            if (!(cov & 0xFFFFFF)) continue;
            float covR = ((cov >> 16) & 0xFF) / 255.0f;
            float covG = ((cov >> 8) & 0xFF) / 255.0f;
            float covB = (cov & 0xFF) / 255.0f;
            if (!opts.subpixel) { // grayscale AA: one coverage, zero color fringe
                covR = covG = covB = (covR + covG + covB) / 3.0f;
            }
            if (opts.contrast != 1.0f) {
                covR = std::pow(covR, invContrast);
                covG = std::pow(covG, invContrast);
                covB = std::pow(covB, invContrast);
            }
            std::uint32_t& dst = row[x];
            const std::uint8_t r = blendChannel(color.r, std::uint8_t((dst >> 16) & 0xFF),
                                                covR * alpha, opts.gammaCorrect);
            const std::uint8_t g = blendChannel(color.g, std::uint8_t((dst >> 8) & 0xFF),
                                                covG * alpha, opts.gammaCorrect);
            const std::uint8_t b = blendChannel(color.b, std::uint8_t(dst & 0xFF),
                                                covB * alpha, opts.gammaCorrect);
            dst = kOpaque | (std::uint32_t(r) << 16) | (std::uint32_t(g) << 8) | b;
        }
    }
}

void SoftwareCanvas::drawBitmap(const Bitmap& src, const Rect& srcRect, const Rect& dstRect,
                        float cornerRadius, float opacity) {
    if (src.width() == 0 || src.height() == 0 || opacity <= 0) return;
    const Rect d = dstRect.scaled(scale_);
    if (d.w <= 0 || d.h <= 0) return;
    const float rad = std::min({cornerRadius * scale_, d.w / 2, d.h / 2});
    const int x0 = std::max(clip_.x0, int(std::floor(d.x)));
    const int y0 = std::max(clip_.y0, int(std::floor(d.y)));
    const int x1 = std::min(clip_.x1, int(std::ceil(d.right())));
    const int y1 = std::min(clip_.y1, int(std::ceil(d.bottom())));
    const float cx = d.x + d.w / 2, cy = d.y + d.h / 2;
    const float hw = d.w / 2, hh = d.h / 2;
    const float maxSrcX = float(src.width()) - 1.001f;
    const float maxSrcY = float(src.height()) - 1.001f;

    for (int y = y0; y < y1; ++y) {
        std::uint32_t* row = target_.data() + std::size_t(y) * target_.width();
        const float py = y + 0.5f;
        const float v = (py - d.y) / d.h;
        const float sy = std::clamp(srcRect.y + v * srcRect.h - 0.5f, 0.0f, maxSrcY);
        const int iy = int(sy);
        const float fy = sy - iy;
        const std::uint32_t* srcRow0 = src.data() + std::size_t(iy) * src.width();
        const std::uint32_t* srcRow1 = src.data() + std::size_t(iy + 1) * src.width();
        for (int x = x0; x < x1; ++x) {
            float coverage = 1;
            if (rad >= 0.5f) {
                const float dist = roundedRectDistance(x + 0.5f, py, cx, cy, hw, hh, rad);
                coverage = std::clamp(0.5f - dist, 0.0f, 1.0f);
                if (coverage <= 0) continue;
            }
            const float u = (x + 0.5f - d.x) / d.w;
            const float sx = std::clamp(srcRect.x + u * srcRect.w - 0.5f, 0.0f, maxSrcX);
            const int ix = int(sx);
            const float fx = sx - ix;

            auto channel = [&](int shift) {
                const float t0 = float((srcRow0[ix] >> shift) & 0xFF) * (1 - fx) +
                                 float((srcRow0[ix + 1] >> shift) & 0xFF) * fx;
                const float t1 = float((srcRow1[ix] >> shift) & 0xFF) * (1 - fx) +
                                 float((srcRow1[ix + 1] >> shift) & 0xFF) * fx;
                return t0 * (1 - fy) + t1 * fy;
            };
            const float a = channel(24) * opacity * coverage;
            if (a < 0.5f) continue;
            const Color c{std::uint8_t(channel(16) + 0.5f), std::uint8_t(channel(8) + 0.5f),
                          std::uint8_t(channel(0) + 0.5f), 255};
            blendPixel(row[x], c, std::uint32_t(a + 0.5f));
        }
    }
}

Size SoftwareCanvas::measureText(const std::string& utf8, const FontSpec& font) {
    FontSpec deviceFont = font;
    deviceFont.size = font.size * scale_;
    const Size s = fonts_.measure(utf8, deviceFont);
    return {s.w / scale_, s.h / scale_};
}

FontMetrics SoftwareCanvas::fontMetrics(const FontSpec& font) {
    FontSpec deviceFont = font;
    deviceFont.size = font.size * scale_;
    const FontMetrics m = fonts_.metrics(deviceFont);
    return {m.ascent / scale_, m.descent / scale_, m.lineHeight / scale_};
}

} // namespace yopp
