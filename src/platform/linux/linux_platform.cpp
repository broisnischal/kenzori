// Linux backend: window + event loop via Xlib (works natively on X11 and via
// XWayland on Wayland compositors), presentation with XPutImage, and text via
// FreeType + Fontconfig with LCD subpixel rendering. Software frames from the
// shared Canvas (0xAARRGGBB, top-down) map directly onto a 32-bit TrueColor
// XImage, so no per-pixel conversion is needed on a little-endian display.

#include "yopp/async/dispatch.hpp"
#include "yopp/platform/platform.hpp"

#include <X11/Xlib.h>
#include <X11/Xresource.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

// Xlib defines `None` (and friends) as macros, which collide with
// enum members like MouseButton::None. Drop the ones we clash with and use
// the literal 0L (which is what `None` expands to) where we need it.
#ifdef None
#undef None
#endif
constexpr unsigned long kXNone = 0L;

#include <fontconfig/fontconfig.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_LCD_FILTER_H

#include <poll.h>

#include <algorithm>
#include <clocale>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

// The dispatch fd + pump live in linux_dispatch.cpp; they are not part of the
// public header, so declare the hooks the event loop needs here.
namespace yopp::async::detail {
int dispatchFd();
int pump();
} // namespace yopp::async::detail

namespace yopp::platform {

namespace {

// --------------------------------------------------------------------------
// UTF-8 decoding
// --------------------------------------------------------------------------

// Decodes `utf8` into a vector of Unicode code points; malformed bytes are
// skipped rather than aborting the run.
std::vector<char32_t> decodeUtf8(const std::string& utf8) {
    std::vector<char32_t> out;
    out.reserve(utf8.size());
    std::size_t i = 0;
    const std::size_t n = utf8.size();
    while (i < n) {
        const auto b0 = static_cast<unsigned char>(utf8[i]);
        char32_t cp = 0;
        int extra = 0;
        if (b0 < 0x80) {
            cp = b0;
        } else if ((b0 & 0xE0) == 0xC0) {
            cp = b0 & 0x1F;
            extra = 1;
        } else if ((b0 & 0xF0) == 0xE0) {
            cp = b0 & 0x0F;
            extra = 2;
        } else if ((b0 & 0xF8) == 0xF0) {
            cp = b0 & 0x07;
            extra = 3;
        } else {
            ++i; // stray continuation / invalid lead byte
            continue;
        }
        if (i + std::size_t(extra) >= n) break;
        bool ok = true;
        for (int k = 1; k <= extra; ++k) {
            const auto b = static_cast<unsigned char>(utf8[i + std::size_t(k)]);
            if ((b & 0xC0) != 0x80) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (b & 0x3F);
        }
        if (ok) {
            out.push_back(cp);
            i += std::size_t(extra) + 1;
        } else {
            ++i;
        }
    }
    return out;
}

// --------------------------------------------------------------------------
// FreeType + Fontconfig backend
// --------------------------------------------------------------------------

// Renders UTF-8 runs into subpixel coverage masks (0xRRGGBB per pixel) the same
// way the Win32 GDI backend does, so Canvas blends every LCD channel
// independently. Left-to-right advance only (no complex shaping yet).
class FreeTypeBackend : public FontBackend {
public:
    FreeTypeBackend() {
        FT_Init_FreeType(&lib_);
        FT_Library_SetLcdFilter(lib_, FT_LCD_FILTER_DEFAULT);
        FcInit();
    }

    ~FreeTypeBackend() override {
        for (auto& [key, face] : faces_) FT_Done_Face(face);
        FT_Done_FreeType(lib_);
    }

    Size measure(const std::string& utf8, const FontSpec& font) override {
        FT_Face face = sizedFace(font);
        if (!face) return {0, 0};
        float advance = 0;
        for (char32_t cp : decodeUtf8(utf8)) {
            if (FT_Load_Char(face, cp, FT_LOAD_DEFAULT) == 0)
                advance += float(face->glyph->advance.x) / 64.0f;
        }
        const float h = lineCellHeight(face);
        return {std::round(advance), h};
    }

    FontMetrics metrics(const FontSpec& font) override {
        FT_Face face = sizedFace(font);
        if (!face) return {};
        const auto& m = face->size->metrics;
        return {float(m.ascender) / 64.0f, float(-m.descender) / 64.0f,
                float(m.height) / 64.0f};
    }

    const TextRaster& rasterize(const std::string& utf8, const FontSpec& font) override {
        const std::string key = fontKey(font) + '\x1f' + utf8;
        if (auto it = cache_.find(key); it != cache_.end()) return it->second;
        if (cache_.size() > 512) cache_.clear();

        TextRaster raster;
        FT_Face face = sizedFace(font);
        if (!face) return cache_.emplace(key, std::move(raster)).first->second;

        const auto& m = face->size->metrics;
        const int ascent = int(std::ceil(float(m.ascender) / 64.0f));
        const int descent = int(std::ceil(float(-m.descender) / 64.0f));
        const Size sz = measure(utf8, font);
        const int w = std::max(1, int(std::lround(sz.w)) + 2);
        const int h = std::max(1, ascent + descent + 1);

        raster.width = w;
        raster.height = h;
        raster.coverage.assign(std::size_t(w) * std::size_t(h), 0);

        const auto blend = [&](int x, int y, std::uint32_t rgb) {
            if (x < 0 || y < 0 || x >= w || y >= h) return;
            std::uint32_t& dst = raster.coverage[std::size_t(y) * w + x];
            // Non-overlapping glyphs mostly; max keeps kerned overlaps sane.
            const std::uint32_t r = std::max(dst >> 16 & 0xFF, rgb >> 16 & 0xFF);
            const std::uint32_t g = std::max(dst >> 8 & 0xFF, rgb >> 8 & 0xFF);
            const std::uint32_t b = std::max(dst & 0xFF, rgb & 0xFF);
            dst = (r << 16) | (g << 8) | b;
        };

        float penX = 0;
        for (char32_t cp : decodeUtf8(utf8)) {
            if (FT_Load_Char(face, cp, FT_LOAD_RENDER | FT_LOAD_TARGET_LCD) != 0) {
                if (FT_Load_Char(face, cp, FT_LOAD_RENDER) != 0) continue;
            }
            const FT_GlyphSlot g = face->glyph;
            const FT_Bitmap& bmp = g->bitmap;
            const int baseX = int(std::lround(penX)) + g->bitmap_left;
            const int baseY = ascent - g->bitmap_top;

            if (bmp.pixel_mode == FT_PIXEL_MODE_LCD) {
                const int cols = int(bmp.width) / 3;
                for (unsigned row = 0; row < bmp.rows; ++row) {
                    const unsigned char* src = bmp.buffer + std::ptrdiff_t(row) * bmp.pitch;
                    for (int col = 0; col < cols; ++col) {
                        const std::uint32_t rgb = (std::uint32_t(src[col * 3 + 0]) << 16) |
                                                  (std::uint32_t(src[col * 3 + 1]) << 8) |
                                                  std::uint32_t(src[col * 3 + 2]);
                        if (rgb) blend(baseX + col, baseY + int(row), rgb);
                    }
                }
            } else if (bmp.pixel_mode == FT_PIXEL_MODE_GRAY) {
                for (unsigned row = 0; row < bmp.rows; ++row) {
                    const unsigned char* src = bmp.buffer + std::ptrdiff_t(row) * bmp.pitch;
                    for (unsigned col = 0; col < bmp.width; ++col) {
                        const std::uint32_t v = src[col];
                        if (v) blend(baseX + int(col), baseY + int(row), v * 0x010101);
                    }
                }
            }
            penX += float(g->advance.x) / 64.0f;
        }

        return cache_.emplace(key, std::move(raster)).first->second;
    }

private:
    struct FaceKey {
        std::string file;
        int index;
        bool operator==(const FaceKey& o) const {
            return index == o.index && file == o.file;
        }
    };
    struct FaceKeyHash {
        std::size_t operator()(const FaceKey& k) const {
            return std::hash<std::string>{}(k.file) ^ (std::size_t(k.index) << 1);
        }
    };

    static std::string fontKey(const FontSpec& f) {
        return f.family + '|' + std::to_string(int(std::lround(f.size))) + '|' +
               std::to_string(f.weight) + '|' + (f.italic ? '1' : '0');
    }

    static float lineCellHeight(FT_Face face) {
        const auto& m = face->size->metrics;
        return std::round(float(m.ascender - m.descender) / 64.0f);
    }

    // Resolves a FontSpec through Fontconfig, loads (and caches) the FT_Face,
    // and sets it to the requested pixel size before returning it.
    FT_Face sizedFace(const FontSpec& font) {
        FT_Face face = loadFace(font);
        if (face) FT_Set_Pixel_Sizes(face, 0, std::max(1u, unsigned(std::lround(font.size))));
        return face;
    }

    FT_Face loadFace(const FontSpec& font) {
        FcPattern* pat = FcPatternCreate();
        FcPatternAddString(pat, FC_FAMILY,
                           reinterpret_cast<const FcChar8*>(font.family.c_str()));
        FcPatternAddInteger(pat, FC_WEIGHT,
                            font.weight >= 700 ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
        FcPatternAddInteger(pat, FC_SLANT, font.italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
        FcConfigSubstitute(nullptr, pat, FcMatchPattern);
        FcDefaultSubstitute(pat);

        FcResult result;
        FcPattern* match = FcFontMatch(nullptr, pat, &result);
        FT_Face face = nullptr;
        if (match) {
            FcChar8* file = nullptr;
            int index = 0;
            if (FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch && file) {
                FcPatternGetInteger(match, FC_INDEX, 0, &index);
                const FaceKey key{reinterpret_cast<const char*>(file), index};
                if (auto it = faces_.find(key); it != faces_.end()) {
                    face = it->second;
                } else if (FT_New_Face(lib_, key.file.c_str(), index, &face) == 0) {
                    faces_.emplace(key, face);
                } else {
                    face = nullptr;
                }
            }
            FcPatternDestroy(match);
        }
        FcPatternDestroy(pat);
        return face;
    }

    FT_Library lib_ = nullptr;
    std::unordered_map<FaceKey, FT_Face, FaceKeyHash> faces_;
    std::unordered_map<std::string, TextRaster> cache_;
};

// --------------------------------------------------------------------------
// X11 display + globals
// --------------------------------------------------------------------------

struct X11Globals {
    Display* dpy = nullptr;
    int screen = 0;
    Visual* visual = nullptr;
    int depth = 24;
    XIM im = nullptr;
    Atom wmDeleteWindow = 0;
    Atom wmProtocols = 0;
    Atom netWmName = 0;
    Atom utf8String = 0;
    float scale = 1.0f;
    int windowCount = 0;
    bool quit = false;
    int exitCode = 0;
};

X11Globals& g() {
    static X11Globals globals;
    return globals;
}

// Reads Xft.dpi from the resource manager (set by most DEs) to derive the
// device-pixel-per-logical-pixel scale; falls back to the physical DPI.
float detectScale(Display* dpy) {
    if (char* rms = XResourceManagerString(dpy)) {
        XrmDatabase db = XrmGetStringDatabase(rms);
        if (db) {
            char* type = nullptr;
            XrmValue value{};
            if (XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &value) && value.addr) {
                const double dpi = std::atof(value.addr);
                XrmDestroyDatabase(db);
                if (dpi > 1) return float(dpi) / 96.0f;
            }
            XrmDestroyDatabase(db);
        }
    }
    const int px = DisplayWidth(dpy, DefaultScreen(dpy));
    const int mm = DisplayWidthMM(dpy, DefaultScreen(dpy));
    if (mm > 0) {
        const float dpi = float(px) * 25.4f / float(mm);
        if (dpi > 40 && dpi < 500) return std::max(1.0f, std::round(dpi / 96.0f));
    }
    return 1.0f;
}

void ensureDisplay() {
    X11Globals& x = g();
    if (x.dpy) return;
    std::setlocale(LC_ALL, ""); // required for Xutf8LookupString / XIM
    XInitThreads();
    XrmInitialize();
    x.dpy = XOpenDisplay(nullptr);
    if (!x.dpy) {
        std::fprintf(stderr, "yopp: cannot open X display (DISPLAY=%s)\n",
                     std::getenv("DISPLAY") ? std::getenv("DISPLAY") : "(unset)");
        std::abort();
    }
    x.screen = DefaultScreen(x.dpy);
    x.visual = DefaultVisual(x.dpy, x.screen);
    x.depth = DefaultDepth(x.dpy, x.screen);
    x.wmDeleteWindow = XInternAtom(x.dpy, "WM_DELETE_WINDOW", False);
    x.wmProtocols = XInternAtom(x.dpy, "WM_PROTOCOLS", False);
    x.netWmName = XInternAtom(x.dpy, "_NET_WM_NAME", False);
    x.utf8String = XInternAtom(x.dpy, "UTF8_STRING", False);
    x.scale = detectScale(x.dpy);
    XSetLocaleModifiers("");
    x.im = XOpenIM(x.dpy, nullptr, nullptr, nullptr);
}

// --------------------------------------------------------------------------
// Key translation (X11 keysym -> yopp::keys, which match Win32 VK codes)
// --------------------------------------------------------------------------

int keysymToKeyCode(KeySym ks) {
    switch (ks) {
    case XK_BackSpace: return keys::Backspace;
    case XK_Tab: return keys::Tab;
    case XK_Return:
    case XK_KP_Enter: return keys::Enter;
    case XK_Escape: return keys::Escape;
    case XK_Prior: return keys::PageUp;
    case XK_Next: return keys::PageDown;
    case XK_End: return keys::End;
    case XK_Home: return keys::Home;
    case XK_Left: return keys::Left;
    case XK_Up: return keys::Up;
    case XK_Right: return keys::Right;
    case XK_Down: return keys::Down;
    case XK_Delete: return keys::Delete;
    default: break;
    }
    if (ks >= XK_a && ks <= XK_z) return int(ks - XK_a) + 'A'; // VK letters are uppercase
    if (ks >= XK_A && ks <= XK_Z) return int(ks - XK_A) + 'A';
    if (ks >= XK_0 && ks <= XK_9) return int(ks - XK_0) + '0';
    return 0;
}

// --------------------------------------------------------------------------
// Window
// --------------------------------------------------------------------------

class X11Window;
void unregisterWindow(X11Window* w);

class X11Window : public NativeWindow {
public:
    X11Window(const WindowDesc& desc, WindowListener* listener) : listener_(listener) {
        X11Globals& x = g();
        const int wpx = std::max(1, int(std::lround(desc.size.w * x.scale)));
        const int hpx = std::max(1, int(std::lround(desc.size.h * x.scale)));
        widthPx_ = wpx;
        heightPx_ = hpx;

        XSetWindowAttributes attrs{};
        attrs.background_pixel = BlackPixel(x.dpy, x.screen);
        attrs.event_mask = ExposureMask | KeyPressMask | KeyReleaseMask |
                           ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                           StructureNotifyMask | LeaveWindowMask | FocusChangeMask;
        window_ = XCreateWindow(x.dpy, RootWindow(x.dpy, x.screen), 0, 0,
                                unsigned(wpx), unsigned(hpx), 0, x.depth, InputOutput,
                                x.visual, CWBackPixel | CWEventMask, &attrs);

        Atom protocols[] = {x.wmDeleteWindow};
        XSetWMProtocols(x.dpy, window_, protocols, 1);
        setTitle(desc.title);

        if (!desc.resizable) {
            XSizeHints* hints = XAllocSizeHints();
            hints->flags = PMinSize | PMaxSize;
            hints->min_width = hints->max_width = wpx;
            hints->min_height = hints->max_height = hpx;
            XSetWMNormalHints(x.dpy, window_, hints);
            XFree(hints);
        }

        if (x.im) {
            ic_ = XCreateIC(x.im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                            XNClientWindow, window_, XNFocusWindow, window_, nullptr);
        }

        gc_ = XCreateGC(x.dpy, window_, 0, nullptr);
        XMapWindow(x.dpy, window_);
        ++x.windowCount;
    }

    ~X11Window() override {
        X11Globals& x = g();
        unregisterWindow(this);
        if (ic_) XDestroyIC(ic_);
        if (gc_) XFreeGC(x.dpy, gc_);
        if (window_) XDestroyWindow(x.dpy, window_);
        XFlush(x.dpy);
    }

    void setTitle(const std::string& title) override {
        X11Globals& x = g();
        XStoreName(x.dpy, window_, title.c_str());
        XChangeProperty(x.dpy, window_, x.netWmName, x.utf8String, 8, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(title.c_str()),
                        int(title.size()));
    }

    Size logicalSize() const override {
        const float s = g().scale;
        return {float(widthPx_) / s, float(heightPx_) / s};
    }

    float scale() const override { return g().scale; }

    void requestRedraw() override { needsPaint_ = true; }

    void close() override { requestClose(); }

    // -- event loop plumbing ------------------------------------------------

    Window handle() const { return window_; }
    bool needsPaint() const { return needsPaint_; }
    XIC ic() const { return ic_; }

    void paintIfNeeded() {
        if (!needsPaint_ || !listener_) return;
        needsPaint_ = false;
        X11Globals& x = g();
        if (widthPx_ <= 0 || heightPx_ <= 0) return;
        backbuffer_.resize(widthPx_, heightPx_);
        listener_->onPaint(backbuffer_, x.scale);

        XImage img{};
        img.width = widthPx_;
        img.height = heightPx_;
        img.xoffset = 0;
        img.format = ZPixmap;
        img.data = reinterpret_cast<char*>(backbuffer_.data());
        img.byte_order = LSBFirst;
        img.bitmap_unit = 32;
        img.bitmap_bit_order = LSBFirst;
        img.bitmap_pad = 32;
        img.depth = x.depth;
        img.bytes_per_line = widthPx_ * 4;
        img.bits_per_pixel = 32;
        img.red_mask = 0x00FF0000;
        img.green_mask = 0x0000FF00;
        img.blue_mask = 0x000000FF;
        XInitImage(&img);
        XPutImage(x.dpy, window_, gc_, &img, 0, 0, 0, 0, unsigned(widthPx_),
                  unsigned(heightPx_));
    }

    void onConfigure(int wpx, int hpx) {
        if (wpx == widthPx_ && hpx == heightPx_) return;
        widthPx_ = wpx;
        heightPx_ = hpx;
        if (listener_) listener_->onResize(logicalSize(), g().scale);
        needsPaint_ = true;
    }

    void dispatchMouse(MouseEventType type, MouseButton button, int px, int py,
                       float wheel = 0) {
        if (!listener_) return;
        const float s = g().scale;
        listener_->onMouseEvent({type, {float(px) / s, float(py) / s}, button, wheel});
    }

    void dispatchLeave() {
        if (listener_)
            listener_->onMouseEvent({MouseEventType::Leave, {}, MouseButton::None, 0});
    }

    void dispatchKey(XKeyEvent& ev, bool down) {
        if (!listener_) return;
        KeySym keysym = 0;
        char buffer[64];
        int len = 0;
        bool haveText = false;

        if (down && ic_) {
            Status status;
            len = Xutf8LookupString(ic_, &ev, buffer, sizeof(buffer) - 1, &keysym, &status);
            haveText = (status == XLookupChars || status == XLookupBoth);
        } else {
            len = XLookupString(&ev, buffer, sizeof(buffer) - 1, &keysym, nullptr);
            haveText = down && len > 0;
        }

        const int vk = keysymToKeyCode(keysym);
        KeyEvent ke{down, vk, 0, false, false, false};
        ke.shift = (ev.state & ShiftMask) != 0;
        ke.ctrl = (ev.state & ControlMask) != 0;
        ke.alt = (ev.state & Mod1Mask) != 0;

        // Mirror Win32: deliver the key-code event, then character event(s).
        if (vk != 0) listener_->onKeyEvent(ke);

        if (down && haveText && !ke.ctrl && len > 0) {
            buffer[len] = '\0';
            for (char32_t cp : decodeUtf8(std::string(buffer, std::size_t(len)))) {
                if (cp == 0) continue;
                KeyEvent ce{true, 0, cp, ke.shift, ke.ctrl, ke.alt};
                listener_->onKeyEvent(ce);
            }
        }
    }

    void requestClose() {
        if (!listener_ || listener_->onCloseRequest()) destroyNow();
    }

    void destroyNow() {
        X11Globals& x = g();
        if (window_) {
            XDestroyWindow(x.dpy, window_);
            window_ = 0;
            if (listener_) listener_->onWindowDestroyed();
            if (--x.windowCount <= 0) x.quit = true;
        }
    }

    bool alive() const { return window_ != 0; }

private:
    WindowListener* listener_ = nullptr;
    Window window_ = 0;
    GC gc_ = nullptr;
    XIC ic_ = nullptr;
    Bitmap backbuffer_;
    int widthPx_ = 0;
    int heightPx_ = 0;
    bool needsPaint_ = true;
};

// All live windows, so the event loop can route XEvents by their Window id.
std::vector<X11Window*>& windows() {
    static std::vector<X11Window*> list;
    return list;
}

X11Window* findWindow(Window w) {
    for (X11Window* win : windows())
        if (win->handle() == w) return win;
    return nullptr;
}

void unregisterWindow(X11Window* w) {
    std::erase(windows(), w);
}

MouseButton buttonFromX(unsigned int button) {
    switch (button) {
    case Button1: return MouseButton::Left;
    case Button2: return MouseButton::Middle;
    case Button3: return MouseButton::Right;
    case 8: return MouseButton::X1;  // "back" thumb button
    case 9: return MouseButton::X2;  // "forward" thumb button
    default: return MouseButton::None;
    }
}

void handleEvent(XEvent& ev) {
    X11Globals& x = g();
    X11Window* win = findWindow(ev.xany.window);
    if (!win) return;

    switch (ev.type) {
    case Expose:
        if (ev.xexpose.count == 0) win->requestRedraw();
        break;
    case ConfigureNotify:
        win->onConfigure(ev.xconfigure.width, ev.xconfigure.height);
        break;
    case ButtonPress: {
        const unsigned int b = ev.xbutton.button;
        if (b == Button4 || b == Button5) {
            win->dispatchMouse(MouseEventType::Wheel, MouseButton::None, ev.xbutton.x,
                               ev.xbutton.y, b == Button4 ? 1.0f : -1.0f);
        } else {
            win->dispatchMouse(MouseEventType::Down, buttonFromX(b), ev.xbutton.x,
                               ev.xbutton.y);
        }
        break;
    }
    case ButtonRelease: {
        const unsigned int b = ev.xbutton.button;
        if (b != Button4 && b != Button5)
            win->dispatchMouse(MouseEventType::Up, buttonFromX(b), ev.xbutton.x,
                               ev.xbutton.y);
        break;
    }
    case MotionNotify:
        win->dispatchMouse(MouseEventType::Move, MouseButton::None, ev.xmotion.x,
                           ev.xmotion.y);
        break;
    case LeaveNotify:
        win->dispatchLeave();
        break;
    case KeyPress:
        win->dispatchKey(ev.xkey, true);
        break;
    case KeyRelease: {
        // Collapse X11 auto-repeat (Release immediately followed by an
        // identical Press) so held keys don't emit spurious up events.
        if (XPending(x.dpy)) {
            XEvent next;
            XPeekEvent(x.dpy, &next);
            if (next.type == KeyPress && next.xkey.time == ev.xkey.time &&
                next.xkey.keycode == ev.xkey.keycode) {
                break;
            }
        }
        win->dispatchKey(ev.xkey, false);
        break;
    }
    case ClientMessage:
        if (Atom(ev.xclient.data.l[0]) == x.wmDeleteWindow) win->requestClose();
        break;
    default:
        break;
    }
}

} // namespace

std::unique_ptr<NativeWindow> createWindow(const WindowDesc& desc, WindowListener* listener) {
    ensureDisplay();
    async::detail::ensureDispatcher();
    auto win = std::make_unique<X11Window>(desc, listener);
    windows().push_back(win.get());
    return win;
}

int runLoop() {
    X11Globals& x = g();
    ensureDisplay();
    const int xfd = ConnectionNumber(x.dpy);

    while (!x.quit) {
        // Drain all pending X events.
        while (XPending(x.dpy)) {
            XEvent ev;
            XNextEvent(x.dpy, &ev);
            if (XFilterEvent(&ev, kXNone)) continue; // input method consumed it
            handleEvent(ev);
        }
        if (x.quit) break;

        // Run queued main-thread tasks + due timers, and coalesce a repaint.
        const int timerMs = async::detail::pump();
        for (X11Window* w : windows()) w->paintIfNeeded();
        XFlush(x.dpy);
        if (x.quit) break;

        struct pollfd fds[2];
        fds[0].fd = xfd;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        fds[1].fd = async::detail::dispatchFd();
        fds[1].events = POLLIN;
        fds[1].revents = 0;

        // If a paint is still pending (e.g. requested from a task), don't block.
        bool pendingPaint = false;
        for (X11Window* w : windows()) pendingPaint |= w->needsPaint();
        int timeout = pendingPaint ? 0 : timerMs;
        poll(fds, 2, timeout);
    }
    return x.exitCode;
}

void quit(int exitCode) {
    g().quit = true;
    g().exitCode = exitCode;
}

FontBackend& fontBackend() {
    static FreeTypeBackend backend;
    return backend;
}

std::string iconFontFamily() {
    // No Segoe MDL2 on Linux; nerd-font builds ship compatible glyph ranges.
    return "Symbols Nerd Font";
}

// Image decoding is not wired up on Linux yet (no libpng/libjpeg dependency);
// callers treat nullopt as "no image", so widgets degrade gracefully.
std::optional<Bitmap> loadImage(const std::string&) {
    return std::nullopt;
}

std::optional<Bitmap> decodeImage(const void*, std::size_t) {
    return std::nullopt;
}

} // namespace yopp::platform
