# yopp — research & roadmap

Where yopp is headed and why. This is the thinking behind the task list; the
concrete API lives in GUIDE.md / AGENTS.md.

## 1. Text rendering (done — see graphics/canvas.cpp)

The pain: naive sRGB alpha blending makes antialiased glyphs look thin and
ragged on dark backgrounds (bytes are gamma-encoded, so `src*a + dst*(1-a)`
under-weights partial coverage). Fixes shipped:

- **Gamma-correct compositing** — coverage is blended in linear light via
  sRGB⇄linear lookup tables, so stems keep correct weight on any background.
- **Contrast control** (`textRenderOptions().contrast`, default 1.35) — a
  power curve on coverage that fattens stems, matching ClearType's look.
- **Subpixel/grayscale toggle** — subpixel (LCD) by default for crispness;
  grayscale for panels where RGB-stripe fringing is wrong.

Future: per-glyph atlas caching (we already cache per-run rasters), HarfBuzz
shaping for complex scripts, and a rotation-aware AA mode.

## 2. Rendering: CPU now, GPU next

**Today**: a software rasterizer (SDF rounded rects, gamma-correct text,
bilinear image blits, clip stack). It has zero dependencies, is pixel-identical
across platforms, and is fast enough for typical UIs (thousands of nodes at
60fps). This is the reference and the mobile/embedded fallback.

**GPU path (shipped on Windows)**: `Canvas` is now an interface with two
implementations:
- `SoftwareCanvas` — reference + fallback (default).
- `GpuCanvas` — **Direct2D + DirectWrite** on Windows, rendering into the
  window's DC via `ID2D1DCRenderTarget` (hardware-accelerated shapes, text,
  images, clips). Same call surface, so the UI layer is untouched.

Pick per app via `AppConfig::renderer` (`Auto|Software|Gpu`); `Auto`/`Gpu` use
the GPU when available and fall back to software otherwise. Default is
`Software` for now because GPU text is measured by DirectWrite while layout
still measures via GDI — self-consistent per mode, but a ~1px metric drift
between modes. Unifying measurement (one text-metrics source feeding both
layout and both canvases) is the follow-up. Metal (macOS) / Vulkan (Linux)
`GpuCanvas` implementations slot in behind the same interface.

Why not GPU-first: the software path already meets the perf bar for forms and
dashboards, and it's the thing that makes new-platform ports tiny. GPU matters
for large scrolling surfaces, blur/shadow effects, and high-refresh animation —
so it's a performance tier, not a prerequisite.

## 3. Terminal apps (implementing now)

The Termius-style reference the project keeps pointing at is fundamentally a
**terminal emulator**. To let yopp build those, three pieces:

- **PTY** (`term::Pty`) — spawn a child process attached to a pseudo-terminal.
  Windows: ConPTY (`CreatePseudoConsole` + `STARTUPINFOEX`). Unix: `forkpty`.
  Output is pumped on a reader thread and delivered on the UI thread.
- **VT/ANSI parser + screen model** (`term::Screen`) — a grid of styled cells
  (fg/bg/bold/underline/inverse), a cursor, and scrollback. Handles the common
  CSI/SGR/erase/cursor sequences that cmd, PowerShell, bash, vim, etc. emit.
- **`TerminalView` widget** — monospace cell-grid rendering, keyboard input
  translated to VT sequences (arrows→`ESC[A`…, Ctrl+C→`0x03`, …), wheel
  scrollback, and auto-resize (recompute cols/rows → `ResizePseudoConsole`).

With these, an SSH client, a build-log viewer, an embedded shell panel, or a
full Termius-like app become straightforward yopp apps. (SSH transport itself
is out of scope for the core — pair the terminal with libssh2 or spawn `ssh`.)

## 4. Capability roadmap (prioritized)

Shipped: widgets, CSS-grade layout, navigation/overlays/menus/tooltips/toasts,
multi-window, virtualized lists, animation, images, dialogs, tray, secure
storage, async HTTP, gamma-correct text.

Next, in order:
1. **Terminal support** (PTY + VT + TerminalView) — in progress.
2. **GPU canvas** (D3D11) behind the Canvas interface.
3. **Linux backend** (X11/XCB + FreeType/fontconfig + libcurl + libsecret) —
   dispatch layer already written (`src/platform/linux/linux_dispatch.cpp`).
4. **macOS backend** (Cocoa + CoreText + NSURLSession + Keychain).
5. **Rich text / markdown view**, **table/data-grid widget**, **charts**.
6. **Accessibility providers** (UIA / AX / AT-SPI) on top of the focus model.
7. **Video/media**, **WebView embed** (optional, host-provided).

## 5. Non-goals (deliberately)

- No bundled web engine — the whole point is native, small binaries.
- No scripting runtime — apps are C++.
- No global retained scene mutation — the rebuild-from-state model stays; GPU
  batching happens under it, not by changing the programming model.
