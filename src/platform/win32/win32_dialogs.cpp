// Native file dialogs via the Common Item Dialog (IFileDialog).

#include "win32_util.hpp"

#include "yopp/dialogs/dialogs.hpp"

#include <shobjidl.h>

namespace yopp::dialogs {

namespace {

using platform::win32::narrow;
using platform::win32::widen;

template <typename T>
struct ComPtr {
    T* p = nullptr;
    ~ComPtr() {
        if (p) p->Release();
    }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

std::optional<std::string> itemPath(IShellItem* item) {
    PWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return std::nullopt;
    std::string result = narrow(path);
    CoTaskMemFree(path);
    return result;
}

struct FilterSpecs {
    std::vector<std::wstring> names, patterns;
    std::vector<COMDLG_FILTERSPEC> specs;

    explicit FilterSpecs(const std::vector<FileFilter>& filters) {
        for (const auto& f : filters) {
            names.push_back(widen(f.name));
            patterns.push_back(widen(f.pattern));
        }
        for (std::size_t i = 0; i < names.size(); ++i) {
            specs.push_back({names[i].c_str(), patterns[i].c_str()});
        }
    }
};

template <typename TDialog>
ComPtr<TDialog> makeDialog(const CLSID& clsid) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ComPtr<TDialog> dialog;
    CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    return dialog;
}

} // namespace

std::optional<std::string> openFile(const std::vector<FileFilter>& filters) {
    auto dialog = makeDialog<IFileOpenDialog>(CLSID_FileOpenDialog);
    if (!dialog) return std::nullopt;
    FilterSpecs fs(filters);
    if (!fs.specs.empty()) dialog->SetFileTypes(UINT(fs.specs.size()), fs.specs.data());
    if (FAILED(dialog->Show(GetActiveWindow()))) return std::nullopt;
    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(&item))) return std::nullopt;
    return itemPath(item.p);
}

std::vector<std::string> openFiles(const std::vector<FileFilter>& filters) {
    std::vector<std::string> result;
    auto dialog = makeDialog<IFileOpenDialog>(CLSID_FileOpenDialog);
    if (!dialog) return result;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_ALLOWMULTISELECT);
    FilterSpecs fs(filters);
    if (!fs.specs.empty()) dialog->SetFileTypes(UINT(fs.specs.size()), fs.specs.data());
    if (FAILED(dialog->Show(GetActiveWindow()))) return result;
    ComPtr<IShellItemArray> items;
    if (FAILED(dialog->GetResults(&items))) return result;
    DWORD count = 0;
    items->GetCount(&count);
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(items->GetItemAt(i, &item))) {
            if (auto path = itemPath(item.p)) result.push_back(*path);
        }
    }
    return result;
}

std::optional<std::string> saveFile(const std::string& suggestedName,
                                    const std::vector<FileFilter>& filters) {
    auto dialog = makeDialog<IFileSaveDialog>(CLSID_FileSaveDialog);
    if (!dialog) return std::nullopt;
    if (!suggestedName.empty()) dialog->SetFileName(widen(suggestedName).c_str());
    FilterSpecs fs(filters);
    if (!fs.specs.empty()) dialog->SetFileTypes(UINT(fs.specs.size()), fs.specs.data());
    if (FAILED(dialog->Show(GetActiveWindow()))) return std::nullopt;
    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(&item))) return std::nullopt;
    return itemPath(item.p);
}

std::optional<std::string> pickFolder() {
    auto dialog = makeDialog<IFileOpenDialog>(CLSID_FileOpenDialog);
    if (!dialog) return std::nullopt;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS);
    if (FAILED(dialog->Show(GetActiveWindow()))) return std::nullopt;
    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(&item))) return std::nullopt;
    return itemPath(item.p);
}

} // namespace yopp::dialogs
