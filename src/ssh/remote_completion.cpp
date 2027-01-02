#include "remote_completion.hpp"

#include "common/background_jobs.hpp"
#include "completion/shell_history.hpp"
#include "ssh_connection.hpp"
#include "ssh_loop.hpp"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QByteArray>
#include <QHash>
#include <QUuid>
#include <algorithm>
#include <deque>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include <libssh/callbacks.h>
#include <libssh/libssh.h>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr auto commandTimeout = std::chrono::seconds(15);
constexpr qsizetype maxReadyBannerBytes = 64 * 1024;
constexpr qsizetype maxOutputBytes = 2 * 1024 * 1024;
constexpr int maxRemoteHistoryEntries = 2000;

bool hasControlCharacters(QStringView text) noexcept
{
    return std::ranges::any_of(text, [](QChar ch) { return ch.category() == QChar::Other_Control; });
}

QByteArray singleQuote(QByteArray bytes)
{
    return '\'' + bytes.replace("'", "'\\''") + '\'';
}

QByteArray relativeQuote(const QByteArray& bytes)
{
    return singleQuote(bytes.startsWith('-') ? "./" + bytes : bytes);
}

QByteArray shellPathExpression(const QString& path)
{
    if (path == u"~")
        return "\"$HOME\"";
    if (path.startsWith(u"~/"_s)) {
        const QByteArray rest = path.sliced(2).toUtf8();
        return rest.isEmpty() ? QByteArray("\"$HOME\"") : "\"$HOME\"/" + singleQuote(rest);
    }
    if (path.startsWith(u'/'))
        return singleQuote(path.toUtf8());
    return relativeQuote(path.toUtf8());
}

QString normalizeHostKey(const QString& host)
{
    return host.startsWith(u"ssh:"_s) ? host.sliced(4) : host;
}

QString refusedCommands(const SshConnection& connection)
{
    return QCoreApplication::translate("Muxora", "Remote completion is limited on %1: the server refused to run commands.")
        .arg(connection.name());
}

struct Output {
    QByteArray stdoutBytes;
    int exitCode = -1;
    QString notice;
};

struct Job {
    QString hostKey;
    QByteArray script;
    std::stop_token stop;
    QDeadlineTimer deadline{commandTimeout};
    std::function<void(Output)> done;
    std::unique_ptr<std::stop_callback<std::function<void()>>> cancelWake;
};

} // namespace

struct RemoteCompletion::Refusals {
    mutable std::mutex mutex;
    QHash<QString, QString> hosts;
};

std::shared_ptr<RemoteCompletion::Refusals> RemoteCompletion::createRefusals()
{
    return std::make_shared<Refusals>();
}

struct RemoteCompletion::State : std::enable_shared_from_this<State> {
    class AuxChannel;

    State(std::chrono::milliseconds idle, std::chrono::milliseconds dynamicTimeout,
          std::shared_ptr<Refusals> sharedRefusals)
        : idleTimeout(idle)
        , dynamicCommandTimeout(dynamicTimeout)
        , refusals(sharedRefusals ? std::move(sharedRefusals) : std::make_shared<Refusals>())
    {
    }

    [[nodiscard]] QString refusalFor(const QString& hostKey) const
    {
        if (hostKey.isEmpty())
            return {};
        const std::scoped_lock lock(refusals->mutex);
        return refusals->hosts.value(hostKey);
    }

    QString markRefused(const QString& hostKey, QString reason)
    {
        if (hostKey.isEmpty())
            return reason;
        const std::scoped_lock lock(refusals->mutex);
        auto it = refusals->hosts.find(hostKey);
        if (it == refusals->hosts.end())
            it = refusals->hosts.insert(hostKey, std::move(reason));
        return *it;
    }

    void run(const QString& host,
             const std::shared_ptr<SshConnection>& connection,
             QByteArray script,
             const std::stop_token& stop,
             std::chrono::milliseconds timeout,
             std::function<void(Output)> done);
    void fetchHistory(const QString& host,
                      const std::shared_ptr<SshConnection>& connection,
                      const std::stop_token& stop,
                      std::function<void(CommandCompletion::RemoteHistoryResult)> done);
    void listDirectory(const QString& host,
                       const std::shared_ptr<SshConnection>& connection,
                       const std::shared_ptr<FileSystem>& existingFiles,
                       const QString& directory,
                       const QString& workingDirectory,
                       const std::stop_token& stop,
                       std::function<void(CommandCompletion::DirectoryResult)> done);
    void runCommand(const QString& host,
                    const std::shared_ptr<SshConnection>& connection,
                    const QStringList& command,
                    const QString& workingDirectory,
                    const std::stop_token& stop,
                    std::function<void(CommandCompletion::CommandResult)> done);
    void dispatch(const std::shared_ptr<SshConnection>& connection, Job job);
    void dispatchMany(const std::shared_ptr<SshConnection>& connection, std::deque<Job> jobs);
    void shutdown();

    const std::chrono::milliseconds idleTimeout;
    const std::chrono::milliseconds dynamicCommandTimeout;
    const std::shared_ptr<Refusals> refusals;
    mutable std::mutex mutex;
    bool stopping = false;
    QHash<SshConnection*, std::weak_ptr<AuxChannel>> channels;
    BackgroundJobs sftpJobs;
};

class RemoteCompletion::State::AuxChannel final : public SshUser, public std::enable_shared_from_this<AuxChannel> {
public:
    AuxChannel(std::shared_ptr<State> state, std::shared_ptr<SshConnection> connection, QString initialHostKey)
        : state_(std::move(state))
        , connection_(std::move(connection))
        , hostKey_(std::move(initialHostKey))
    {
    }

    ~AuxChannel() override
    {
        closeChannel(true);
        current_.reset();
    }

    bool enqueue(Job& job)
    {
        if (job.stop.stop_possible() && !job.cancelWake) {
            job.cancelWake = std::make_unique<std::stop_callback<std::function<void()>>>(
                job.stop, [conn = connection_] { conn->loop().post([] {}); });
        }
        {
            const std::scoped_lock lock(mutex_);
            if (!accepting_)
                return false;
            if (hostKey_.isEmpty() && !job.hostKey.isEmpty())
                hostKey_ = job.hostKey;
            queue_.push_back(std::move(job));
        }
        connection_->loop().post([] {});
        return true;
    }

    void requestClose()
    {
        {
            const std::scoped_lock lock(mutex_);
            stopping_ = true;
            accepting_ = false;
        }
        connection_->loop().post([] {});
    }

    [[nodiscard]] QDeadlineTimer nextTurn() const override
    {
        QDeadlineTimer earliest(QDeadlineTimer::Forever);
        switch (step_) {
        case Step::Open:
        case Step::Exec:
        case Step::WaitReady:
            earliest = startupDeadline_;
            break;
        case Step::Ready:
            earliest = idleDeadline_;
            break;
        case Step::Running:
            earliest = commandDeadline_;
            break;
        case Step::Done:
            break;
        }
        const std::scoped_lock lock(mutex_);
        for (const Job& job : queue_) {
            if (job.deadline < earliest)
                earliest = job.deadline;
        }
        return earliest;
    }

    bool takeTurn() override
    {
        const bool lost = connection_->lost() || !ssh_is_connected(connection_->session());
        if (isStopping()) {
            // A half-open channel must finish opening before libssh can free it cleanly.
            if (step_ == Step::Open && channel_ && !lost && !startupDeadline_.hasExpired()
                && ssh_channel_open_session(channel_) == SSH_AGAIN) {
                return true;
            }
            closeChannel(lost);
            failAll({});
            return false;
        }

        if (!connection_->runsCommands()) {
            const QString reason = !lost ? refuseExec() : QString();
            closeChannel(lost);
            failAll(reason);
            return false;
        }

        pruneQueued();

        if (step_ == Step::Open) {
            if (!channel_) {
                channel_ = ssh_channel_new(connection_->session());
                if (!channel_) {
                    closeChannel(lost);
                    failAll({});
                    return false;
                }
                callbacks_ = {};
                callbacks_.userdata = this;
                callbacks_.channel_data_function = [](ssh_session, ssh_channel, void* data, uint32_t size, int isStderr, void* self) {
                    if (isStderr != 0)
                        return int(size);
                    auto* aux = static_cast<AuxChannel*>(self);
                    const qsizetype limit = aux->step_ == Step::WaitReady ? maxReadyBannerBytes : maxOutputBytes;
                    if (aux->buffer_.size() + qsizetype(size) > limit)
                        aux->overflow_ = true;
                    else
                        aux->buffer_.append(static_cast<const char*>(data), qsizetype(size));
                    return int(size);
                };
                ssh_callbacks_init(&callbacks_);
                ssh_set_channel_callbacks(channel_, &callbacks_);
                startupDeadline_ = QDeadlineTimer(commandTimeout);
            }
            if (lost || startupDeadline_.hasExpired()) {
                closeChannel(lost);
                failAll({});
                return false;
            }
            const int rc = ssh_channel_open_session(channel_);
            if (rc == SSH_AGAIN)
                return true;
            if (rc != SSH_OK) {
                const bool stillConnected = !connection_->lost() && ssh_is_connected(connection_->session());
                const QString reason = stillConnected ? refuseChannel() : QString();
                closeChannel(!stillConnected);
                failAll(reason);
                return false;
            }
            openedSession_ = true;
            connection_->addShell();
            if (connection_->shells() > 1)
                hadPeerShell_ = true;
            step_ = Step::Exec;
        }

        if (step_ == Step::Exec) {
            if (lost || startupDeadline_.hasExpired()) {
                closeChannel(lost);
                failAll({});
                return false;
            }
            const int rc = ssh_channel_request_exec(channel_, "exec sh -s");
            if (rc == SSH_AGAIN)
                return true;
            if (rc != SSH_OK) {
                const bool stillConnected = !connection_->lost() && ssh_is_connected(connection_->session());
                const QString reason = stillConnected ? refuseExec() : QString();
                closeChannel(!stillConnected);
                failAll(reason);
                return false;
            }
            readyToken_ = QUuid::createUuid().toByteArray(QUuid::Id128);
            outgoing_ = "unalias -a 2>/dev/null\nunset CDPATH\nprintf '__MUXORA_READY_" + readyToken_ + "__\\n'\n";
            step_ = Step::WaitReady;
        }

        if (step_ == Step::WaitReady) {
            flushOutgoing();
            const QByteArray marker = "__MUXORA_READY_" + readyToken_ + "__";
            if (const qsizetype idx = buffer_.indexOf(marker); idx >= 0) {
                const qsizetype nl = buffer_.indexOf('\n', idx + marker.size());
                if (nl >= 0) {
                    buffer_.remove(0, nl + 1);
                    overflow_ = false;
                    step_ = Step::Ready;
                    idleDeadline_ = QDeadlineTimer(state_->idleTimeout);
                }
            }
            if (step_ == Step::WaitReady) {
                const bool nowLost = connection_->lost() || !ssh_is_connected(connection_->session());
                const bool closed = ssh_channel_is_closed(channel_) || ssh_channel_is_eof(channel_);
                if (nowLost || closed || overflow_ || startupDeadline_.hasExpired()) {
                    const QString reason = (!nowLost && closed && !startupDeadline_.hasExpired()) ? refuseExec() : QString();
                    closeChannel(nowLost);
                    failAll(reason);
                    return false;
                }
                return true;
            }
        }

        for (;;) {
            if (connection_->shells() > 1)
                hadPeerShell_ = true;

            if (step_ == Step::Ready) {
                if (!startNextJob()) {
                    const bool peerGone = hadPeerShell_ && connection_->shells() <= 1;
                    if (peerGone || idleDeadline_.hasExpired()) {
                        bool canClose = false;
                        {
                            const std::scoped_lock lock(mutex_);
                            if (queue_.empty()) {
                                accepting_ = false;
                                canClose = true;
                            }
                        }
                        if (canClose) {
                            const bool nowLost = connection_->lost() || !ssh_is_connected(connection_->session());
                            if (!nowLost && channel_) {
                                outgoing_ += "exit 0\n";
                                flushOutgoing();
                                ssh_channel_send_eof(channel_);
                            }
                            closeChannel(nowLost);
                            return false;
                        }
                        continue;
                    }
                    return true;
                }
            }

            if (step_ == Step::Running) {
                flushOutgoing();
                if (tryFinishCurrent())
                    continue;

                const bool nowLost = connection_->lost() || !ssh_is_connected(connection_->session());
                const bool closed = ssh_channel_is_closed(channel_) || ssh_channel_is_eof(channel_);
                const bool aborted = current_->stop.stop_requested() || overflow_ || commandDeadline_.hasExpired();
                if (nowLost || closed || aborted) {
                    std::deque<Job> leftover;
                    {
                        const std::scoped_lock lock(mutex_);
                        accepting_ = false;
                        leftover.swap(queue_);
                    }
                    Job failedJob = std::move(*current_);
                    current_.reset();
                    failedJob.cancelWake.reset();
                    closeChannel(nowLost);
                    failedJob.done({});
                    if (!nowLost && !leftover.empty())
                        state_->dispatchMany(connection_, std::move(leftover));
                    else {
                        for (Job& item : leftover) {
                            item.cancelWake.reset();
                            item.done({});
                        }
                    }
                    return false;
                }
                return true;
            }
            break;
        }
        return true;
    }

private:
    enum class Step : quint8 { Open, Exec, WaitReady, Ready, Running, Done };

    [[nodiscard]] bool isStopping() const
    {
        const std::scoped_lock lock(mutex_);
        return stopping_;
    }

    QString currentHostKey() const
    {
        const std::scoped_lock lock(mutex_);
        return hostKey_;
    }

    QString refuseChannel()
    {
        return state_->markRefused(
            currentHostKey(),
            QCoreApplication::translate("Muxora", "Remote completion is limited on %1: the server did not allow an extra channel.")
                .arg(connection_->name()));
    }

    QString refuseExec()
    {
        return state_->markRefused(currentHostKey(), refusedCommands(*connection_));
    }

    void pruneQueued()
    {
        std::vector<Job> expired;
        {
            const std::scoped_lock lock(mutex_);
            for (auto it = queue_.begin(); it != queue_.end();) {
                if (it->stop.stop_requested() || it->deadline.hasExpired()) {
                    expired.push_back(std::move(*it));
                    it = queue_.erase(it);
                } else {
                    ++it;
                }
            }
        }
        for (Job& job : expired) {
            job.cancelWake.reset();
            job.done({});
        }
    }

    bool startNextJob()
    {
        std::vector<Job> cancelled;
        std::optional<Job> next;
        {
            const std::scoped_lock lock(mutex_);
            while (!queue_.empty()) {
                Job front = std::move(queue_.front());
                queue_.pop_front();
                if (front.stop.stop_requested() || front.deadline.hasExpired()) {
                    cancelled.push_back(std::move(front));
                    continue;
                }
                if (!front.hostKey.isEmpty())
                    hostKey_ = front.hostKey;
                next = std::move(front);
                break;
            }
        }
        for (Job& job : cancelled) {
            job.cancelWake.reset();
            job.done({});
        }
        if (!next)
            return false;

        current_ = std::move(next);
        jobToken_ = QUuid::createUuid().toByteArray(QUuid::Id128);
        buffer_.clear();
        overflow_ = false;
        commandDeadline_ = current_->deadline;
        outgoing_ += "(\n" + current_->script + "\n) </dev/null 2>/dev/null\n"
                     "muxora_s=$?\n"
                     "printf '\\n__MUXORA_DONE_" + jobToken_ + "_%d__\\n' \"$muxora_s\"\n";
        step_ = Step::Running;
        return true;
    }

    bool tryFinishCurrent()
    {
        const QByteArray prefix = "\n__MUXORA_DONE_" + jobToken_ + "_";
        const qsizetype idx = buffer_.indexOf(prefix);
        if (idx < 0)
            return false;
        const qsizetype codeStart = idx + prefix.size();
        const qsizetype suffix = buffer_.indexOf("__", codeStart);
        if (suffix < 0)
            return false;
        const qsizetype nl = buffer_.indexOf('\n', suffix + 2);
        if (nl < 0)
            return false;

        bool ok = false;
        const int exitCode = buffer_.sliced(codeStart, suffix - codeStart).toInt(&ok);
        QByteArray payload = buffer_.first(idx);
        buffer_.remove(0, nl + 1);
        overflow_ = false;

        Job finished = std::move(*current_);
        current_.reset();
        finished.cancelWake.reset();
        step_ = Step::Ready;
        idleDeadline_ = QDeadlineTimer(state_->idleTimeout);
        finished.done(Output{
            .stdoutBytes = std::move(payload),
            .exitCode = ok ? exitCode : -1,
            .notice = {},
        });
        return true;
    }

    void flushOutgoing()
    {
        if (!channel_ || outgoing_.isEmpty())
            return;
        qsizetype sent = 0;
        while (sent < outgoing_.size()) {
            const auto window = qsizetype(ssh_channel_window_size(channel_));
            const auto chunk = std::min<qsizetype>(outgoing_.size() - sent, window);
            if (chunk <= 0)
                break;
            const int written = ssh_channel_write(channel_, outgoing_.constData() + sent, uint32_t(chunk));
            if (written <= 0)
                break;
            sent += written;
        }
        if (sent > 0)
            outgoing_.remove(0, sent);
    }

    void closeChannel(bool connectionLost)
    {
        {
            const std::scoped_lock lock(mutex_);
            accepting_ = false;
        }
        if (channel_) {
            ssh_remove_channel_callbacks(channel_, &callbacks_);
            if (openedSession_ && !connectionLost && !ssh_channel_is_closed(channel_))
                ssh_channel_close(channel_);
            ssh_channel_free(std::exchange(channel_, nullptr));
        }
        if (std::exchange(openedSession_, false))
            connection_->removeShell();
        step_ = Step::Done;
    }

    void failAll(const QString& notice)
    {
        std::optional<Job> active = std::exchange(current_, std::nullopt);
        std::deque<Job> pending;
        {
            const std::scoped_lock lock(mutex_);
            accepting_ = false;
            pending.swap(queue_);
        }
        if (active) {
            active->cancelWake.reset();
            active->done(Output{.notice = notice});
        }
        for (Job& job : pending) {
            job.cancelWake.reset();
            job.done(Output{.notice = notice});
        }
    }

    const std::shared_ptr<State> state_;
    const std::shared_ptr<SshConnection> connection_;

    mutable std::mutex mutex_;
    QString hostKey_;
    bool accepting_ = true;
    bool stopping_ = false;
    std::deque<Job> queue_;

    // Accessed only on the connection's SshLoop thread.
    Step step_ = Step::Open;
    ssh_channel channel_ = nullptr;
    ssh_channel_callbacks_struct callbacks_{};
    bool openedSession_ = false;
    bool hadPeerShell_ = false;
    bool overflow_ = false;
    QByteArray readyToken_;
    QByteArray jobToken_;
    QByteArray outgoing_;
    QByteArray buffer_;
    std::optional<Job> current_;
    QDeadlineTimer startupDeadline_{QDeadlineTimer::Forever};
    QDeadlineTimer commandDeadline_{QDeadlineTimer::Forever};
    QDeadlineTimer idleDeadline_{QDeadlineTimer::Forever};
};

void RemoteCompletion::State::dispatch(const std::shared_ptr<SshConnection>& connection, Job job)
{
    if (job.stop.stop_requested()) {
        job.done({});
        return;
    }
    if (const QString refused = refusalFor(job.hostKey); !refused.isEmpty()) {
        job.done(Output{.notice = refused});
        return;
    }
    if (!connection || connection->lost()) {
        job.done({});
        return;
    }
    if (!connection->runsCommands()) {
        job.done(Output{.notice = markRefused(job.hostKey, refusedCommands(*connection))});
        return;
    }

    std::shared_ptr<AuxChannel> created;
    {
        const std::scoped_lock lock(mutex);
        if (stopping) {
            job.done({});
            return;
        }
        for (auto it = channels.begin(); it != channels.end();) {
            if (it.value().expired())
                it = channels.erase(it);
            else
                ++it;
        }
        if (const auto existing = channels.value(connection.get()).lock()) {
            if (existing->enqueue(job))
                return;
        }
        created = std::make_shared<AuxChannel>(shared_from_this(), connection, job.hostKey);
        (void)created->enqueue(job);
        channels.insert(connection.get(), created);
    }
    connection->add(std::move(created));
}

void RemoteCompletion::State::dispatchMany(const std::shared_ptr<SshConnection>& connection, std::deque<Job> jobs)
{
    for (Job& job : jobs)
        dispatch(connection, std::move(job));
}

void RemoteCompletion::State::shutdown()
{
    std::vector<std::shared_ptr<AuxChannel>> active;
    {
        const std::scoped_lock lock(mutex);
        stopping = true;
        for (const auto& weak : std::as_const(channels)) {
            if (auto ch = weak.lock())
                active.push_back(std::move(ch));
        }
        channels.clear();
    }
    for (const auto& ch : active)
        ch->requestClose();
}

void RemoteCompletion::State::run(const QString& host,
                                  const std::shared_ptr<SshConnection>& connection,
                                  QByteArray script,
                                  const std::stop_token& stop,
                                  std::chrono::milliseconds timeout,
                                  std::function<void(Output)> done)
{
    if (!done)
        return;
    if (script.contains('\0')) {
        done({});
        return;
    }
    dispatch(connection, Job{
        .hostKey = normalizeHostKey(host),
        .script = std::move(script),
        .stop = stop,
        .deadline = QDeadlineTimer(timeout),
        .done = std::move(done),
    });
}

void RemoteCompletion::State::fetchHistory(const QString& host,
                                           const std::shared_ptr<SshConnection>& connection,
                                           const std::stop_token& stop,
                                           std::function<void(CommandCompletion::RemoteHistoryResult)> done)
{
    if (!done)
        return;
    const QByteArray mark = QUuid::createUuid().toByteArray(QUuid::Id128);
    const QByteArray script =
        "case \"${SHELL:-}\" in\n"
        "  */fish) muxora_o='bash zsh fish' ;;\n"
        "  */zsh)  muxora_o='bash fish zsh' ;;\n"
        "  *)      muxora_o='fish zsh bash' ;;\n"
        "esac\n"
        "for muxora_k in $muxora_o; do\n"
        "  muxora_f=\n"
        "  case \"$muxora_k\" in\n"
        "    fish)\n"
        "      muxora_f=\"${XDG_DATA_HOME:-$HOME/.local/share}/fish/fish_history\"\n"
        "      ;;\n"
        "    zsh)\n"
        "      if [ -r \"$HOME/.zsh_history\" ]; then muxora_f=\"$HOME/.zsh_history\"\n"
        "      elif [ -r \"$HOME/.zhistory\" ]; then muxora_f=\"$HOME/.zhistory\"; fi\n"
        "      ;;\n"
        "    bash)\n"
        "      muxora_f=\"$HOME/.bash_history\"\n"
        "      ;;\n"
        "  esac\n"
        "  if [ -n \"$muxora_f\" ] && [ -r \"$muxora_f\" ]; then\n"
        "    printf '\\n__MUXORA_HIST_" + mark + "_%s__\\n' \"$muxora_k\"\n"
        "    LC_ALL=C tail -n 2000 \"$muxora_f\" 2>/dev/null || LC_ALL=C cat \"$muxora_f\" 2>/dev/null\n"
        "  fi\n"
        "done";

    run(host, connection, script, stop, commandTimeout, [mark, done = std::move(done)](Output output) {
        if (!output.notice.isEmpty()) {
            done({.entries = {}, .notice = std::move(output.notice)});
            return;
        }
        const QByteArray prefix = "\n__MUXORA_HIST_" + mark + "_";
        QList<ShellHistoryFile> files;
        qsizetype pos = output.stdoutBytes.indexOf(prefix);
        while (pos >= 0) {
            const qsizetype kindStart = pos + prefix.size();
            const qsizetype suffix = output.stdoutBytes.indexOf("__", kindStart);
            if (suffix < 0)
                break;
            const qsizetype nl = output.stdoutBytes.indexOf('\n', suffix + 2);
            if (nl < 0)
                break;
            const QByteArrayView kind = QByteArrayView(output.stdoutBytes).sliced(kindStart, suffix - kindStart);
            const qsizetype nextPos = output.stdoutBytes.indexOf(prefix, nl + 1);
            const QByteArrayView body = nextPos >= 0
                ? QByteArrayView(output.stdoutBytes).sliced(nl + 1, nextPos - (nl + 1))
                : QByteArrayView(output.stdoutBytes).sliced(nl + 1);

            std::optional<ShellHistoryFormat> format;
            if (kind == "bash")
                format = ShellHistoryFormat::Bash;
            else if (kind == "zsh")
                format = ShellHistoryFormat::Zsh;
            else if (kind == "fish")
                format = ShellHistoryFormat::Fish;

            if (format)
                files.append({*format, body});
            pos = nextPos;
        }
        done({.entries = parseShellHistory(files, maxRemoteHistoryEntries), .notice = {}});
    });
}

void RemoteCompletion::State::listDirectory(const QString& host,
                                            const std::shared_ptr<SshConnection>& connection,
                                            const std::shared_ptr<FileSystem>& existingFiles,
                                            const QString& directory,
                                            const QString& workingDirectory,
                                            const std::stop_token& stop,
                                            std::function<void(CommandCompletion::DirectoryResult)> done)
{
    if (!done)
        return;
    if (directory.contains(QChar(u'\0')) || workingDirectory.contains(QChar(u'\0'))) {
        done({.ok = false});
        return;
    }

    const auto self = shared_from_this();
    const auto listViaExec = [self, host, connection, directory, workingDirectory, stop, done] {
        QByteArray cdScript;
        if (directory.isEmpty()) {
            const QString target = workingDirectory.isEmpty() ? u"~"_s : workingDirectory;
            cdScript = "cd " + shellPathExpression(target) + " || exit 1\n";
        } else if (directory == u"~" || directory.startsWith(u"~/"_s) || directory.startsWith(u'/')) {
            cdScript = "cd " + shellPathExpression(directory) + " || exit 1\n";
        } else {
            const QString base = workingDirectory.isEmpty() ? u"~"_s : workingDirectory;
            cdScript = "cd " + shellPathExpression(base) + " && cd " + relativeQuote(directory.toUtf8()) + " || exit 1\n";
        }

        QByteArray script = cdScript +
            "[ -r . ] || exit 1\n"
            "muxora_n=0\n"
            "for muxora_p in ./* ./.[!.]* ./..?*; do\n"
            "  [ -e \"$muxora_p\" ] || [ -L \"$muxora_p\" ] || continue\n"
            "  muxora_t=f\n"
            "  if [ -d \"$muxora_p\" ]; then muxora_t=d; elif [ -x \"$muxora_p\" ]; then muxora_t=x; fi\n"
            "  printf '%s%s\\0' \"$muxora_t\" \"${muxora_p#./}\"\n"
            "  muxora_n=$((muxora_n + 1))\n"
            "  [ \"$muxora_n\" -ge " + QByteArray::number(CommandCompletion::maximumDirectoryEntries) + " ] && break\n"
            "done";

        self->dispatch(connection, Job{
            .hostKey = normalizeHostKey(host),
            .script = std::move(script),
            .stop = stop,
            .done = [done](Output output) {
                if (!output.notice.isEmpty()) {
                    done({.entries = {}, .notice = std::move(output.notice), .ok = false});
                    return;
                }
                if (output.exitCode != 0) {
                    done({.ok = false});
                    return;
                }
                if (output.stdoutBytes.isEmpty()) {
                    done({.entries = {}, .notice = {}, .ok = true});
                    return;
                }
                CommandCompletion::DirectoryResult out;
                qsizetype start = 0;
                while (start < output.stdoutBytes.size()
                       && out.entries.size() < CommandCompletion::maximumDirectoryEntries) {
                    const qsizetype end = output.stdoutBytes.indexOf('\0', start);
                    const QByteArrayView rec = end >= 0
                        ? QByteArrayView(output.stdoutBytes).sliced(start, end - start)
                        : QByteArrayView(output.stdoutBytes).sliced(start);
                    start = end >= 0 ? end + 1 : output.stdoutBytes.size();
                    if (rec.size() < 2)
                        continue;
                    const char kind = rec[0];
                    const QByteArrayView rawName = rec.sliced(1);
                    if (rawName == "." || rawName == ".." || !rawName.isValidUtf8())
                        continue;
                    const QString name = QString::fromUtf8(rawName);
                    if (name.isEmpty() || hasControlCharacters(name))
                        continue;
                    out.entries.append({
                        .name = name,
                        .isDirectory = kind == 'd',
                        .executable = kind == 'd' || kind == 'x',
                    });
                }
                done(std::move(out));
            },
        });
    };

    if (existingFiles) {
        sftpJobs.add([existingFiles, directory, workingDirectory, stop,
                      done = std::move(done), listViaExec](const std::stop_token& jobStop) mutable {
            if (stop.stop_requested() || jobStop.stop_requested()) {
                done({.ok = false});
                return;
            }
            std::stop_source combined;
            const std::stop_callback fromQuery(stop, [&] { combined.request_stop(); });
            const std::stop_callback fromPool(jobStop, [&] { combined.request_stop(); });
            FileError err;
            auto result = CommandCompletion::listFileSystem(
                *existingFiles, directory, workingDirectory, {}, combined.get_token(), &err);
            if (combined.stop_requested()) {
                done({.ok = false});
                return;
            }
            if (err.kind == FileError::Kind::Lost) {
                listViaExec();
                return;
            }
            done(std::move(result));
        });
        return;
    }

    listViaExec();
}

void RemoteCompletion::State::runCommand(const QString& host,
                                         const std::shared_ptr<SshConnection>& connection,
                                         const QStringList& command,
                                         const QString& workingDirectory,
                                         const std::stop_token& stop,
                                         std::function<void(CommandCompletion::CommandResult)> done)
{
    if (!done)
        return;
    if (command.isEmpty() || command.first().isEmpty() || workingDirectory.contains(QChar(0))
        || std::ranges::any_of(command, [](const QString& arg) { return arg.contains(QChar(0)); })) {
        done({.ok = false});
        return;
    }

    QByteArray script;
    if (!workingDirectory.isEmpty())
        script = "cd -- " + shellPathExpression(workingDirectory) + " || exit 1\n";
    QByteArray line;
    for (const QString& arg : command) {
        if (!line.isEmpty())
            line += ' ';
        line += singleQuote(arg.toUtf8());
    }
    script += "exec " + line;

    run(host, connection, std::move(script), stop, dynamicCommandTimeout, [done = std::move(done)](Output output) {
        if (!output.notice.isEmpty()) {
            done({.lines = {}, .notice = std::move(output.notice), .ok = false});
            return;
        }
        if (output.exitCode != 0) {
            done({.ok = false});
            return;
        }
        done({.lines = CommandCompletion::parseCommandOutputLines(output.stdoutBytes, CommandCompletion::maximumCommandValues),
              .notice = {},
              .ok = true});
    });
}

RemoteCompletion::RemoteCompletion(std::chrono::milliseconds idleTimeout,
                                   std::chrono::milliseconds dynamicCommandTimeout,
                                   std::shared_ptr<Refusals> refusals)
    : state_(std::make_shared<State>(idleTimeout, dynamicCommandTimeout, std::move(refusals)))
{
}

RemoteCompletion::~RemoteCompletion()
{
    state_->shutdown();
}

CommandCompletion::Session RemoteCompletion::sessionFor(
    const std::function<QString()>& host,
    const std::function<std::shared_ptr<SshConnection>()>& connection,
    std::function<std::shared_ptr<FileSystem>()> existingFiles) const
{
    const std::shared_ptr<State> state = state_;
    return {
        .host = host,
        .listDirectory = [state, host, connection, existingFiles = std::move(existingFiles)](
                             const QString& directory,
                             const QString& workingDirectory,
                             const std::stop_token& stop,
                             std::function<void(CommandCompletion::DirectoryResult)> done) {
            state->listDirectory(
                host ? host() : QString(),
                connection ? connection() : nullptr,
                existingFiles ? existingFiles() : nullptr,
                directory,
                workingDirectory,
                stop,
                std::move(done));
        },
        .fetchRemoteHistory = [state, host, connection](
                                  const std::stop_token& stop,
                                  std::function<void(CommandCompletion::RemoteHistoryResult)> done) {
            state->fetchHistory(
                host ? host() : QString(),
                connection ? connection() : nullptr,
                stop,
                std::move(done));
        },
        .runCommand = [state, host, connection](
                          const QStringList& command,
                          const QString& workingDirectory,
                          const std::stop_token& stop,
                          std::function<void(CommandCompletion::CommandResult)> done) {
            state->runCommand(
                host ? host() : QString(),
                connection ? connection() : nullptr,
                command,
                workingDirectory,
                stop,
                std::move(done));
        },
    };
}

} // namespace muxora
