#pragma once

#include <optional>
#include <string>
#include <vector>

// Native modal file dialogs (IFileDialog / NSOpenPanel / GtkFileChooser).
// These block until the user picks or cancels; call them from UI callbacks.

namespace yopp::dialogs {

struct FileFilter {
    std::string name;    // "Images"
    std::string pattern; // "*.png;*.jpg"
};

std::optional<std::string> openFile(const std::vector<FileFilter>& filters = {});
std::vector<std::string> openFiles(const std::vector<FileFilter>& filters = {});
std::optional<std::string> saveFile(const std::string& suggestedName = "",
                                    const std::vector<FileFilter>& filters = {});
std::optional<std::string> pickFolder();

} // namespace yopp::dialogs
