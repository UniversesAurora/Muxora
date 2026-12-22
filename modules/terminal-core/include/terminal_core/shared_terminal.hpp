#pragma once

#include <terminal_core/terminal.hpp>

#include <QMutex>
#include <QObject>
#include <atomic>
#include <utility>

namespace terminal_core {

// A terminal that is filled on the thread its output arrives on and shown and
// typed into on another. Parsing on the arriving thread keeps the interface
// free, and typing goes straight to the terminal without waiting in a queue.
class SharedTerminal final : public QObject {
    Q_OBJECT

public:
    explicit SharedTerminal(const Options& options, Events events = {}, QObject* parent = nullptr);

    // Runs use(terminal) while no other thread uses it. Keep it short.
    template <typename Use>
    decltype(auto) access(Use&& use)
    {
        // Under a flood of output the writer would otherwise take the lock
        // again before a waiting thread wakes up.
        waiting_.fetch_add(1, std::memory_order_relaxed);
        const QMutexLocker locker(&mutex_);
        waiting_.fetch_sub(1, std::memory_order_relaxed);
        return std::forward<Use>(use)(terminal_);
    }

    void write(QByteArrayView bytes);
    // Announces a change made through access(), such as scrolling.
    void notifyChanged();
    // The picture to show, and the start of the next change.
    [[nodiscard]] Frame takeFrame();

signals:
    // Emitted on the thread that made the change, once until takeFrame().
    void changed();

private:
    QMutex mutex_;
    std::atomic<int> waiting_ = 0;
    std::atomic<bool> announced_ = false;
    Terminal terminal_;
};

} // namespace terminal_core
