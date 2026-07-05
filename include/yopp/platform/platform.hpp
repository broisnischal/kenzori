#pragma once

#include "yopp/core/event.hpp"
#include "yopp/core/geometry.hpp"
#include "yopp/graphics/bitmap.hpp"
#include "yopp/graphics/font.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Platform abstraction layer (PAL).
//
// This header is the ENTIRE contract a new platform must fulfil. To port yopp
// to another OS, implement in one translation unit:
//
//   * NativeWindow            — a top-level window with a presentable surface
//   * WindowListener delivery — paint, mouse, key, resize, close callbacks
//   * FontBackend             — text measurement + rasterization (font.hpp)
//   * createWindow / runLoop / quit / fontBackend
//
// Backends:  win32 (GDI)         — implemented, src/platform/win32/
//            macOS (Cocoa)       — planned,     src/platform/macos/
//            Linux  (X11/Wayland)— planned,     src/platform/linux/
//            Android / iOS       — planned
// ---------------------------------------------------------------------------

namespace yopp::platform {

struct WindowDesc {
    std::string title = "Yopp";
    Size size{800, 600}; // logical client size
    bool resizable = true;
};

// Implemented by the framework runtime (UiHost); called by the platform backend.
class WindowListener {
public:
    virtual ~WindowListener() = default;

    // Draw the frame into `target` (already sized to the client area in device
    // pixels). `scale` is device-pixels-per-logical-pixel for this window.
    virtual void onPaint(Bitmap& target, float scale) = 0;

    // GPU path: if this returns true, the backend calls onPaintGpu with the
    // window's native paint handle (HDC on Windows) instead of onPaint.
    virtual bool usesGpu() { return false; }
    virtual void onPaintGpu(void* /*nativeDC*/, int /*wpx*/, int /*hpx*/, float /*scale*/) {}

    virtual void onMouseEvent(const MouseEvent& event) = 0;
    virtual void onKeyEvent(const KeyEvent& event) = 0;
    virtual void onResize(Size logicalSize, float scale) = 0;

    // Return false to veto the close.
    virtual bool onCloseRequest() { return true; }

    // Files dropped from the shell (logical coordinates).
    virtual void onFilesDropped(const std::vector<std::string>&, Point) {}

    // The native window was destroyed (last chance to release the host).
    virtual void onWindowDestroyed() {}

    // Backend queries this to pick the pointer cursor (e.g. hand over buttons).
    virtual bool useHandCursor() { return false; }
};

class NativeWindow {
public:
    virtual ~NativeWindow() = default;

    virtual void setTitle(const std::string& title) = 0;
    virtual Size logicalSize() const = 0;
    virtual float scale() const = 0;

    // Schedule a repaint; the backend will call WindowListener::onPaint.
    virtual void requestRedraw() = 0;
    virtual void close() = 0;
};

// The listener must outlive the window.
std::unique_ptr<NativeWindow> createWindow(const WindowDesc& desc, WindowListener* listener);

// Blocks running the native event loop until quit() is called or the last
// window closes. Returns the process exit code.
int runLoop();
void quit(int exitCode = 0);

// The platform's text engine (singleton, main thread only).
FontBackend& fontBackend();

// Image decoding via the OS codec (WIC / ImageIO / libpng+libjpeg).
// Returns a straight-alpha ARGB bitmap, or nullopt on failure.
std::optional<Bitmap> loadImage(const std::string& utf8Path);
std::optional<Bitmap> decodeImage(const void* data, std::size_t size);

// Font family providing Fluent-style icon glyphs (see ui/icons.hpp).
// Windows: "Segoe MDL2 Assets" (ships with the OS); other backends bundle a
// codepoint-compatible font.
std::string iconFontFamily();

} // namespace yopp::platform
