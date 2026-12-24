#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>

namespace muxora {

// Does one thing after the other on a thread of its own. Nobody has to wait
// for that at the end: a job that is under way is told to stop, and goes on
// by itself until it does. So it must hold whatever it needs.
class BackgroundJobs {
public:
    using Job = std::function<void(const std::stop_token& stop)>;

    ~BackgroundJobs() { state_->stop.request_stop(); }

    void add(Job job)
    {
        const std::scoped_lock lock(state_->mutex);
        state_->jobs.push_back(std::move(job));
        state_->added.notify_one();
        if (std::exchange(started_, true))
            return;
        std::thread([state = state_] {
            const std::stop_token stop = state->stop.get_token();
            for (;;) {
                std::unique_lock lock(state->mutex);
                if (!state->added.wait(lock, stop, [&] { return !state->jobs.empty(); }) || stop.stop_requested())
                    return;
                const Job job = std::move(state->jobs.front());
                state->jobs.pop_front();
                lock.unlock();
                job(stop);
            }
        }).detach();
    }

private:
    struct State {
        std::mutex mutex;
        std::condition_variable_any added;
        std::deque<Job> jobs;
        std::stop_source stop;
    };
    const std::shared_ptr<State> state_ = std::make_shared<State>();
    bool started_ = false;
};

} // namespace muxora
