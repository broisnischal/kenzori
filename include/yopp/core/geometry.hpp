#pragma once

#include <algorithm>

namespace yopp {

struct Point {
    float x = 0;
    float y = 0;

    constexpr Point operator+(const Point& o) const { return {x + o.x, y + o.y}; }
    constexpr Point operator-(const Point& o) const { return {x - o.x, y - o.y}; }
    constexpr Point operator*(float s) const { return {x * s, y * s}; }
};

struct Size {
    float w = 0;
    float h = 0;

    constexpr bool empty() const { return w <= 0 || h <= 0; }
};

struct EdgeInsets {
    float left = 0;
    float top = 0;
    float right = 0;
    float bottom = 0;

    static constexpr EdgeInsets all(float v) { return {v, v, v, v}; }
    static constexpr EdgeInsets symmetric(float horizontal, float vertical) {
        return {horizontal, vertical, horizontal, vertical};
    }
    constexpr float horizontal() const { return left + right; }
    constexpr float vertical() const { return top + bottom; }
};

struct Rect {
    float x = 0;
    float y = 0;
    float w = 0;
    float h = 0;

    constexpr Rect() = default;
    constexpr Rect(float x_, float y_, float w_, float h_) : x(x_), y(y_), w(w_), h(h_) {}
    constexpr Rect(Point origin, Size size) : x(origin.x), y(origin.y), w(size.w), h(size.h) {}

    constexpr float right() const { return x + w; }
    constexpr float bottom() const { return y + h; }
    constexpr Point origin() const { return {x, y}; }
    constexpr Size size() const { return {w, h}; }
    constexpr Point center() const { return {x + w / 2, y + h / 2}; }

    constexpr bool contains(Point p) const {
        return p.x >= x && p.y >= y && p.x < right() && p.y < bottom();
    }

    constexpr Rect inset(const EdgeInsets& e) const {
        return {x + e.left, y + e.top,
                std::max(0.0f, w - e.horizontal()),
                std::max(0.0f, h - e.vertical())};
    }

    constexpr Rect scaled(float s) const { return {x * s, y * s, w * s, h * s}; }
};

} // namespace yopp
