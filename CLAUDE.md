# CLAUDE.md — working on the yopp framework

yopp is a cross-platform, owner-drawn, declarative C++20 UI/application
framework. This file is for agents **developing the framework itself**.
For building apps *with* yopp, read `docs/AGENTS.md` instead.

## Build & verify

```powershell
# Toolchain (scoop GCC/CMake/Ninja) is NOT on the harness PATH — prepend it:
$env:Path = "$HOME\scoop\apps\gcc\current\bin;$HOME\scoop\shims;$env:Path"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build build
```

- Zero warnings is the bar (`-Wall -Wextra`).
- **Always verify visually**: launch an example, screenshot via PrintWindow,
  synthesize clicks/keys via PostMessage, screenshot again. Compiling ≠ working.
- Linking fails with "Permission denied" when an example is still running —
  stop the process first. NEVER `Stop-Process -Name conduish` blindly: the
  user runs their own app with that name; filter by window title
  ("Conduish v0.1.0").
- Examples: hello, counter, devices (services), conduish (real-world sign-in),
  gallery (image/textarea/animation/toast), layouts (flex/grid/wrap/zstack).

## Architecture (strict layering — never violate)

```
core (geometry/color/events, header-only, no deps)
 └ graphics (Bitmap, Canvas software rasterizer, FontSpec/TextRaster)
    └ platform (the OS contract: platform.hpp + font.hpp interfaces)
       └ ui (View/ViewNode tree, widgets, layout, StateRegistry, animation)
          └ app (App, UiHost runtime, run())
services: net / device / secure / fs / async — headers in include/yopp/<mod>,
          one impl file per OS under src/platform/win32/
```

Only `src/platform/win32/` may contain OS-specific code. Porting = implement
platform.hpp + FontBackend + the service headers on another OS (guide in
docs/ARCHITECTURE.md).

## Key invariants

- The view tree is REBUILT from `App::body()` on every `invalidate()`.
  Persistent widget state (focus, caret, selection anchor, scroll) lives in
  `ui::StateRegistry`, keyed by build-order auto keys ("textfield#0") or
  explicit `.key()`. Never store cross-rebuild state in ViewNodes.
- Layout: constraints down (`Constraints`), sizes up; `performLayout` clamps
  the returned size. `kUnbounded` (1e9) = infinite; check with `isBounded()`.
- All coordinates are logical pixels; Canvas multiplies by `scale` at raster
  time. Text is measured at device size via `LayoutContext` (never measure at
  logical size — 150% DPI would drift).
- Text rendering is ClearType subpixel: `TextRaster.coverage` is 0xRRGGBB
  per-channel coverage; `Canvas::drawText` blends R/G/B independently.
- Hit testing: `hitTest(local, HitKind)` — Interactive / Focusable / Wheel.
  Deepest match wins; containers translate coordinates.
- `net::fetch` completes on a worker thread and hops back via
  `async::postToMainThread`; user callbacks always run on the UI thread.

## Adding a widget (checklist)

1. Node class in src/ui/widgets.cpp (anon namespace): subclass `ViewNode`,
   implement `layout()` + `paint()`; interaction via `interactive()/
   setHovered/setPressed/activate/onPointer/onKey/focusable/wantsWheel`.
2. Public wrapper class in include/yopp/ui/widgets.hpp deriving `View`;
   modifier methods mutate the node via `as<Node>(node_)` and return a copy.
3. Stateful across rebuilds? Bind a registry key in the node ctor
   (see TextFieldNode) and store state in StateRegistry.
4. Export in include/yopp/yopp.hpp (`using ui::X;`).
5. Document in docs/GUIDE.md (catalog table) AND docs/AGENTS.md.
6. Exercise it in an example; verify with a screenshot.

## Docs map

- README.md — pitch + feature list + CLI table (keep versioned "What exists")
- docs/GUIDE.md — human tutorial + API catalog
- docs/AGENTS.md — terse complete API reference for AI app-builders
- docs/ARCHITECTURE.md — internals, frame lifecycle, porting guide
- tools/cli — the `yopp` CLI (new/dev/run/build/clean/doctor); scaffold
  templates are inline C++ string constants in tools/cli/main.cpp
