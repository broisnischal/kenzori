// Device, filesystem-path, and security services for Windows:
// power status, displays, clipboard, shell, Known Folders, Credential
// Manager secrets, and named-mutex instance locking.

#include "win32_util.hpp"

#include "yopp/device/device.hpp"
#include "yopp/fs/paths.hpp"
#include "yopp/secure/secure.hpp"

#include <shellapi.h>
#include <shlobj.h>
#include <wincred.h>

#include <cstring>
#include <thread>

namespace yopp {

namespace {
using platform::win32::narrow;
using platform::win32::widen;
} // namespace

// ---------------------------------------------------------------------------
// device
// ---------------------------------------------------------------------------

namespace device {

BatteryStatus battery() {
    SYSTEM_POWER_STATUS sps{};
    BatteryStatus status;
    if (!GetSystemPowerStatus(&sps)) return status;
    status.hasBattery = (sps.BatteryFlag & 128) == 0 && sps.BatteryFlag != 255;
    status.charging = sps.ACLineStatus == 1;
    status.percent = sps.BatteryLifePercent == 255 ? -1 : int(sps.BatteryLifePercent);
    return status;
}

SystemInfo systemInfo() {
    SystemInfo info;
    info.osName = "Windows";

    using RtlGetVersionFn = LONG(WINAPI*)(RTL_OSVERSIONINFOW*);
    if (auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(
            GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))) {
        RTL_OSVERSIONINFOW vi{};
        vi.dwOSVersionInfoSize = sizeof(vi);
        if (fn(&vi) == 0) {
            info.osVersion = std::to_string(vi.dwMajorVersion) + '.' +
                             std::to_string(vi.dwMinorVersion) + '.' +
                             std::to_string(vi.dwBuildNumber);
        }
    }

    wchar_t buffer[256];
    DWORD size = 256;
    if (GetComputerNameW(buffer, &size)) info.machineName = narrow({buffer, size});
    size = 256;
    if (GetUserNameW(buffer, &size)) {
        info.userName = narrow({buffer, size > 0 ? size - 1 : 0}); // size includes NUL
    }

    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem)) info.totalRamBytes = mem.ullTotalPhys;

    info.cpuCores = int(std::thread::hardware_concurrency());
    return info;
}

std::vector<DisplayInfo> displays() {
    std::vector<DisplayInfo> result;

    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static GetDpiForMonitorFn getDpi = [] {
        HMODULE shcore = LoadLibraryW(L"shcore.dll");
        return shcore ? reinterpret_cast<GetDpiForMonitorFn>(reinterpret_cast<void*>(
                            GetProcAddress(shcore, "GetDpiForMonitor")))
                      : nullptr;
    }();

    auto callback = [](HMONITOR monitor, HDC, LPRECT, LPARAM param) -> BOOL {
        auto* list = reinterpret_cast<std::vector<DisplayInfo>*>(param);
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(monitor, &mi)) {
            DisplayInfo di;
            di.bounds = {float(mi.rcMonitor.left), float(mi.rcMonitor.top),
                         float(mi.rcMonitor.right - mi.rcMonitor.left),
                         float(mi.rcMonitor.bottom - mi.rcMonitor.top)};
            di.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
            di.scale = 1;
            if (getDpi) {
                UINT dx = 96, dy = 96;
                if (getDpi(monitor, 0 /*MDT_EFFECTIVE_DPI*/, &dx, &dy) == S_OK) {
                    di.scale = float(dx) / 96.0f;
                }
            }
            list->push_back(di);
        }
        return TRUE;
    };
    EnumDisplayMonitors(nullptr, nullptr, callback, reinterpret_cast<LPARAM>(&result));
    return result;
}

std::string clipboardText() {
    if (!OpenClipboard(nullptr)) return {};
    std::string result;
    if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* text = static_cast<const wchar_t*>(GlobalLock(data))) {
            result = narrow(text);
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return result;
}

bool setClipboardText(const std::string& utf8) {
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    const std::wstring wide = widen(utf8);
    const std::size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (mem) {
        if (void* dst = GlobalLock(mem)) {
            std::memcpy(dst, wide.c_str(), bytes);
            GlobalUnlock(mem);
            ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
        }
        if (!ok) GlobalFree(mem);
    }
    CloseClipboard();
    return ok;
}

bool openUrl(const std::string& url) {
    const auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(nullptr, L"open", widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    return result > 32;
}

void beep() {
    MessageBeep(MB_OK);
}

} // namespace device

// ---------------------------------------------------------------------------
// fs
// ---------------------------------------------------------------------------

namespace fs {

namespace {

std::string knownFolder(const KNOWNFOLDERID& id) {
    PWSTR path = nullptr;
    std::string result;
    if (SHGetKnownFolderPath(id, 0, nullptr, &path) == S_OK) result = narrow(path);
    if (path) CoTaskMemFree(path);
    return result;
}

} // namespace

std::string appDataDir(const std::string& appName) {
    std::string dir = knownFolder(FOLDERID_RoamingAppData);
    if (dir.empty()) return dir;
    dir += '\\' + appName;
    CreateDirectoryW(widen(dir).c_str(), nullptr);
    return dir;
}

std::string documentsDir() {
    return knownFolder(FOLDERID_Documents);
}

std::string tempDir() {
    wchar_t buffer[MAX_PATH + 1];
    const DWORD len = GetTempPathW(MAX_PATH + 1, buffer);
    std::string path = narrow({buffer, len});
    while (!path.empty() && path.back() == '\\') path.pop_back();
    return path;
}

std::string homeDir() {
    return knownFolder(FOLDERID_Profile);
}

std::string executablePath() {
    wchar_t buffer[MAX_PATH];
    const DWORD len = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    return narrow({buffer, len});
}

} // namespace fs

// ---------------------------------------------------------------------------
// secure
// ---------------------------------------------------------------------------

namespace secure {

namespace {

std::wstring credTarget(const std::string& service, const std::string& account) {
    return widen(service + '/' + account);
}

} // namespace

bool storeSecret(const std::string& service, const std::string& account,
                 const std::string& secret) {
    const std::wstring target = credTarget(service, account);
    const std::wstring user = widen(account);

    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<LPWSTR>(target.c_str());
    cred.UserName = const_cast<LPWSTR>(user.c_str());
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(secret.data()));
    cred.CredentialBlobSize = DWORD(secret.size());
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&cred, 0) != FALSE;
}

std::optional<std::string> loadSecret(const std::string& service, const std::string& account) {
    PCREDENTIALW cred = nullptr;
    if (!CredReadW(credTarget(service, account).c_str(), CRED_TYPE_GENERIC, 0, &cred)) {
        return std::nullopt;
    }
    std::string secret(reinterpret_cast<const char*>(cred->CredentialBlob),
                       cred->CredentialBlobSize);
    CredFree(cred);
    return secret;
}

bool deleteSecret(const std::string& service, const std::string& account) {
    return CredDeleteW(credTarget(service, account).c_str(), CRED_TYPE_GENERIC, 0) != FALSE;
}

InstanceLock::InstanceLock(const std::string& name) {
    handle_ = CreateMutexW(nullptr, TRUE, widen("Local\\" + name).c_str());
    acquired_ = handle_ != nullptr && GetLastError() != ERROR_ALREADY_EXISTS;
}

InstanceLock::~InstanceLock() {
    if (handle_) {
        if (acquired_) ReleaseMutex(handle_);
        CloseHandle(handle_);
    }
}

} // namespace secure

} // namespace yopp
