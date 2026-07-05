#pragma once

#include <chrono>
#include <functional>

// Animated values for the rebuild-the-world model: keep anim::Value objects
// in your App state, sample them in body(), and call animateTo() to start a
// transition. A shared ticker repaints ~60 fps while any value is animating,
// so body() re-samples every frame:
//
//   struct MyApp : App {
//       anim::Value progress{0};
//       View body() override { return ProgressBar(progress); }
//       void go() { progress.animateTo(1.0f, std::chrono::milliseconds(600)); }
//   };

namespace yopp::anim {

enum class Easing { Linear, EaseIn, EaseOut, EaseInOut };

class Value {
public:
    explicit Value(float initial = 0) : from_(initial), to_(initial) {}
    ~Value();

    Value(const Value&) = delete;
    Value& operator=(const Value&) = delete;

    float get() const;
    operator float() const { return get(); }

    void set(float v); // jump, no animation
    void animateTo(float target, std::chrono::milliseconds duration,
                   Easing easing = Easing::EaseInOut);

    bool animating() const { return active_; }

private:
    friend struct Scheduler;
    mutable float from_, to_;
    mutable bool active_ = false;
    std::chrono::steady_clock::time_point start_{};
    std::chrono::milliseconds duration_{0};
    Easing easing_ = Easing::EaseInOut;
};

namespace detail {
// Wired by the framework runtime: called every animation tick to repaint.
void setFrameCallback(std::function<void()> requestFrame);
} // namespace detail

} // namespace yopp::anim
