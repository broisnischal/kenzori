# yopp — reference for AI agents building applications

yopp is a cross-platform, owner-drawn, declarative C++20 application
framework (Windows today; the API is platform-neutral). One include:
`#include <yopp/yopp.hpp>`. Everything below lives in `namespace yopp`.

## Project setup

```cmake
cmake_minimum_required(VERSION 3.20)
project(myapp LANGUAGES CXX)
set(YOPP_DIR "<path-to-yopp>" CACHE PATH "")
set(YOPP_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(YOPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
add_subdirectory(${YOPP_DIR} yopp-framework)
add_executable(myapp main.cpp)
target_link_libraries(myapp PRIVATE yopp)
```

Or use the CLI: `yopp new myapp && cd myapp && yopp dev` (dev = build + run +
rebuild-and-restart on save). `yopp build` → `dist/myapp.exe`.

## Application model (memorize this)

```cpp
struct MyApp : App {
    int count = 0;                       // ALL state lives in the App subclass
    View body() override {               // describes the ENTIRE UI from state
        return Center(VStack{
            Text(std::format("{}", count)).fontSize(40).bold(),
            Button("+", [this]{ count++; invalidate(); }),   // mutate → invalidate()
        }.spacing(12));
    }
};
int main() { return run<MyApp>({.title = "My App", .size = {800, 600}}); }
```

Rules:
1. Widgets are **controlled**: they show the value you pass and report edits
   via callbacks. Callbacks mutate App state then call `invalidate()`.
2. `body()` is re-run after every `invalidate()`; never cache Views.
3. Everything UI runs on one thread. Background work returns via
   `async::postToMainThread`; `net::fetch` already does this for you.
4. Stateful widgets that appear **conditionally** need a stable
   `.key("name")` so focus/caret/scroll survive rebuilds.

## Widgets (constructor → own modifiers)

```cpp
Text("s")                 .fontSize(f) .bold() .italic() .font(fam) .color(c) .wrap()
Button("s", fn)           .tint(c) .textColor(c) .fontSize(f) .cornerRadius(r)
TextField(val, onChange)  .placeholder(s) .width(w) .fontSize(f) .password() .onSubmit(fn) .key(s)
TextArea(val, onChange)   .placeholder(s) .width(w) .rows(n) .key(s)      // multi-line
Checkbox("s", on, fn)     // fn(bool)
Switch(on, fn)            // fn(bool)
Radio("s", selected, fn)  // group state in App: Radio("A", v==0, [this]{v=0;invalidate();})
Select(options, idx, fn)  .width(w) .placeholder(s)   // vector<string>, fn(int); popup via overlay
Slider(v01, fn)           .width(w)                    // fn(float 0..1)
ProgressBar(v01)          .width(w)
Icon(icons::Search)       .size(px) .color(c)          // ~45 Fluent glyphs in yopp::icons
Image("path.png")         .size(w,h) .cornerRadius(r) .fit(ImageFit::Cover|Contain|Fill) .opacity(o)
ScrollView(child)         // vertical; wheel + PageUp/Down + draggable scrollbar
ListView(count, buildRow) .itemHeight(h)   // virtualized — only visible rows built
Spacer(flex = 1)          // fills stack main axis
Center(child)             // fills offered space, centers child
```

Buttons/Checkbox/Switch/Radio/Slider/Select are Tab-focusable and activate on
Enter/Space; a focus ring shows only for keyboard focus.

## Layout (CSS mental model)

```cpp
VStack{a, b}   // flex column   .spacing(g) .align(Alignment) .justify(Justify)
HStack{a, b}   // flex row      (same modifiers)
// Alignment (align-items): Start | Center(default) | End | Stretch
// Justify (justify-content): Start | Center | End | SpaceBetween | SpaceAround | SpaceEvenly
view.flexible(2)          // flex-grow: 2
Grid{a,b,c,d}.columns(3).gap(12).align(Alignment::Stretch)
Grid{...}.columns({GridTrack::px(120), GridTrack::fr(1), GridTrack::fr(2)})  // grid-template-columns
Wrap{chips...}.spacing(8).runSpacing(8)        // flex-wrap
ZStack{base, badge.offset(96, -40)}            // layering; .align(h, v)
```

Universal modifiers (apply inside-out, order matters):

```cpp
.padding(all) / .padding(h, v) / .padding(EdgeInsets)
.background(color, cornerRadius) .border(color, thickness, radius)
.frame(w, h) .minSize(w, h) .maxSize(w, h) .offset(dx, dy)
.onTap(fn)      // make anything clickable; nested interactive children win
```

Constraint model: parents pass max sizes down, children return sizes up.
`frame(320)` fixes width; a bare `Text` sizes to its content; `ScrollView`
gives its child unbounded height.

## App shell

```cpp
push([this]{ return detailScreen(); });   // animated; back = pop(), Alt+Left, mouse back btn
pop(); canPop();
showOverlay([this]{ return dialogView; }); dismissOverlay();  // modal + scrim; Esc/scrim-click closes
showPopup(pos, [this]{ return Menu({{"Copy", fn}, {"Delete", fn}}); }); // anchored, no scrim
showToast("Saved!");                       // transient bottom pill
openWindow(std::make_unique<OtherApp>(), {.title="..."});  // extra top-level window (own App)
quit();
```

View-level: `.onContextMenu([this](Point p){ showPopup(p, ...); })`,
`.tooltip("text")`. Override `App::onFilesDropped(paths, pos)` for drag-drop.

## Native integration

```cpp
dialogs::openFile({{"Images","*.png;*.jpg"}}); dialogs::openFiles(...);
dialogs::saveFile("name.txt", filters); dialogs::pickFolder();   // std::optional / vector
tray::show("tooltip", onClick, {{"Item", fn}}); tray::notify("Title", "msg"); tray::remove();
```

## Terminal apps

```cpp
// A live shell: ConPTY + ANSI parser + monospace grid.
auto shell = term::startShell("cmd.exe", 100, 30);   // keep this alive (App member)
shell->pty->onOutput = [this](std::string d){ shell->screen->feed(d); invalidate(); };
// In body(): render + wire input/resize back to the PTY.
term::TerminalView(shell->screen,
    [this](std::string in){ shell->pty->write(in); },       // keystrokes -> shell
    [this](int c,int r){ shell->pty->resize(c,r); })         // grid resized
  .fontSize(14).font("Consolas").flexible(1);
```

Handles SGR colors, cursor moves, erase, scrollback (wheel), and translates
arrows/Enter/Ctrl-keys to VT sequences. Pair with libssh2 / an `ssh` child
process to build an SSH client (Termius-style).

Theming (mutable globals, set before run() or anytime + invalidate()):
`ui::theme::{windowBackground, text, textDim, accent, surface, outline}`.

Animation: keep `anim::Value v{0};` in App state, sample in body()
(`ProgressBar(v)`), start with
`v.animateTo(1.0f, std::chrono::milliseconds(600), anim::Easing::EaseInOut)`.

## Services

```cpp
net::fetch("https://...", [this](net::HttpResponse r){ if (r.ok()) {...} invalidate(); });
net::HttpRequest{.method="POST", .url=..., .headers={{"Content-Type","application/json"}}, .body=...};
secure::storeSecret(service, account, secret); secure::loadSecret(...); secure::deleteSecret(...);
secure::InstanceLock lock("com.example.app"); // single instance
device::battery() / systemInfo() / displays() / clipboardText() / setClipboardText(s) / openUrl(s) / beep()
fs::appDataDir("MyApp") / documentsDir() / tempDir() / homeDir() / executablePath()
async::postToMainThread(fn); async::setInterval(ms, fn) → id; async::setTimeout(ms, fn); async::clearTimer(id)
```

## Pitfalls (agents get these wrong)

- Forgetting `invalidate()` after mutating state — UI silently stays stale.
- Calling `net::fetchSync` on the UI thread — freezes the app; use `net::fetch`.
- Reusing a View object across body() calls — always construct fresh.
- Widget-specific modifiers must come before generic ones:
  `Text("x").fontSize(20).padding(8)` ✓ (padding returns plain `View`).
- `VStack{...}` literals need braces; from a runtime list use
  `VStack(std::vector<ui::View>)`.
- Conditional UI: build a `std::vector<ui::View>` and `push_back`
  conditionally, then wrap in `VStack(vec)`.
- Colors: `Color::rgb(0x1E90FF)`, `.withAlpha(a)`, `.lighten(f)`, `.darken(f)`.
- Sizes are logical pixels; never multiply by DPI scale.

## Verifying your work

Build and run, then screenshot the window (PrintWindow) and inspect it;
synthesize input with PostMessage (WM_LBUTTONDOWN/UP, WM_CHAR) to test flows.
A build that compiles is not a verified UI.
