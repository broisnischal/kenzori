#pragma once

#include <cstdint>
#include <vector>

namespace yopp {

// A CPU-side pixel buffer: 32-bit 0xAARRGGBB, row-major, top-down.
// This is what the software rasterizer draws into and what the platform
// layer presents to the screen.
class Bitmap {
public:
    Bitmap() = default;
    Bitmap(int w, int h) { resize(w, h); }

    void resize(int w, int h) {
        if (w == width_ && h == height_) return;
        width_ = w;
        height_ = h;
        pixels_.assign(std::size_t(w) * std::size_t(h), 0);
    }

    int width() const { return width_; }
    int height() const { return height_; }

    std::uint32_t* data() { return pixels_.data(); }
    const std::uint32_t* data() const { return pixels_.data(); }

    std::uint32_t& at(int x, int y) { return pixels_[std::size_t(y) * width_ + x]; }

private:
    int width_ = 0;
    int height_ = 0;
    std::vector<std::uint32_t> pixels_;
};

} // namespace yopp
