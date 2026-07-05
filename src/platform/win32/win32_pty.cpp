// Pseudo-terminal via ConPTY (Windows 10 1809+). A child process is attached
// to a pseudo console; we exchange bytes over two pipes and resize with
// ResizePseudoConsole. A reader thread pumps output onto the UI thread.

#include "win32_util.hpp"

#include "yopp/async/dispatch.hpp"
#include "yopp/term/pty.hpp"

#include <atomic>
#include <thread>
#include <vector>

namespace yopp::term {

namespace {

using platform::win32::widen;

// ConPTY entry points are resolved dynamically so the library still links on
// older SDKs; spawn() fails gracefully if the OS lacks ConPTY.
using CreatePCFn = HRESULT(WINAPI*)(COORD, HANDLE, HANDLE, DWORD, void**);
using ResizePCFn = HRESULT(WINAPI*)(void*, COORD);
using ClosePCFn = void(WINAPI*)(void*);

struct ConPtyApi {
    CreatePCFn create = nullptr;
    ResizePCFn resize = nullptr;
    ClosePCFn close = nullptr;
    bool ok() const { return create && resize && close; }
};

const ConPtyApi& conpty() {
    static ConPtyApi api = [] {
        ConPtyApi a;
        HMODULE k = GetModuleHandleW(L"kernel32.dll");
        a.create = reinterpret_cast<CreatePCFn>(
            reinterpret_cast<void*>(GetProcAddress(k, "CreatePseudoConsole")));
        a.resize = reinterpret_cast<ResizePCFn>(
            reinterpret_cast<void*>(GetProcAddress(k, "ResizePseudoConsole")));
        a.close = reinterpret_cast<ClosePCFn>(
            reinterpret_cast<void*>(GetProcAddress(k, "ClosePseudoConsole")));
        return a;
    }();
    return api;
}

class ConPty : public Pty {
public:
    ~ConPty() override { close(); }

    bool spawn(const std::string& command, int cols, int rows) override {
        if (!conpty().ok()) return false;

        HANDLE inRead = nullptr, outWrite = nullptr;
        if (!CreatePipe(&inRead, &inputWrite_, nullptr, 0)) return false;
        if (!CreatePipe(&outputRead_, &outWrite, nullptr, 0)) {
            CloseHandle(inRead);
            return false;
        }

        const COORD size{SHORT(cols), SHORT(rows)};
        if (FAILED(conpty().create(size, inRead, outWrite, 0, &hpc_))) {
            CloseHandle(inRead);
            CloseHandle(outWrite);
            return false;
        }
        // The PTY owns copies of these ends now.
        CloseHandle(inRead);
        CloseHandle(outWrite);

        // STARTUPINFOEX carrying the pseudoconsole attribute.
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(si);
        SIZE_T attrSize = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
        attrList_.resize(attrSize);
        si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrList_.data());
        if (!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attrSize)) {
            return false;
        }
        attrInited_ = true;
        if (!UpdateProcThreadAttribute(si.lpAttributeList, 0,
                                       0x00020016 /*PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE*/,
                                       hpc_, sizeof(hpc_), nullptr, nullptr)) {
            return false;
        }

        std::wstring cmd = widen(command);
        cmd.push_back(L'\0');
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                            EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                            &si.StartupInfo, &pi)) {
            return false;
        }
        child_ = pi.hProcess;
        CloseHandle(pi.hThread);
        alive_ = true;

        reader_ = std::thread([this] { readLoop(); });
        waiter_ = std::thread([this] {
            WaitForSingleObject(child_, INFINITE);
            DWORD code = 0;
            GetExitCodeProcess(child_, &code);
            alive_ = false;
            auto cb = onExit;
            async::postToMainThread([cb, code] {
                if (cb) cb(int(code));
            });
        });
        return true;
    }

    void write(const std::string& data) override {
        if (inputWrite_ && !data.empty()) {
            DWORD written = 0;
            WriteFile(inputWrite_, data.data(), DWORD(data.size()), &written, nullptr);
        }
    }

    void resize(int cols, int rows) override {
        if (hpc_) conpty().resize(hpc_, COORD{SHORT(cols), SHORT(rows)});
    }

    bool alive() const override { return alive_; }

    void close() override {
        alive_ = false;
        // Closing the PTY signals EOF to the child and unblocks the reader.
        if (hpc_) {
            conpty().close(hpc_);
            hpc_ = nullptr;
        }
        if (inputWrite_) {
            CloseHandle(inputWrite_);
            inputWrite_ = nullptr;
        }
        if (outputRead_) {
            CloseHandle(outputRead_);
            outputRead_ = nullptr;
        }
        if (reader_.joinable()) reader_.join();
        if (waiter_.joinable()) waiter_.join();
        if (child_) {
            CloseHandle(child_);
            child_ = nullptr;
        }
        if (attrInited_) {
            DeleteProcThreadAttributeList(
                reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrList_.data()));
            attrInited_ = false;
        }
    }

private:
    void readLoop() {
        char buffer[4096];
        for (;;) {
            DWORD read = 0;
            if (!ReadFile(outputRead_, buffer, sizeof(buffer), &read, nullptr) || read == 0) {
                break;
            }
            std::string chunk(buffer, read);
            auto cb = onOutput;
            async::postToMainThread([cb, chunk = std::move(chunk)]() mutable {
                if (cb) cb(std::move(chunk));
            });
        }
    }

    void* hpc_ = nullptr;
    HANDLE inputWrite_ = nullptr;
    HANDLE outputRead_ = nullptr;
    HANDLE child_ = nullptr;
    std::vector<char> attrList_;
    bool attrInited_ = false;
    std::thread reader_;
    std::thread waiter_;
    std::atomic<bool> alive_{false};
};

} // namespace

std::unique_ptr<Pty> createPty() {
    return std::make_unique<ConPty>();
}

} // namespace yopp::term
