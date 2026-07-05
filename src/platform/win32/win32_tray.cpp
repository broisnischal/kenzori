// System tray icon + balloon notifications via Shell_NotifyIcon. The icon's
// callbacks arrive on a dedicated message-only window.

#include "win32_util.hpp"

#include "yopp/tray/tray.hpp"

#include <shellapi.h>

#include <cstring>
#include <vector>

namespace yopp::tray {

namespace {

using platform::win32::widen;

constexpr UINT kTrayMsg = WM_APP + 0x72;
constexpr UINT kIconId = 1;

HWND g_trayWindow = nullptr;
bool g_iconShown = false;
std::function<void()> g_onClick;
std::vector<MenuItem> g_menu;

void openMenu() {
    if (g_menu.empty()) return;
    HMENU menu = CreatePopupMenu();
    for (std::size_t i = 0; i < g_menu.size(); ++i) {
        AppendMenuW(menu, MF_STRING, i + 1, widen(g_menu[i].label).c_str());
    }
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(g_trayWindow); // required so the menu can dismiss
    const UINT cmd = UINT(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0,
                                         g_trayWindow, nullptr));
    DestroyMenu(menu);
    if (cmd >= 1 && cmd <= g_menu.size() && g_menu[cmd - 1].onSelect) {
        g_menu[cmd - 1].onSelect();
    }
}

LRESULT CALLBACK trayProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == kTrayMsg) {
        if (LOWORD(lp) == WM_LBUTTONUP && g_onClick) g_onClick();
        else if (LOWORD(lp) == WM_RBUTTONUP) openMenu();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND trayWindow() {
    if (g_trayWindow) return g_trayWindow;
    WNDCLASSW wc{};
    wc.lpfnWndProc = trayProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"YoppTray";
    RegisterClassW(&wc);
    g_trayWindow = CreateWindowExW(0, L"YoppTray", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                   wc.hInstance, nullptr);
    return g_trayWindow;
}

NOTIFYICONDATAW baseData() {
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = trayWindow();
    data.uID = kIconId;
    return data;
}

bool ensureIcon(const std::wstring& tip) {
    NOTIFYICONDATAW data = baseData();
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data.uCallbackMessage = kTrayMsg;
    data.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    std::wcsncpy(data.szTip, tip.c_str(), 127);
    if (g_iconShown) return Shell_NotifyIconW(NIM_MODIFY, &data) != FALSE;
    g_iconShown = Shell_NotifyIconW(NIM_ADD, &data) != FALSE;
    return g_iconShown;
}

} // namespace

bool show(const std::string& tooltip, std::function<void()> onClick,
          std::vector<MenuItem> menu) {
    g_onClick = std::move(onClick);
    g_menu = std::move(menu);
    return ensureIcon(widen(tooltip));
}

void remove() {
    if (!g_iconShown) return;
    NOTIFYICONDATAW data = baseData();
    Shell_NotifyIconW(NIM_DELETE, &data);
    g_iconShown = false;
    g_onClick = nullptr;
    g_menu.clear();
}

bool notify(const std::string& title, const std::string& message) {
    if (!g_iconShown && !ensureIcon(widen(title))) return false;
    NOTIFYICONDATAW data = baseData();
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = NIIF_INFO;
    std::wcsncpy(data.szInfoTitle, widen(title).c_str(), 63);
    std::wcsncpy(data.szInfo, widen(message).c_str(), 255);
    return Shell_NotifyIconW(NIM_MODIFY, &data) != FALSE;
}

} // namespace yopp::tray
