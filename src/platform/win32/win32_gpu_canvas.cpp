// GPU canvas: Direct2D (hardware-accelerated 2D on D3D) + DirectWrite for
// text, rendering into the window's HDC via an ID2D1DCRenderTarget. Implements
// the same Canvas interface as the software rasterizer, so the UI layer is
// identical whether it runs on CPU or GPU.

#include "win32_util.hpp"

#include "yopp/graphics/gpu_canvas.hpp"

#include <d2d1.h>
#include <dwrite.h>

#include <unordered_map>

namespace yopp {

namespace {

using platform::win32::widen;

template <typename T>
void safeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

ID2D1Factory* d2dFactory() {
    static ID2D1Factory* factory = [] {
        ID2D1Factory* f = nullptr;
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, IID_ID2D1Factory, nullptr,
                          reinterpret_cast<void**>(&f));
        return f;
    }();
    return factory;
}

IDWriteFactory* dwriteFactory() {
    static IDWriteFactory* factory = [] {
        IDWriteFactory* f = nullptr;
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(&f));
        return f;
    }();
    return factory;
}

D2D1_COLOR_F toColorF(Color c) {
    return D2D1::ColorF(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f);
}

class GpuCanvas : public Canvas {
public:
    GpuCanvas(HDC dc, int widthPx, int heightPx, float scale)
        : scale_(scale), widthPx_(widthPx), heightPx_(heightPx) {
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            0, 0); // 0 dpi => 1px == 1 unit; we scale coordinates ourselves
        if (d2dFactory() &&
            SUCCEEDED(d2dFactory()->CreateDCRenderTarget(&props, &rt_))) {
            RECT rc{0, 0, widthPx, heightPx};
            rt_->BindDC(dc, &rc);
            rt_->BeginDraw();
            rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        }
    }

    ~GpuCanvas() override {
        if (rt_) {
            for (auto& [k, fmt] : formats_) safeRelease(fmt);
            rt_->EndDraw(); // flushes GPU work to the bound DC
            safeRelease(rt_);
        }
    }

    float scale() const override { return scale_; }
    Size logicalSize() const override { return {widthPx_ / scale_, heightPx_ / scale_}; }

    void clear(Color color) override {
        if (rt_) rt_->Clear(toColorF(color));
    }

    void fillRect(const Rect& r, Color color) override {
        if (!rt_ || color.a == 0) return;
        rt_->FillRectangle(dev(r), brush(color));
    }

    void fillRoundedRect(const Rect& r, float radius, Color color) override {
        if (!rt_ || color.a == 0) return;
        if (radius < 0.5f) {
            rt_->FillRectangle(dev(r), brush(color));
            return;
        }
        rt_->FillRoundedRectangle(D2D1::RoundedRect(dev(r), radius * scale_, radius * scale_),
                                  brush(color));
    }

    void strokeRoundedRect(const Rect& r, float radius, float thickness, Color color) override {
        if (!rt_ || color.a == 0 || thickness <= 0) return;
        // Inset by half the stroke so the outline stays inside the rect (matches
        // the software renderer, which centers a thin border on the edge).
        const float half = thickness * scale_ / 2;
        D2D1_RECT_F rr = dev(r);
        rr.left += half;
        rr.top += half;
        rr.right -= half;
        rr.bottom -= half;
        rt_->DrawRoundedRectangle(
            D2D1::RoundedRect(rr, std::max(0.0f, radius * scale_ - half),
                              std::max(0.0f, radius * scale_ - half)),
            brush(color), thickness * scale_);
    }

    void drawText(const std::string& utf8, Point topLeft, const FontSpec& font,
                  Color color) override {
        if (!rt_ || utf8.empty() || color.a == 0) return;
        IDWriteTextFormat* fmt = textFormat(font);
        if (!fmt) return;
        const std::wstring wide = widen(utf8);
        const D2D1_RECT_F box =
            D2D1::RectF(topLeft.x * scale_, topLeft.y * scale_,
                        topLeft.x * scale_ + 100000.0f, topLeft.y * scale_ + 100000.0f);
        rt_->DrawText(wide.c_str(), UINT32(wide.size()), fmt, box, brush(color),
                      D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    }

    void drawBitmap(const Bitmap& src, const Rect& srcRect, const Rect& dstRect,
                    float cornerRadius, float opacity) override {
        if (!rt_ || src.width() == 0 || src.height() == 0 || opacity <= 0) return;
        ID2D1Bitmap* bmp = nullptr;
        const D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (FAILED(rt_->CreateBitmap(D2D1::SizeU(UINT32(src.width()), UINT32(src.height())),
                                     src.data(), UINT32(src.width() * 4), &bp, &bmp))) {
            return;
        }
        const bool rounded = cornerRadius >= 0.5f;
        ID2D1RoundedRectangleGeometry* geo = nullptr;
        ID2D1Layer* layer = nullptr;
        if (rounded && d2dFactory()) {
            d2dFactory()->CreateRoundedRectangleGeometry(
                D2D1::RoundedRect(dev(dstRect), cornerRadius * scale_, cornerRadius * scale_),
                &geo);
            if (geo) {
                rt_->CreateLayer(nullptr, &layer);
                rt_->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), geo), layer);
            }
        }
        const D2D1_RECT_F srcF =
            D2D1::RectF(srcRect.x, srcRect.y, srcRect.right(), srcRect.bottom());
        rt_->DrawBitmap(bmp, dev(dstRect), opacity,
                        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, srcF);
        if (layer) {
            rt_->PopLayer();
            safeRelease(layer);
        }
        safeRelease(geo);
        safeRelease(bmp);
    }
    using Canvas::drawBitmap;

    Size measureText(const std::string& utf8, const FontSpec& font) override {
        IDWriteTextFormat* fmt = textFormat(font);
        if (!fmt || !dwriteFactory()) return {0, 0};
        const std::wstring wide = widen(utf8);
        IDWriteTextLayout* layout = nullptr;
        if (FAILED(dwriteFactory()->CreateTextLayout(wide.c_str(), UINT32(wide.size()), fmt,
                                                     100000.0f, 100000.0f, &layout))) {
            return {0, 0};
        }
        DWRITE_TEXT_METRICS tm{};
        layout->GetMetrics(&tm);
        safeRelease(layout);
        return {tm.widthIncludingTrailingWhitespace / scale_, tm.height / scale_};
    }

    FontMetrics fontMetrics(const FontSpec& font) override {
        // Approximate from a sample line; good enough for line layout.
        const Size s = measureText("Mg", font);
        return {s.h * 0.8f, s.h * 0.2f, s.h};
    }

    void pushClip(const Rect& r) override {
        if (rt_) rt_->PushAxisAlignedClip(dev(r), D2D1_ANTIALIAS_MODE_ALIASED);
    }
    void popClip() override {
        if (rt_) rt_->PopAxisAlignedClip();
    }

private:
    D2D1_RECT_F dev(const Rect& r) const {
        const Rect s = r.scaled(scale_);
        return D2D1::RectF(s.x, s.y, s.right(), s.bottom());
    }

    ID2D1SolidColorBrush* brush(Color color) {
        if (!brush_) {
            rt_->CreateSolidColorBrush(toColorF(color), &brush_);
        } else {
            brush_->SetColor(toColorF(color));
        }
        return brush_;
    }

    IDWriteTextFormat* textFormat(const FontSpec& font) {
        const std::string key = font.family + '|' + std::to_string(int(font.size)) + '|' +
                                std::to_string(font.weight) + (font.italic ? "i" : "");
        if (auto it = formats_.find(key); it != formats_.end()) return it->second;
        if (!dwriteFactory()) return nullptr;
        IDWriteTextFormat* fmt = nullptr;
        dwriteFactory()->CreateTextFormat(
            widen(font.family).c_str(), nullptr,
            DWRITE_FONT_WEIGHT(font.weight),
            font.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, font.size * scale_, L"", &fmt);
        formats_.emplace(key, fmt);
        return fmt;
    }

    float scale_;
    int widthPx_, heightPx_;
    ID2D1DCRenderTarget* rt_ = nullptr;
    ID2D1SolidColorBrush* brush_ = nullptr;
    std::unordered_map<std::string, IDWriteTextFormat*> formats_;
};

} // namespace

bool gpuCanvasAvailable() {
    return d2dFactory() != nullptr && dwriteFactory() != nullptr;
}

std::unique_ptr<Canvas> createGpuCanvas(void* nativeDC, int widthPx, int heightPx, float scale,
                                        FontBackend&) {
    if (!gpuCanvasAvailable()) return nullptr;
    return std::make_unique<GpuCanvas>(static_cast<HDC>(nativeDC), widthPx, heightPx, scale);
}

} // namespace yopp
