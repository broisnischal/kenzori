#include "yopp/ui/animation.hpp"

#include "yopp/async/dispatch.hpp"

#include <algorithm>
#include <unordered_set>

namespace yopp::anim {

struct Scheduler {
    std::unordered_set<Value*> active;
    std::uint64_t timer = 0;
    std::function<void()> requestFrame;

    static Scheduler& instance() {
        static Scheduler s;
        return s;
    }

    void add(Value* v) {
        active.insert(v);
        if (!timer) {
            timer = async::setInterval(std::chrono::milliseconds(16), [this] { tick(); });
        }
    }

    void remove(Value* v) { active.erase(v); }

    void tick() {
        for (auto it = active.begin(); it != active.end();) {
            (*it)->get(); // samples; flips active_ off when finished
            it = (*it)->animating() ? std::next(it) : active.erase(it);
        }
        if (active.empty() && timer) {
            async::clearTimer(timer);
            timer = 0;
        }
        if (requestFrame) requestFrame();
    }
};

namespace {

float ease(Easing e, float t) {
    switch (e) {
    case Easing::Linear: return t;
    case Easing::EaseIn: return t * t;
    case Easing::EaseOut: return 1 - (1 - t) * (1 - t);
    case Easing::EaseInOut:
        return t < 0.5f ? 2 * t * t : 1 - 2 * (1 - t) * (1 - t);
    }
    return t;
}

} // namespace

Value::~Value() {
    Scheduler::instance().remove(this);
}

float Value::get() const {
    if (!active_) return to_;
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start_);
    if (elapsed >= duration_ || duration_.count() <= 0) {
        active_ = false;
        from_ = to_;
        return to_;
    }
    const float t = float(elapsed.count()) / float(duration_.count());
    return from_ + (to_ - from_) * ease(easing_, std::clamp(t, 0.0f, 1.0f));
}

void Value::set(float v) {
    from_ = to_ = v;
    active_ = false;
    Scheduler::instance().remove(this);
}

void Value::animateTo(float target, std::chrono::milliseconds duration, Easing easing) {
    from_ = get();
    to_ = target;
    duration_ = duration;
    easing_ = easing;
    start_ = std::chrono::steady_clock::now();
    active_ = true;
    Scheduler::instance().add(this);
}

namespace detail {
void setFrameCallback(std::function<void()> requestFrame) {
    Scheduler::instance().requestFrame = std::move(requestFrame);
}
} // namespace detail

} // namespace yopp::anim
