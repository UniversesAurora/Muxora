#include <terminal_core/shared_terminal.hpp>

#include <QThread>
#include <QTimerEvent>
#include <algorithm>
#include <mutex>

namespace terminal_core {
namespace {

// Small enough that a waiting thread gets its turn well within a frame.
constexpr qsizetype writeBlock = 16 * 1024;
// As Ghostty: when nothing has changed for so long, and between two steps.
constexpr int quietMs = 250;
constexpr int stepMs = 1;

} // namespace

SharedTerminal::SharedTerminal(const Options& options, Events events, QObject* parent)
    : QObject(parent)
    , terminal_(options, std::move(events))
{
}

void SharedTerminal::write(QByteArrayView bytes)
{
    while (!bytes.isEmpty()) {
        const QByteArrayView block = bytes.first(std::min(writeBlock, bytes.size()));
        bytes = bytes.sliced(block.size());
        while (waiting_.load(std::memory_order_relaxed) > 0)
            QThread::yieldCurrentThread();
        {
            const QMutexLocker locker(&mutex_);
            terminal_.write(block);
        }
        notifyChanged();
    }
}

void SharedTerminal::notifyChanged()
{
    if (!announced_.exchange(true))
        emit changed();
    if (!compressing_.exchange(true))
        QMetaObject::invokeMethod(this, [this] { compressTimer_.start(quietMs, this); }, Qt::QueuedConnection);
}

void SharedTerminal::timerEvent(QTimerEvent*)
{
    compressTimer_.stop();
    // Before looking: a change from now on starts the timer again.
    compressing_.store(false);
    int next = quietMs;
    if (const std::unique_lock lock(mutex_, std::try_to_lock); lock) {
        const quint64 activity = terminal_.historyActivity();
        if (activity == historyActivity_) {
            if (!terminal_.compressHistory())
                return;
            next = stepMs;
        }
        historyActivity_ = activity;
    }
    compressing_.store(true);
    compressTimer_.start(next, this);
}

Frame SharedTerminal::takeFrame()
{
    // Before reading: a change during the read announces itself again.
    announced_.store(false);
    return access([](Terminal& terminal) { return terminal.frame(); });
}

} // namespace terminal_core
