#include "terminal_session.hpp"

#include <QMetaObject>
#include <utility>

namespace muxora {

using terminal_core::SharedTerminal;
using terminal_core::Size;

namespace {

// Seconds before the n-th try, as VS Code waits at most.
constexpr int longestWait = 30;
int waitBefore(int attempt)
{
    return attempt > 5 ? longestWait : std::min(1 << (attempt - 1), longestWait);
}

} // namespace

TerminalSession::TerminalSession(const terminal_core::Options& options, Connect connect, QObject* parent)
    : QObject(parent)
    , connect_(std::move(connect))
{
    terminal_core::Events events;
    events.output = [this](QByteArrayView bytes) { send(bytes); };
    events.clipboardWrite = [this](const QString& text) {
        post(clipboardText_, text, &TerminalSession::clipboardRequested);
        return true;
    };
    events.workingDirectoryChanged = [this](const QString& location) {
        post(directory_, location, &TerminalSession::directoryReported);
    };
    terminal_ = std::make_shared<SharedTerminal>(options, std::move(events));
    retryTimer_.setSingleShot(true);
    QObject::connect(&retryTimer_, &QTimer::timeout, this, [this] { start(size_); });
}

TerminalSession::~TerminalSession()
{
    // First of all, since it calls the terminal, which calls this. Not under
    // the lock, which such a call may be waiting for.
    std::unique_ptr<TerminalTransport> transport;
    {
        const std::lock_guard lock(transportMutex_);
        transport = std::move(transport_);
    }
}

void TerminalSession::start(const Size& size)
{
    if (running_)
        return;
    retryTimer_.stop();
    size_ = size;
    const int connection = ++connection_;
    TerminalTransport::Callbacks callbacks;
    callbacks.received = [terminal = terminal_](QByteArrayView bytes) { terminal->write(bytes); };
    callbacks.ended = [this, connection](const TransportEnd& end) {
        QMetaObject::invokeMethod(this, [this, connection, end] { finish(connection, end); }, Qt::QueuedConnection);
    };
    callbacks.progress = [this](const QString& text) {
        terminal_->write(retrying_ ? statusLine(text) : plainOutput(text + u'\n'));
    };
    callbacks.opened = [this, connection] {
        // An empty screen, while what earlier programs wrote can be scrolled to.
        terminal_->write(connection > 1 ? "\x1b[22J\x1b[H" : "\x1b[H\x1b[2J");
        retrying_ = false;
        QMetaObject::invokeMethod(this, [this, connection] {
            if (connection == connection_)
                opened_.start();
        }, Qt::QueuedConnection);
    };
    QString error;
    std::unique_ptr<TerminalTransport> previous;
    {
        const std::lock_guard lock(transportMutex_);
        previous = std::exchange(transport_, connect_(size, std::move(callbacks), &error));
        running_ = transport_ != nullptr;
    }
    if (!running_)
        finish(connection, {std::nullopt, error});
}

void TerminalSession::giveUp()
{
    if (!retrying_)
        return;
    retryTimer_.stop();
    lastEnd_.network = TransportEnd::Network::Works; // No more tries.
    finish(++connection_, lastEnd_);
}

void TerminalSession::resize(const Size& size)
{
    size_ = size;
    if (running_)
        transport_->resize(size);
}

QStringList TerminalSession::runningPrograms() const
{
    return running_ ? transport_->runningPrograms() : QStringList();
}

void TerminalSession::send(QByteArrayView bytes)
{
    bool sent = true;
    {
        const std::lock_guard lock(transportMutex_);
        if (transport_ && !retrying_)
            sent = transport_->write(bytes);
    }
    if (!sent)
        emit inputRefused();
}

void TerminalSession::post(std::optional<QString>& value, const QString& text,
                           void (TerminalSession::*signal)(const QString&))
{
    const std::lock_guard lock(postedMutex_);
    if (std::exchange(value, text))
        return;
    QMetaObject::invokeMethod(this, [this, &value, signal] {
        std::optional<QString> last;
        {
            const std::lock_guard lock(postedMutex_);
            last.swap(value);
        }
        emit (this->*signal)(*last);
    }, Qt::QueuedConnection);
}

void TerminalSession::finish(int connection, const TransportEnd& end)
{
    if (connection != connection_)
        return;
    running_ = false;
    std::unique_ptr<TerminalTransport> over; // The pane may stay for long, what it used need not.
    {
        const std::lock_guard lock(transportMutex_);
        over = std::move(transport_);
    }
    if (!retrying_) {
        // A program that was cut off leaves its modes behind: the other
        // screen, reports of mouse, focus and keys, a hidden cursor.
        terminal_->write("\x1b[?1049l\x1b[!p\x1b[?9001l\x1b[?1000l\x1b[?1002l\x1b[?1003l\x1b[?1004l\x1b[?2004l"
                         "\x1b[?25h\x1b[m");
    }
    // One that breaks again at once does not start over with short waits.
    if (opened_.isValid() && opened_.hasExpired(longestWait * 1000))
        attempt_ = 0;
    opened_.invalidate();
    using Network = TransportEnd::Network;
    const bool mayHelp = end.network == Network::Lost || (end.network == Network::Unreachable && retrying_);
    if (mayHelp && retry_ && retry_(attempt_ + 1)) {
        retrying_ = true;
        lastEnd_ = end;
        const int seconds = waitBefore(++attempt_);
        retryTimer_.start(seconds * 1000);
        emit retryScheduled(end, attempt_, seconds);
        return;
    }
    retrying_ = false;
    attempt_ = 0;
    emit ended(end);
}

} // namespace muxora
