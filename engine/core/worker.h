#pragma once

// One thread that runs jobs in the order they were posted (docs/XR_PORT_AUDIT.md E16): the frame thread hands it a file
// write or a sync to storage and returns at once, since in XR the frame thread also carries the player's head and hands.
// flush() waits until everything posted so far has run: a pause or a shutdown, where a save must be on disk before the
// app goes.

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace warlok::core {

class Worker {
public:
    Worker() = default;
    ~Worker() { stop(); }
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    // Starts the thread; on_start runs first, on it (xr::IXrSession::register_worker_thread). A second start does nothing.
    void start(std::function<void()> on_start = {}) {
        std::lock_guard<std::mutex> lock(m_);
        if (started_) return;
        started_ = true;
        quit_ = false;
        th_ = std::thread([this, fn = std::move(on_start)] {
            if (fn) fn();
            run();
        });
    }

    bool started() const {
        std::lock_guard<std::mutex> lock(m_);
        return started_;
    }

    // Queues a job. With no thread (never started, or stopped: tools, tests, before the game is up) it runs here and now,
    // so a caller never has to know which it is.
    void post(std::function<void()> job) {
        {
            std::unique_lock<std::mutex> lock(m_);
            if (started_ && !quit_) {
                q_.push_back(std::move(job));
                lock.unlock();
                cv_job_.notify_one();
                return;
            }
        }
        job();
    }

    // Blocks until every job posted before the call has run.
    void flush() {
        std::unique_lock<std::mutex> lock(m_);
        if (!started_) return;
        cv_idle_.wait(lock, [this] { return q_.empty() && !busy_; });
    }

    // Runs what is queued, then ends the thread. post() afterwards runs in place.
    void stop() {
        {
            std::lock_guard<std::mutex> lock(m_);
            if (!started_) return;
            quit_ = true;
        }
        cv_job_.notify_all();
        if (th_.joinable()) th_.join();
        std::lock_guard<std::mutex> lock(m_);
        started_ = false;
    }

    size_t pending() const {
        std::lock_guard<std::mutex> lock(m_);
        return q_.size() + (busy_ ? 1u : 0u);
    }

private:
    void run() {
        std::unique_lock<std::mutex> lock(m_);
        for (;;) {
            cv_job_.wait(lock, [this] { return quit_ || !q_.empty(); });
            if (q_.empty()) break;   // quit asked and nothing left to do
            std::function<void()> job = std::move(q_.front());
            q_.pop_front();
            busy_ = true;
            lock.unlock();
            job();
            job = nullptr;           // its captures (a save's bytes) go before the lock is taken again
            lock.lock();
            busy_ = false;
            if (q_.empty()) cv_idle_.notify_all();
        }
    }

    mutable std::mutex m_;
    std::condition_variable cv_job_, cv_idle_;
    std::deque<std::function<void()>> q_;
    std::thread th_;
    bool started_ = false, quit_ = false, busy_ = false;
};

// The app's file-writing thread: the saves and the log's sync to storage, in the order they were asked for. The game starts
// it (WarlokXrGame::init) and stops it (shutdown); the Android app flushes it when the activity pauses.
inline Worker& io_worker() {
    static Worker w;
    return w;
}

} // namespace warlok::core
