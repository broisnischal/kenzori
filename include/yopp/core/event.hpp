#pragma once

#include "yopp/core/geometry.hpp"

#include <cstdint>

namespace yopp {

enum class MouseEventType {
    Move,
    Down,
    Up,
    Leave,
    Wheel,
};

enum class MouseButton {
    None,
    Left,
    Right,
    Middle,
    X1, // "back" thumb button
    X2, // "forward" thumb button
};

struct MouseEvent {
    MouseEventType type = MouseEventType::Move;
    Point pos;                              // logical (DPI-independent) coordinates
    MouseButton button = MouseButton::None;
    float wheelDelta = 0;                   // +1 per notch scrolled up
};

// Portable key codes. Platform backends translate their native codes to these
// (they happen to match Win32 VK codes; other backends map accordingly).
namespace keys {
inline constexpr int Backspace = 0x08;
inline constexpr int Tab = 0x09;
inline constexpr int Enter = 0x0D;
inline constexpr int Escape = 0x1B;
inline constexpr int PageUp = 0x21;
inline constexpr int PageDown = 0x22;
inline constexpr int End = 0x23;
inline constexpr int Home = 0x24;
inline constexpr int Left = 0x25;
inline constexpr int Up = 0x26;
inline constexpr int Right = 0x27;
inline constexpr int Down = 0x28;
inline constexpr int Delete = 0x2E;
} // namespace keys

struct KeyEvent {
    bool down = false;
    int keyCode = 0;          // one of yopp::keys, or 0 for character events
    char32_t character = 0;   // translated character, 0 if none
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
};

} // namespace yopp
