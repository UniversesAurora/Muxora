#include "ssh_loop.hpp"

#include "ssh_connection.hpp"

#include <QDeadlineTimer>
#include <algorithm>
#include <libssh/libssh.h>
#include <thread>

namespace muxora {
namespace {

// So that one busy server does not hold up all the others.
constexpr size_t mostLoops = 4;

} // namespace

SshLoop& SshLoop::next()
{
    static std::mutex mutex;
    static std::vector<SshLoop*> loops;
    const std::lock_guard lock(mutex);
    const auto least = std::min_element(loops.begin(), loops.end(),
                                        [](const SshLoop* a, const SshLoop* b) { return a->load_ < b->load_; });
    const bool enough = least != loops.end() && ((*least)->load_ == 0 || loops.size() == mostLoops);
    SshLoop* loop = enough ? *least : loops.emplace_back(new SshLoop);
    ++loop->load_;
    return *loop;
}

SshLoop::SshLoop()
    : event_(ssh_event_new())
{
    std::tie(wake_, wakeable_) = socketPair();
    const auto drain = [](socket_t socket, int, void* self) {
        char bytes[64];
        while (readSocket(socket, bytes, sizeof(bytes)).bytes > 0) {
        }
        ++static_cast<SshLoop*>(self)->woken_;
        return 0;
    };
    ssh_event_add_fd(event_, wakeable_.get(), POLLIN, drain, this);
    std::thread([this] { run(); }).detach();
}

void SshLoop::post(std::function<void()> task)
{
    bool first;
    {
        const std::lock_guard lock(mutex_);
        first = tasks_.empty();
        tasks_.push_back(std::move(task));
    }
    if (first)
        Q_UNUSED(writeSocket(wake_.get(), "", 1)); // One that is full wakes too.
}

void SshLoop::add(SshConnection& connection)
{
    connections_ << &connection;
}

void SshLoop::remove(SshConnection& connection)
{
    connections_.removeOne(&connection);
    --load_;
}

void SshLoop::run()
{
    for (QDeadlineTimer next(QDeadlineTimer::Forever);;) {
        ssh_event_dopoll(event_, int(next.remainingTime()));
        // Many functions of libssh handle what has arrived for any session of
        // the event, and the wake-up as well, not only for the session they
        // are called with. Nothing would tell again of what came during a turn.
        uint64_t before;
        do {
            before = arrived();
            runTasks();
            next = QDeadlineTimer(QDeadlineTimer::Forever);
            for (SshConnection* connection : std::as_const(connections_))
                next = std::min(next, connection->takeTurn());
        } while (before != arrived());
    }
}

uint64_t SshLoop::arrived() const
{
    uint64_t sum = woken_;
    for (const SshConnection* connection : connections_)
        sum += connection->arrived();
    return sum;
}

void SshLoop::runTasks()
{
    std::vector<std::function<void()>> tasks;
    {
        const std::lock_guard lock(mutex_);
        tasks.swap(tasks_);
    }
    for (const auto& task : tasks)
        task();
}

} // namespace muxora
