#pragma once

#include <string>

// Standard per-user locations, resolved through OS conventions
// (Known Folders on Windows, ~/Library on macOS, XDG on Linux).
// All paths are UTF-8.

namespace yopp::fs {

// Per-app writable data directory (created if missing), e.g.
// %APPDATA%\<appName> / ~/Library/Application Support/<appName> /
// $XDG_DATA_HOME/<appName>.
std::string appDataDir(const std::string& appName);

std::string documentsDir();
std::string tempDir();
std::string homeDir();
std::string executablePath();

} // namespace yopp::fs
