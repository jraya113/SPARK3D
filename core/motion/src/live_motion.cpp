#include "spark3d/motion/live_motion.hpp"

#include "spark3d/motion/motion_engine.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace spark3d::motion {

struct LiveMotion::Impl {
    StudyScene model;
    std::unique_ptr<IMotionEngine> engine; // Only the thread uses it.

    mutable std::mutex guard; // For everything below
    std::condition_variable_any wake;
    std::vector<std::function<void(IMotionEngine&)>> wishes;
    Moment now;
    std::string error;
    bool isPaused = false;

    std::jthread thread; // Last, so that it ends before the rest goes

    void Run(const std::stop_token& stop) {
        using Clock = std::chrono::steady_clock;
        constexpr double kPicture = 1.0 / 60.0;
        auto next = Clock::now();
        while (!stop.stop_requested()) {
            std::vector<std::function<void(IMotionEngine&)>> todo;
            {
                std::unique_lock lock(guard);
                if (isPaused) {
                    wake.wait(lock, stop, [this]() { return !isPaused; });
                    next = Clock::now();
                }
                todo = std::exchange(wishes, {});
            }
            for (const auto& wish : todo) {
                wish(*engine);
            }
            const auto done = engine->Advance(kPicture);
            auto moment = engine->Now();
            {
                const std::lock_guard lock(guard);
                if (!done) {
                    error = done.error;
                    return;
                }
                now = std::move(moment);
            }
            next += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(kPicture));
            // A slow computer shows it slower instead of catching up in jumps.
            next = std::max(next, Clock::now() - std::chrono::milliseconds(2));
            std::unique_lock lock(guard);
            wake.wait_until(lock, stop, next, []() { return false; });
        }
    }

    void Wish(std::function<void(IMotionEngine&)> wish) {
        const std::lock_guard lock(guard);
        wishes.push_back(std::move(wish));
    }
};

kernel::Result<std::unique_ptr<LiveMotion>> LiveMotion::Start(StudyScene model) {
    using Out = kernel::Result<std::unique_ptr<LiveMotion>>;
    auto engine = MakeMotionEngine(model.scene);
    if (!engine) {
        return Out::Failure(engine.error);
    }
    auto impl = std::make_unique<Impl>();
    impl->model = std::move(model);
    impl->engine = std::move(engine.value);
    impl->now = impl->engine->Now();
    auto* own = impl.get();
    impl->thread = std::jthread([own](const std::stop_token& stop) { own->Run(stop); });
    return Out::Success(std::unique_ptr<LiveMotion>(new LiveMotion(std::move(impl))));
}

LiveMotion::LiveMotion(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
LiveMotion::~LiveMotion() = default;

const StudyScene& LiveMotion::Model() const { return impl_->model; }

std::vector<document::ComponentPlace> LiveMotion::Places() const {
    const std::lock_guard lock(impl_->guard);
    return impl_->model.PlacesAt(impl_->now);
}

std::string LiveMotion::Error() const {
    const std::lock_guard lock(impl_->guard);
    return impl_->error;
}

void LiveMotion::SetPaused(bool paused) {
    {
        const std::lock_guard lock(impl_->guard);
        impl_->isPaused = paused;
    }
    impl_->wake.notify_all();
}

void LiveMotion::SetGravity(const Vec3& g) {
    impl_->Wish([g](IMotionEngine& engine) { engine.SetGravity(g); });
}

void LiveMotion::SetCollides(bool collides) {
    impl_->Wish([collides](IMotionEngine& engine) { engine.SetCollides(collides); });
}

bool LiveMotion::Grab(const std::string& bodyId, const Vec3& point) {
    const auto& parts = impl_->model.parts;
    const auto found = std::find_if(parts.begin(), parts.end(), [&](const auto& p) { return p.bodyId == bodyId; });
    if (found == parts.end()) {
        return false;
    }
    const auto index = static_cast<std::size_t>(found - parts.begin());
    if (impl_->model.scene.bodies[index].fixed) {
        return false;
    }
    impl_->Wish([index, point](IMotionEngine& engine) { engine.Grab(index, point); });
    return true;
}

void LiveMotion::PullTo(const Vec3& target) {
    impl_->Wish([target](IMotionEngine& engine) { engine.PullTo(target); });
}

void LiveMotion::Release() {
    impl_->Wish([](IMotionEngine& engine) { engine.Release(); });
}

} // namespace spark3d::motion
