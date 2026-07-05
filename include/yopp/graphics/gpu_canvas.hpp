#pragma once

#include "yopp/graphics/canvas.hpp"

#include <memory>

// GPU canvas factory. Returns a hardware-accelerated Canvas that renders into
// the given native device context for one frame (Direct2D on Windows), or
// nullptr if no GPU backend is available (caller falls back to SoftwareCanvas).

namespace yopp {

bool gpuCanvasAvailable();

// `nativeDC` is an HDC on Windows. The returned Canvas is valid for a single
// frame: draw, then destroy it (which flushes/presents to the DC).
std::unique_ptr<Canvas> createGpuCanvas(void* nativeDC, int widthPx, int heightPx,
                                        float scale, FontBackend& fonts);

} // namespace yopp
