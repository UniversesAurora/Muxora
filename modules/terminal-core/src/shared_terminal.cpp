#include <terminal_core/shared_terminal.hpp>

#include <QThread>
#include <algorithm>

namespace terminal_core {
namespace {

// Small enough that a waiting thread gets its turn well within a frame.
constexpr qsizetype writeBlock = 16 * 1024;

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
}

Frame SharedTerminal::takeFrame()
{
    // Before reading: a change during the read announces itself again.
    announced_.store(false);
    return access([](Terminal& terminal) { return terminal.frame(); });
}

} // namespace terminal_core
