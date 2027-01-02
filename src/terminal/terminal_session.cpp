#include "terminal_session.hpp"

#include "terminal/shell_integration/unix_shell.hpp"

#include <QCoreApplication>
#include <QMetaObject>
#include <QScopedValueRollback>
#include <algorithm>
#include <utility>

namespace muxora {

using terminal_core::SharedTerminal;
using terminal_core::Size;
using terminal_core::Terminal;

namespace {

constexpr qsizetype mostCommands = 200;

bool hasDrivePrefix(QStringView path) noexcept
{
    return path.size() >= 3 && path[1] == u':'
        && ((path[0] >= u'a' && path[0] <= u'z') || (path[0] >= u'A' && path[0] <= u'Z'))
        && (path[2] == u'/' || path[2] == u'\\');
}

bool containsPrintableInput(QByteArrayView bytes) noexcept
{
    if (bytes.isEmpty() || bytes.front() == '\x1b')
        return false;
    for (const char ch : bytes) {
        const unsigned char byte = static_cast<unsigned char>(ch);
        if (byte >= 0x21 && byte != 0x7f)
            return true;
    }
    return false;
}

} // namespace

bool looksLikePasswordPrompt(QStringView text) noexcept
{
    text = text.trimmed();
    if (text.isEmpty() || (!text.endsWith(u':') && !text.endsWith(QChar(0xff1a))))
        return false;
    static const QRegularExpression pattern(
        QStringLiteral(R"((?:\b(?:password|passphrase|passcode|pin)\b|(?:\x{5bc6}\x{7801}|\x{53e3}\x{4ee4}))[^$#>%\r\n]*[:\x{ff1a}]$)"),
        QRegularExpression::CaseInsensitiveOption);
    return pattern.matchView(text).hasMatch();
}

namespace {

bool asksForPassword(const Terminal& terminal)
{
    // Some programs show a star for each character.
    QString line = terminal.unfinishedLine();
    while (line.endsWith(u'*'))
        line.chop(1);
    return looksLikePasswordPrompt(line);
}

} // namespace

TerminalSession::TerminalSession(const terminal_core::Options& options, Connect connect, QObject* parent)
    : QObject(parent)
    , connect_(std::move(connect))
{
    terminal_core::Events events;
    events.typed = [this](QByteArrayView bytes) { send(bytes); };
    events.input = [this](const terminal_core::TypedInput& input) { record(input); };
    events.reported = [this](QByteArrayView bytes) { report(bytes); };
    events.clipboardWrite = [this](const QString& text) {
        post(clipboardText_, text, &TerminalSession::clipboardRequested);
        return true;
    };
    events.titleChanged = [this](const QString& title) { post(title_, title, &TerminalSession::titleReported); };
    events.workingDirectoryChanged = [this](const QString& location) {
        {
            const std::lock_guard lock(postedMutex_);
            if (const auto parsed = ReportedDirectory::parse(location)) {
                if (reportedHost_.isEmpty())
                    reportedHost_ = parsed->host;
                if (reportedHost_ == parsed->host) {
                    QString path = parsed->path;
                    if (path.startsWith(u'/') && hasDrivePrefix(QStringView(path).sliced(1)))
                        path.remove(0, 1);
                    currentDirectory_ = std::move(path);
                }
            } else {
                QString path = location;
                if (path.size() > 1 && path.startsWith(u'"') && path.endsWith(u'"'))
                    path = path.sliced(1, path.size() - 2);
                currentDirectory_ = std::move(path);
            }
        }
        post(directory_, location, &TerminalSession::directoryReported);
    };
    events.unknownCommand = [this](const QString& content) {
        QMetaObject::invokeMethod(this, &TerminalSession::unknownCommand, Qt::QueuedConnection, content);
    };
    events.programStatus = [this](const terminal_core::ProgramStatus& status) {
        changeActivity([&](TerminalActivity& activity) { activity.programStatus(status); });
    };
    events.progressChanged = [this](const terminal_core::Progress& progress) {
        changeActivity([&](TerminalActivity& activity) { activity.progressChanged(progress); });
    };
    events.commandMark = [this](const terminal_core::CommandMark& mark) {
        using Kind = terminal_core::CommandMark::Kind;
        const auto now = std::chrono::steady_clock::now();
        std::optional<FinishedCommand> finished;
        int conn = 0;
        bool redactActivity = false;
        {
            const std::lock_guard lock(postedMutex_);
            conn = connection_.load(std::memory_order_acquire);
            // A shell may show its next prompt without saying that the command ended.
            if ((mark.kind == Kind::CommandEnd || mark.kind == Kind::PromptStart) && shell_.running()) {
                shell_.ended = shell_.begun;
                shell_.command.exitCode = mark.exitCode;
                shell_.command.durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - commandStart_).count();
                shell_.command.output = mark.output;
                if (commands_.size() == mostCommands)
                    commands_.removeFirst();
                commands_.append(shell_.command);
                finished = shell_.command;
            }
            shell_.prompts += mark.kind == Kind::PromptStart;
            if (submitted_ && shell_.prompts > submitted_->prompts)
                submitted_.reset();
            if (mark.kind == Kind::PromptStart || mark.kind == Kind::InputStart)
                typedPrintable_ = false;
            if (mark.kind == Kind::OutputStart) {
                const bool echoOff = typedPrintable_.exchange(false) && mark.screenCommandEmpty;
                const bool sensitive = echoOff || looksLikePasswordPrompt(mark.prompt);
                redactActivity = sensitive;
                ++shell_.begun;
                submitted_.reset();
                shell_.command = FinishedCommand{
                    .command = sensitive ? QString() : mark.commandLine,
                    .directory = currentDirectory_,
                    .broadcast = broadcasting_,
                    .sensitive = sensitive,
                    .number = shell_.begun,
                    .startedAt = QDateTime::currentDateTimeUtc(),
                };
                commandStart_ = now;
            }
        }
        if (finished) {
            QMetaObject::invokeMethod(this, [this, conn, command = std::move(*finished)] {
                if (conn == connection_.load(std::memory_order_acquire))
                    emit commandFinished(command);
            }, Qt::QueuedConnection);
        }
        if (redactActivity) {
            terminal_core::CommandMark redacted = mark;
            redacted.commandLine.clear();
            changeActivity([&](TerminalActivity& activity) { activity.commandMark(redacted, now); });
        } else {
            changeActivity([&](TerminalActivity& activity) { activity.commandMark(mark, now); });
        }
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
    keepAliveTimer_.setSingleShot(true);
    QObject::connect(&keepAliveTimer_, &QTimer::timeout, this, &TerminalSession::keepAlive);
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
    if (log_ || !triggers_.isEmpty() || !login_.finished() || !lineWatchers_.isEmpty() || !awaited_.isEmpty() || recorded_) {
        listener.line = [this, &terminal](const QString& text) { lineFinished(terminal, text); };
        listener.bytes = [this, &terminal](QByteArrayView bytes) { outputTaken(terminal, bytes); };
    }
    terminal.setListener(std::move(listener));
}

quint64 TerminalSession::watchLines(const QRegularExpression& pattern, std::function<void(const QString& line)> callback)
{
    return terminal_->access([&](Terminal& terminal) {
        lineWatchers_.append({++lastWatcher_, pattern, std::move(callback)});
        follow(terminal);
        return lastWatcher_;
    });
}

quint64 TerminalSession::awaitOutput(const QRegularExpression& pattern,
                                     std::function<void(const terminal_core::UnreadMatch&)> callback)
{
    return terminal_->access([&](Terminal& terminal) {
        awaited_.append({++lastWatcher_, pattern, std::move(callback)});
        lookForAwaited(terminal, true);
        follow(terminal);
        return lastWatcher_;
    });
}

void TerminalSession::stopWatching(quint64 id)
{
    terminal_->access([&](Terminal& terminal) {
        const auto same = [id](const auto& watcher) { return watcher.id == id; };
        lineWatchers_.removeIf(same);
        awaited_.removeIf(same);
        follow(terminal);
    });
}

void TerminalSession::lookForAwaited(Terminal& terminal, bool again)
{
    while (!awaited_.isEmpty()) {
        QList<QRegularExpression> patterns;
        for (const auto& watcher : std::as_const(awaited_))
            patterns << watcher.pattern;
        const QList<terminal_core::UnreadMatch> matches = terminal.readTo(patterns, std::exchange(again, false));
        if (matches.isEmpty())
            return;
        const auto watchers = awaited_;
        for (const auto& match : matches)
            awaited_.removeIf([id = watchers[match.pattern].id](const auto& watcher) { return watcher.id == id; });
        for (const auto& match : matches)
            watchers[match.pattern].callback(match);
    }
}

void TerminalSession::lineFinished(Terminal& terminal, const QString& text)
{
    if (log_)
        log_->addLine(text);
    if (echoing_)
        return;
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
    for (const auto& watcher : std::as_const(lineWatchers_)) {
        if (watcher.pattern.match(text).hasMatch())
            watcher.callback(text);
    }
    lookForAwaited(terminal); // Now, as the line may be gone when all is taken.
}

void TerminalSession::startRecording()
{
    terminal_->access([this](Terminal& terminal) {
        recorded_.emplace();
        passwordAsked_ = asksForPassword(terminal);
        follow(terminal);
    });
}

TerminalSession::RecordedInput TerminalSession::stopRecording()
{
    return terminal_->access([this](Terminal& terminal) {
        const auto recorded = std::exchange(recorded_, std::nullopt);
        follow(terminal);
        return recorded.value_or(RecordedInput());
    });
}

void TerminalSession::record(const terminal_core::TypedInput& input)
{
    if (!recorded_ || !acceptsInput())
        return;
    if (passwordAsked_)
        recorded_->leftOut = true;
    else
        recorded_->typed << input;
}

void TerminalSession::outputTaken(Terminal& terminal, QByteArrayView bytes)
{
    if (recorded_)
        passwordAsked_ = asksForPassword(terminal);
    if (!echoing_) {
        if (!login_.finished())
            if (const auto answer = login_.answer(terminal.unfinishedLine(), false))
                type(*answer);
        lookForAwaited(terminal);
    }
    if (!log_)
        return;
    if (!echoing_)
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
    connecting_ = true;
    typedPrintable_ = false;
    {
        const std::lock_guard lock(postedMutex_);
        reportedHost_.clear();
        currentDirectory_.clear();
        shell_ = {};
        commands_.clear();
        submitted_.reset();
    }
    terminal_->access([](Terminal& terminal) { terminal.clearCommandLine(); });
    size_ = size;
    emit started();
    const int connection = ++connection_;
    beginLogin(loginScript_);
    changeActivity([](TerminalActivity& activity) { activity.programStatus({.state = terminal_core::ProgramStatus::State::Clear}); });
    TerminalTransport::Callbacks callbacks;
    callbacks.received = [this](QByteArrayView bytes) {
        connecting_ = false;
        const std::lock_guard lock(transferMutex_);
        take(bytes);
    };
    callbacks.echoed = [this](QByteArrayView bytes) {
        const std::lock_guard lock(transferMutex_);
        QByteArray buffer;
        terminal_->access([&](Terminal& terminal) {
            const QScopedValueRollback echoing(echoing_, true);
            terminal.write(output_.shown(bytes, buffer));
        });
        terminal_->notifyChanged();
        hasNewOutput_ = true;
        ++outputCount_;
    };
    callbacks.ended = [this, connection](const TransportEnd& end) {
        QMetaObject::invokeMethod(this, [this, connection, end] { finish(connection, end); }, Qt::QueuedConnection);
    };
    callbacks.progress = [this](const QString& text) {
        connecting_ = true;
        beginLogin({}); // Not from this text, but from what the server writes.
        terminal_->write(retrying_ ? statusLine(text) : plainOutput(text + u'\n'));
    };
    callbacks.opened = [this, connection, over = connection > 1 || showsEarlier_, script = loginScript_] {
        {
            const std::lock_guard lock(postedMutex_);
            reportedHost_.clear();
            currentDirectory_.clear();
            shell_ = {};
            commands_.clear();
            submitted_.reset();
        }
        // An empty screen, while what earlier programs wrote can be scrolled to.
        terminal_->write(over ? "\x1b[22J\x1b[H" : "\x1b[H\x1b[2J");
        terminal_->access([](Terminal& terminal) { terminal.clearCommandLine(); });
        connecting_ = false;
        retrying_ = false;
        typedPrintable_ = false;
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
        if (running_) {
            protocol_ = transport_->protocol();
            if (protocol_ == TerminalTransport::Protocol::Local)
                connecting_ = false;
            transport_->setText(input_.options());
        }
        input_.setOptions(input_.options()); // Without the rest of what was before.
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
    if (retrying_) {
        retryTimer_.stop();
        TransportEnd end = lastEnd_;
        end.network = TransportEnd::Network::Works;
        end.hungUp = true;
        finish(++connection_, end);
    } else if (running_ || waiting_) {
        finish(++connection_, {std::nullopt, QCoreApplication::translate("Muxora", "Disconnected."),
                               TransportEnd::Network::Works, true});
    }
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

void TerminalSession::clear()
{
    terminal_->access([](Terminal& terminal) { terminal.clear(); });
    terminal_->notifyChanged();
    if (running_)
        transport_->clear();
}

QStringList TerminalSession::runningPrograms() const
{
    switch (transferring_.load()) {
    case ActiveTransfer::None:
        return running_ ? transport_->runningPrograms() : QStringList();
    case ActiveTransfer::Zmodem:
        return {QStringLiteral("rz/sz")};
    case ActiveTransfer::Trzsz:
        return {QStringLiteral("trz/tsz")};
    case ActiveTransfer::Xmodem:
        return {QStringLiteral("XMODEM")};
    case ActiveTransfer::Ymodem:
        return {QStringLiteral("YMODEM")};
    }
    Q_UNREACHABLE_RETURN(QStringList());
}

void TerminalSession::setBroadcasting(bool broadcasting)
{
    broadcasting_ = broadcasting;
}

bool TerminalSession::acceptsInput() const
{
    return running_ && !retrying_ && transferring_.load() == ActiveTransfer::None;
}

bool TerminalSession::sendSecret(QByteArrayView bytes)
{
    if (!acceptsInput() || connecting_ || broadcasting_ || bytes.isEmpty())
        return false;
    typedPrintable_ = true;
    const bool ok = pass(bytes);
    if (!ok)
        emit inputRefused();
    terminal_->access([](Terminal& terminal) {
        terminal.scrollToBottom();
        terminal.clearSelection();
    });
    terminal_->notifyChanged();
    return ok;
}

QString TerminalSession::reportedDirectory() const
{
    const std::lock_guard lock(postedMutex_);
    return currentDirectory_;
}

ShellState TerminalSession::shell() const
{
    const std::lock_guard lock(postedMutex_);
    return shell_;
}

QList<FinishedCommand> TerminalSession::commands() const
{
    const std::lock_guard lock(postedMutex_);
    return commands_;
}

void TerminalSession::noteCommandSubmitted(const QString& command)
{
    const std::lock_guard lock(postedMutex_);
    if (shell_.prompts > 0 && !shell_.running()) {
        submitted_ = shell_;
        submitted_->command = {.command = command, .number = shell_.begun + 1};
    }
}

std::optional<ShellState> TerminalSession::submittedCommand() const
{
    const std::lock_guard lock(postedMutex_);
    return submitted_;
}

void TerminalSession::send(QByteArrayView bytes)
{
    if (transferring_ != ActiveTransfer::None) {
        if (bytes.contains('\x03'))
            QMetaObject::invokeMethod(this, &TerminalSession::cancelTransfer, Qt::QueuedConnection);
    } else {
        if (containsPrintableInput(bytes))
            typedPrintable_ = true;
        if (!pass(bytes))
            emit inputRefused();
    }
}

void TerminalSession::report(QByteArrayView bytes)
{
    const std::lock_guard lock(transportMutex_);
    if (transport_ && !retrying_ && transferring_ == ActiveTransfer::None)
        transport_->writeData(bytes);
}

bool TerminalSession::pass(QByteArrayView bytes)
{
    const std::lock_guard lock(transportMutex_);
    if (!transport_ || retrying_)
        return true;
    typedAt_ = std::chrono::steady_clock::now();
    QByteArray buffer;
    return transport_->write(input_.sent(bytes, buffer));
}

void TerminalSession::setKeepAlive(std::chrono::milliseconds idle, const QByteArray& bytes)
{
    keepAliveIdle_ = idle;
    keepAliveBytes_ = bytes;
    if (idle > idle.zero())
        keepAliveTimer_.start(idle);
    else
        keepAliveTimer_.stop();
}

void TerminalSession::keepAlive()
{
    using namespace std::chrono;
    const auto left = keepAliveIdle_ - floor<milliseconds>(steady_clock::now() - typedAt_.load());
    keepAliveTimer_.start(left > left.zero() ? left : keepAliveIdle_);
    if (left > left.zero() || !acceptsInput() || connecting_ || protocol_ == TerminalTransport::Protocol::Local)
        return;
    if (terminal_->access([](const Terminal& terminal) { return terminal.alternateScreen() || asksForPassword(terminal); }))
        return;
    const std::lock_guard lock(transportMutex_);
    if (!acceptsInput()) // A transfer may have begun meanwhile.
        return;
    QByteArray buffer;
    transport_->writeData(input_.sent(keepAliveBytes_, buffer));
}

void TerminalSession::setTextOptions(const TextOptions& options)
{
    {
        const std::lock_guard lock(transportMutex_);
        if (options == input_.options())
            return;
        input_.setOptions(options);
        if (transport_)
            transport_->setText(options);
    }
    const std::lock_guard lock(transferMutex_);
    output_.setOptions(options);
}

void TerminalSession::setShowsBytes(bool shows)
{
    showsBytes_ = shows;
    const std::lock_guard lock(transferMutex_);
    output_.setShowsBytes(shows);
}

void TerminalSession::take(QByteArrayView bytes)
{
    if (transfer_) {
        transfer_->received(bytes);
        return;
    }
    const auto zmodem = transferStart_.find(bytes);
    auto trzsz = zmodem ? std::nullopt : trzszStart_.find(bytes);
    QByteArray buffer;
    terminal_->write(output_.shown(zmodem ? bytes.first(zmodem->before) : trzsz ? bytes.first(trzsz->before) : bytes, buffer));
    hasNewOutput_ = true;
    ++outputCount_;
    if (!zmodem && !trzsz)
        return;
    const bool programSends = zmodem ? zmodem->programSends : trzsz->trigger.programSends;
    const bool directory = trzsz && trzsz->trigger.directory;
    terminal_->write(statusLine(programSends ? QCoreApplication::translate("Muxora", "Choose the folder for the files. Ctrl+C cancels.")
                                : directory  ? QCoreApplication::translate("Muxora", "Choose the folder to send. Ctrl+C cancels.")
                                             : QCoreApplication::translate("Muxora", "Choose the files to send. Ctrl+C cancels.")));
    if (trzsz) {
        const std::lock_guard lock(transportMutex_);
        trzsz->trigger.throughConsole = transport_ && transport_->throughConsole();
    }
    beginTransfer(zmodem ? ActiveTransfer::Zmodem : ActiveTransfer::Trzsz, trzsz ? std::optional(trzsz->trigger) : std::nullopt);
    transfer_->received(zmodem ? zmodem->rest : trzsz->rest);
    QMetaObject::invokeMethod(this, [this, programSends, directory, number = transferNumber_] {
        {
            const std::lock_guard lock(transferMutex_);
            if (!transfer_ || number != transferNumber_) // The connection has ended since.
                return;
        }
        if (programSends)
            emit filesOffered(number);
        else
            emit filesRequested(number, directory);
    }, Qt::QueuedConnection);
}

void TerminalSession::beginTransfer(ActiveTransfer kind, const std::optional<TrzszTrigger>& trzsz)
{
    FileTransfer::Callbacks callbacks;
    callbacks.send = [this](QByteArrayView sent) {
        const std::lock_guard lock(transportMutex_);
        return !transport_ || transport_->writeData(sent);
    };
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
            {
                const std::lock_guard lock(transferMutex_);
                if (!transfer_ || number != transferNumber_) // The connection has ended since.
                    return;
                const QByteArray rest = transfer_->rest();
                transfer_.reset();
                // trzsz goes back to where the cursor was before it, and clears
                // what follows: what has been said here.
                if (transferring_.exchange(ActiveTransfer::None) == ActiveTransfer::Trzsz)
                    terminal_->write("\x1b""7\x1b[s");
                take(rest);
            }
            emit transferChanged();
        }, Qt::QueuedConnection);
    };
    transferStart_ = {};
    trzszStart_.reset();
    transfer_ = std::make_unique<FileTransfer>(std::move(callbacks), trzsz);
    {
        const std::lock_guard lock(transportMutex_); // So that nothing else is sent from here on.
        transferring_ = kind;
    }
    QMetaObject::invokeMethod(this, &TerminalSession::transferChanged, Qt::QueuedConnection);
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

void TerminalSession::receiveFiles(TransferProtocol protocol, const QString& target)
{
    if (!target.isEmpty())
        startTransfer(protocol, [&] { transfer_->receive(protocol, target); });
}

void TerminalSession::sendFiles(TransferProtocol protocol, const QStringList& files)
{
    Q_ASSERT(protocol == TransferProtocol::Ymodem || files.size() <= 1);
    if (!files.isEmpty())
        startTransfer(protocol, [&] { transfer_->send(protocol, files); });
}

void TerminalSession::startTransfer(TransferProtocol protocol, const std::function<void()>& start)
{
    const std::lock_guard lock(transferMutex_);
    if (!running_ || retrying_ || transfer_)
        return;
    const bool several = protocol == TransferProtocol::Ymodem;
    beginTransfer(several ? ActiveTransfer::Ymodem : ActiveTransfer::Xmodem);
    terminal_->write(statusLine(QCoreApplication::translate("Muxora", "Waiting for the other side to start %1. Ctrl+C cancels.")
                                    .arg(several ? QStringLiteral("YMODEM") : QStringLiteral("XMODEM"))));
    start();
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
    connecting_ = false;
    typedPrintable_ = false;
    {
        const std::lock_guard lock(postedMutex_);
        shell_ = {};
        commands_.clear();
        submitted_.reset();
    }
    std::unique_ptr<TerminalTransport> over; // The pane may stay for long, what it used need not.
    {
        const std::lock_guard lock(transportMutex_);
        over = std::move(transport_);
    }
    over.reset(); // Now, as it may still be writing to the terminal.
    std::unique_ptr<FileTransfer> transfer;
    bool hadTransfer = false;
    {
        const std::lock_guard lock(transferMutex_);
        hadTransfer = transferring_.exchange(ActiveTransfer::None) != ActiveTransfer::None;
        transfer = std::move(transfer_);
        transferStart_ = {};
        trzszStart_ = {};
        output_.setOptions(output_.options()); // Without the rest of a character.
    }
    transfer.reset();
    if (hadTransfer)
        emit transferChanged();
    changeActivity([](TerminalActivity& activity) { activity.disconnected(); });
    if (!retrying_) {
        terminal_->access([](Terminal& terminal) { terminal.leaveProgram(); });
        terminal_->notifyChanged();
    } else {
        terminal_->access([](Terminal& terminal) { terminal.clearCommandLine(); });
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
