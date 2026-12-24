#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stop_token>

namespace muxora {

// Shared by all that move data in one direction.
class SpeedLimit {
public:
    void set(qint64 bytesPerSecond) // 0: none.
    {
        const std::scoped_lock lock(mutex_);
        limit_ = bytesPerSecond;
        next_ = {};
        changed_.notify_all();
    }

    // Waits until it is time for as many bytes.
    void take(qint64 bytes, const std::stop_token& stop)
    {
        std::unique_lock lock(mutex_);
        if (limit_ == 0)
            return;
        const auto start = std::max(next_, Clock::now());
        next_ = start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(bytes) / double(limit_)));
        const qint64 limit = limit_;
        changed_.wait_until(lock, stop, start, [&] { return limit_ != limit; });
    }

private:
    using Clock = std::chrono::steady_clock;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    qint64 limit_ = 0;
    Clock::time_point next_;
};

} // namespace muxora
