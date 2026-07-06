// Linux main-thread dispatch + timers. There is no OS message pump like
// Win32, so we run our own: a self-pipe wakes poll() when a task is queued,
// and a timer heap computes the poll timeout. The X11 event loop
// (linux_platform.cpp) polls dispatchFd() alongside the X connection fd and
// calls pump() to drain tasks and fire due timers.

#include "yopp/async/dispatch.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <vector>

namespace yopp::async {

namespace {

using Clock = std::chrono::steady_clock;

struct Timer {
    std::uint64_t id;
    Clock::time_point next;
    std::chrono::milliseconds interval;
    bool repeat;
    std::function<void()> fn;
};

std::mutex g_mutex;
std::vector<std::function<void()>> g_tasks;
std::vector<Timer> g_timers;
std::uint64_t g_nextTimerId = 1;
int g_pipe[2] = {-1, -1};

void ensurePipe() {
    if (g_pipe[0] == -1) {
        // Non-blocking so pump()'s drain loop returns EAGAIN on an empty pipe
        // instead of blocking the event loop; CLOEXEC to avoid fd leaks.
        if (pipe2(g_pipe, O_NONBLOCK | O_CLOEXEC) != 0) return;
    }
}

std::uint64_t addTimer(std::chrono::milliseconds interval, std::function<void()> fn,
                       bool repeat) {
    std::lock_guard lock(g_mutex);
    ensurePipe();
    const std::uint64_t id = g_nextTimerId++;
    g_timers.push_back({id, Clock::now() + interval, interval, repeat, std::move(fn)});
    if (g_pipe[1] != -1) {
        const char byte = 1;
        [[maybe_unused]] ssize_t n = write(g_pipe[1], &byte, 1); // wake poll to recompute timeout
    }
    return id;
}

} // namespace

namespace detail {

void ensureDispatcher() {
    std::lock_guard lock(g_mutex);
    ensurePipe();
}

// Read end of the self-pipe, for the event loop's poll set.
int dispatchFd() {
    std::lock_guard lock(g_mutex);
    ensurePipe();
    return g_pipe[0];
}

// Drain queued tasks and fire due timers; returns ms until the next timer
// (or -1 for "no timers, block indefinitely").
int pump() {
    std::vector<std::function<void()>> tasks;
    std::vector<std::function<void()>> due;
    {
        std::lock_guard lock(g_mutex);
        char drain[256];
        while (g_pipe[0] != -1 && read(g_pipe[0], drain, sizeof(drain)) > 0) {
        }
        tasks.swap(g_tasks);
        const auto now = Clock::now();
        for (auto it = g_timers.begin(); it != g_timers.end();) {
            if (it->next <= now) {
                due.push_back(it->fn);
                if (it->repeat) {
                    it->next = now + it->interval;
                    ++it;
                } else {
                    it = g_timers.erase(it);
                }
            } else {
                ++it;
            }
        }
    }
    for (auto& t : tasks) t();
    for (auto& t : due) t();

    std::lock_guard lock(g_mutex);
    if (g_timers.empty()) return -1;
    const auto now = Clock::now();
    auto soonest = g_timers.front().next;
    for (const auto& t : g_timers) soonest = std::min(soonest, t.next);
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(soonest - now).count();
    return int(std::max<std::int64_t>(0, ms));
}

} // namespace detail

void postToMainThread(std::function<void()> task) {
    if (!task) return;
    std::lock_guard lock(g_mutex);
    if (g_pipe[1] == -1) { // no loop yet
        task();
        return;
    }
    g_tasks.push_back(std::move(task));
    const char byte = 1;
    [[maybe_unused]] ssize_t n = write(g_pipe[1], &byte, 1);
}

std::uint64_t setTimeout(std::chrono::milliseconds delay, std::function<void()> task) {
    return addTimer(delay, std::move(task), false);
}

std::uint64_t setInterval(std::chrono::milliseconds period, std::function<void()> task) {
    return addTimer(period, std::move(task), true);
}

void clearTimer(std::uint64_t id) {
    std::lock_guard lock(g_mutex);
    std::erase_if(g_timers, [id](const Timer& t) { return t.id == id; });
}

} // namespace yopp::async
