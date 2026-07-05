#pragma once

#include <chrono>
#include <cstdint>
#include <functional>

// Main-thread dispatch and timers, integrated with the platform event loop.
// This is what makes background work (HTTP, file IO, computation) safe to
// combine with the single-threaded UI: finish on any thread, then hop back.

namespace yopp::async {

// Queue `task` to run on the UI thread. Safe to call from any thread once the
// first window exists; before that the task runs inline on the caller.
void postToMainThread(std::function<void()> task);

// One-shot / repeating timers on the UI thread. Return an id for clearTimer.
std::uint64_t setTimeout(std::chrono::milliseconds delay, std::function<void()> task);
std::uint64_t setInterval(std::chrono::milliseconds period, std::function<void()> task);
void clearTimer(std::uint64_t id);

namespace detail {
// Called by the platform backend when the first window is created.
void ensureDispatcher();
} // namespace detail

} // namespace yopp::async
