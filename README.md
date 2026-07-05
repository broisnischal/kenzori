# yopp

A cross-platform, owner-drawn, declarative **application framework** for
C++20 — built from the core up, no dependencies beyond the OS.

```sh
yopp new todo && cd todo && yopp dev
```

One tool, zero config — like bun, for native apps: `yopp new` scaffolds a
project in milliseconds, `yopp dev` builds it, runs it, and rebuilds +
restarts the app every time you save (~1.3s per cycle), and `yopp build`
ships a single static exe into `dist/`.

Like Flutter or Qt Quick, yopp draws every pixel itself, so your UI is
pixel-identical on every platform. Unlike webview-based stacks (Electron,
Tauri), a yopp app is a single small native binary: no bundled browser, no
JS runtime, no IPC bridge — the counter example is one ~2 MB static exe that
idles at a few MB of RAM. The OS only has to provide a window, input events,
glyph rasterization, and native service APIs — a deliberately tiny contract
that makes desktop *and* mobile ports realistic.

```cpp
#include <yopp/yopp.hpp>
#include <format>

using namespace yopp;

struct CounterApp : App {
    int count = 0;

    View body() override {
        return Center(
            VStack{
                Text(std::format("{}", count)).fontSize(64).bold(),
                HStack{
                    Button("−", [this] { count--; invalidate(); }),
                    Button("+", [this] { count++; invalidate(); }),
                }.spacing(10),
            }.spacing(18)
        );
    }
};

int main() {
    return run<CounterApp>({.title = "Counter", .size = {520, 440}});
}
```

`body()` describes the whole UI from your app state. Call `invalidate()` after
mutating state; the framework rebuilds the view tree, lays it out, and repaints.

## Beyond UI: application services

Real apps need more than widgets. Each service is a small cross-platform API
implemented per-OS with native facilities:

```cpp
// Async HTTPS — callback runs on the UI thread, so touching state is safe.
net::fetch("https://api.example.com/user", [this](net::HttpResponse r) {
    if (r.ok()) userJson = r.body;
    invalidate();
});

// Device & hardware
auto battery = device::battery();        // percent, charging
auto info    = device::systemInfo();     // OS, RAM, cores, machine, user
auto screens = device::displays();       // bounds + DPI scale per monitor
device::setClipboardText("hello");
device::openUrl("https://example.com");

// Secrets in the OS credential vault (Credential Manager / Keychain / libsecret)
secure::storeSecret("com.example.app", "api-token", token);
auto token = secure::loadSecret("com.example.app", "api-token");

// Single-instance locking
secure::InstanceLock lock("com.example.app");
if (!lock.acquired()) return 0;

// Standard paths + main-thread dispatch / timers
auto dir = fs::appDataDir("MyApp");
async::postToMainThread([...]{ ... });
async::setInterval(std::chrono::seconds(1), [...]{ ... });
```

## Documentation

- **[User guide](docs/GUIDE.md)** — setup, first app, widget catalog, icons,
  networking, secrets, custom widgets.
- **[Agent reference](docs/AGENTS.md)** — terse, complete API reference for
  AI agents building yopp apps (`yopp new` also drops an AGENTS.md into every
  scaffolded project).
- **[Architecture](docs/ARCHITECTURE.md)** — internals, frame lifecycle,
  porting guide for new platforms.

## The yopp CLI

Build the repo once, then use `build/tools/yopp.exe` (put it on your PATH):

| Command | What it does |
| ------- | ------------ |
| `yopp new <name>` | scaffold a ready-to-run app (main.cpp + CMakeLists) |
| `yopp dev` | build, run, **watch**: rebuild + restart the app on every save |
| `yopp run` | build (debug) and run once |
| `yopp build` | release build → `dist/<name>.exe` (single static binary) |
| `yopp clean` | remove build artifacts |
| `yopp doctor` | verify cmake/ninja/compiler/framework are all in place |

The CLI finds the framework relative to its own location (override with
`YOPP_HOME`), so scaffolded projects need zero configuration.

## Building the framework itself

Requires CMake ≥ 3.20, Ninja (or any generator), and a C++20 compiler
(GCC 11+, Clang 13+, MSVC 19.29+).

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
build/examples/devices.exe   # full showcase: HTTP, hardware, secrets, widgets
build/examples/conduish.exe  # real-world sign-in screen
```

## What exists today (v0.5)

- **Widgets**: `Text` (word wrap), `Button`, `TextField` (selection, clipboard,
  password), `TextArea` (multi-line, soft-wrap), `Checkbox`, `Switch`, `Radio`,
  `Select`, `Slider`, `ProgressBar`, `Image` (OS-codec decoding), `Icon`
  (Fluent glyphs), `ScrollView`, `ListView` (virtualized — 100k rows), stacks,
  `Spacer`, `Center`
- **App shell**: animated navigation stack (back via Alt+Left / mouse button),
  modal overlays + dialogs, anchored popups & context menus, hover tooltips,
  toasts, multiple windows, runtime theming
- **Layout**: CSS-grade — flex stacks with `align`/`justify`
  (space-between/around/evenly, stretch), `Grid` with `fr/px/auto` tracks,
  `Wrap`, `ZStack` layering, `offset`/`minSize`/`maxSize`
- **Input & a11y**: full mouse (drag-select, wheel, back buttons, right-click),
  Tab focus traversal with focus rings, Enter/Space activation, IME/CJK text
  input, text-editing shortcuts (Ctrl+A/C/X/V, Shift+arrows); drag-and-drop
- **Animation**: `anim::Value` with easing on a 60 fps ticker; screen
  transitions and implicit hover fades
- **Rendering**: software rasterizer — antialiased rounded rects, alpha
  blending, clip stack, bilinear image blits, ClearType subpixel text;
  per-monitor DPI aware
- **Native integration**: `dialogs` (file open/save/folder), `tray` (icon +
  menu + notifications), `net` (async HTTPS), `device`, `secure`, `fs`, `async`
- **Terminal**: `term` — ConPTY-backed pseudo-terminal, ANSI/VT parser, and a
  `TerminalView` widget, so you can embed a live shell or build a terminal app
  (see `examples/terminal`)
- **Text**: gamma-correct, contrast-tuned subpixel rendering (crisp on dark UIs)
- **Rendering**: software rasterizer (default, pixel-identical everywhere) **or**
  a hardware-accelerated Direct2D/DirectWrite GPU canvas — same `Canvas`
  interface, pick per app via `AppConfig::renderer` (`examples/gpu`)
- **Platforms**: Windows (Win32). Linux/macOS backends are the next milestone
  (the platform contract is small and documented).
- **Platforms**: Windows (Win32 + GDI + WinHTTP + Credential Manager). The
  platform contract is small and documented — see the porting guide in
  [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Roadmap

- macOS (Cocoa/CoreText/NSURLSession) and Linux (X11/Wayland + FreeType +
  libcurl) backends
- GPU canvas (D3D11/Metal/Vulkan) behind the existing `Canvas` call surface
- Text selection, multi-line editing, IME; Tab focus traversal
- Animation timeline; image decoding and an `Image` widget
- WebSockets; file dialogs; tray icons and notifications
- Android/iOS backends (touch, lifecycle)
- Accessibility bridge (UIA / AX / AT-SPI)

## Layout of the source tree

```
include/yopp/
  core/       geometry, color, events            (no dependencies)
  graphics/   Bitmap, Canvas, fonts              (depends on core)
  platform/   the OS window/input/text contract  (depends on core+graphics)
  ui/         View tree, widgets, layout, state  (depends on graphics)
  app/        App base class + run()             (ties everything together)
  net/ device/ secure/ fs/ async/                (service APIs, per-OS impls)
src/
  platform/win32/   the only OS-specific code in the repo
examples/
  hello/      smallest possible app
  counter/    state, stacks, modifiers
  devices/    HTTP, hardware APIs, clipboard, secrets, all widgets
```
