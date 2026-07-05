// Win32 backend: window + event loop via user32, presentation and text via GDI.
// Software frames from the shared Canvas are blitted with StretchDIBits; text
// is rasterized by GDI into coverage masks so the renderer stays portable.

#include "win32_util.hpp"

#include <imm.h>
#include <ole2.h>
#include <shellapi.h>
#include <windowsx.h>

#include "yopp/async/dispatch.hpp"
#include "yopp/platform/platform.hpp"

#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace yopp::platform {

namespace {

using win32::narrow;
using win32::widen;

int g_windowCount = 0;

// Accepts CF_HDROP drags from Explorer and forwards dropped file paths.
class DropTarget : public IDropTarget {
public:
    DropTarget(HWND hwnd, WindowListener* listener, float (*scaleOf)(HWND))
        : hwnd_(hwnd), listener_(listener), scaleOf_(scaleOf) {}

    // IUnknown -------------------------------------------------------------
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (riid == IID_IUnknown || riid == IID_IDropTarget) {
            *out = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = --refs_;
        if (n == 0) delete this;
        return n;
    }

    // IDropTarget ----------------------------------------------------------
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        hasFiles_ = data && data->QueryGetData(&fmt) == S_OK;
        *effect = hasFiles_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override {
        *effect = hasFiles_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL pt, DWORD* effect) override {
        *effect = DROPEFFECT_NONE;
        if (!hasFiles_ || !data || !listener_) return S_OK;
        FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM medium{};
        if (FAILED(data->GetData(&fmt, &medium))) return S_OK;
        if (auto drop = static_cast<HDROP>(GlobalLock(medium.hGlobal))) {
            std::vector<std::string> paths;
            const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < count; ++i) {
                wchar_t buffer[MAX_PATH];
                if (DragQueryFileW(drop, i, buffer, MAX_PATH)) paths.push_back(narrow(buffer));
            }
            GlobalUnlock(medium.hGlobal);
            POINT client{pt.x, pt.y};
            ScreenToClient(hwnd_, &client);
            const float s = scaleOf_(hwnd_);
            listener_->onFilesDropped(paths, {client.x / s, client.y / s});
            *effect = DROPEFFECT_COPY;
        }
        ReleaseStgMedium(&medium);
        return S_OK;
    }

private:
    HWND hwnd_;
    WindowListener* listener_;
    float (*scaleOf_)(HWND);
    ULONG refs_ = 1;
    bool hasFiles_ = false;
};

void enableDpiAwareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    using SetCtxFn = BOOL(WINAPI*)(HANDLE);
    if (auto setCtx = reinterpret_cast<SetCtxFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")))) {
        setCtx(reinterpret_cast<HANDLE>(-4)); // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
        return;
    }
    SetProcessDPIAware();
}

float windowScale(HWND hwnd) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    using GetDpiFn = UINT(WINAPI*)(HWND);
    if (auto getDpi = reinterpret_cast<GetDpiFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")))) {
        return float(getDpi(hwnd)) / 96.0f;
    }
    HDC dc = GetDC(hwnd);
    const int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(hwnd, dc);
    return float(dpi) / 96.0f;
}

float systemScale() {
    HDC dc = GetDC(nullptr);
    const int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    return float(dpi) / 96.0f;
}

// --------------------------------------------------------------------------
// GDI font backend
// --------------------------------------------------------------------------

class GdiFontBackend : public FontBackend {
public:
    GdiFontBackend() : dc_(CreateCompatibleDC(nullptr)) {}

    ~GdiFontBackend() override {
        for (auto& [key, font] : fonts_) DeleteObject(font);
        DeleteDC(dc_);
    }

    Size measure(const std::string& utf8, const FontSpec& font) override {
        SelectObject(dc_, getFont(font));
        const std::wstring text = widen(utf8);
        SIZE sz{};
        GetTextExtentPoint32W(dc_, text.c_str(), int(text.size()), &sz);
        return {float(sz.cx), float(sz.cy)};
    }

    FontMetrics metrics(const FontSpec& font) override {
        SelectObject(dc_, getFont(font));
        TEXTMETRICW tm{};
        GetTextMetricsW(dc_, &tm);
        return {float(tm.tmAscent), float(tm.tmDescent),
                float(tm.tmHeight + tm.tmExternalLeading)};
    }

    const TextRaster& rasterize(const std::string& utf8, const FontSpec& font) override {
        const std::string key = fontKey(font) + '\x1f' + utf8;
        if (auto it = rasterCache_.find(key); it != rasterCache_.end()) return it->second;
        if (rasterCache_.size() > 512) rasterCache_.clear();

        const Size textSize = measure(utf8, font);
        const int w = std::max(1, int(std::lround(textSize.w)) + 2);
        const int h = std::max(1, int(std::lround(textSize.h)) + 1);

        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h; // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HDC memDC = CreateCompatibleDC(nullptr);
        HBITMAP dib = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ oldBmp = SelectObject(memDC, dib);
        HGDIOBJ oldFont = SelectObject(memDC, getFont(font));

        std::memset(bits, 0, std::size_t(w) * h * 4);
        SetBkColor(memDC, RGB(0, 0, 0));
        SetTextColor(memDC, RGB(255, 255, 255));
        const std::wstring text = widen(utf8);
        TextOutW(memDC, 0, 0, text.c_str(), int(text.size()));
        GdiFlush();

        TextRaster raster;
        raster.width = w;
        raster.height = h;
        raster.coverage.resize(std::size_t(w) * h);
        // White-on-black ClearType output: each RGB channel is that display
        // subpixel's coverage, ready for per-channel blending.
        const auto* px = static_cast<const std::uint32_t*>(bits);
        for (std::size_t i = 0; i < raster.coverage.size(); ++i) {
            raster.coverage[i] = px[i] & 0xFFFFFF;
        }

        SelectObject(memDC, oldFont);
        SelectObject(memDC, oldBmp);
        DeleteObject(dib);
        DeleteDC(memDC);

        return rasterCache_.emplace(key, std::move(raster)).first->second;
    }

private:
    static std::string fontKey(const FontSpec& f) {
        return f.family + '|' + std::to_string(int(std::lround(f.size))) + '|' +
               std::to_string(f.weight) + '|' + (f.italic ? '1' : '0');
    }

    HFONT getFont(const FontSpec& f) {
        const std::string key = fontKey(f);
        if (auto it = fonts_.find(key); it != fonts_.end()) return it->second;
        HFONT font = CreateFontW(
            -int(std::lround(f.size)), 0, 0, 0, f.weight, f.italic ? TRUE : FALSE,
            FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, widen(f.family).c_str());
        fonts_.emplace(key, font);
        return font;
    }

    HDC dc_;
    std::unordered_map<std::string, HFONT> fonts_;
    std::unordered_map<std::string, TextRaster> rasterCache_;
};

// --------------------------------------------------------------------------
// Win32 window
// --------------------------------------------------------------------------

constexpr wchar_t kWindowClass[] = L"YoppWindow";

class Win32Window : public NativeWindow {
public:
    Win32Window(const WindowDesc& desc, WindowListener* listener) : listener_(listener) {
        registerClassOnce();

        DWORD style = WS_OVERLAPPEDWINDOW;
        if (!desc.resizable) style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);

        const float s = systemScale();
        RECT rc{0, 0, LONG(std::lround(desc.size.w * s)), LONG(std::lround(desc.size.h * s))};
        AdjustWindowRectEx(&rc, style, FALSE, 0);

        CreateWindowExW(0, kWindowClass, widen(desc.title).c_str(), style,
                        CW_USEDEFAULT, CW_USEDEFAULT,
                        rc.right - rc.left, rc.bottom - rc.top,
                        nullptr, nullptr, GetModuleHandleW(nullptr), this);
        ++g_windowCount;
        dropTarget_ = new DropTarget(hwnd_, listener_, &windowScale);
        RegisterDragDrop(hwnd_, dropTarget_);
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    }

    ~Win32Window() override {
        if (hwnd_) {
            SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
            DestroyWindow(hwnd_);
        }
    }

    void setTitle(const std::string& title) override {
        SetWindowTextW(hwnd_, widen(title).c_str());
    }

    Size logicalSize() const override {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        const float s = windowScale(hwnd_);
        return {rc.right / s, rc.bottom / s};
    }

    float scale() const override { return windowScale(hwnd_); }

    void requestRedraw() override { InvalidateRect(hwnd_, nullptr, FALSE); }

    void close() override {
        if (hwnd_) DestroyWindow(hwnd_);
    }

private:
    static void registerClassOnce() {
        static bool registered = false;
        if (registered) return;
        WNDCLASSW wc{};
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &Win32Window::wndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = nullptr; // cursor handled in WM_SETCURSOR
        wc.lpszClassName = kWindowClass;
        RegisterClassW(&wc);
        registered = true;
    }

    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            auto* self = static_cast<Win32Window*>(cs->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        auto* self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
        return self->handleMessage(msg, wp, lp);
    }

    LRESULT handleMessage(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            const int w = rc.right, h = rc.bottom;
            if (w > 0 && h > 0 && listener_) {
                if (listener_->usesGpu()) {
                    // Direct2D renders straight into the window DC.
                    listener_->onPaintGpu(hdc, w, h, windowScale(hwnd_));
                } else {
                    backbuffer_.resize(w, h);
                    listener_->onPaint(backbuffer_, windowScale(hwnd_));
                    BITMAPINFO bi{};
                    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                    bi.bmiHeader.biWidth = w;
                    bi.bmiHeader.biHeight = -h;
                    bi.bmiHeader.biPlanes = 1;
                    bi.bmiHeader.biBitCount = 32;
                    bi.bmiHeader.biCompression = BI_RGB;
                    StretchDIBits(hdc, 0, 0, w, h, 0, 0, w, h, backbuffer_.data(), &bi,
                                  DIB_RGB_COLORS, SRCCOPY);
                }
            }
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            if (listener_ && wp != SIZE_MINIMIZED) {
                listener_->onResize(logicalSize(), windowScale(hwnd_));
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case WM_DPICHANGED: {
            const RECT* suggested = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!trackingMouse_) {
                TRACKMOUSEEVENT tme{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd_, 0};
                TrackMouseEvent(&tme);
                trackingMouse_ = true;
            }
            dispatchMouse(MouseEventType::Move, MouseButton::None, lp);
            return 0;
        }
        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            if (listener_) {
                listener_->onMouseEvent({MouseEventType::Leave, {}, MouseButton::None, 0});
            }
            return 0;
        case WM_LBUTTONDOWN:
            SetCapture(hwnd_);
            dispatchMouse(MouseEventType::Down, MouseButton::Left, lp);
            return 0;
        case WM_LBUTTONUP:
            ReleaseCapture();
            dispatchMouse(MouseEventType::Up, MouseButton::Left, lp);
            return 0;
        case WM_RBUTTONDOWN:
            dispatchMouse(MouseEventType::Down, MouseButton::Right, lp);
            return 0;
        case WM_RBUTTONUP:
            dispatchMouse(MouseEventType::Up, MouseButton::Right, lp);
            return 0;
        case WM_MOUSEWHEEL: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd_, &pt);
            const float s = windowScale(hwnd_);
            MouseEvent e{MouseEventType::Wheel, {pt.x / s, pt.y / s}, MouseButton::None,
                         float(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA};
            if (listener_) listener_->onMouseEvent(e);
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                const bool hand = listener_ && listener_->useHandCursor();
                SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_KEYDOWN:
        case WM_KEYUP:
            if (listener_) listener_->onKeyEvent(makeKeyEvent(msg == WM_KEYDOWN, int(wp), 0));
            return 0;
        case WM_SYSKEYDOWN: // Alt+key combos (e.g. Alt+Left for back)
            if (listener_) listener_->onKeyEvent(makeKeyEvent(true, int(wp), 0));
            break; // fall through to DefWindowProc so Alt+F4 etc. keep working
        case WM_CHAR: {
            char32_t cp = char32_t(wp);
            if (cp >= 0xD800 && cp <= 0xDBFF) { // high surrogate: wait for the pair
                pendingHighSurrogate_ = wchar_t(wp);
                return 0;
            }
            if (cp >= 0xDC00 && cp <= 0xDFFF) {
                if (!pendingHighSurrogate_) return 0;
                cp = 0x10000 + ((char32_t(pendingHighSurrogate_) - 0xD800) << 10) +
                     (cp - 0xDC00);
                pendingHighSurrogate_ = 0;
            }
            if (listener_) listener_->onKeyEvent(makeKeyEvent(true, 0, cp));
            return 0;
        }
        case WM_IME_COMPOSITION:
            // Commit IME results (CJK etc.) ourselves so no duplicate WM_CHARs.
            if ((lp & GCS_RESULTSTR) && listener_) {
                if (HIMC imc = ImmGetContext(hwnd_)) {
                    const LONG bytes =
                        ImmGetCompositionStringW(imc, GCS_RESULTSTR, nullptr, 0);
                    if (bytes > 0) {
                        std::wstring text(std::size_t(bytes) / sizeof(wchar_t), L'\0');
                        ImmGetCompositionStringW(imc, GCS_RESULTSTR, text.data(),
                                                 DWORD(bytes));
                        for (std::size_t i = 0; i < text.size(); ++i) {
                            char32_t cp = text[i];
                            if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < text.size()) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) +
                                     (char32_t(text[i + 1]) - 0xDC00);
                                ++i;
                            }
                            listener_->onKeyEvent(makeKeyEvent(true, 0, cp));
                        }
                    }
                    ImmReleaseContext(hwnd_, imc);
                    return 0;
                }
            }
            break;
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP: {
            const MouseButton button =
                GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? MouseButton::X1 : MouseButton::X2;
            dispatchMouse(msg == WM_XBUTTONDOWN ? MouseEventType::Down : MouseEventType::Up,
                          button, lp);
            return TRUE;
        }
        case WM_CLOSE:
            if (!listener_ || listener_->onCloseRequest()) DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            RevokeDragDrop(hwnd_);
            if (dropTarget_) {
                dropTarget_->Release();
                dropTarget_ = nullptr;
            }
            if (listener_) listener_->onWindowDestroyed();
            hwnd_ = nullptr;
            if (--g_windowCount <= 0) PostQuitMessage(0);
            return 0;
        default:
            break;
        }
        return DefWindowProcW(hwnd_, msg, wp, lp);
    }

    void dispatchMouse(MouseEventType type, MouseButton button, LPARAM lp) {
        if (!listener_) return;
        const float s = windowScale(hwnd_);
        listener_->onMouseEvent(
            {type, {GET_X_LPARAM(lp) / s, GET_Y_LPARAM(lp) / s}, button, 0});
    }

    static KeyEvent makeKeyEvent(bool down, int keyCode, char32_t character) {
        KeyEvent e{down, keyCode, character};
        e.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        e.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        e.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        return e;
    }

    HWND hwnd_ = nullptr;
    WindowListener* listener_ = nullptr;
    Bitmap backbuffer_;
    bool trackingMouse_ = false;
    wchar_t pendingHighSurrogate_ = 0;
    DropTarget* dropTarget_ = nullptr;
};

} // namespace

std::unique_ptr<NativeWindow> createWindow(const WindowDesc& desc, WindowListener* listener) {
    enableDpiAwareness();
    OleInitialize(nullptr); // drag-and-drop registration needs OLE
    async::detail::ensureDispatcher();
    return std::make_unique<Win32Window>(desc, listener);
}

int runLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return int(msg.wParam);
}

void quit(int exitCode) {
    PostQuitMessage(exitCode);
}

FontBackend& fontBackend() {
    static GdiFontBackend backend;
    return backend;
}

std::string iconFontFamily() {
    return "Segoe MDL2 Assets";
}

} // namespace yopp::platform
