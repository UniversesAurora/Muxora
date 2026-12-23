#include "ssh_shell_transport.hpp"

#include "ssh_connection.hpp"
#include "ssh_loop.hpp"

#include <QCoreApplication>
#include <atomic>
#include <mutex>
#include <thread>

#include <libssh/callbacks.h>
#include <libssh/libssh.h>

using namespace Qt::StringLiterals;

namespace muxora {

using terminal_core::Size;

namespace {

constexpr qsizetype queueLimit = 16 * 1024 * 1024;
constexpr int pollMs = 50; // Between looks at what the user does.

} // namespace

class SshShellTransport::Shell : public std::enable_shared_from_this<Shell> {
public:
    Shell(SshShellCommand command, Size size, Callbacks callbacks)
        : command_(std::move(command))
        , size_(size)
        , callbacks_(std::move(callbacks))
    {
    }

    // The thread that logs in.
    void run(const SshTarget& target, SshAsk ask)
    {
        SshConnection::Login login;
        login.ask = std::move(ask);
        login.stop = stop_.get_token();
        login.progress = [this](const QString& text) { say(text); };
        QString error;
        SshConnection::Ptr connection = SshConnection::open(target, login, &error);
        const bool plain = command_.command.isEmpty();
        bool open = connection && openShell(*connection, &error) && (plain || becomesShell(*connection));
        command_ = {};
        if (connection && !open && !plain) {
            ssh_channel_free(std::exchange(channel_, nullptr));
            // Some servers hang up on what they cannot run.
            if (!ssh_is_connected(connection->session()))
                connection = SshConnection::open(target, login, &error);
            open = connection && openShell(*connection, &error);
        }
        if (!open) {
            connection.reset();
            finish({std::nullopt, error});
            return;
        }
        name_ = connection->name();
        const std::lock_guard lock(callbacksMutex_);
        if (!callbacks_.received)
            return; // Not wanted any more.
        connection_ = std::move(connection);
        loop_ = &connection_->serve([self = shared_from_this()] { self->takeTurn(); });
    }

    bool write(QByteArrayView bytes)
    {
        const std::lock_guard lock(queueMutex_);
        if (queued_.size() + unsent_ > queueLimit)
            return false;
        queued_.append(bytes);
        wake();
        return true;
    }

    void resize(const Size& size)
    {
        const std::lock_guard lock(queueMutex_);
        size_ = size;
        wake();
    }

    void close()
    {
        stop_.request_stop();
        const std::lock_guard lock(queueMutex_);
        wake();
    }

    // Nothing is called from here on.
    void drop()
    {
        stop_.request_stop();
        SshConnection::Ptr connection;
        const std::lock_guard lock(callbacksMutex_);
        callbacks_ = {};
        connection = std::move(connection_);
    }

private:
    bool openShell(const SshConnection& connection, QString* error)
    {
        end_ = {};
        const auto wait = [&](const std::function<int()>& call) {
            return connection.wait(call, SSH_AGAIN, stop_.get_token());
        };
        channel_ = ssh_channel_new(connection.session());
        channelCallbacks_.userdata = this;
        channelCallbacks_.channel_data_function = [](ssh_session, ssh_channel, void* data, uint32_t size, int, void* self) {
            auto* shell = static_cast<Shell*>(self);
            const QByteArrayView bytes(static_cast<const char*>(data), size);
            if (!shell->command_.command.isEmpty())
                shell->lookForMark(bytes);
            shell->receive(bytes);
            return int(size);
        };
        channelCallbacks_.channel_exit_status_function = [](ssh_session, ssh_channel, int status, void* self) {
            static_cast<Shell*>(self)->end_.exitCode = status;
        };
        channelCallbacks_.channel_exit_signal_function = [](ssh_session, ssh_channel, const char* signal, int,
                                                            const char*, const char*, void* self) {
            static_cast<Shell*>(self)->end_.error =
                QCoreApplication::translate("Muxora", "The shell was ended by signal %1.").arg(QString::fromUtf8(signal));
        };
        ssh_callbacks_init(&channelCallbacks_);
        ssh_set_channel_callbacks(channel_, &channelCallbacks_);

        // An empty screen for the server, before it can write anything.
        receive("\x1b[H\x1b[2J");
        sentSize_ = size();
        const bool open = wait([&] { return ssh_channel_open_session(channel_); }) == SSH_OK
            && wait([&] {
                   return ssh_channel_request_pty_size(channel_, "xterm-256color", sentSize_.columns, sentSize_.rows);
               }) == SSH_OK;
        // Most servers only take what they were told to; the shell works
        // without it.
        if (open)
            wait([&] { return ssh_channel_request_env(channel_, "COLORTERM", "truecolor"); });
        const auto start = [&] {
            return command_.command.isEmpty() ? ssh_channel_request_shell(channel_)
                                              : ssh_channel_request_exec(channel_, command_.command.constData());
        };
        if (open && wait(start) == SSH_OK)
            return true;
        *error = QCoreApplication::translate("Muxora", "%1 did not open a shell: %2").arg(connection.name(), connection.lastError());
        return false;
    }

    // Waits until the command says that it works. A server may run something
    // else instead that never says so, such as a menu; that stays once the user
    // types something into it, or when it ended well.
    bool becomesShell(const SshConnection& connection)
    {
        const ssh_event event = ssh_event_new();
        ssh_event_add_session(event, connection.session());
        const auto used = [this] { return typedBefore_ && queued() > *typedBefore_; };
        while (!marked_ && !used() && !stop_.stop_requested() && !ssh_channel_is_closed(channel_)
               && ssh_is_connected(connection.session()))
            ssh_event_dopoll(event, pollMs);
        ssh_event_remove_session(event, connection.session());
        ssh_event_free(event);
        return marked_ || used() || stop_.stop_requested() || end_.exitCode == 0;
    }

    // While waiting for the mark.
    void lookForMark(QByteArrayView bytes)
    {
        if (!typedBefore_)
            typedBefore_ = queued();
        lastOutput_ += bytes;
        marked_ = marked_ || lastOutput_.contains(command_.mark);
        lastOutput_ = lastOutput_.last(std::min(lastOutput_.size(), command_.mark.size()));
    }

    qsizetype queued()
    {
        const std::lock_guard lock(queueMutex_);
        return queued_.size();
    }

    // On the loop from here on.
    void takeTurn()
    {
        if (ended_)
            return;
        if (stop_.stop_requested()) {
            finish({0, {}});
        } else if (ssh_channel_is_closed(channel_)) {
            if (!end_.exitCode && end_.error.isEmpty())
                end_.error = QCoreApplication::translate("Muxora", "The connection to %1 was lost.").arg(name_);
            finish(end_);
        } else {
            const Size size = this->size();
            if (size.columns != sentSize_.columns || size.rows != sentSize_.rows) {
                sentSize_ = size;
                ssh_channel_change_pty_size(channel_, size.columns, size.rows);
            }
            send();
        }
    }

    void send()
    {
        {
            const std::lock_guard lock(queueMutex_);
            outgoing_ += std::exchange(queued_, {});
            unsent_ = outgoing_.size();
        }
        qsizetype sent = 0;
        while (sent < outgoing_.size()) {
            // More would wait for the server.
            const auto size = std::min<qsizetype>(outgoing_.size() - sent, ssh_channel_window_size(channel_));
            const int written = size ? ssh_channel_write(channel_, outgoing_.constData() + sent, uint32_t(size)) : 0;
            if (written <= 0)
                break;
            sent += written;
        }
        if (sent > 0) {
            outgoing_.remove(0, sent);
            const std::lock_guard lock(queueMutex_);
            unsent_ = outgoing_.size();
        }
    }

    // With the queue locked.
    void wake()
    {
        if (SshLoop* loop = loop_)
            loop->post([] {});
    }

    Size size()
    {
        const std::lock_guard lock(queueMutex_);
        return size_;
    }

    void say(const QString& text)
    {
        receive(plainOutput(text + u'\n'));
    }

    void receive(QByteArrayView bytes)
    {
        const std::lock_guard lock(callbacksMutex_);
        if (callbacks_.received)
            callbacks_.received(bytes);
    }

    void finish(const TransportEnd& end)
    {
        ended_ = true;
        const std::lock_guard lock(callbacksMutex_);
        if (callbacks_.ended)
            callbacks_.ended(end);
    }

    std::stop_source stop_;
    QString name_;

    std::mutex queueMutex_;
    Size size_;
    QByteArray queued_;
    qsizetype unsent_ = 0; // Of what the loop has taken from the queue.

    // Held during a callback.
    std::mutex callbacksMutex_;
    Callbacks callbacks_;
    SshConnection::Ptr connection_;
    std::atomic<SshLoop*> loop_ = nullptr;

    // Of the thread that logs in.
    SshShellCommand command_; // Empty once the shell is there.
    bool marked_ = false;
    QByteArray lastOutput_; // As much as may be the start of a mark.
    std::optional<qsizetype> typedBefore_; // Before the first output.

    // Of the thread that logs in, and then of the loop.
    ssh_channel channel_ = nullptr;
    ssh_channel_callbacks_struct channelCallbacks_{};
    Size sentSize_;
    QByteArray outgoing_;
    TransportEnd end_;
    bool ended_ = false;
};

SshShellTransport::SshShellTransport(const SshTarget& target, const SshShellCommand& command, SshAsk ask, const Size& size,
                                     Callbacks callbacks)
    : shell_(std::make_shared<Shell>(command, size, std::move(callbacks)))
{
    std::thread([shell = shell_, target, ask = std::move(ask)] { shell->run(target, ask); }).detach();
}

SshShellTransport::~SshShellTransport() { shell_->drop(); }

bool SshShellTransport::write(QByteArrayView bytes) { return shell_->write(bytes); }

void SshShellTransport::resize(const Size& size) { shell_->resize(size); }

void SshShellTransport::close() { shell_->close(); }

} // namespace muxora
