#include "terminal_session.hpp"

#include <QCoreApplication>
#include <QMetaObject>
#include <algorithm>
#include <utility>

namespace muxora {

using terminal_core::SharedTerminal;
using terminal_core::Size;
using terminal_core::Terminal;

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
    events.titleChanged = [this](const QString& title) { post(title_, title, &TerminalSession::titleReported); };
    events.workingDirectoryChanged = [this](const QString& location) {
        post(directory_, location, &TerminalSession::directoryReported);
    };
    events.programStatus = [this](const terminal_core::ProgramStatus& status) {
        changeActivity([&](TerminalActivity& activity) { activity.programStatus(status); });
    };
    events.progressChanged = [this](const terminal_core::Progress& progress) {
        changeActivity([&](TerminalActivity& activity) { activity.progressChanged(progress); });
    };
    events.commandMark = [this](const terminal_core::CommandMark& mark) {
        changeActivity([&](TerminalActivity& activity) { activity.commandMark(mark, std::chrono::steady_clock::now()); });
    };
    events.notification = [this](const QString& title, const QString& body) {
        changeActivity([&](TerminalActivity& activity) { activity.notified(title, body); });
    };
    events.bell = [this] {
        changeActivity([](TerminalActivity& activity) { activity.rang(); });
        QMetaObject::invokeMethod(this, &TerminalSession::bellRang, Qt::QueuedConnection);
    };
    terminal_ = std::make_shared<SharedTerminal>(options, std::move(events));
    retryTimer_.setSingleShot(true);
    QObject::connect(&retryTimer_, &QTimer::timeout, this, [this] {
        if (retry_(waits_.tries())) // What spoke for it may have changed since.
            start(size_);
        else
            giveUp();
    });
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
    transport.reset();
    transfer_.reset();
    stopLog();
}

bool TerminalSession::startLog(const SessionLog::Options& options, QString* error)
{
    auto log = std::make_unique<SessionLog>();
    if (!log->open(options)) {
        *error = log->error();
        return false;
    }
    terminal_->access([&](Terminal& terminal) {
        log_ = std::move(log);
        follow(terminal);
    });
    return true;
}

void TerminalSession::stopLog()
{
    terminal_->access([this](Terminal& terminal) {
        if (log_) {
            if (const QString rest = terminal.unfinishedLine(); !rest.isEmpty())
                log_->addLine(rest);
            log_->write();
        }
        log_.reset();
        follow(terminal);
    });
}

QString TerminalSession::logPath() const
{
    return terminal_->access([this](Terminal&) { return log_ ? log_->path() : QString(); });
}

void TerminalSession::setTriggers(const QList<Trigger>& triggers)
{
    terminal_->access([&](Terminal& terminal) {
        triggers_.clear();
        std::ranges::copy_if(triggers, std::back_inserter(triggers_), &Trigger::acts);
        follow(terminal);
    });
}

void TerminalSession::beginLogin(const LoginScript& script)
{
    terminal_->access([&](Terminal& terminal) {
        login_ = script;
        follow(terminal);
    });
}

void TerminalSession::follow(Terminal& terminal)
{
    terminal_core::Listener listener;
    if (log_ || !triggers_.isEmpty() || !login_.finished()) {
        listener.line = [this](const QString& text) { lineFinished(text); };
        listener.bytes = [this, &terminal](QByteArrayView bytes) { outputTaken(terminal, bytes); };
    }
    terminal.setListener(std::move(listener));
}

void TerminalSession::lineFinished(const QString& text)
{
    if (log_)
        log_->addLine(text);
    if (const auto answer = login_.answer(text, true))
        type(*answer);
    for (const Trigger& trigger : std::as_const(triggers_)) {
        const auto match = trigger.match.match(text);
        if (!match.hasMatch())
            continue;
        const QStringList captured = match.capturedTexts();
        type(filledIn(trigger.send, captured));
        QMetaObject::invokeMethod(this, [this, trigger, captured] { emit triggered(trigger, captured); }, Qt::QueuedConnection);
    }
}

void TerminalSession::outputTaken(const Terminal& terminal, QByteArrayView bytes)
{
    if (!login_.finished()) {
        if (const auto answer = login_.answer(terminal.unfinishedLine(), false))
            type(*answer);
    }
    if (!log_)
        return;
    log_->addBytes(bytes);
    if (log_->write())
        return;
    QMetaObject::invokeMethod(this, [this, error = log_->error()] {
        stopLog();
        emit logFailed(error);
    }, Qt::QueuedConnection);
}

void TerminalSession::type(const QString& text)
{
    if (!text.isEmpty())
        send(QString(text).replace(u'\n', u'\r').toUtf8());
}

void TerminalSession::start(const Size& size)
{
    if (running_)
        return;
    retryTimer_.stop();
    waiting_ = false;
    size_ = size;
    emit started();
    const int connection = ++connection_;
    beginLogin(loginScript_);
    changeActivity([](TerminalActivity& activity) { activity.programStatus({.state = terminal_core::ProgramStatus::State::Clear}); });
    TerminalTransport::Callbacks callbacks;
    callbacks.received = [this](QByteArrayView bytes) {
        const std::lock_guard lock(transferMutex_);
        take(bytes);
    };
    callbacks.ended = [this, connection](const TransportEnd& end) {
        QMetaObject::invokeMethod(this, [this, connection, end] { finish(connection, end); }, Qt::QueuedConnection);
    };
    callbacks.progress = [this](const QString& text) {
        beginLogin({}); // Not from this text, but from what the server writes.
        terminal_->write(retrying_ ? statusLine(text) : plainOutput(text + u'\n'));
    };
    callbacks.opened = [this, connection, over = connection > 1 || showsEarlier_, script = loginScript_] {
        // An empty screen, while what earlier programs wrote can be scrolled to.
        terminal_->write(over ? "\x1b[22J\x1b[H" : "\x1b[H\x1b[2J");
        retrying_ = false;
        beginLogin(script);
        QMetaObject::invokeMethod(this, [this, connection] {
            if (connection != connection_)
                return;
            waits_.opened();
            missed_ = false;
            emit opened();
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

void TerminalSession::restart(const Size& size)
{
    ++connection_; // Whatever still comes of the old one does not count.
    leave();
    retrying_ = false;
    waits_.reset();
    start(size);
}

void TerminalSession::hangUp()
{
    if (retrying_)
        giveUp();
    else if (running_ || waiting_)
        finish(++connection_, {std::nullopt, QCoreApplication::translate("Muxora", "Disconnected.")});
}

void TerminalSession::showEarlier(const QByteArray& content, const QString& remark)
{
    showsEarlier_ = true;
    terminal_->write(content + "\x1b[m\r\n" + "\x1b[2m" + plainOutput(remark) + "\x1b[m\r\n");
}

std::optional<QByteArray> TerminalSession::contentToKeep(int rows, qsizetype bytes, bool atEnd)
{
    if (!hasNewOutput_)
        return {};
    return terminal_->access([&](Terminal& terminal) -> std::optional<QByteArray> {
        const bool hidden = terminal.alternateScreen();
        if (hidden && !atEnd)
            return {};
        hasNewOutput_ = false;
        // Not for good, as the application may stay open after all.
        if (hidden)
            terminal.write("\x1b[?47l");
        QByteArray content;
        do {
            content = terminal.styledText(rows);
            rows /= 2;
        } while (content.size() > bytes && rows > 0);
        if (hidden)
            terminal.write("\x1b[?47h");
        return content;
    });
}

void TerminalSession::resize(const Size& size)
{
    size_ = size;
    if (running_)
        transport_->resize(size);
}

QStringList TerminalSession::runningPrograms() const
{
    if (transferring_)
        return {QStringLiteral("rz/sz")};
    return running_ ? transport_->runningPrograms() : QStringList();
}

void TerminalSession::send(QByteArrayView bytes)
{
    if (transferring_) {
        if (bytes.contains('\x03'))
            QMetaObject::invokeMethod(this, &TerminalSession::cancelTransfer, Qt::QueuedConnection);
    } else if (!pass(bytes)) {
        emit inputRefused();
    }
}

bool TerminalSession::pass(QByteArrayView bytes)
{
    const std::lock_guard lock(transportMutex_);
    return !transport_ || retrying_ || transport_->write(bytes);
}

void TerminalSession::take(QByteArrayView bytes)
{
    if (transfer_) {
        transfer_->received(bytes);
        return;
    }
    const auto start = transferStart_.find(bytes);
    terminal_->write(start ? bytes.first(start->before) : bytes);
    hasNewOutput_ = true;
    if (!start)
        return;
    ZmodemTransfer::Callbacks callbacks;
    callbacks.send = [this](QByteArrayView sent) { return pass(sent); };
    callbacks.waiting = [this] {
        const std::lock_guard lock(transportMutex_);
        return transport_ ? transport_->waiting() : 0;
    };
    callbacks.hold = [this](bool hold) {
        const std::lock_guard lock(transportMutex_);
        if (transport_)
            transport_->hold(hold);
    };
    callbacks.tell = [this](const QString& text, bool stays) {
        terminal_->write(stays ? "\r\x1b[2K" + plainOutput(text + u'\n') : statusLine(text));
    };
    const int number = ++transferNumber_;
    callbacks.finished = [this, number] {
        QMetaObject::invokeMethod(this, [this, number] {
            const std::lock_guard lock(transferMutex_);
            if (!transfer_ || number != transferNumber_) // The connection has ended since.
                return;
            const QByteArray rest = transfer_->rest();
            transfer_.reset();
            transferring_ = false;
            take(rest);
        }, Qt::QueuedConnection);
    };
    callbacks.tell(start->programSends ? QCoreApplication::translate("Muxora", "Choose the folder for the files. Ctrl+C cancels.")
                                       : QCoreApplication::translate("Muxora", "Choose the files to send. Ctrl+C cancels."), false);
    transfer_ = std::make_unique<ZmodemTransfer>(std::move(callbacks));
    transfer_->received(start->rest);
    transferring_ = true;
    QMetaObject::invokeMethod(this, start->programSends ? &TerminalSession::filesOffered : &TerminalSession::filesRequested,
                              Qt::QueuedConnection, number);
}

void TerminalSession::receiveFiles(int transfer, const QString& folder)
{
    const std::lock_guard lock(transferMutex_);
    if (transfer_ && transfer == transferNumber_)
        folder.isEmpty() ? transfer_->cancel() : transfer_->receive(folder);
}

void TerminalSession::sendFiles(int transfer, const QStringList& files)
{
    const std::lock_guard lock(transferMutex_);
    if (transfer_ && transfer == transferNumber_)
        files.isEmpty() ? transfer_->cancel() : transfer_->send(files);
}

void TerminalSession::cancelTransfer()
{
    const std::lock_guard lock(transferMutex_);
    if (transfer_)
        transfer_->cancel();
}

void TerminalSession::setActivityOptions(const TerminalActivity::Options& options)
{
    const std::lock_guard lock(postedMutex_);
    activity_.setOptions(options);
}

TerminalActivity TerminalSession::activity() const
{
    const std::lock_guard lock(postedMutex_);
    return activity_;
}

void TerminalSession::activitySeen()
{
    const std::lock_guard lock(postedMutex_);
    activity_.seen();
}

void TerminalSession::changeActivity(const std::function<void(TerminalActivity&)>& change)
{
    const std::lock_guard lock(postedMutex_);
    change(activity_);
    if (std::exchange(activityPosted_, true))
        return;
    QMetaObject::invokeMethod(this, [this] {
        {
            const std::lock_guard lock(postedMutex_);
            activityPosted_ = false;
        }
        emit activityChanged();
    }, Qt::QueuedConnection);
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

void TerminalSession::leave()
{
    running_ = false;
    std::unique_ptr<TerminalTransport> over; // The pane may stay for long, what it used need not.
    {
        const std::lock_guard lock(transportMutex_);
        over = std::move(transport_);
    }
    over.reset(); // Now, as it may still be writing to the terminal.
    std::unique_ptr<ZmodemTransfer> transfer;
    {
        const std::lock_guard lock(transferMutex_);
        transfer = std::move(transfer_);
        transferStart_ = {};
        transferring_ = false;
    }
    transfer.reset();
    if (!retrying_) {
        // A program that was cut off leaves its modes behind: the other
        // screen, reports of mouse, focus and keys, a hidden cursor.
        terminal_->write("\x1b[?1049l\x1b[!p\x1b[?9001l\x1b[?1000l\x1b[?1002l\x1b[?1003l\x1b[?1004l\x1b[?2004l"
                         "\x1b[?25h\x1b[m");
    }
}

void TerminalSession::finish(int connection, const TransportEnd& end)
{
    if (connection != connection_)
        return;
    waiting_ = false;
    leave();
    using Network = TransportEnd::Network;
    const bool mayHelp = end.network == Network::Lost || (end.network == Network::Unreachable && (retrying_ || missed_));
    if (mayHelp && retry_) {
        const int seconds = waits_.next();
        if (retry_(waits_.tries())) {
            retrying_ = true;
            lastEnd_ = end;
            retryTimer_.start(seconds * 1000);
            emit retryScheduled(end, waits_.tries(), seconds);
            return;
        }
    }
    retrying_ = false;
    waits_.reset();
    changeActivity([&](TerminalActivity& activity) { activity.ended(end.text(), end.failed()); });
    emit ended(end);
}

} // namespace muxora
