# yopp architecture

## Layering

```
┌────────────────────────────────────────────────────┐
│ app        App, AppConfig, run<T>()                │  your code subclasses App
├────────────────────────────────────────────────────┤
│ ui         View, ViewNode, widgets, layout engine  │  declarative tree, rebuilt
│                                                    │  from body() on invalidate()
├──────────────────────────┬─────────────────────────┤
│ graphics                 │ platform                │
│ Canvas (software raster) │ NativeWindow, event     │
│ Bitmap, FontSpec         │ loop, FontBackend       │
├──────────────────────────┴─────────────────────────┤
│ core       geometry, color, events (header-only)   │
└────────────────────────────────────────────────────┘
```

Only `src/platform/<os>/` contains OS-specific code. Everything above the
platform layer is shared by all targets, which is what makes the UI
pixel-identical across platforms.

## Frame lifecycle

1. App state changes → user code calls `App::invalidate()`.
2. `UiHost` (src/app/app.cpp) marks the tree dirty and asks the window for a
   redraw.
3. On the platform's paint callback, `UiHost`:
   - rebuilds the tree by calling `App::body()` (only if dirty),
   - lays it out (`Constraints` down, `Size` up, parents position children),
   - re-applies hover to the fresh tree using the last mouse position,
   - paints the tree into the window's `Bitmap` through `Canvas`.
4. The platform backend presents the bitmap (Win32: `StretchDIBits`).

Input flows the other way: native events → logical-coordinate `MouseEvent` →
`UiHost` hit-tests the tree → interactive nodes get hover/press/activate.

## DPI model

All UI code works in logical pixels. The platform reports a `scale` per window
(e.g. 1.5 at 150%); `Canvas` multiplies coordinates and font sizes at raster
time, and text is *measured* at device resolution during layout (via
`LayoutContext`) so metrics stay consistent with what gets drawn.

## Text

Owner-drawn frameworks still delegate glyph rasterization to the platform —
that is where fonts, hinting, and (eventually) shaping live:

- `FontBackend` (include/yopp/graphics/font.hpp) turns a UTF-8 string plus
  `FontSpec` into a **subpixel coverage mask** (`TextRaster`: one 0xRRGGBB
  value per pixel, each channel the coverage of that LCD subpixel) and
  provides metrics.
- Windows implements it with GDI ClearType (white-on-black rasterization,
  channels read back as coverage). macOS/iOS would use CoreText;
  Linux/Android FreeType with LCD filtering.
- `Canvas::drawText` blends each display channel independently — the same
  compositing native apps get, which is what makes text look full and crisp
  instead of thin grayscale AA. The renderer itself stays platform-neutral.

## Widget state across rebuilds

The tree is rebuilt from scratch on every `invalidate()`, so state that must
survive a rebuild — keyboard focus, text carets, scroll offsets — lives in
`ui::StateRegistry` (owned by `UiHost`), keyed by stable widget keys.
Keys are auto-assigned in build order (`"textfield#0"`, …); widgets that
appear conditionally should pass an explicit `.key("...")`. This is the same
ID model immediate-mode UIs use, chosen over Flutter-style element
reconciliation because it keeps rebuilds trivially simple.

## Services

Everything an application needs beyond widgets lives in per-domain modules
with one implementation file per OS:

| Module   | API                                   | Win32 impl                       | macOS / Linux plan        |
| -------- | ------------------------------------- | -------------------------------- | ------------------------- |
| `net`    | `fetch` (async), `fetchSync`          | WinHTTP (win32_http.cpp)         | NSURLSession / libcurl    |
| `async`  | `postToMainThread`, timers            | message-only window + `SetTimer` | CFRunLoop / eventfd       |
| `device` | battery, displays, clipboard, shell   | user32/shell32 (win32_services)  | IOKit+NSPasteboard / D-Bus|
| `secure` | secrets, `InstanceLock`               | Credential Manager, named mutex  | Keychain / libsecret      |
| `fs`     | appData/documents/temp/home paths     | Known Folders                    | NSSearchPath / XDG        |

Threading rule: `net::fetch` completes on a worker thread and hops back via
`async::postToMainThread`, so user callbacks always run on the UI thread and
may touch app state and call `invalidate()` directly.

## Porting guide — adding a platform backend

Implement `include/yopp/platform/platform.hpp` plus the service headers in
translation units under `src/platform/<os>/`, then add them to the CMake
platform chain. The windowing contract:

| To implement            | Win32 reference (win32_platform.cpp)        |
| ----------------------- | ------------------------------------------- |
| `createWindow()`        | `CreateWindowExW` + backbuffer `Bitmap`     |
| paint → present         | `WM_PAINT` → listener → `StretchDIBits`     |
| mouse/key → listener    | `WM_MOUSE*`, `WM_KEY*` (logical coords!)    |
| resize + DPI            | `WM_SIZE`, `WM_DPICHANGED`, `GetDpiForWindow` |
| `runLoop()` / `quit()`  | `GetMessage` pump / `PostQuitMessage`       |
| `FontBackend`           | GDI `TextOut` into a DIB, read coverage     |

Key codes: backends translate native keys to the `yopp::keys` constants in
core/event.hpp (they match Win32 VK codes by definition).

Sketches per target:

- **macOS**: `NSApplication` + `NSWindow`; present the bitmap via
  `CGImage`/`CALayer.contents`; CoreText for `FontBackend`; scale from
  `backingScaleFactor`. (~one Objective-C++ file.)
- **Linux**: XCB or Wayland (`wl_shm` buffer) for the window;
  FreeType for `FontBackend`; scale from output scale / Xft.dpi.
- **Android**: `ANativeWindow_lock` gives you exactly the `Bitmap` model;
  input from `AInputQueue`; FreeType for text; touch maps to the existing
  Down/Move/Up mouse events until a gesture layer exists.
- **iOS**: `CADisplayLink` + layer contents, CoreText, touch as above.

## Design decisions and their reasons

- **Owner-drawn, software-first.** A CPU rasterizer works everywhere with zero
  dependencies and makes the first port of a new platform tiny. `Canvas` is a
  narrow call surface (fill/stroke/text) precisely so a GPU implementation can
  replace it without touching the ui layer.
- **Rebuild-the-world updates.** `body()` re-describes the whole UI; there is
  no diffing yet. Trees are shallow and nodes are cheap, so this is fine well
  past 10⁴ nodes. If profiling ever says otherwise, reconciliation slots into
  `UiHost::ensureTree()` without changing the public API.
- **Views are shared_ptr handles.** `View` copies are pointer copies, which is
  what lets widget expressions (`VStack{...}.spacing(8)`) compose without
  lifetime headaches. Modifier methods mutate the freshly-built node — safe
  because trees are built, used, and discarded within one frame cycle.
- **Single window, single thread (for now).** The listener/window split
  already supports multiple windows; `runApp` just doesn't expose it yet.

## Known v0.2 limitations

- Single-line text only (no wrapping, selection, or IME yet).
- No Tab focus traversal; focus is mouse-driven.
- `Canvas` has no path/arbitrary-line API — rects, rounded rects, clips, text.
- One window per app via the public API.
- `ScrollView` is vertical-only and wheel-driven (no thumb dragging yet).
