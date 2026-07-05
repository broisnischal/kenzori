#pragma once

#include <algorithm>
#include <cstdint>

namespace yopp {

// 8-bit-per-channel straight-alpha RGBA color.
struct Color {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;

    // Color::rgb(0x1E90FF) — 24-bit hex, opaque.
    static constexpr Color rgb(std::uint32_t hex) {
        return {std::uint8_t(hex >> 16), std::uint8_t(hex >> 8), std::uint8_t(hex), 255};
    }

    // Color::rgba(0x1E90FF, 128) — 24-bit hex plus explicit alpha.
    static constexpr Color rgba(std::uint32_t hex, std::uint8_t alpha) {
        Color c = rgb(hex);
        c.a = alpha;
        return c;
    }

    constexpr Color withAlpha(std::uint8_t alpha) const { return {r, g, b, alpha}; }

    // t in [0,1]: 0 → this, 1 → other.
    constexpr Color lerp(Color other, float t) const {
        auto mix = [t](std::uint8_t from, std::uint8_t to) {
            return std::uint8_t(float(from) + (float(to) - float(from)) * t);
        };
        return {mix(r, other.r), mix(g, other.g), mix(b, other.b), mix(a, other.a)};
    }

    constexpr Color lighten(float amount) const { return lerp({255, 255, 255, a}, amount); }
    constexpr Color darken(float amount) const { return lerp({0, 0, 0, a}, amount); }

    // Packed 0xAARRGGBB as used by the software rasterizer's pixel buffer.
    constexpr std::uint32_t packedARGB() const {
        return (std::uint32_t(a) << 24) | (std::uint32_t(r) << 16) |
               (std::uint32_t(g) << 8) | std::uint32_t(b);
    }
};

namespace colors {
inline constexpr Color transparent{0, 0, 0, 0};
inline constexpr Color black = Color::rgb(0x000000);
inline constexpr Color white = Color::rgb(0xFFFFFF);
} // namespace colors

} // namespace yopp
