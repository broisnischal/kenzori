#pragma once

#include "yopp/ui/view.hpp"

#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

namespace yopp::ui {

// Cross-axis alignment inside stacks/grids (Stretch fills the cross axis).
enum class Alignment { Start, Center, End, Stretch };

// Main-axis distribution (CSS justify-content).
enum class Justify { Start, Center, End, SpaceBetween, SpaceAround, SpaceEvenly };

// Theme palette used by every widget. Mutable at runtime: assign before
// run() (or any time + invalidate()) to rebrand the whole app, e.g.
//   ui::theme::accent = Color::rgb(0x7C3AED);
namespace theme {
inline Color windowBackground = Color::rgb(0x101318);
inline Color text = Color::rgb(0xE8EAED);
inline Color textDim = Color::rgb(0x9AA3AF);
inline Color accent = Color::rgb(0x3D7EFF);
inline Color surface = Color::rgb(0x1A1F27);
inline Color outline = Color::rgb(0x2A3038);
} // namespace theme

class Text : public View {
public:
    explicit Text(std::string content);

    Text fontSize(float size) const;
    Text bold() const;
    Text italic() const;
    Text font(const std::string& family) const;
    Text color(Color c) const;
    Text wrap() const; // word-wrap to the width offered by the parent
};

class Button : public View {
public:
    Button(std::string label, std::function<void()> onClick);

    Button tint(Color background) const;
    Button textColor(Color c) const;
    Button fontSize(float size) const;
    Button cornerRadius(float radius) const;
};

// Controlled single-line text input: `value` comes from app state, every edit
// calls `onChange(newValue)` (typically: update state + invalidate()). Focus,
// caret, and horizontal scroll survive rebuilds via the StateRegistry.
class TextField : public View {
public:
    TextField(std::string value, std::function<void(std::string)> onChange);

    TextField placeholder(std::string hint) const;
    TextField width(float w) const;
    TextField fontSize(float size) const;
    TextField password(bool masked = true) const; // render as bullets
    TextField onSubmit(std::function<void(std::string)> fn) const; // Enter key
    // Stable identity across rebuilds; needed when fields appear conditionally.
    TextField key(const std::string& stableKey) const;
};

class Checkbox : public View {
public:
    Checkbox(std::string label, bool checked, std::function<void(bool)> onChange);
};

// Toggle pill (on/off).
class Switch : public View {
public:
    Switch(bool on, std::function<void(bool)> onChange);
};

// One option of a radio group; group state lives in the app:
//   Radio("Small", size == 0, [this]{ size = 0; invalidate(); })
class Radio : public View {
public:
    Radio(std::string label, bool selected, std::function<void()> onSelect);
};

// Dropdown. Clicking opens an options popup through the overlay system.
class Select : public View {
public:
    Select(std::vector<std::string> options, int selectedIndex,
           std::function<void(int)> onSelect);

    Select width(float w) const;
    Select placeholder(std::string hint) const; // shown when selectedIndex < 0
};

// Horizontal slider over [0, 1].
class Slider : public View {
public:
    Slider(float value, std::function<void(float)> onChange);

    Slider width(float w) const;
};

class ProgressBar : public View {
public:
    explicit ProgressBar(float value); // 0..1

    ProgressBar width(float w) const;
};

// Multi-line text editor. Same controlled pattern as TextField; supports
// explicit newlines (Enter), Up/Down caret movement, multi-line selection,
// clipboard shortcuts, and wheel scrolling. Long lines are clipped (no soft
// wrap yet).
class TextArea : public View {
public:
    TextArea(std::string value, std::function<void(std::string)> onChange);

    TextArea placeholder(std::string hint) const;
    TextArea width(float w) const;
    TextArea rows(int visibleRows) const;
    TextArea key(const std::string& stableKey) const;
};

enum class ImageFit { Fill, Contain, Cover };

// Decoded once per path (PNG/JPEG/GIF/BMP via the OS codec) and cached.
// Falls back to an outlined placeholder when the file can't be decoded.
class Image : public View {
public:
    explicit Image(std::string path);

    Image size(float w, float h) const;
    Image cornerRadius(float r) const;
    Image fit(ImageFit f) const;
    Image opacity(float o) const;
};

// Vertical scroll container: child is laid out with unbounded height, clipped
// to the viewport, scrolled with the mouse wheel, PageUp/PageDown, or by
// dragging the scrollbar. Offset survives rebuilds.
class ScrollView : public View {
public:
    explicit ScrollView(View child);
};

// Virtualized list: only visible rows are built and laid out, so item counts
// in the tens of thousands stay cheap. Rows have a fixed height (v1).
//   ListView(10000, [](int i){ return Text(std::format("row {}", i)); })
class ListView : public View {
public:
    ListView(int itemCount, std::function<View(int)> buildItem);

    ListView itemHeight(float h) const; // default 36
};

// Context-menu content for App::showPopup.
struct MenuItem {
    std::string label;
    std::function<void()> onSelect;
};
View Menu(std::vector<MenuItem> items);

class VStack : public View {
public:
    VStack(std::initializer_list<View> children);
    explicit VStack(std::vector<View> children);

    VStack spacing(float gap) const;
    VStack align(Alignment a) const;   // cross axis (align-items)
    VStack justify(Justify j) const;   // main axis (justify-content)
};

class HStack : public View {
public:
    HStack(std::initializer_list<View> children);
    explicit HStack(std::vector<View> children);

    HStack spacing(float gap) const;
    HStack align(Alignment a) const;
    HStack justify(Justify j) const;
};

// Grid column track (CSS grid-template-columns): fr / px / auto.
struct GridTrack {
    enum class Kind { Fr, Px, Auto };
    Kind kind = Kind::Fr;
    float value = 1;

    static constexpr GridTrack fr(float fraction = 1) { return {Kind::Fr, fraction}; }
    static constexpr GridTrack px(float pixels) { return {Kind::Px, pixels}; }
    static constexpr GridTrack autoSized() { return {Kind::Auto, 0}; }
};

// Row-major grid. Columns default to 2 equal fractions.
//   Grid{a, b, c, d}.columns(2).gap(12)
//   Grid{...}.columns({GridTrack::px(120), GridTrack::fr(1), GridTrack::fr(2)})
class Grid : public View {
public:
    Grid(std::initializer_list<View> children);
    explicit Grid(std::vector<View> children);

    Grid columns(int equalColumns) const;
    Grid columns(std::vector<GridTrack> tracks) const;
    Grid gap(float both) const;
    Grid gap(float column, float row) const;
    Grid align(Alignment cellAlignment) const; // horizontal alignment in cells
};

// Flex-wrap row: children flow left-to-right and break into new runs.
class Wrap : public View {
public:
    Wrap(std::initializer_list<View> children);
    explicit Wrap(std::vector<View> children);

    Wrap spacing(float gap) const;
    Wrap runSpacing(float gap) const;
};

// Layers children on top of each other (first = bottom). Combine with
// .offset() for badges and decorations.
class ZStack : public View {
public:
    ZStack(std::initializer_list<View> children);
    explicit ZStack(std::vector<View> children);

    ZStack align(Alignment horizontal, Alignment vertical) const;
};

// Expands to fill leftover space along a stack's main axis.
class Spacer : public View {
public:
    explicit Spacer(float flexFactor = 1);
};

// Centers its child within the space offered by the parent.
class Center : public View {
public:
    explicit Center(View child);
};

} // namespace yopp::ui
