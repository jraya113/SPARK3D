#include "worker.hpp"

#include <condition_variable>
#include <deque>
#include <thread>
#include <utility>

namespace spark3d::drawing::detail {

namespace {

class Worker {
public:
    Worker() : thread_([this]() { Run(); }) {}
    ~Worker() {
        {
            const std::lock_guard lock(mutex_);
            ending_ = true;
            jobs_.clear();
        }
        added_.notify_one();
        thread_.join();
    }
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    void Add(std::function<void()> job) {
        {
            const std::lock_guard lock(mutex_);
            jobs_.push_back(std::move(job));
        }
        added_.notify_one();
    }

private:
    void Run() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock lock(mutex_);
                added_.wait(lock, [this]() { return ending_ || !jobs_.empty(); });
                if (ending_) {
                    return;
                }
                job = std::move(jobs_.front());
                jobs_.pop_front();
            }
            job();
        }
    }

    std::mutex mutex_;
    std::condition_variable added_;
    std::deque<std::function<void()>> jobs_;
    bool ending_ = false;
    std::thread thread_; // The last member, because it uses the others from the start.
};

} // namespace

std::mutex& Computing() {
    static std::mutex mutex;
    return mutex;
}

void RunLater(std::function<void()> job) {
    static_cast<void>(Computing()); // Made first, so that it is still there when the worker ends.
    static Worker worker;
    worker.Add(std::move(job));
}

} // namespace spark3d::drawing::detail
