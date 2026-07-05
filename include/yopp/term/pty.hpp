#pragma once

#include <functional>
#include <memory>
#include <string>

// Pseudo-terminal: spawn a child process (a shell, ssh, any CLI program)
// attached to a PTY, exchange raw bytes, and resize it. Windows uses ConPTY;
// Unix backends use forkpty. Output arrives on the UI thread so callbacks may
// touch app state directly.

namespace yopp::term {

class Pty {
public:
    virtual ~Pty() = default;

    // Launch `command` (e.g. "cmd.exe", "powershell", "/bin/bash") at the given
    // grid size. Returns false if the process couldn't start.
    virtual bool spawn(const std::string& command, int cols, int rows) = 0;

    // Send raw bytes to the child's stdin.
    virtual void write(const std::string& data) = 0;

    // Tell the PTY the grid was resized.
    virtual void resize(int cols, int rows) = 0;

    virtual bool alive() const = 0;
    virtual void close() = 0;

    // Delivered on the UI thread.
    std::function<void(std::string)> onOutput;
    std::function<void(int)> onExit; // exit code
};

std::unique_ptr<Pty> createPty();

} // namespace yopp::term
