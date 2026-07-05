// Terminal — a live embedded shell built with yopp's terminal support:
// ConPTY + ANSI parser + TerminalView. Type into it like a real terminal.
#include <yopp/yopp.hpp>

using namespace yopp;

struct TerminalApp : App {
    std::shared_ptr<term::Session> shell;

    void onStart() override {
        // Spawn a shell attached to a pseudo-terminal.
        shell = term::startShell("cmd.exe", 100, 30);
        shell->screen->title = "shell";
        // Repaint whenever the shell produces output.
        shell->pty->onOutput = [this](std::string data) {
            shell->screen->feed(data);
            invalidate();
        };
        shell->pty->onExit = [this](int) { invalidate(); };
    }

    View body() override {
        return VStack{
            View(HStack{
                     Icon(icons::Globe).size(14).color(theme::accent),
                     Text(shell && shell->pty->alive() ? "cmd — connected"
                                                       : "session ended")
                         .fontSize(13),
                     Spacer(),
                     Button("Clear", [this] {
                         if (shell) shell->pty->write("cls\r");
                     }).fontSize(12).tint(theme::surface),
                 }.spacing(8).align(Alignment::Center))
                .padding(12, 8)
                .background(Color::rgb(0x181818)),
            term::TerminalView(
                shell ? shell->screen : std::make_shared<term::Screen>(80, 24),
                [this](std::string input) {
                    if (shell) shell->pty->write(input);
                },
                [this](int cols, int rows) {
                    if (shell) shell->pty->resize(cols, rows);
                })
                .fontSize(14)
                .font("Consolas")
                .key("term")
                .flexible(1),
        }.spacing(0).align(Alignment::Stretch);
    }
};

int main() {
    return run<TerminalApp>(
        {.title = "Yopp — Terminal", .size = {860, 560}, .background = Color::rgb(0x1E1E1E)});
}
