#pragma once

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace sl {

// One ordered lane for transport commands, two workers for regular requests,
// and one for thumbnails. Slow image downloads cannot delay playback commands.
class TaskQueue {
    using Task = std::function<void()>;
    struct Worker {
        std::thread thread;
        bool running = false;
    };
    struct Lane {
        std::condition_variable wake;
        std::deque<Task> pending;
        size_t idle = 0;
    };
    std::mutex mutex_;
    bool stopping_ = false;
    Lane control_, normal_, low_;
    std::array<Worker, 4> workers_;

    void run(Lane& lane, Worker& worker) {
        std::unique_lock lock(mutex_);
        for (;;) {
            ++lane.idle;
            lane.wake.wait_for(lock, std::chrono::seconds(20), [&] {
                return stopping_ || !lane.pending.empty();
            });
            --lane.idle;
            if (stopping_ || lane.pending.empty()) {
                worker.running = false;
                return;
            }
            {
                auto task = std::move(lane.pending.front());
                lane.pending.pop_front();
                lock.unlock();
                task();
            }
            lock.lock();
        }
    }

    bool enqueue(Lane& lane, size_t first, size_t end, size_t limit, Task task) {
        std::lock_guard lock(mutex_);
        if (stopping_ || !task || lane.pending.size() >= limit) return false;
        if (lane.pending.size() >= lane.idle) {
            for (size_t i = first; i != end; ++i) {
                Worker& worker = workers_[i];
                if (worker.running) continue;
                // Only a worker that has already released the lock on exit can be joined here.
                if (worker.thread.joinable()) worker.thread.join();
                try {
                    worker.thread = std::thread([this, &lane, &worker] { run(lane, worker); });
                } catch (const std::system_error&) {
                    return false;
                }
                worker.running = true;
                break;
            }
        }
        lane.pending.push_back(std::move(task));
        lane.wake.notify_one();
        return true;
    }

public:
    bool post(Task task)         { return enqueue(normal_, 0, 2, 48, std::move(task)); }
    bool post_control(Task task) { return enqueue(control_, 2, 3, 32, std::move(task)); }
    bool post_low(Task task)     { return enqueue(low_, 3, 4, 48, std::move(task)); }

    // Called by the owning UI thread before releasing any objects used by jobs.
    void shutdown() {
        std::array<std::deque<Task>, 3> discarded;
        {
            std::lock_guard lock(mutex_);
            if (stopping_) return;
            stopping_ = true;
            size_t i = 0;
            for (Lane* lane : {&control_, &normal_, &low_}) {
                lane->pending.swap(discarded[i++]);
                lane->wake.notify_all();
            }
        }
        // Captures can release other resources or schedule follow-up work.
        // Run their destructors outside the queue lock.
        for (auto& pending : discarded) pending.clear();
        for (auto& worker : workers_) {
            if (worker.thread.joinable()) worker.thread.join();
        }
    }

    ~TaskQueue() { shutdown(); }
};

} // namespace sl
