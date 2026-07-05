// Main-thread dispatch and timers via a message-only window. PostMessage is
// thread-safe, which is the entire trick: worker threads heap-allocate a
// task, post its pointer, and the wndproc (running on the UI thread) runs it.

#include "win32_util.hpp"

#include "yopp/async/dispatch.hpp"

#include <memory>
#include <mutex>
#include <unordered_map>

namespace yopp::async {

namespace {

constexpr UINT kDispatchMsg = WM_APP + 0x71;

HWND g_dispatchWindow = nullptr;

struct TimerEntry {
    std::function<void()> task;
    bool repeat = true;
};

std::mutex g_timerMutex;
std::unordered_map<UINT_PTR, TimerEntry> g_timers;
UINT_PTR g_nextTimerId = 1;

LRESULT CALLBACK dispatchProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == kDispatchMsg) {
        std::unique_ptr<std::function<void()>> task(
            reinterpret_cast<std::function<void()>*>(lp));
        if (task && *task) (*task)();
        return 0;
    }
    if (msg == WM_TIMER) {
        std::function<void()> task;
        {
            std::lock_guard lock(g_timerMutex);
            auto it = g_timers.find(wp);
            if (it != g_timers.end()) {
                task = it->second.task;
                if (!it->second.repeat) {
                    KillTimer(hwnd, wp);
                    g_timers.erase(it);
                }
            }
        }
        if (task) task();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

UINT_PTR startTimer(std::chrono::milliseconds interval, std::function<void()> task,
                    bool repeat) {
    detail::ensureDispatcher();
    UINT_PTR id;
    {
        std::lock_guard lock(g_timerMutex);
        id = g_nextTimerId++;
        g_timers[id] = {std::move(task), repeat};
    }
    SetTimer(g_dispatchWindow, id, UINT(interval.count()), nullptr);
    return id;
}

} // namespace

namespace detail {

void ensureDispatcher() {
    if (g_dispatchWindow) return;
    WNDCLASSW wc{};
    wc.lpfnWndProc = dispatchProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"YoppDispatch";
    RegisterClassW(&wc);
    g_dispatchWindow = CreateWindowExW(0, L"YoppDispatch", L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                       nullptr, wc.hInstance, nullptr);
}

} // namespace detail

void postToMainThread(std::function<void()> task) {
    if (!task) return;
    if (!g_dispatchWindow) {
        // No event loop yet — run inline (startup, tests, CLI mode).
        task();
        return;
    }
    auto* heapTask = new std::function<void()>(std::move(task));
    if (!PostMessageW(g_dispatchWindow, kDispatchMsg, 0, reinterpret_cast<LPARAM>(heapTask))) {
        delete heapTask;
    }
}

std::uint64_t setTimeout(std::chrono::milliseconds delay, std::function<void()> task) {
    return startTimer(delay, std::move(task), false);
}

std::uint64_t setInterval(std::chrono::milliseconds period, std::function<void()> task) {
    return startTimer(period, std::move(task), true);
}

void clearTimer(std::uint64_t id) {
    std::lock_guard lock(g_timerMutex);
    if (g_timers.erase(id) && g_dispatchWindow) KillTimer(g_dispatchWindow, UINT_PTR(id));
}

} // namespace yopp::async
