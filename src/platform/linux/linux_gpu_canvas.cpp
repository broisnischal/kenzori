// Linux has no GPU canvas backend yet; the app runtime falls back to the
// portable SoftwareCanvas whenever createGpuCanvas returns nullptr.

#include "yopp/graphics/gpu_canvas.hpp"

namespace yopp {

bool gpuCanvasAvailable() { return false; }

std::unique_ptr<Canvas> createGpuCanvas(void*, int, int, float, FontBackend&) {
    return nullptr;
}

} // namespace yopp
