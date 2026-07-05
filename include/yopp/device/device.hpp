#pragma once

#include "yopp/core/geometry.hpp"

#include <cstdint>
#include <string>
#include <vector>

// Device and OS integration: hardware status, displays, clipboard, shell.
// Each platform backend implements these against native APIs.

namespace yopp::device {

struct BatteryStatus {
    bool hasBattery = false;
    bool charging = false;
    int percent = -1; // -1 = unknown
};
BatteryStatus battery();

struct SystemInfo {
    std::string osName;      // "Windows", "macOS", "Linux", ...
    std::string osVersion;   // "10.0.19045"
    std::string machineName;
    std::string userName;
    std::uint64_t totalRamBytes = 0;
    int cpuCores = 0;
};
SystemInfo systemInfo();

struct DisplayInfo {
    Rect bounds;         // desktop coordinates, device pixels
    float scale = 1;     // DPI scale factor
    bool primary = false;
};
std::vector<DisplayInfo> displays();

// Clipboard (UTF-8 text).
std::string clipboardText();
bool setClipboardText(const std::string& utf8);

// Open a URL (or file/folder path) with the system default handler.
bool openUrl(const std::string& url);

// System alert sound.
void beep();

} // namespace yopp::device
