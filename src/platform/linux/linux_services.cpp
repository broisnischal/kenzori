// Linux device services. For now this provides the clipboard the widget layer
// needs (TextField copy/paste); it is process-local — full X11/Wayland
// selection ownership across applications is a future addition. The remaining
// device/net/secure/fs services are not yet ported, so examples that use them
// are gated out of the Linux build.

#include "yopp/device/device.hpp"

#include <string>

namespace yopp::device {

namespace {
std::string& clipboard() {
    static std::string text;
    return text;
}
} // namespace

std::string clipboardText() { return clipboard(); }

bool setClipboardText(const std::string& utf8) {
    clipboard() = utf8;
    return true;
}

} // namespace yopp::device
