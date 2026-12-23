#pragma once

#include <condition_variable>
#include <mutex>
#include <optional>
#include <stop_token>

namespace muxora {

// Something that another thread is going to tell.
template <typename T>
class Answer {
public:
    void give(T value)
    {
        const std::lock_guard lock(mutex_);
        value_ = std::move(value);
        arrived_.notify_all();
    }
    // Nothing when it was stopped before.
    std::optional<T> wait(const std::stop_token& stop)
    {
        std::unique_lock lock(mutex_);
        arrived_.wait(lock, stop, [this] { return value_.has_value(); });
        return value_;
    }

private:
    std::mutex mutex_;
    std::condition_variable_any arrived_;
    std::optional<T> value_;
};

} // namespace muxora
