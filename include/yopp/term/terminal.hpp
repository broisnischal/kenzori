#pragma once

#include "yopp/core/color.hpp"
#include "yopp/term/pty.hpp"
#include "yopp/ui/view.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// A VT/ANSI terminal emulator: a screen model driven by a byte stream, plus a
// TerminalView widget that renders it in a monospace grid and forwards
// keyboard input. Pair it with term::Pty to embed a live shell.

namespace yopp::term {

using ui::View;

struct CellStyle {
    Color fg = Color::rgb(0xD0D0D0);
    Color bg{0, 0, 0, 0}; // transparent = use the view's default background
    bool bold = false;
    bool underline = false;
    bool inverse = false;
};

struct Cell {
    char32_t ch = U' ';
    CellStyle style;
};

// The parsed screen: a grid of styled cells + cursor + scrollback. Feed it the
// raw bytes coming out of a PTY.
class Screen {
public:
    Screen(int cols, int rows) { resize(cols, rows); }

    void resize(int cols, int rows);
    void feed(const std::string& bytes); // parse VT/ANSI and mutate the grid

    int cols() const { return cols_; }
    int rows() const { return rows_; }
    int cursorX() const { return cursorX_; }
    int cursorY() const { return cursorY_; }
    bool cursorVisible() const { return cursorVisible_; }

    // Total lines including scrollback; use with scrollback offset for display.
    int totalLines() const { return int(scrollback_.size()) + rows_; }
    int scrollbackLines() const { return int(scrollback_.size()); }

    // Row `y` of the visible screen, accounting for a scrollback offset
    // (0 = live bottom). Returns a reference to a cached line.
    const std::vector<Cell>& displayLine(int y, int scrollOffset) const;

    std::string title; // set via OSC 0/2

private:
    void putChar(char32_t ch);
    void newLine();
    void carriageReturn();
    void lineFeed();
    void scrollUp();
    void handleCsi(char final);
    void handleSgr(const std::vector<int>& params);
    void eraseInDisplay(int mode);
    void eraseInLine(int mode);
    Cell& at(int x, int y);

    int cols_ = 80, rows_ = 24;
    int cursorX_ = 0, cursorY_ = 0;
    int savedX_ = 0, savedY_ = 0;
    bool cursorVisible_ = true;
    CellStyle current_;
    std::vector<std::vector<Cell>> grid_;      // rows_ lines
    std::vector<std::vector<Cell>> scrollback_; // oldest first
    std::size_t scrollbackLimit_ = 5000;

    // Escape-sequence parser state.
    enum class State { Ground, Escape, Csi, Osc } state_ = State::Ground;
    std::string csiParams_;
    std::string oscBuffer_;
    // UTF-8 decode accumulator.
    char32_t utf8Acc_ = 0;
    int utf8Remaining_ = 0;
};

// Monospace terminal widget. Renders a Screen, forwards keystrokes as VT
// input, resizes the grid to fit, and scrolls the scrollback with the wheel.
class TerminalView : public View {
public:
    // `onInput` receives bytes the user typed (wire it to Pty::write).
    // `onResize(cols, rows)` fires when the grid size changes (wire it to
    // Pty::resize / Screen::resize).
    TerminalView(std::shared_ptr<Screen> screen, std::function<void(std::string)> onInput,
                 std::function<void(int, int)> onResize);

    TerminalView fontSize(float px) const;
    TerminalView font(const std::string& family) const;
    TerminalView background(Color c) const;
    TerminalView key(const std::string& stableKey) const;
};

// Convenience: a live shell terminal wired to a spawned PTY. Owns the Pty and
// Screen; returns a TerminalView plus the pieces so the app can send input or
// react to exit. Keep `session` alive as long as the view is shown.
struct Session {
    std::shared_ptr<Screen> screen;
    std::unique_ptr<Pty> pty;
};
std::shared_ptr<Session> startShell(const std::string& command, int cols = 80, int rows = 24);

} // namespace yopp::term
