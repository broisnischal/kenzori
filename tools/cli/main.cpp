// yopp CLI — the all-in-one developer tool for yopp applications.
//
//   yopp new <name>    scaffold a project
//   yopp dev           build + run + watch: rebuilds and restarts on save
//   yopp run           build (debug) and run once
//   yopp build         release build -> dist/<name>.exe
//   yopp clean         remove build artifacts
//   yopp doctor        check the toolchain
//
// The CLI locates the framework relative to its own executable (or $YOPP_HOME)
// and bakes that path into scaffolded projects, so `yopp new && yopp dev` works
// with zero configuration.

#include "yopp/fs/paths.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace fsys = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr const char* kVersion = "0.2.0";

// ---------------------------------------------------------------------------
// Console styling
// ---------------------------------------------------------------------------

namespace ansi {
constexpr const char* reset = "\x1b[0m";
constexpr const char* bold = "\x1b[1m";
constexpr const char* dim = "\x1b[2m";
constexpr const char* red = "\x1b[31m";
constexpr const char* green = "\x1b[32m";
constexpr const char* yellow = "\x1b[33m";
constexpr const char* cyan = "\x1b[36m";
} // namespace ansi

void setupConsole() {
    // Unbuffered stdout so status lines appear immediately when piped
    // (yopp dev runs forever; buffered output would never flush).
    std::setvbuf(stdout, nullptr, _IONBF, 0);
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(out, &mode)) {
        SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
#endif
}

void ok(const std::string& msg) {
    std::printf("%s✓%s %s\n", ansi::green, ansi::reset, msg.c_str());
}
void note(const std::string& msg) {
    std::printf("%s→%s %s\n", ansi::cyan, ansi::reset, msg.c_str());
}
void warn(const std::string& msg) {
    std::printf("%s!%s %s\n", ansi::yellow, ansi::reset, msg.c_str());
}
void fail(const std::string& msg) {
    std::printf("%s✗ %s%s\n", ansi::red, msg.c_str(), ansi::reset);
}

std::string seconds(Clock::time_point since) {
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - since).count();
    return ms < 1000 ? std::format("{}ms", ms) : std::format("{:.2f}s", ms / 1000.0);
}

// ---------------------------------------------------------------------------
// Processes
// ---------------------------------------------------------------------------

#ifdef _WIN32

std::wstring toWide(const std::string& utf8) {
    const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), out.data(), len);
    return out;
}

// Run a command line, inheriting the console. Returns exit code (-1 = spawn failure).
int runCommand(const std::string& cmdline) {
    std::wstring cmd = toWide(cmdline);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si,
                        &pi)) {
        return -1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return int(code);
}

// Capture the first line of a command's stdout ("" on failure).
std::string captureFirstLine(const std::string& cmdline) {
    FILE* pipe = _popen((cmdline + " 2>nul").c_str(), "r");
    if (!pipe) return {};
    char buffer[512] = {};
    if (!std::fgets(buffer, sizeof(buffer), pipe)) buffer[0] = '\0';
    _pclose(pipe);
    std::string line(buffer);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
    return line;
}

struct ChildApp {
    PROCESS_INFORMATION pi{};

    bool valid() const { return pi.hProcess != nullptr; }

    bool running() const {
        if (!valid()) return false;
        DWORD code = 0;
        return GetExitCodeProcess(pi.hProcess, &code) && code == STILL_ACTIVE;
    }

    void kill() {
        if (!valid()) return;
        if (running()) TerminateProcess(pi.hProcess, 0);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        pi = {};
    }
};

ChildApp spawnApp(const std::string& exePath) {
    ChildApp child;
    // CreateProcess wants a native absolute path (backslashes) for the image.
    const std::string native = fsys::absolute(exePath).make_preferred().string();
    std::wstring cmd = L"\"" + toWide(native) + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                   &child.pi);
    return child;
}

ChildApp* g_devChild = nullptr;

BOOL WINAPI ctrlHandler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_CLOSE_EVENT) {
        if (g_devChild) g_devChild->kill();
        std::printf("\n");
        ExitProcess(0);
    }
    return FALSE;
}

#endif // _WIN32

// ---------------------------------------------------------------------------
// Framework + project discovery
// ---------------------------------------------------------------------------

std::optional<fsys::path> frameworkRoot() {
    if (const char* env = std::getenv("YOPP_HOME")) {
        fsys::path p(env);
        if (fsys::exists(p / "include/yopp/yopp.hpp")) return p;
    }
    fsys::path dir = fsys::path(yopp::fs::executablePath()).parent_path();
    for (int i = 0; i < 6 && !dir.empty(); ++i) {
        if (fsys::exists(dir / "include/yopp/yopp.hpp")) return dir;
        dir = dir.parent_path();
    }
    return std::nullopt;
}

bool inProject() {
    return fsys::exists("CMakeLists.txt") && fsys::exists("main.cpp");
}

std::string projectName() {
    std::ifstream in("CMakeLists.txt");
    std::string line;
    while (std::getline(in, line)) {
        const auto at = line.find("project(");
        if (at == std::string::npos) continue;
        std::string name;
        for (std::size_t i = at + 8; i < line.size(); ++i) {
            const char c = line[i];
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') {
                name += c;
            } else if (!name.empty()) {
                break;
            }
        }
        if (!name.empty()) return name;
    }
    return fsys::current_path().filename().string();
}

// ---------------------------------------------------------------------------
// Source watching (for `yopp dev`)
// ---------------------------------------------------------------------------

bool isWatchedFile(const fsys::path& p) {
    const auto ext = p.extension().string();
    return ext == ".cpp" || ext == ".hpp" || ext == ".h" || ext == ".cc" ||
           p.filename() == "CMakeLists.txt";
}

std::uint64_t sourceStamp() {
    std::uint64_t stamp = 1469598103934665603ull;
    std::error_code ec;
    for (auto it = fsys::recursive_directory_iterator(".", ec);
         it != fsys::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        const auto& entry = *it;
        if (entry.is_directory(ec)) {
            const auto name = entry.path().filename().string();
            if (name == ".yopp" || name == "dist" || name == ".git" || name == "build") {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!isWatchedFile(entry.path())) continue;
        const auto mtime = fsys::last_write_time(entry.path(), ec).time_since_epoch().count();
        for (const char c : entry.path().string()) stamp = (stamp ^ std::uint8_t(c)) * 1099511628211ull;
        stamp = (stamp ^ std::uint64_t(mtime)) * 1099511628211ull;
    }
    return stamp;
}

// ---------------------------------------------------------------------------
// Build
// ---------------------------------------------------------------------------

struct BuildResult {
    int exitCode = 1;
    std::string exePath;
};

BuildResult buildProject(bool release, bool quiet) {
    BuildResult result;
    const std::string cfg = release ? "Release" : "Debug";
    const std::string dir = std::string(".yopp/build-") + (release ? "release" : "debug");

    if (!fsys::exists(fsys::path(dir) / "CMakeCache.txt")) {
        if (!quiet) note("configuring (" + cfg + ")…");
        const int rc = runCommand("cmake -S . -B " + dir + " -G Ninja -DCMAKE_BUILD_TYPE=" +
                                  cfg);
        if (rc != 0) {
            result.exitCode = rc;
            return result;
        }
    }
    result.exitCode = runCommand("cmake --build " + dir + (quiet ? " -- --quiet" : ""));
    if (result.exitCode == 0) {
        result.exePath = dir + "/" + projectName() + ".exe";
    }
    return result;
}

// ---------------------------------------------------------------------------
// Templates for `yopp new`
// ---------------------------------------------------------------------------

constexpr const char* kTemplateMain = R"(#include <yopp/yopp.hpp>

#include <format>

using namespace yopp;

struct {{name}}App : App {
    int clicks = 0;

    View body() override {
        return Center(
            VStack{
                Icon(icons::Home).size(28).color(theme::accent),
                Text("{{name}}").fontSize(30).bold(),
                Text("Edit main.cpp and save — yopp dev reloads instantly.")
                    .color(theme::textDim),
                Button(std::format("Clicked {} times", clicks),
                       [this] { clicks++; invalidate(); }),
            }
                .spacing(14));
    }
};

int main() {
    return run<{{name}}App>({.title = "{{name}}", .size = {640, 480}});
}
)";

constexpr const char* kTemplateCMake = R"(cmake_minimum_required(VERSION 3.20)
project({{name}} LANGUAGES CXX)

set(YOPP_DIR "{{yopp_dir}}" CACHE PATH "Path to the yopp framework")
set(YOPP_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(YOPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
add_subdirectory(${YOPP_DIR} yopp-framework)

add_executable({{name}} main.cpp)
target_link_libraries({{name}} PRIVATE yopp)
if(MINGW)
  target_link_options({{name}} PRIVATE -static)
endif()
)";

constexpr const char* kTemplateGitignore = R"(.yopp/
dist/
build/
)";

constexpr const char* kTemplateReadme = R"(# {{name}}

A [yopp](https://github.com/yopp) application.

```sh
yopp dev      # run with rebuild-on-save
yopp build    # release build -> dist/{{name}}.exe
```
)";

constexpr const char* kTemplateAgents = R"(# AGENTS.md — {{name}}

This is a **yopp** application (cross-platform, owner-drawn, declarative
C++20 UI framework). Full API reference for agents:
`{{yopp_dir}}/docs/AGENTS.md` — read it before making UI changes.

## Commands
- `yopp dev`   — build + run + rebuild-and-restart on save
- `yopp build` — release build into dist/
- `yopp doctor` / `yopp clean`

## Core rules
- All state lives in the `App` subclass; `body()` describes the whole UI
  from that state; mutate state then call `invalidate()`.
- Widgets are controlled: `TextField(value, onChange)` etc.
- Layout: `VStack/HStack` (+ `.spacing/.align/.justify`), `Grid` (fr/px/auto
  tracks), `Wrap`, `ZStack`, `Spacer`, `Center`; modifiers `.padding()
  .background() .border() .frame() .flexible() .onTap()`.
- Navigation `push/pop`, dialogs `showOverlay/dismissOverlay`, `showToast`.
- Services: `net::fetch` (async, callback on UI thread), `secure::*` secrets,
  `device::*`, `fs::*`, `anim::Value` for animation.
- Verify UI changes by running the app, not just compiling.
)";

std::string fillTemplate(std::string text, const std::string& key, const std::string& value) {
    const std::string tag = "{{" + key + "}}";
    for (auto at = text.find(tag); at != std::string::npos; at = text.find(tag)) {
        text.replace(at, tag.size(), value);
    }
    return text;
}

void writeFile(const fsys::path& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary);
    out << content;
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

int cmdNew(const std::string& name) {
    for (const char c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') {
            fail("project names may contain letters, digits, '-' and '_' only");
            return 1;
        }
    }
    if (fsys::exists(name)) {
        fail("'" + name + "' already exists");
        return 1;
    }
    const auto root = frameworkRoot();
    if (!root) {
        fail("cannot locate the yopp framework — set YOPP_HOME to its directory");
        return 1;
    }
    const auto t0 = Clock::now();

    std::string yoppDir = root->string();
    for (auto& c : yoppDir) {
        if (c == '\\') c = '/'; // CMake wants forward slashes
    }

    fsys::create_directories(name);
    writeFile(fsys::path(name) / "main.cpp", fillTemplate(kTemplateMain, "name", name));
    writeFile(fsys::path(name) / "CMakeLists.txt",
              fillTemplate(fillTemplate(kTemplateCMake, "name", name), "yopp_dir", yoppDir));
    writeFile(fsys::path(name) / ".gitignore", kTemplateGitignore);
    writeFile(fsys::path(name) / "README.md", fillTemplate(kTemplateReadme, "name", name));
    writeFile(fsys::path(name) / "AGENTS.md",
              fillTemplate(fillTemplate(kTemplateAgents, "name", name), "yopp_dir", yoppDir));

    ok(std::format("scaffolded {}{}{} in {}", ansi::bold, name, ansi::reset, seconds(t0)));
    note(std::format("cd {} && yopp dev", name));
    return 0;
}

int cmdBuild(bool release) {
    if (!inProject()) {
        fail("not a yopp project here — run 'yopp new <name>' first");
        return 1;
    }
    const auto t0 = Clock::now();
    const BuildResult build = buildProject(release, false);
    if (build.exitCode != 0) {
        fail("build failed");
        return build.exitCode;
    }

    std::string finalPath = build.exePath;
    if (release) {
        fsys::create_directories("dist");
        finalPath = "dist/" + projectName() + ".exe";
        fsys::copy_file(build.exePath, finalPath, fsys::copy_options::overwrite_existing);
    }
    std::error_code ec;
    const auto bytes = fsys::file_size(finalPath, ec);
    ok(std::format("built {}{}{} in {} ({:.1f} MB)", ansi::bold, finalPath, ansi::reset,
                   seconds(t0), ec ? 0.0 : double(bytes) / (1 << 20)));
    return 0;
}

int cmdRun(bool release) {
    if (!inProject()) {
        fail("not a yopp project here — run 'yopp new <name>' first");
        return 1;
    }
    const auto t0 = Clock::now();
    const BuildResult build = buildProject(release, false);
    if (build.exitCode != 0) {
        fail("build failed");
        return build.exitCode;
    }
    ok(std::format("built in {} — launching {}", seconds(t0), projectName()));
#ifdef _WIN32
    ChildApp child = spawnApp(build.exePath);
    if (!child.valid()) {
        fail("could not launch " + build.exePath);
        return 1;
    }
    WaitForSingleObject(child.pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(child.pi.hProcess, &code);
    child.kill();
    return int(code);
#else
    return runCommand(build.exePath);
#endif
}

int cmdDev() {
    if (!inProject()) {
        fail("not a yopp project here — run 'yopp new <name>' first");
        return 1;
    }
#ifdef _WIN32
    ChildApp child;
    g_devChild = &child;
    SetConsoleCtrlHandler(ctrlHandler, TRUE);

    for (;;) {
        const auto t0 = Clock::now();
        // Stop the app before linking: Windows locks the image of a running
        // process, so ninja could never overwrite the exe otherwise.
        child.kill();
        const BuildResult build = buildProject(false, false);
        std::uint64_t stamp = sourceStamp();
        if (build.exitCode == 0) {
            child = spawnApp(build.exePath);
            if (child.valid()) {
                ok(std::format(
                    "built in {} — {} is running {}(watching for changes, ctrl+c to quit){}",
                    seconds(t0), projectName(), ansi::dim, ansi::reset));
            } else {
                fail("built, but could not launch " + build.exePath);
            }
        } else {
            fail("build failed — fix the error and save to retry");
        }

        bool announcedExit = false;
        while (sourceStamp() == stamp) {
            Sleep(400);
            if (build.exitCode == 0 && !child.running() && !announcedExit) {
                note("app window closed — will relaunch on next save");
                announcedExit = true;
            }
        }
        std::printf("%s↻ change detected — rebuilding…%s\n", ansi::cyan, ansi::reset);
    }
#else
    fail("yopp dev is not implemented on this platform yet");
    return 1;
#endif
}

int cmdClean() {
    std::error_code ec;
    const auto removed = fsys::remove_all(".yopp", ec);
    fsys::remove_all("dist", ec);
    ok(std::format("cleaned ({} files)", removed));
    return 0;
}

int cmdDoctor() {
    std::printf("%syopp doctor%s\n", ansi::bold, ansi::reset);
    bool healthy = true;

    auto check = [&](const std::string& label, const std::string& probe,
                     const std::string& hint) {
        const std::string version = captureFirstLine(probe);
        if (!version.empty()) {
            ok(label + ": " + version);
        } else {
            fail(label + ": not found — " + hint);
            healthy = false;
        }
    };

    check("cmake", "cmake --version", "install from cmake.org or 'scoop install cmake'");
    check("ninja", "ninja --version", "'scoop install ninja'");
    const std::string gcc = captureFirstLine("g++ --version");
    const std::string msvc = captureFirstLine("cl 2>&1");
    if (!gcc.empty()) ok("compiler: " + gcc);
    else if (!msvc.empty()) ok("compiler: MSVC");
    else {
        fail("compiler: no g++ or cl on PATH — 'scoop install gcc'");
        healthy = false;
    }

    if (const auto root = frameworkRoot()) {
        ok("framework: " + root->string());
    } else {
        fail("framework: not found — set YOPP_HOME");
        healthy = false;
    }

    std::printf(healthy ? "%severything looks good.%s\n" : "%sfix the issues above.%s\n",
                healthy ? ansi::green : ansi::yellow, ansi::reset);
    return healthy ? 0 : 1;
}

void printHelp() {
    std::printf(
        "%syopp %s%s — build native apps like it's bun\n\n"
        "%susage:%s yopp <command> [options]\n\n"
        "  %snew%s <name>      scaffold a new application\n"
        "  %sdev%s             build + run + rebuild-and-restart on save\n"
        "  %srun%s [--release] build and run once\n"
        "  %sbuild%s [--debug] release build into dist/ (default: release)\n"
        "  %sclean%s           remove build artifacts\n"
        "  %sdoctor%s          check the toolchain\n"
        "  %sversion%s         print the version\n",
        ansi::bold, kVersion, ansi::reset, ansi::bold, ansi::reset, ansi::cyan, ansi::reset,
        ansi::cyan, ansi::reset, ansi::cyan, ansi::reset, ansi::cyan, ansi::reset, ansi::cyan,
        ansi::reset, ansi::cyan, ansi::reset, ansi::cyan, ansi::reset);
}

int main(int argc, char** argv) {
    setupConsole();

    const std::string cmd = argc > 1 ? argv[1] : "help";
    std::vector<std::string> args(argv + std::min(argc, 2), argv + argc);
    auto hasFlag = [&](const std::string& f) {
        for (const auto& a : args)
            if (a == f) return true;
        return false;
    };

    if (cmd == "new") {
        if (args.empty() || args[0][0] == '-') {
            fail("usage: yopp new <name>");
            return 1;
        }
        return cmdNew(args[0]);
    }
    if (cmd == "dev") return cmdDev();
    if (cmd == "run") return cmdRun(hasFlag("--release"));
    if (cmd == "build") return cmdBuild(!hasFlag("--debug"));
    if (cmd == "clean") return cmdClean();
    if (cmd == "doctor") return cmdDoctor();
    if (cmd == "version" || cmd == "--version" || cmd == "-v") {
        std::printf("yopp %s\n", kVersion);
        return 0;
    }
    printHelp();
    return cmd == "help" || cmd == "--help" ? 0 : 1;
}
