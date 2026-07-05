#pragma once

#include "yopp/core/geometry.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace yopp {

struct FontSpec {
    std::string family = "Segoe UI"; // platform backends map this to a native family
    float size = 15;                 // pixel size (logical; scaled by DPI at raster time)
    int weight = 400;                // 400 = regular, 700 = bold
    bool italic = false;
};

struct FontMetrics {
    float ascent = 0;
    float descent = 0;
    float lineHeight = 0;
};

// Subpixel coverage for a rasterized run of text: one 0x00RRGGBB value per
// pixel where each channel is the coverage of that display subpixel
// (ClearType-style LCD antialiasing). Produced by the platform's FontBackend,
// consumed by Canvas, which blends each channel independently.
struct TextRaster {
    int width = 0;
    int height = 0;
    std::vector<std::uint32_t> coverage; // width * height, 0xRRGGBB per pixel
};

// Text shaping/rasterization interface. Each platform provides one:
//   Windows: GDI  |  macOS/iOS: CoreText  |  Linux/Android: FreeType+HarfBuzz
class FontBackend {
public:
    virtual ~FontBackend() = default;

    virtual Size measure(const std::string& utf8, const FontSpec& font) = 0;
    virtual FontMetrics metrics(const FontSpec& font) = 0;

    // Returned reference stays valid until the next rasterize() call at least;
    // Canvas consumes it immediately.
    virtual const TextRaster& rasterize(const std::string& utf8, const FontSpec& font) = 0;
};

} // namespace yopp
