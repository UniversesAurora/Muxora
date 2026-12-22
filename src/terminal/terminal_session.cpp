#include "terminal_session.hpp"

#include <QMetaObject>
#include <utility>

namespace muxora {

using terminal_core::SharedTerminal;
using terminal_core::Size;

TerminalSession::TerminalSession(const terminal_core::Options& options, Connect connect, QObject* parent)
    : QObject(parent)
    , connect_(std::move(connect))
{
    terminal_core::Events events;
    events.output = [this](QByteArrayView bytes) { send(bytes); };
    events.clipboardWrite = [this](const QString& text) {
        const std::lock_guard lock(clipboardMutex_);
        // Only the last of many counts.
        if (!std::exchange(clipboardText_, text))
            QMetaObject::invokeMethod(this, &TerminalSession::requestClipboard, Qt::QueuedConnection);
        return true;
    };
    terminal_ = std::make_shared<SharedTerminal>(options, std::move(events));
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
    const int connection = ++connection_;
    TerminalTransport::Callbacks callbacks;
    callbacks.received = [terminal = terminal_](QByteArrayView bytes) { terminal->write(bytes); };
    callbacks.ended = [this, connection](const TransportEnd& end) {
        QMetaObject::invokeMethod(this, [this, connection, end] { finish(connection, end); }, Qt::QueuedConnection);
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

void TerminalSession::resize(const Size& size)
{
    if (running_)
        transport_->resize(size);
}

QStringList TerminalSession::runningPrograms() const
{
    return running_ ? transport_->runningPrograms() : QStringList();
}

void TerminalSession::send(QByteArrayView bytes)
{
    const std::lock_guard lock(transportMutex_);
    if (transport_)
        transport_->write(bytes);
}

void TerminalSession::requestClipboard()
{
    std::optional<QString> text;
    {
        const std::lock_guard lock(clipboardMutex_);
        text.swap(clipboardText_);
    }
    emit clipboardRequested(*text);
}

void TerminalSession::finish(int connection, const TransportEnd& end)
{
    if (connection != connection_)
        return;
    running_ = false;
    // A program that was cut off leaves its modes behind: the other screen,
    // reports of mouse, focus and keys, a hidden cursor.
    terminal_->write("\x1b[?1049l\x1b[!p\x1b[?9001l\x1b[?1000l\x1b[?1002l\x1b[?1003l\x1b[?1004l\x1b[?2004l"
                     "\x1b[?25h\x1b[m");
    emit ended(end);
}

} // namespace muxora
