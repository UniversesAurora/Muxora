#include "ssh_shell_transport.hpp"

#include "ssh_connections.hpp"
#include "ssh_loop.hpp"
#include "x11/x11_greeting.hpp"

#include <QCoreApplication>
#include <array>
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

} // namespace

// Holds its connection, which holds it in turn until it is over.
class SshShellTransport::Shell final : public SshUser, public std::enable_shared_from_this<Shell> {
public:
    Shell(const SshTarget& target, SshShellCommand command, SshAsk ask, Size size, Callbacks callbacks, std::function<void()> waits)
        : target_(target)
        , ask_(std::move(ask))
        , waits_(std::move(waits))
        , size_(size)
        , server_(target.text())
        , callbacks_(std::move(callbacks))
        , command_(std::move(command))
    {
    }

    void connect()
    {
        std::thread([self = shared_from_this()] {
            self->notices_.clear();
            SshConnection::Login login;
            login.ask = self->ask_;
            login.stop = self->stop_.get_token();
            login.waits = self->waits_;
            login.progress = [&](const QString& text) { self->call(&Callbacks::progress, text); };
            login.notice = [&](const QString& text) { self->notices_ << text; };
            SshError error;
            const auto [connection, forwards] = ssh_connections::open(self->target_, login, &error);
            if (!connection) {
                for (const QString& notice : std::as_const(self->notices_))
                    self->call(&Callbacks::received, plainOutput(u'\n' + notice));
                self->finish({std::nullopt, error.text, error.network ? Network::Unreachable : Network::Works});
                return;
            }
            if (self->hungUp_)
                connection->setRunsNoCommands();
            {
                const std::lock_guard lock(self->queueMutex_);
                self->loop_ = &connection->loop();
                self->activeConnection_ = connection;
                const SshConfig& cfg = connection->config();
                const QString alias = cfg.value("hostkeyalias");
                self->server_ = SshTarget{cfg.host(), cfg.user(), cfg.port()}.text();
                self->endpoint_ = Endpoint{alias.isEmpty() ? cfg.host() : alias, cfg.user(), cfg.port()};
            }
            self->connection_ = connection;
            self->forwards_ = forwards;
            connection->add(self);
        }).detach();
    }

    bool write(QByteArrayView bytes)
    {
        const std::lock_guard lock(queueMutex_);
        if (queued_.size() + unsent_ > queueLimit)
            return false;
        queued_.append(bytes);
        totalWritten_ += bytes.size();
        wake();
        return true;
    }

    qsizetype waiting()
    {
        const std::lock_guard lock(queueMutex_);
        return queued_.size() + unsent_;
    }

    void hold(bool hold)
    {
        const std::lock_guard lock(queueMutex_);
        held_ = hold;
        wake();
    }

    void tell(const QByteArray& answer)
    {
        const std::lock_guard lock(queueMutex_);
        answer_ = answer;
        wake();
    }

    void resize(const Size& size)
    {
        const std::lock_guard lock(queueMutex_);
        size_ = size;
        wake();
    }

    std::shared_ptr<SshConnection> activeConnection()
    {
        const std::lock_guard lock(queueMutex_);
        return activeConnection_.lock();
    }

    QString server()
    {
        const std::lock_guard lock(queueMutex_);
        return server_;
    }

    std::optional<Endpoint> endpoint()
    {
        const std::lock_guard lock(queueMutex_);
        return activeConnection_.expired() ? std::nullopt : endpoint_;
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
        close();
        const std::lock_guard lock(callbacksMutex_);
        callbacks_ = {};
    }

    bool takeTurn() override
    {
        const bool lost = connection_->lost();
        if (stop_.stop_requested()) {
            finish({0, {}});
            // One that is about to open can only be closed once it is there.
            if (step_ == Step::Open && channel_ && !lost && ssh_channel_open_session(channel_) == SSH_AGAIN)
                return true;
            leave();
            return false;
        }
        if (step_ == Step::Open && !channel_)
            prepare();
        while (step_ < Step::Wait && !lost) {
            const int result = request();
            if (result == SSH_AGAIN)
                return true;
            // Most servers only take variables they were told to; the shell
            // works without.
            if (step_ == Step::X11) {
                if (connection_->lend().x11Missing)
                    notices_ << QCoreApplication::translate("Muxora", "Graphical programs cannot be shown: X11 forwarding needs an X server on this computer, such as VcXsrv.");
                else if (result != SSH_OK)
                    notices_ << QCoreApplication::translate("Muxora", "Graphical programs cannot be shown: the server does not forward X11.");
            } else if (step_ == Step::Environment) {
                if (!variables_.isEmpty())
                    variables_.removeFirst();
                if (!variables_.isEmpty())
                    continue;
            } else if (result != SSH_OK && step_ != Step::Agent) {
                return startOtherwise();
            }
            if (step_ == Step::Open)
                connection_->addShell();
            else if (step_ == Step::Start)
                open();
            step_ = Step(int(step_) + 1);
        }
        if (step_ == Step::Wait && !becameShell())
            return ssh_channel_is_closed(channel_) || lost ? startOtherwise() : true;
        if (left_ && !held_ && !lost)
            takeLeft();
        if (left_ && !lost && ssh_channel_is_closed(channel_))
            return true; // There is more to come.
        if (lost || ssh_channel_is_closed(channel_)) {
            // The wrapper script prints its mark before execing the login shell so
            // it can receive secret variables first; if that exec fails immediately
            // before the user has typed anything, fall back to a plain login shell.
            if (!lost && !command_.mark.isEmpty() && end_.exitCode && *end_.exitCode != 0
                && totalWritten() == writtenAtRun_) {
                return startOtherwise();
            }
            if (!end_.exitCode && end_.error.isEmpty()) {
                end_.error = QCoreApplication::translate("Muxora", "The connection to %1 was lost.").arg(connection_->name());
                end_.network = lost || !ssh_is_connected(connection_->session()) ? Network::Lost : Network::Works;
            }
            finish(end_);
            leave();
            return false;
        }
        const Size size = this->size();
        if (size.columns != sentSize_.columns || size.rows != sentSize_.rows) {
            sentSize_ = size;
            ssh_channel_change_pty_size(channel_, size.columns, size.rows);
        }
        send();
        return true;
    }

private:
    using Network = TransportEnd::Network;
    // What is asked of the server, one after the other.
    enum class Step { Open, Terminal, Agent, X11, Environment, Start, Wait, Run };

    void prepare()
    {
        const SshConfig& config = connection_->config();
        if (const QString command = config.remoteCommand(); !command.isEmpty()) {
            if (!command_.withoutCommand.isEmpty())
                notices_ << std::exchange(command_.withoutCommand, {});
            command_ = {.command = command.toUtf8(), .terminal = command_.terminal};
        } else if (!connection_->runsCommands()) {
            if (!command_.withoutCommand.isEmpty())
                notices_ << std::exchange(command_.withoutCommand, {});
            command_ = {.terminal = command_.terminal};
        }
        type_ = "xterm-256color";
        variables_.clear();
        for (const QString& variable : config.environment()) {
            if (variable.startsWith("TERM="_L1)) // Belongs to the terminal, so servers take it.
                type_ = variable.sliced(5).toUtf8();
            else
                variables_ << variable.toUtf8();
        }
        if (!command_.terminal.isEmpty())
            type_ = command_.terminal;
        // One that knows few colors was chosen for programs that must not use more.
        if (type_.startsWith("xterm") || type_.contains("256color"))
            variables_.prepend("COLORTERM=truecolor");
        end_ = {};
        marked_ = false;
        told_ = false;
        writtenAtRun_ = 0;
        lastOutput_.clear();
        typedBefore_.reset();
        channel_ = ssh_channel_new(connection_->session());
        channelCallbacks_ = {};
        channelCallbacks_.userdata = this;
        channelCallbacks_.channel_data_function = [](ssh_session, ssh_channel, void* data, uint32_t size, int, void* self) {
            auto* shell = static_cast<Shell*>(self);
            if (shell->held_) {
                shell->left_ = true;
                return 0; // So the server sends no more than fits its window.
            }
            const QByteArrayView bytes(static_cast<const char*>(data), size);
            shell->open();
            if (shell->step_ < Step::Run)
                shell->lookForMark(bytes);
            shell->call(&Callbacks::received, bytes);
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
        sentSize_ = size();
        open_ = false;
    }

    // What came while it was held.
    void takeLeft()
    {
        left_ = false;
        std::array<char, 16 * 1024> buffer;
        for (const int isError : {0, 1}) {
            int count = 0;
            while (!held_ && (count = ssh_channel_read_nonblocking(channel_, buffer.data(), uint32_t(buffer.size()), isError)) > 0)
                call(&Callbacks::received, QByteArrayView(buffer.data(), count));
        }
        left_ = left_ || held_;
    }

    // Once the server has agreed, or writes before we know that it has.
    void open()
    {
        if (std::exchange(open_, true))
            return;
        call(&Callbacks::opened);
        for (const QString& notice : std::as_const(notices_))
            call(&Callbacks::received, plainOutput(notice + u'\n'));
    }

    int request()
    {
        switch (step_) {
        case Step::Open:
            return ssh_channel_open_session(channel_);
        case Step::Terminal:
            return ssh_channel_request_pty_size(channel_, type_.constData(), sentSize_.columns, sentSize_.rows);
        case Step::Agent:
            return connection_->lend().agent.isEmpty() ? SSH_OK : ssh_channel_request_auth_agent(channel_);
        case Step::X11: {
            const QByteArray cookie = connection_->lend().x11Cookie.toHex();
            return cookie.isEmpty() ? SSH_OK : ssh_channel_request_x11(channel_, 0, x11_greeting::protocol, cookie.constData(), 0);
        }
        case Step::Environment:
            return variables_.isEmpty() ? SSH_OK : requestVariable(variables_.first());
        default:
            return command_.command.isEmpty() ? ssh_channel_request_shell(channel_)
                                              : ssh_channel_request_exec(channel_, command_.command.constData());
        }
    }

    int requestVariable(const QByteArray& variable)
    {
        const auto equals = variable.indexOf('=');
        return ssh_channel_request_env(channel_, variable.first(equals).constData(), variable.sliced(equals + 1).constData());
    }

    // Another way is a new connection where this one takes no more shells, or
    // the shell itself where the command does not work.
    bool startOtherwise()
    {
        const bool lost = connection_->lost() || !ssh_is_connected(connection_->session());
        const bool command = step_ >= Step::Start && !command_.mark.isEmpty();
        if (!command && (lost || step_ != Step::Open || connection_->shells() == 0)) {
            finish({std::nullopt,
                    QCoreApplication::translate("Muxora", "%1 did not open a shell: %2").arg(connection_->name(), connection_->lastError()),
                    lost ? Network::Lost : Network::Works});
            leave();
            return false;
        }
        if (command && !lost) {
            connection_->setRunsNoCommands();
            leaveChannel();
            return takeTurn();
        }
        hungUp_ = command; // Some servers do that on what they cannot run.
        const bool full = !command;
        const std::shared_ptr<SshConnection> connection = connection_;
        leave();
        if (full)
            connection->setFull();
        connect();
        return false;
    }

    // Once the command says that it works. A server may run something else
    // instead that never says so, such as a menu; that stays once the user
    // types something into it, or when it ended well.
    bool becameShell()
    {
        const bool used = typedBefore_ && queued() > *typedBefore_;
        if (!command_.mark.isEmpty() && !marked_ && !used && end_.exitCode != 0)
            return false;
        told_ = !marked_; // What was typed goes there already, so nothing secret may follow.
        writtenAtRun_ = totalWritten();
        step_ = Step::Run;
        return true;
    }

    void lookForMark(QByteArrayView bytes)
    {
        if (!typedBefore_)
            typedBefore_ = queued();
        lastOutput_ += bytes;
        marked_ = marked_ || lastOutput_.contains(command_.mark);
        lastOutput_ = lastOutput_.last(std::min(lastOutput_.size(), command_.mark.size()));
    }

    void leaveChannel()
    {
        if (channel_)
            ssh_channel_free(std::exchange(channel_, nullptr));
        if (step_ > Step::Open)
            connection_->removeShell();
        step_ = Step::Open;
    }

    // The connection ends with the last one who uses it.
    void leave()
    {
        leaveChannel();
        {
            const std::lock_guard lock(queueMutex_);
            loop_ = nullptr;
            activeConnection_.reset();
        }
        forwards_.reset();
        connection_.reset();
    }

    qsizetype queued()
    {
        const std::lock_guard lock(queueMutex_);
        return queued_.size();
    }

    qsizetype totalWritten()
    {
        const std::lock_guard lock(queueMutex_);
        return totalWritten_;
    }

    void send()
    {
        {
            const std::lock_guard lock(queueMutex_);
            if (marked_ && command_.asks && !told_) {
                if (!answer_)
                    return;
                outgoing_ = *answer_;
                told_ = true;
            }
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
        if (loop_)
            loop_->post([] {});
    }

    Size size()
    {
        const std::lock_guard lock(queueMutex_);
        return size_;
    }

    template <typename... Arguments>
    void call(std::function<void(Arguments...)> Callbacks::* callback, const std::type_identity_t<Arguments>&... arguments)
    {
        const std::lock_guard lock(callbacksMutex_);
        if (const auto& function = callbacks_.*callback)
            function(arguments...);
    }

    void finish(const TransportEnd& end)
    {
        call(&Callbacks::ended, end);
        const std::lock_guard lock(callbacksMutex_);
        callbacks_ = {};
    }

    const SshTarget target_;
    const SshAsk ask_;
    const std::function<void()> waits_;
    std::stop_source stop_;

    std::mutex queueMutex_;
    Size size_;
    QString server_;
    std::optional<Endpoint> endpoint_;
    std::weak_ptr<SshConnection> activeConnection_;
    QByteArray queued_;
    qsizetype totalWritten_ = 0;
    std::optional<QByteArray> answer_; // For the command that asks.
    qsizetype unsent_ = 0; // Of what the loop has taken from the queue.
    SshLoop* loop_ = nullptr; // While it uses a connection.

    // Held during a callback.
    std::mutex callbacksMutex_;
    Callbacks callbacks_;

    // Of the thread that connects, and then of the loop.
    std::shared_ptr<void> forwards_; // See ssh_connections.
    std::shared_ptr<SshConnection> connection_;
    bool hungUp_ = false; // On the command, so a new connection is not for it.
    SshShellCommand command_; // That of the configuration comes first, and has no mark.
    QByteArray type_; // Of the terminal.
    QByteArrayList variables_; // Still to be set.
    Step step_ = Step::Open;
    ssh_channel channel_ = nullptr;
    ssh_channel_callbacks_struct channelCallbacks_{};
    bool open_ = false; // The terminal knows of the shell.
    std::atomic<bool> held_ = false;
    bool left_ = false; // Something is still in the channel.
    bool marked_ = false;
    bool told_ = false; // The command has its answer.
    qsizetype writtenAtRun_ = 0;
    QByteArray lastOutput_; // As much as may be the start of a mark.
    std::optional<qsizetype> typedBefore_; // Before the first output.
    Size sentSize_;
    QByteArray outgoing_;
    TransportEnd end_;
    QStringList notices_;
};

SshShellTransport::SshShellTransport(const SshTarget& target, const SshShellCommand& command, SshAsk ask, const Size& size,
                                     Callbacks callbacks, std::function<void()> waits)
    : shell_(std::make_shared<Shell>(target, command, std::move(ask), size, std::move(callbacks), std::move(waits)))
{
    shell_->connect();
}

SshShellTransport::~SshShellTransport() { shell_->drop(); }

bool SshShellTransport::write(QByteArrayView bytes) { return shell_->write(bytes); }

qsizetype SshShellTransport::waiting() const { return shell_->waiting(); }

void SshShellTransport::hold(bool hold) { shell_->hold(hold); }

std::function<void(const QByteArray&)> SshShellTransport::teller() const
{
    return [shell = shell_](const QByteArray& answer) { shell->tell(answer); };
}

std::shared_ptr<SshConnection> SshShellTransport::connection() const { return shell_->activeConnection(); }

std::function<std::shared_ptr<SshConnection>()> SshShellTransport::connectionLater() const
{
    return [shell = std::weak_ptr<Shell>(shell_)] {
        const auto active = shell.lock();
        return active ? active->activeConnection() : nullptr;
    };
}

std::function<QString()> SshShellTransport::serverLater() const
{
    return [shell = std::weak_ptr<Shell>(shell_)] {
        const auto active = shell.lock();
        return active ? active->server() : QString();
    };
}

std::function<std::optional<SshShellTransport::Endpoint>()> SshShellTransport::endpointLater() const
{
    return [shell = std::weak_ptr<Shell>(shell_)]() -> std::optional<Endpoint> {
        const auto active = shell.lock();
        return active ? active->endpoint() : std::nullopt;
    };
}

QString SshShellTransport::server() const { return shell_->server(); }

void SshShellTransport::resize(const Size& size) { shell_->resize(size); }

void SshShellTransport::close() { shell_->close(); }

} // namespace muxora
