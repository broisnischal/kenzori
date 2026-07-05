#include "yopp/term/terminal.hpp"

#include "yopp/platform/platform.hpp"
#include "yopp/ui/state.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace yopp::term {

using namespace yopp::ui; // View, ViewNode, Constraints, LayoutContext, StateRegistry, ...

namespace {

// Standard 16-colour ANSI palette (xterm-ish).
constexpr std::array<std::uint32_t, 16> kPalette = {
    0x1E1E1E, 0xCD3131, 0x0DBC79, 0xE5E510, 0x2472C8, 0xBC3FBC, 0x11A8CD, 0xD0D0D0,
    0x666666, 0xF14C4C, 0x23D18B, 0xF5F543, 0x3B8EEA, 0xD670D6, 0x29B8DB, 0xFFFFFF};

Color ansiColor(int index) {
    if (index >= 0 && index < 16) return Color::rgb(kPalette[std::size_t(index)]);
    if (index >= 16 && index < 232) { // 6x6x6 cube
        const int n = index - 16;
        auto comp = [](int v) { return std::uint8_t(v == 0 ? 0 : 55 + v * 40); };
        return {comp((n / 36) % 6), comp((n / 6) % 6), comp(n % 6), 255};
    }
    if (index >= 232 && index < 256) { // grayscale ramp
        const std::uint8_t v = std::uint8_t(8 + (index - 232) * 10);
        return {v, v, v, 255};
    }
    return Color::rgb(0xD0D0D0);
}

void appendUtf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out += char(cp);
    } else if (cp < 0x800) {
        out += char(0xC0 | (cp >> 6));
        out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    } else {
        out += char(0xF0 | (cp >> 18));
        out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    }
}

std::vector<int> parseParams(const std::string& s, int defaultValue) {
    std::vector<int> out;
    int value = 0;
    bool any = false;
    for (const char c : s) {
        if (c >= '0' && c <= '9') {
            value = value * 10 + (c - '0');
            any = true;
        } else if (c == ';') {
            out.push_back(any ? value : defaultValue);
            value = 0;
            any = false;
        }
    }
    out.push_back(any ? value : defaultValue);
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// Screen (VT/ANSI parser + cell grid)
// ---------------------------------------------------------------------------

void Screen::resize(int cols, int rows) {
    cols = std::max(1, cols);
    rows = std::max(1, rows);
    if (cols == cols_ && rows == rows_ && !grid_.empty()) return; // no-op: keep content

    // Preserve as much existing content as possible (bottom-aligned).
    std::vector<std::vector<Cell>> old = std::move(grid_);
    cols_ = cols;
    rows_ = rows;
    grid_.assign(std::size_t(rows_), std::vector<Cell>(std::size_t(cols_)));
    for (std::size_t y = 0; y < old.size() && y < grid_.size(); ++y) {
        for (std::size_t x = 0; x < old[y].size() && x < std::size_t(cols_); ++x) {
            grid_[y][x] = old[y][x];
        }
    }
    cursorX_ = std::min(cursorX_, cols_ - 1);
    cursorY_ = std::min(cursorY_, rows_ - 1);
}

Cell& Screen::at(int x, int y) {
    x = std::clamp(x, 0, cols_ - 1);
    y = std::clamp(y, 0, rows_ - 1);
    return grid_[std::size_t(y)][std::size_t(x)];
}

void Screen::carriageReturn() { cursorX_ = 0; }

void Screen::scrollUp() {
    // Top line falls into scrollback; a blank line appears at the bottom.
    scrollback_.push_back(std::move(grid_.front()));
    if (scrollback_.size() > scrollbackLimit_) {
        scrollback_.erase(scrollback_.begin());
    }
    grid_.erase(grid_.begin());
    grid_.emplace_back(std::size_t(cols_));
}

void Screen::lineFeed() {
    if (cursorY_ + 1 >= rows_) {
        scrollUp();
    } else {
        ++cursorY_;
    }
}

void Screen::newLine() {
    lineFeed();
    carriageReturn();
}

void Screen::putChar(char32_t ch) {
    if (cursorX_ >= cols_) { // wrap
        carriageReturn();
        lineFeed();
    }
    Cell& cell = at(cursorX_, cursorY_);
    cell.ch = ch;
    cell.style = current_;
    ++cursorX_;
}

void Screen::eraseInLine(int mode) {
    auto& line = grid_[std::size_t(cursorY_)];
    const Cell blank{U' ', current_};
    if (mode == 0) {
        for (int x = cursorX_; x < cols_; ++x) line[std::size_t(x)] = blank;
    } else if (mode == 1) {
        for (int x = 0; x <= cursorX_ && x < cols_; ++x) line[std::size_t(x)] = blank;
    } else {
        std::fill(line.begin(), line.end(), blank);
    }
}

void Screen::eraseInDisplay(int mode) {
    const Cell blank{U' ', current_};
    if (mode == 2 || mode == 3) {
        for (auto& line : grid_) std::fill(line.begin(), line.end(), blank);
        return;
    }
    if (mode == 0) {
        eraseInLine(0);
        for (int y = cursorY_ + 1; y < rows_; ++y) {
            std::fill(grid_[std::size_t(y)].begin(), grid_[std::size_t(y)].end(), blank);
        }
    } else if (mode == 1) {
        eraseInLine(1);
        for (int y = 0; y < cursorY_; ++y) {
            std::fill(grid_[std::size_t(y)].begin(), grid_[std::size_t(y)].end(), blank);
        }
    }
}

void Screen::handleSgr(const std::vector<int>& params) {
    for (std::size_t i = 0; i < params.size(); ++i) {
        const int p = params[i];
        if (p == 0) {
            current_ = CellStyle{};
        } else if (p == 1) {
            current_.bold = true;
        } else if (p == 4) {
            current_.underline = true;
        } else if (p == 7) {
            current_.inverse = true;
        } else if (p == 22) {
            current_.bold = false;
        } else if (p == 24) {
            current_.underline = false;
        } else if (p == 27) {
            current_.inverse = false;
        } else if (p >= 30 && p <= 37) {
            current_.fg = ansiColor(p - 30);
        } else if (p == 39) {
            current_.fg = CellStyle{}.fg;
        } else if (p >= 40 && p <= 47) {
            current_.bg = ansiColor(p - 40);
        } else if (p == 49) {
            current_.bg = Color{0, 0, 0, 0};
        } else if (p >= 90 && p <= 97) {
            current_.fg = ansiColor(p - 90 + 8);
        } else if (p >= 100 && p <= 107) {
            current_.bg = ansiColor(p - 100 + 8);
        } else if ((p == 38 || p == 48) && i + 2 < params.size() && params[i + 1] == 5) {
            const Color c = ansiColor(params[i + 2]);
            if (p == 38) current_.fg = c;
            else current_.bg = c;
            i += 2;
        } else if ((p == 38 || p == 48) && i + 4 < params.size() && params[i + 1] == 2) {
            const Color c{std::uint8_t(params[i + 2]), std::uint8_t(params[i + 3]),
                          std::uint8_t(params[i + 4]), 255};
            if (p == 38) current_.fg = c;
            else current_.bg = c;
            i += 4;
        }
    }
}

void Screen::handleCsi(char final) {
    const std::vector<int> params = parseParams(csiParams_, 0);
    const int p0 = params.empty() ? 0 : params[0];
    const bool isPrivate = !csiParams_.empty() && csiParams_[0] == '?';

    switch (final) {
    case 'A': cursorY_ = std::max(0, cursorY_ - std::max(1, p0)); break;
    case 'B': cursorY_ = std::min(rows_ - 1, cursorY_ + std::max(1, p0)); break;
    case 'C': cursorX_ = std::min(cols_ - 1, cursorX_ + std::max(1, p0)); break;
    case 'D': cursorX_ = std::max(0, cursorX_ - std::max(1, p0)); break;
    case 'E': cursorX_ = 0; cursorY_ = std::min(rows_ - 1, cursorY_ + std::max(1, p0)); break;
    case 'F': cursorX_ = 0; cursorY_ = std::max(0, cursorY_ - std::max(1, p0)); break;
    case 'G': cursorX_ = std::clamp(p0 - 1, 0, cols_ - 1); break;
    case 'd': cursorY_ = std::clamp(p0 - 1, 0, rows_ - 1); break;
    case 'H':
    case 'f': {
        const int row = params.size() > 0 ? params[0] : 1;
        const int col = params.size() > 1 ? params[1] : 1;
        cursorY_ = std::clamp(row - 1, 0, rows_ - 1);
        cursorX_ = std::clamp(col - 1, 0, cols_ - 1);
        break;
    }
    case 'J': eraseInDisplay(p0); break;
    case 'K': eraseInLine(p0); break;
    case 'm': handleSgr(params); break;
    case 'h':
        if (isPrivate && p0 == 25) cursorVisible_ = true;
        break;
    case 'l':
        if (isPrivate && p0 == 25) cursorVisible_ = false;
        break;
    case 's': savedX_ = cursorX_; savedY_ = cursorY_; break;
    case 'u': cursorX_ = savedX_; cursorY_ = savedY_; break;
    default: break;
    }
}

void Screen::feed(const std::string& bytes) {
    for (unsigned char byte : bytes) {
        // UTF-8 continuation while decoding a multi-byte codepoint (ground only).
        if (utf8Remaining_ > 0 && state_ == State::Ground && (byte & 0xC0) == 0x80) {
            utf8Acc_ = (utf8Acc_ << 6) | (byte & 0x3F);
            if (--utf8Remaining_ == 0) putChar(utf8Acc_);
            continue;
        }

        switch (state_) {
        case State::Ground:
            if (byte == 0x1B) {
                state_ = State::Escape;
            } else if (byte == '\r') {
                carriageReturn();
            } else if (byte == '\n') {
                lineFeed();
            } else if (byte == '\b') {
                cursorX_ = std::max(0, cursorX_ - 1);
            } else if (byte == '\t') {
                cursorX_ = std::min(cols_ - 1, (cursorX_ / 8 + 1) * 8);
            } else if (byte == 0x07) {
                // bell — ignore
            } else if (byte >= 0x20) {
                if (byte < 0x80) {
                    putChar(byte);
                } else if ((byte & 0xE0) == 0xC0) {
                    utf8Acc_ = byte & 0x1F;
                    utf8Remaining_ = 1;
                } else if ((byte & 0xF0) == 0xE0) {
                    utf8Acc_ = byte & 0x0F;
                    utf8Remaining_ = 2;
                } else if ((byte & 0xF8) == 0xF0) {
                    utf8Acc_ = byte & 0x07;
                    utf8Remaining_ = 3;
                }
            }
            break;

        case State::Escape:
            if (byte == '[') {
                state_ = State::Csi;
                csiParams_.clear();
            } else if (byte == ']') {
                state_ = State::Osc;
                oscBuffer_.clear();
            } else if (byte == 'M') { // reverse index
                if (cursorY_ == 0) {
                    grid_.insert(grid_.begin(), std::vector<Cell>(std::size_t(cols_)));
                    grid_.pop_back();
                } else {
                    --cursorY_;
                }
                state_ = State::Ground;
            } else {
                state_ = State::Ground; // unhandled 2-byte escape
            }
            break;

        case State::Csi:
            if ((byte >= '0' && byte <= '9') || byte == ';' || byte == '?') {
                csiParams_ += char(byte);
            } else if (byte >= 0x40 && byte <= 0x7E) {
                handleCsi(char(byte));
                state_ = State::Ground;
            }
            break;

        case State::Osc:
            if (byte == 0x07) { // BEL terminator
                if (oscBuffer_.rfind("0;", 0) == 0 || oscBuffer_.rfind("2;", 0) == 0) {
                    title = oscBuffer_.substr(2);
                }
                state_ = State::Ground;
            } else if (byte == 0x1B) {
                state_ = State::Escape; // ST (ESC \) begins
            } else {
                oscBuffer_ += char(byte);
            }
            break;
        }
    }
}

const std::vector<Cell>& Screen::displayLine(int y, int scrollOffset) const {
    // scrollOffset counts lines scrolled up into history.
    const int fromBottom = scrollOffset;
    const int index = int(scrollback_.size()) - fromBottom + y;
    if (index >= 0 && index < int(scrollback_.size())) {
        return scrollback_[std::size_t(index)];
    }
    const int gridRow = index - int(scrollback_.size());
    static const std::vector<Cell> empty;
    if (gridRow >= 0 && gridRow < rows_) return grid_[std::size_t(gridRow)];
    return empty;
}

// ---------------------------------------------------------------------------
// TerminalView widget
// ---------------------------------------------------------------------------

namespace {

class TerminalNode : public ViewNode {
public:
    TerminalNode(std::shared_ptr<Screen> screen, std::function<void(std::string)> onInput,
                 std::function<void(int, int)> onResize)
        : screen_(std::move(screen)), onInput_(std::move(onInput)),
          onResize_(std::move(onResize)) {
        registry_ = detail::buildRegistry();
        if (registry_) {
            key_ = registry_->autoKey("terminal");
            registry_->bind(key_, this);
        }
    }

    float fontSize = 14;
    std::string family = "Cascadia Mono";
    Color background = Color::rgb(0x1E1E1E);

    void rebindKey(const std::string& k) {
        if (!registry_) return;
        registry_->unbind(key_);
        key_ = k;
        registry_->bind(key_, this);
    }

    bool interactive() const override { return true; }
    bool focusable() const override { return true; }
    std::string focusKey() const override { return key_; }
    bool wantsWheel() const override { return true; }

    void onWheel(float delta) override {
        if (!screen_) return;
        const int maxScroll = screen_->scrollbackLines();
        scrollOffset_ = std::clamp(scrollOffset_ + int(delta * 3), 0, maxScroll);
    }

    bool onKey(const KeyEvent& e) override {
        if (!onInput_) return false;
        // Any typing snaps back to the live view.
        if (e.character != 0 || e.down) scrollOffset_ = 0;

        if (e.character != 0) {
            const char32_t ch = e.character;
            if (ch == U'\r' || ch == U'\n') onInput_("\r");
            else if (ch == U'\b' || ch == 127) onInput_("\x7f");
            else if (ch == U'\t') onInput_("\t");
            else if (ch >= 32) {
                std::string s;
                appendUtf8(s, ch);
                onInput_(s);
            } else if (ch < 32) {
                onInput_(std::string(1, char(ch))); // control chars (Ctrl+C = 0x03 etc.)
            }
            return true;
        }
        if (e.down) {
            switch (e.keyCode) {
            case keys::Up: onInput_("\x1b[A"); return true;
            case keys::Down: onInput_("\x1b[B"); return true;
            case keys::Right: onInput_("\x1b[C"); return true;
            case keys::Left: onInput_("\x1b[D"); return true;
            case keys::Home: onInput_("\x1b[H"); return true;
            case keys::End: onInput_("\x1b[F"); return true;
            case keys::Delete: onInput_("\x1b[3~"); return true;
            case keys::Escape: onInput_("\x1b"); return true;
            default: break;
            }
        }
        return false;
    }

    void paint(Canvas& canvas, Point origin) override {
        canvas.fillRect({origin, size_}, background);
        if (!screen_) return;
        canvas.pushClip({origin, size_});

        FontSpec normal = font(false);
        const bool focused = registry_ && registry_->focusedKey == key_;
        for (int y = 0; y < screen_->rows(); ++y) {
            const auto& line = screen_->displayLine(y, scrollOffset_);
            const float py = origin.y + y * cellH_;
            for (int x = 0; x < screen_->cols() && x < int(line.size()); ++x) {
                const Cell& cell = line[std::size_t(x)];
                const float px = origin.x + x * cellW_;
                Color fg = cell.style.fg;
                Color bg = cell.style.bg;
                if (cell.style.inverse) std::swap(fg, bg);
                if (bg.a != 0) canvas.fillRect({px, py, cellW_ + 0.5f, cellH_}, bg);
                if (cell.ch != U' ' && cell.ch != 0) {
                    std::string s;
                    appendUtf8(s, cell.ch);
                    canvas.drawText(s, {px, py}, cell.style.bold ? font(true) : normal, fg);
                }
                if (cell.style.underline) {
                    canvas.fillRect({px, py + cellH_ - 1, cellW_, 1}, fg);
                }
            }
        }

        // Cursor (only on the live view).
        if (scrollOffset_ == 0 && screen_->cursorVisible()) {
            const float cx = origin.x + screen_->cursorX() * cellW_;
            const float cy = origin.y + screen_->cursorY() * cellH_;
            const Color cursor = Color::rgba(0xFFFFFF, focused ? 220 : 110);
            if (focused) {
                canvas.fillRect({cx, cy, cellW_, cellH_}, cursor);
            } else {
                canvas.strokeRoundedRect({cx, cy, cellW_, cellH_}, 0, 1, cursor);
            }
        }
        canvas.popClip();
    }

protected:
    Size layout(const Constraints& c, const LayoutContext& ctx) override {
        // Measure the monospace cell from a wide glyph.
        const Size m = ctx.measureText("M", font(false));
        cellW_ = std::max(1.0f, m.w);
        cellH_ = std::max(1.0f, ctx.fontMetrics(font(false)).lineHeight);

        const float w = isBounded(c.maxW) ? c.maxW : cellW_ * 80;
        const float h = isBounded(c.maxH) ? c.maxH : cellH_ * 24;
        const int cols = std::max(1, int(w / cellW_));
        const int rows = std::max(1, int(h / cellH_));
        // Compare against the persistent Screen size, not node-local state:
        // a new node is built every rebuild, so node-local tracking would
        // wrongly re-resize (and wipe) the grid on every frame.
        if (screen_ && (cols != screen_->cols() || rows != screen_->rows())) {
            screen_->resize(cols, rows);
            if (onResize_) onResize_(cols, rows);
        }
        return {w, h};
    }

private:
    FontSpec font(bool bold) const {
        FontSpec f;
        f.family = family;
        f.size = fontSize;
        f.weight = bold ? 700 : 400;
        return f;
    }

    std::shared_ptr<Screen> screen_;
    std::function<void(std::string)> onInput_;
    std::function<void(int, int)> onResize_;
    StateRegistry* registry_ = nullptr;
    std::string key_;
    float cellW_ = 8, cellH_ = 16;
    int scrollOffset_ = 0;
};

template <typename TNode>
TNode& as(const std::shared_ptr<ViewNode>& node) {
    return static_cast<TNode&>(*node);
}

} // namespace

TerminalView::TerminalView(std::shared_ptr<Screen> screen,
                           std::function<void(std::string)> onInput,
                           std::function<void(int, int)> onResize)
    : View(std::make_shared<TerminalNode>(std::move(screen), std::move(onInput),
                                          std::move(onResize))) {}

TerminalView TerminalView::fontSize(float px) const {
    as<TerminalNode>(node_).fontSize = px;
    return *this;
}
TerminalView TerminalView::font(const std::string& fam) const {
    as<TerminalNode>(node_).family = fam;
    return *this;
}
TerminalView TerminalView::background(Color c) const {
    as<TerminalNode>(node_).background = c;
    return *this;
}
TerminalView TerminalView::key(const std::string& k) const {
    as<TerminalNode>(node_).rebindKey(k);
    return *this;
}

std::shared_ptr<Session> startShell(const std::string& command, int cols, int rows) {
    auto session = std::make_shared<Session>();
    session->screen = std::make_shared<Screen>(cols, rows);
    session->pty = createPty();

    Screen* screen = session->screen.get();
    session->pty->onOutput = [screen](std::string data) { screen->feed(data); };
    session->pty->spawn(command, cols, rows);
    return session;
}

} // namespace yopp::term
