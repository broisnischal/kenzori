# yopp — user guide

Everything you need to build an application with yopp. For internals and the
porting guide, see [ARCHITECTURE.md](ARCHITECTURE.md).

## 1. Setup

### The fast way — the yopp CLI

Build the framework repo once, put `build/tools/yopp.exe` on your PATH, then:

```sh
yopp doctor          # verify cmake, ninja, and a compiler are installed
yopp new myapp       # scaffold a ready-to-run project
cd myapp
yopp dev             # build + run; rebuilds and restarts on every save
yopp build           # release: single static exe in dist/myapp.exe
```

`yopp dev` watches your `.cpp/.hpp` files and `CMakeLists.txt`; a save
triggers an incremental rebuild (~1–2s) and relaunches the app. `Ctrl+C`
stops both. The CLI locates the framework relative to its own executable
(override with the `YOPP_HOME` environment variable).

### The manual way — plain CMake

yopp is a static library with no third-party dependencies. Add it to your
project as a subdirectory:

```cmake
# your app's CMakeLists.txt
cmake_minimum_required(VERSION 3.20)
project(myapp LANGUAGES CXX)

add_subdirectory(path/to/yopp)   # or FetchContent / git submodule

add_executable(myapp main.cpp)
target_link_libraries(myapp PRIVATE yopp)
```

Build with any C++20 compiler (GCC 11+, Clang 13+, MSVC 19.29+):

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

On MinGW add `target_link_options(myapp PRIVATE -static)` to get a fully
self-contained exe.

## 2. Your first app

```cpp
#include <yopp/yopp.hpp>

using namespace yopp;

struct HelloApp : App {
    View body() override {
        return Center(Text("Hello, yopp!").fontSize(28));
    }
};

int main() {
    return run<HelloApp>({.title = "Hello", .size = {420, 260}});
}
```

Three ideas carry the whole framework:

1. **`body()` describes the entire UI** as a value — a tree of widgets built
   from your app's current state. There is nothing to update by hand.
2. **`invalidate()` requests a refresh.** Call it after changing any state
   that `body()` reads; the framework rebuilds the tree, lays it out, and
   repaints. Rebuilds are cheap (a few allocations per widget).
3. **Everything runs on one UI thread.** Background work hops back via
   `async::postToMainThread` (the HTTP client does this for you).

`run<T>(config)` takes an `AppConfig`:

```cpp
run<MyApp>({
    .title = "My App",
    .size = {800, 600},              // logical pixels; DPI is automatic
    .background = Color::rgb(0x101318),
    .resizable = true,
});
```

## 3. State and events

Widgets are *controlled*: they display what you pass in and report changes
through callbacks. The pattern is always the same:

```cpp
struct TodoApp : App {
    std::string draft;               // state lives in your App
    std::vector<std::string> items;

    View body() override {
        std::vector<ui::View> rows;
        for (auto& item : items) rows.push_back(Text(item));   // dynamic UI: build a vector

        return VStack{
            TextField(draft, [this](std::string v) { draft = std::move(v); invalidate(); })
                .placeholder("what needs doing?")
                .onSubmit([this](std::string) { items.push_back(draft); draft.clear(); invalidate(); }),
            ScrollView(VStack(rows).spacing(6).align(Alignment::Start)),
        }.spacing(12).padding(20);
    }
};
```

**Widget keys.** Focus, carets, and scroll offsets survive rebuilds through
auto-assigned keys based on build order. If a stateful widget (TextField,
ScrollView) appears *conditionally*, give it a stable key so its state
doesn't jump to a different widget:

```cpp
TextField(email, onChange).key("email")
```

## 4. Widget catalog

| Widget | Construction | Own modifiers |
| ------ | ------------ | ------------- |
| `Text` | `Text("hi")` | `.fontSize() .bold() .italic() .font(family) .color()` |
| `Button` | `Button("OK", []{...})` | `.tint() .textColor() .fontSize() .cornerRadius()` |
| `TextField` | `TextField(value, onChange)` | `.placeholder() .width() .fontSize() .password() .onSubmit() .key()` |
| `Checkbox` | `Checkbox("label", checked, onChange)` | — |
| `Switch` | `Switch(on, onChange)` | — |
| `Radio` | `Radio("label", selected, onSelect)` | group state lives in your app |
| `Select` | `Select(options, index, onSelect)` | `.width() .placeholder()` — opens an overlay popup |
| `Slider` | `Slider(value01, onChange)` | `.width()` |
| `ProgressBar` | `ProgressBar(value01)` | `.width()` |
| `Icon` | `Icon(icons::Search)` | `.size(px) .color()` |
| `Image` | `Image("logo.png")` | `.size() .cornerRadius() .fit(ImageFit) .opacity()` — PNG/JPEG/GIF/BMP via the OS codec, cached per path |
| `TextArea` | `TextArea(value, onChange)` | `.rows() .width() .placeholder() .key()` — multi-line editing, Up/Down, selection, clipboard |
| `ScrollView` | `ScrollView(child)` | wheel, PageUp/PageDown, draggable scrollbar |
| `VStack`/`HStack` | `VStack{a, b, c}` or `VStack(vector)` | `.spacing() .align(Alignment)` |
| `Spacer` | `Spacer()` | flexes to fill the stack's main axis |
| `Center` | `Center(child)` | fills available space, centers child |

**Universal modifiers** (available on every view, applied inside-out):

```cpp
view.padding(16)                    // or .padding(h, v) or EdgeInsets
    .background(color, cornerRadius)
    .border(color, thickness, cornerRadius)
    .frame(width, height)           // fix one or both dimensions
    .flexible(factor)               // let a stack stretch this view
    .onTap([]{ ... })               // make anything clickable (links, rows)
```

Order matters: `.padding(8).background(c)` draws the background around the
padding; the reverse pads outside the background.

**Layout model (CSS mental model).** Stacks are flex containers:
`.align()` = align-items (`Start/Center/End/Stretch`), `.justify()` =
justify-content (`Start/Center/End/SpaceBetween/SpaceAround/SpaceEvenly`),
`Spacer()`/`.flexible(n)` = flex-grow. Beyond flex:

```cpp
Grid{a,b,c,d,e,f}.columns(3).gap(12)                    // equal fr columns
Grid{...}.columns({GridTrack::px(120), GridTrack::fr(1), GridTrack::fr(2)})
Wrap{chips...}.spacing(8).runSpacing(8)                 // flex-wrap
ZStack{card, badge.offset(96, -40)}                     // layering (position)
view.frame(w,h) .minSize(w,h) .maxSize(w,h) .offset(dx,dy)
```

## 5. Icons

The `Icon` widget draws glyphs from the platform icon font (Fluent/MDL2
codepoints — on Windows this is "Segoe MDL2 Assets", shipped with the OS).
All names live in `yopp::icons`:

```cpp
HStack{
    Icon(icons::Search).size(16).color(theme::textDim),
    Icon(icons::Delete).size(16).onTap([this]{ remove(); }),
    Icon(icons::Lock),
}.spacing(8)
```

Available: GlobalNav, Wifi, Bluetooth, Edit, Add, Cancel, More, Settings,
Mail, Phone, Pin, Link, Filter, Search, Camera, Send, Back, Forward, Refresh,
Share, Lock, Star, Accept, Delete, Save, Volume, Play, Pause, Globe, Contact,
Warning, Calendar, Home, Clock, Battery, View, Download, Upload, Document,
Folder, Copy, Info, Heart.

## 6. Networking

`net::fetch` runs the request on a background thread and calls you back **on
the UI thread**, so the callback may touch state and call `invalidate()`:

```cpp
void loadUser() {
    net::HttpRequest req;
    req.method = "POST";
    req.url = "https://api.example.com/login";
    req.headers = {{"Content-Type", "application/json"}};
    req.body = R"({"user":"nischal"})";

    net::fetch(req, [this](net::HttpResponse r) {
        if (r.ok()) profile = r.body;                    // 2xx and no transport error
        else        error = r.error.empty() ? "HTTP " + std::to_string(r.status) : r.error;
        invalidate();
    });
}
```

`net::fetch(url, cb)` is shorthand for a GET. `r.header("Content-Type")` looks
up response headers case-insensitively. `net::fetchSync(req)` is the blocking
variant for worker threads — never call it on the UI thread. TLS, proxies,
and redirects are handled by the OS network stack.

## 7. Secrets, locking, auth patterns

Never write tokens or passwords to config files — put them in the OS
credential vault:

```cpp
secure::storeSecret("com.example.myapp", "refresh-token", token);
std::optional<std::string> t = secure::loadSecret("com.example.myapp", "refresh-token");
secure::deleteSecret("com.example.myapp", "refresh-token");
```

Single-instance enforcement:

```cpp
int main() {
    yopp::secure::InstanceLock lock("com.example.myapp");
    if (!lock.acquired()) return 0;   // another instance is already running
    return yopp::run<MyApp>({...});
}
```

**OAuth pattern**: `device::openUrl(authorizeUrl)` to send the user to the
browser, exchange the code with `net::fetch`, then `secure::storeSecret` the
refresh token.

## 8. Device, filesystem, timers

```cpp
auto sys = device::systemInfo();      // osName, osVersion, machine, user, RAM, cores
auto bat = device::battery();         // hasBattery, charging, percent
auto scr = device::displays();        // bounds + DPI scale per monitor
device::setClipboardText("hi");
std::string s = device::clipboardText();
device::openUrl("https://example.com");
device::beep();

auto dir = fs::appDataDir("MyApp");   // created if missing
fs::documentsDir(); fs::tempDir(); fs::homeDir(); fs::executablePath();

auto id = async::setInterval(std::chrono::seconds(1), [this]{ tick(); invalidate(); });
async::clearTimer(id);
async::setTimeout(std::chrono::milliseconds(300), []{ ... });   // one-shot
async::postToMainThread([]{ ... });   // from any thread
```

## 9. Custom widgets

Subclass `ui::ViewNode` and wrap it in a `View`. Two methods are mandatory:

```cpp
class BadgeNode : public yopp::ui::ViewNode {
public:
    explicit BadgeNode(int n) : n_(n) {}
    void paint(yopp::Canvas& c, yopp::Point o) override {
        c.fillRoundedRect({o, size_}, size_.h / 2, yopp::ui::theme::accent);
        c.drawText(std::to_string(n_), {o.x + 6, o.y + 2}, {.size = 11}, yopp::colors::white);
    }
protected:
    yopp::Size layout(const yopp::ui::Constraints&, const yopp::ui::LayoutContext& ctx) override {
        auto s = ctx.measureText(std::to_string(n_), {.size = 11});
        return {s.w + 12, s.h + 4};
    }
private:
    int n_;
};

yopp::View Badge(int n) { return yopp::View(std::make_shared<BadgeNode>(n)); }
```

Optional overrides for behavior: `interactive()` + `activate()` (clicks),
`setHovered/setPressed` (visual states), `onPointer` (drags),
`focusable()` + `focusKey()` + `onKey` (keyboard), `wantsWheel()` + `onWheel`.

## 10. Practical notes

- **Coordinates are logical pixels.** DPI scaling (including per-monitor
  changes) is handled by the framework; never multiply by scale yourself.
- **Threading rule of thumb:** UI, widgets, `invalidate()` — main thread only.
  `net::fetchSync` and your own `std::thread`s — anywhere, then hop back with
  `async::postToMainThread`.
- **Distribution:** the build produces a single exe (statically linked on
  MinGW). No runtime, no DLLs, no installer required.
- **Keys on the keyboard** arrive as `yopp::keys::*` codes plus translated
  characters; `Escape` clears focus globally.
- Colors: `Color::rgb(0x1E90FF)`, `Color::rgba(hex, alpha)`, `.lighten(f)`,
  `.darken(f)`, `.withAlpha(a)`. The default palette lives in `yopp::theme`.

## 11. Navigation

Screens are builder functions on a stack; the top one is shown instead of
`body()`:

```cpp
push([this] { return settingsScreen(); });   // navigate forward
pop();                                        // back
```

Back is also triggered by **Alt+Left** and the **mouse back button**. Wire
your own back affordance with any tappable view:
`Icon(icons::Back).onTap([this]{ pop(); })`.

## 12. Overlays and dialogs

`showOverlay` renders any view centered above a dimmed scrim; input goes to
the overlay only, and **Escape** or clicking the scrim dismisses it:

```cpp
showOverlay([this] {
    return View(VStack{
        Text("Delete file?").fontSize(17).bold(),
        HStack{
            Button("Cancel", [this]{ dismissOverlay(); }).tint(ui::theme::surface),
            Button("Delete", [this]{ doDelete(); dismissOverlay(); }),
        }.spacing(10),
    }.spacing(14)).padding(24).background(ui::theme::surface, 14);
});
```

`Select`'s dropdown popup is built on the same mechanism.

## 13. Theming

The palette in `yopp::theme` is mutable — assign before `run()` (or any time,
then `invalidate()`) and every widget re-skins:

```cpp
ui::theme::accent = Color::rgb(0x7C3AED);
ui::theme::surface = Color::rgb(0x131316);
ui::theme::outline = Color::rgb(0x2E2E33);
```

## 14. Animation

Keep `anim::Value` objects in your App state, sample them in `body()`, and
call `animateTo`. A shared ticker repaints ~60 fps while anything animates:

```cpp
anim::Value progress{0};
View body() override { return ProgressBar(progress); }
void go() { progress.animateTo(1.0f, std::chrono::milliseconds(600),
                               anim::Easing::EaseInOut); }
```

`Text("...").wrap()` word-wraps to the parent's width; `showToast("Saved!")`
shows a transient bottom-center notification.

## 15. Text editing shortcuts

TextFields support mouse-drag selection plus: Shift+←/→/Home/End (extend
selection), Ctrl+A (all), Ctrl+C/X/V (copy/cut/paste), Delete/Backspace
(selection-aware), Enter (`onSubmit`), Tab / Shift+Tab (move focus),
Escape (clear focus / close overlay).
