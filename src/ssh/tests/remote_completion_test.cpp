#include "completion/command_completion.hpp"
#include "ssh/remote_completion.hpp"
#include "ssh/server_files.hpp"
#include "ssh/ssh_connection.hpp"
#include "ssh/ssh_shell_transport.hpp"
#include "ssh_test_server.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>
#include <QTimer>
#include <atomic>
#include <mutex>
#include <optional>
#include <stop_token>

using namespace Qt::StringLiterals;
using namespace muxora;
using terminal_core::CommandLine;

namespace {

bool writeBytes(const QString& path, const QByteArray& bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QStringList textsOf(const QList<CommandCompletion::Candidate>& candidates)
{
    QStringList out;
    out.reserve(candidates.size());
    for (const auto& candidate : candidates)
        out.append(candidate.text);
    return out;
}

CommandCompletion::Session sessionOf(const RemoteCompletion& remote, const SshShellTransport& transport,
                                    std::function<std::shared_ptr<FileSystem>()> files = {})
{
    return remote.sessionFor([&] { return u"ssh:"_s + transport.server(); }, [&] { return transport.connection(); }, std::move(files));
}

class ShellPeer {
public:
    explicit ShellPeer(const SshTarget& target)
        : transport_(
              target, {},
              [](const SshQuestion& question, const SshReply& reply) {
                  if (question.prompts.isEmpty())
                      reply(SshAnswer(QStringList{}));
                  else
                      reply(SshAnswer(QStringList{u"secret"_s}));
              },
              terminal_core::Size{80, 24},
              TerminalTransport::Callbacks{
                  .received = [this](QByteArrayView bytes) {
                      const std::scoped_lock lock(mutex_);
                      output_.append(bytes);
                  },
                  .ended = [this](const TransportEnd& end) {
                      const std::scoped_lock lock(mutex_);
                      ended_ = end;
                  },
              })
    {
    }

    SshShellTransport& transport() { return transport_; }

    [[nodiscard]] QByteArray output() const
    {
        const std::scoped_lock lock(mutex_);
        return output_;
    }

    [[nodiscard]] std::optional<TransportEnd> ended() const
    {
        const std::scoped_lock lock(mutex_);
        return ended_;
    }

private:
    mutable std::mutex mutex_;
    QByteArray output_;
    std::optional<TransportEnd> ended_;
    SshShellTransport transport_;
};

SshTarget makeTarget(const QTemporaryDir& sshDir, int port)
{
    SshTarget target;
    target.user = u"dev"_s;
    target.host = u"127.0.0.1"_s;
    target.port = port;
    target.directory = sshDir.path();
    target.options = {
        u"IdentityAgent none"_s,
        u"StrictHostKeyChecking no"_s,
        u"UserKnownHostsFile /dev/null"_s,
        u"PreferredAuthentications password"_s,
    };
    return target;
}

} // namespace

class RemoteCompletionTest final : public QObject {
    Q_OBJECT

private slots:
    void fetchesRemoteHistoryAndDirectoriesThroughSingleIdleClosingChannel()
    {
        if (SshTestServer::shellProgram().isEmpty())
            QSKIP("No sh found through Git or PATH");

        QTemporaryDir sshDir;
        QTemporaryDir historyDir;
        QTemporaryDir remoteHome;
        QVERIFY(sshDir.isValid());
        QVERIFY(historyDir.isValid());
        QVERIFY(remoteHome.isValid());

        QVERIFY(writeBytes(remoteHome.filePath(u".bash_history"_s),
                           "#1700000100\n"
                           "git status\n"
                           "#1700000200\n"
                           " export SECRET=1\n"));
        QVERIFY(writeBytes(remoteHome.filePath(u".zsh_history"_s),
                           ": 1700000300:0;echo \xe7\x83\xb0\x83\xa3\n"));
        QVERIFY(writeBytes(remoteHome.filePath(u".local/share/fish/fish_history"_s),
                           "- cmd: docker compose ps\n"
                           "  when: 1700000400\n"));
        QVERIFY(QDir(remoteHome.path()).mkpath(u"projects/muxora"_s));
        QVERIFY(writeBytes(remoteHome.filePath(u"projects/README.md"_s), "hello\n"));

        SshTestServer::Accepts accepts{"secret"};
        accepts.shells = 2; // 1 main shell + at most 1 shared auxiliary channel.
        accepts.shellDirectory = remoteHome.path();
        SshTestServer server(sshDir.filePath(u"host_key"_s), accepts);

        ShellPeer peer(makeTarget(sshDir, server.port()));
        QTRY_VERIFY(peer.output().contains("welcome"));
        QVERIFY(peer.transport().connection() != nullptr);
        QCOMPARE(server.shells(), 1);

        RemoteCompletion remote(std::chrono::milliseconds(150));
        CommandCompletion completion(historyDir.path());
        const auto session = completion.addSession(sessionOf(remote, peer.transport()));

        // Trigger remote history and remote directory listing concurrently over the same connection.
        const CommandCompletion::Request pathReq{
            .commandLine = CommandLine{.text = u"cat projects/"_s, .integrated = true},
        };
        QVERIFY(completion.complete(session, pathReq).pending);
        QTRY_VERIFY(!completion.complete(session, pathReq).pending);

        const auto pathCandidates = textsOf(completion.complete(session, {
            .commandLine = CommandLine{.text = u"cat projects/"_s, .integrated = true},
            .sources = CommandCompletion::Source::Paths,
        }).candidates);
        QCOMPARE(pathCandidates, (QStringList{u"muxora/"_s, u"README.md"_s}));

        const auto histCandidates = textsOf(completion.complete(session, {
            .commandLine = CommandLine{.text = {}, .integrated = true},
            .sources = CommandCompletion::Source::RemoteHistory,
            .manual = true,
        }).candidates);
        QVERIFY(histCandidates.contains(u"git status"_s));
        QVERIFY(histCandidates.contains(u"echo 球"_s));
        QVERIFY(histCandidates.contains(u"docker compose ps"_s));
        QVERIFY(!histCandidates.contains(u"export SECRET=1"_s));
        QVERIFY(!histCandidates.contains(u" export SECRET=1"_s));

        // After the idle timeout, the auxiliary channel closes while the main shell stays alive.
        QTRY_COMPARE(server.shells(), 1);
        peer.transport().write("still-alive\r");
        QTRY_VERIFY(peer.output().contains("[still-alive]"));
        QVERIFY(!peer.ended().has_value());
    }

    void reusesOpenSftpWithoutOpeningExecChannel()
    {
        QTemporaryDir sshDir;
        QTemporaryDir historyDir;
        QTemporaryDir remoteFiles;
        QVERIFY(sshDir.isValid());
        QVERIFY(historyDir.isValid());
        QVERIFY(remoteFiles.isValid());
        QVERIFY(QDir(remoteFiles.path()).mkdir(u"configs"_s));
        QVERIFY(writeBytes(remoteFiles.filePath(u"app.toml"_s), "port = 8080\n"));

        std::atomic<int> sftpRequests = 0;
        SshTestServer::Accepts accepts{"secret"};
        accepts.files = remoteFiles.path();
        accepts.commands = SshTestServer::Commands::Refuse;
        accepts.requests = &sftpRequests;
        SshTestServer server(sshDir.filePath(u"host_key"_s), accepts);

        const SshTarget target = makeTarget(sshDir, server.port());
        const auto answer = [](const SshQuestion&, SshReply reply) { reply(QStringList{u"secret"_s}); };
        ServerFiles place(u"server"_s, {target, {}}, {answer, answer, [](const QString&) {}});
        QVERIFY(place.existing() == nullptr);

        FileError fileErr;
        const auto openedSftp = place.open({}, &fileErr);
        QVERIFY2(openedSftp, qPrintable(fileErr.text));
        QCOMPARE(place.existing(), openedSftp);

        ShellPeer peer(target);
        QTRY_VERIFY(peer.output().contains("welcome"));

        RemoteCompletion remote;
        CommandCompletion completion(historyDir.path());
        const auto session = completion.addSession(
            sessionOf(remote, peer.transport(), [&place] { return place.existing(); }));

        sftpRequests = 0;
        const CommandCompletion::Request req{
            .commandLine = CommandLine{.text = u"ls /"_s, .integrated = true},
            .sources = CommandCompletion::Source::Paths,
        };
        QVERIFY(completion.complete(session, req).pending);
        QTRY_VERIFY(!completion.complete(session, req).pending);

        const auto done = completion.complete(session, req);
        QVERIFY(done.notice.isEmpty());
        QVERIFY(sftpRequests.load() > 0);
        QCOMPARE(textsOf(done.candidates), (QStringList{u"configs/"_s, u"app.toml"_s}));
    }

    void degradesWithoutDisconnectingOrRetryingWhenServerRefuses_data()
    {
        QTest::addColumn<int>("maxShells");
        QTest::addColumn<SshTestServer::Commands>("commandsMode");

        QTest::newRow("max sessions 1") << 1 << SshTestServer::Commands::Run;
        QTest::newRow("exec refused") << 0 << SshTestServer::Commands::Refuse;
        QTest::newRow("exec fails before ready") << 0 << SshTestServer::Commands::Fail;
    }

    void degradesWithoutDisconnectingOrRetryingWhenServerRefuses()
    {
        QFETCH(int, maxShells);
        QFETCH(SshTestServer::Commands, commandsMode);

        QTemporaryDir sshDir;
        QTemporaryDir historyDir;
        QVERIFY(sshDir.isValid());
        QVERIFY(historyDir.isValid());

        SshTestServer::Accepts accepts{"secret"};
        accepts.shells = maxShells;
        accepts.commands = commandsMode;
        SshTestServer server(sshDir.filePath(u"host_key"_s), accepts);

        ShellPeer peer(makeTarget(sshDir, server.port()));
        QTRY_VERIFY(peer.output().contains("welcome"));

        RemoteCompletion remote;
        CommandCompletion completion(historyDir.path());
        const auto session = completion.addSession(sessionOf(remote, peer.transport()));
        QVERIFY(completion.record(session, u"git status"_s, u"/repo"_s, 0,
                                  QDateTime::fromMSecsSinceEpoch(10'000, QTimeZone::UTC)));

        const CommandCompletion::Request req{
            .commandLine = CommandLine{.text = u"git"_s, .integrated = true},
        };
        QVERIFY(completion.complete(session, req).pending);
        QTRY_VERIFY(!completion.complete(session, req).pending);

        const auto degraded = completion.complete(session, req);
        QCOMPARE(textsOf(degraded.candidates), QStringList{u"git status"_s});
        QVERIFY(!degraded.notice.isEmpty());

        // Main shell stays open and responsive.
        peer.transport().write("ping\r");
        QTRY_VERIFY(peer.output().contains("[ping]"));
        QVERIFY(!peer.ended().has_value());

        // Subsequent queries for that host fail fast from memory without retrying on the wire.
        const auto retryPath = completion.complete(session, {
            .commandLine = CommandLine{.text = u"ls /etc/"_s, .integrated = true},
            .sources = CommandCompletion::Source::Paths,
        });
        QTRY_VERIFY(!completion.complete(session, {
            .commandLine = CommandLine{.text = u"ls /etc/"_s, .integrated = true},
            .sources = CommandCompletion::Source::Paths,
        }).pending);
        QTRY_COMPARE(server.shells(), 1);
        QCOMPARE(server.logins(), 1);
        Q_UNUSED(retryPath);
    }

    void completesQueuedJobAfterFirstJobFails()
    {
        if (SshTestServer::shellProgram().isEmpty())
            QSKIP("No sh found through Git or PATH");

        QTemporaryDir sshDir;
        QTemporaryDir historyDir;
        QTemporaryDir remoteHome;
        QVERIFY(sshDir.isValid());
        QVERIFY(historyDir.isValid());
        QVERIFY(remoteHome.isValid());

        // Exceed RemoteCompletion's 2 MiB output limit so the first queued job aborts its channel.
        const QByteArray hugeLine = "echo " + QByteArray(8192, 'a') + '\n';
        QVERIFY(writeBytes(remoteHome.filePath(u".bash_history"_s), hugeLine.repeated(300)));
        QVERIFY(QDir(remoteHome.path()).mkpath(u"projects/muxora"_s));
        QVERIFY(writeBytes(remoteHome.filePath(u"projects/README.md"_s), "hello\n"));

        std::atomic<int> execCount = 0;
        SshTestServer::Accepts accepts{"secret"};
        accepts.shellDirectory = remoteHome.path();
        accepts.execRequests = &execCount;
        SshTestServer server(sshDir.filePath(u"host_key"_s), accepts);

        ShellPeer peer(makeTarget(sshDir, server.port()));
        QTRY_VERIFY(peer.output().contains("welcome"));

        RemoteCompletion remote(std::chrono::milliseconds(150));
        CommandCompletion completion(historyDir.path());
        const auto session = completion.addSession(sessionOf(remote, peer.transport()));

        // Queue remote history (fails on output overflow) and directory listing back to back on the same channel.
        const CommandCompletion::Request req{
            .commandLine = CommandLine{.text = u"cat projects/"_s, .integrated = true},
            .sources = CommandCompletion::Sources(CommandCompletion::Source::RemoteHistory)
                | CommandCompletion::Source::Paths,
        };
        QVERIFY(completion.complete(session, req).pending);
        QTRY_VERIFY_WITH_TIMEOUT(!completion.complete(session, req).pending, 15'000);

        const auto paths = completion.complete(session, {
            .commandLine = req.commandLine,
            .sources = CommandCompletion::Source::Paths,
        });
        QVERIFY(paths.notice.isEmpty());
        QCOMPARE(textsOf(paths.candidates), (QStringList{u"muxora/"_s, u"README.md"_s}));

        const auto hist = completion.complete(session, {
            .commandLine = CommandLine{.text = {}, .integrated = true},
            .sources = CommandCompletion::Source::RemoteHistory,
            .manual = true,
        });
        QVERIFY(hist.candidates.isEmpty());
        QCOMPARE(execCount.load(), 2);

        peer.transport().write("still-alive\r");
        QTRY_VERIFY(peer.output().contains("[still-alive]"));
        QVERIFY(!peer.ended().has_value());
    }

    void worksBehindJumpHost()
    {
        if (SshTestServer::shellProgram().isEmpty())
            QSKIP("No sh found through Git or PATH");

        QTemporaryDir sshDir;
        QTemporaryDir historyDir;
        QTemporaryDir remoteHome;
        QVERIFY(sshDir.isValid());
        QVERIFY(historyDir.isValid());
        QVERIFY(remoteHome.isValid());
        QVERIFY(writeBytes(remoteHome.filePath(u".bash_history"_s), "kubectl get pods\n"));

        // The jump host refuses exec commands; only the final host runs them.
        SshTestServer::Accepts jumpAccepts{"secret"};
        jumpAccepts.commands = SshTestServer::Commands::Refuse;
        SshTestServer jumpServer(sshDir.filePath(u"jump_key"_s), jumpAccepts);

        SshTestServer::Accepts finalAccepts{"secret"};
        finalAccepts.shellDirectory = remoteHome.path();
        SshTestServer finalServer(sshDir.filePath(u"final_key"_s), finalAccepts);

        SshTarget target = makeTarget(sshDir, finalServer.port());
        target.jumps = QStringList{u"dev@127.0.0.1:%1"_s.arg(jumpServer.port())};

        ShellPeer peer(target);
        QTRY_VERIFY(peer.output().contains("welcome"));

        RemoteCompletion remote(std::chrono::milliseconds(150));
        CommandCompletion completion(historyDir.path());
        const auto session = completion.addSession(sessionOf(remote, peer.transport()));

        const CommandCompletion::Request req{
            .commandLine = CommandLine{.text = u"kube"_s, .integrated = true},
        };
        QVERIFY(completion.complete(session, req).pending);
        QTRY_VERIFY(!completion.complete(session, req).pending);
        QCOMPARE(textsOf(completion.complete(session, req).candidates),
                 QStringList{u"kubectl get pods"_s});
    }

    void runsDynamicCommandOverAuxChannelWithTimeoutCancelAndDisconnectSafety()
    {
        if (SshTestServer::shellProgram().isEmpty())
            QSKIP("No sh found through Git or PATH");

        QTemporaryDir sshDir;
        QTemporaryDir remoteHome;
        QVERIFY(sshDir.isValid());
        QVERIFY(remoteHome.isValid());
        QVERIFY(QDir(remoteHome.path()).mkpath(u"sub"_s));

        SshTestServer::Accepts accepts{"secret"};
        accepts.shells = 3;
        accepts.shellDirectory = remoteHome.path();
        auto server = std::make_unique<SshTestServer>(sshDir.filePath(u"host_key"_s), accepts);

        auto peer = std::make_unique<ShellPeer>(makeTarget(sshDir, server->port()));
        QTRY_VERIFY(peer->output().contains("welcome"));
        const QByteArray mainBefore = peer->output();

        // Only the case of the timeout has a short one: starting a shell may
        // take longer than that on a busy computer.
        RemoteCompletion remote;
        RemoteCompletion hurried(RemoteCompletion::defaultIdleTimeout, std::chrono::milliseconds(300));
        const auto session = sessionOf(remote, peer->transport());
        const auto hurriedSession = sessionOf(hurried, peer->transport());
        QVERIFY(bool(session.runCommand));

        const auto runSync = [](const CommandCompletion::Session& in, const QStringList& cmd, const QString& dir, std::stop_source& stop) {
            struct SyncState {
                std::mutex mutex;
                bool finished = false;
                CommandCompletion::CommandResult result;
            };
            auto state = std::make_shared<SyncState>();
            in.runCommand(cmd, dir, stop.get_token(), [state](CommandCompletion::CommandResult r) {
                const std::scoped_lock lock(state->mutex);
                state->result = std::move(r);
                state->finished = true;
            });
            const bool completed = QTest::qWaitFor([state] {
                const std::scoped_lock lock(state->mutex);
                return state->finished;
            }, 5'000);
            if (!completed)
                stop.request_stop();
            const std::scoped_lock lock(state->mutex);
            return std::pair(completed && state->finished, state->result);
        };

        QObject scope;

        // 1. Read-only dynamic command returns lines in requested directory without touching main shell.
        std::stop_source neverStop;
        const auto [okDone, okRes] = runSync(
            session, {u"sh"_s, u"-c"_s, u"printf 'v2.0.0\\nv1.9.0\\n'"_s}, u"sub"_s, neverStop);
        QVERIFY(okDone);
        QVERIFY(okRes.ok);
        QCOMPARE(okRes.lines, (QStringList{u"v2.0.0"_s, u"v1.9.0"_s}));
        QVERIFY(okRes.notice.isEmpty());
        QCOMPARE(peer->output(), mainBefore);

        // 2. Non-zero exit returns empty and ok=false without refusing the host.
        const auto [failDone, failRes] = runSync(
            session, {u"sh"_s, u"-c"_s, u"echo err; exit 1"_s}, {}, neverStop);
        QVERIFY(failDone);
        QVERIFY(!failRes.ok);
        QVERIFY(failRes.lines.isEmpty());
        QVERIFY(failRes.notice.isEmpty());

        // 3. Timeout aborts a slow command cleanly without harming the main shell.
        QElapsedTimer timer;
        timer.start();
        const auto [timeoutDone, timeoutRes] = runSync(
            hurriedSession, {u"sh"_s, u"-c"_s, u"sleep 5"_s}, {}, neverStop);
        QVERIFY(timeoutDone);
        QVERIFY(!timeoutRes.ok);
        QVERIFY(timeoutRes.lines.isEmpty());
        QVERIFY(timer.elapsed() < 3'000);

        // 4. Explicit stop_token cancellation returns promptly.
        auto cancel = std::make_shared<std::stop_source>();
        QTimer::singleShot(60, &scope, [cancel] { cancel->request_stop(); });
        timer.restart();
        const auto [cancelDone, cancelRes] = runSync(
            session, {u"sh"_s, u"-c"_s, u"sleep 5"_s}, {}, *cancel);
        QVERIFY(cancelDone);
        QVERIFY(!cancelRes.ok);
        QVERIFY(cancelRes.lines.isEmpty());
        QVERIFY(timer.elapsed() < 3'000);

        // Subsequent command still succeeds and main shell stays alive.
        const auto [afterDone, afterRes] = runSync(
            session, {u"sh"_s, u"-c"_s, u"printf 'recovered\\n'"_s}, {}, neverStop);
        QVERIFY(afterDone);
        QCOMPARE(afterRes.lines, QStringList{u"recovered"_s});
        peer->transport().write("alive\r");
        QTRY_VERIFY(peer->output().contains("[alive]"));
        QVERIFY(!peer->ended().has_value());

        // 5. Server disconnect while a command is in flight finishes safely without crashing.
        auto disconnectDone = std::make_shared<std::atomic<bool>>(false);
        session.runCommand({u"sh"_s, u"-c"_s, u"sleep 5"_s}, {}, neverStop.get_token(),
                           [disconnectDone](CommandCompletion::CommandResult) { disconnectDone->store(true); });
        QTimer::singleShot(50, &scope, [&] {
            peer.reset();
            server.reset();
        });
        QTRY_VERIFY(disconnectDone->load());
    }

    void refusalPersistsAcrossRemoteCompletionLifecycle()
    {
        QTemporaryDir sshDir;
        QTemporaryDir historyDir;
        QVERIFY(sshDir.isValid());
        QVERIFY(historyDir.isValid());

        std::atomic<int> execAttempts = 0;
        SshTestServer::Accepts accepts{"secret"};
        accepts.commands = SshTestServer::Commands::Refuse;
        accepts.execRequests = &execAttempts;
        SshTestServer server(sshDir.filePath(u"host_key"_s), accepts);

        ShellPeer peer(makeTarget(sshDir, server.port()));
        QTRY_VERIFY(peer.output().contains("welcome"));

        const auto refusals = RemoteCompletion::createRefusals();
        {
            RemoteCompletion first(RemoteCompletion::defaultIdleTimeout,
                                   CommandCompletion::defaultCommandTimeout, refusals);
            CommandCompletion completion(historyDir.path());
            const auto session = completion.addSession(sessionOf(first, peer.transport()));
            const CommandCompletion::Request req{.commandLine = CommandLine{.text = u"git"_s, .integrated = true}};
            QVERIFY(completion.complete(session, req).pending);
            QTRY_VERIFY(!completion.complete(session, req).pending);
            QVERIFY(!completion.complete(session, req).notice.isEmpty());
        }
        const int attemptsAfterFirst = execAttempts.load();
        QVERIFY(attemptsAfterFirst >= 1);

        // Recreating RemoteCompletion with the shared process-lifetime refusals table fails fast without retrying on wire.
        RemoteCompletion second(RemoteCompletion::defaultIdleTimeout,
                                CommandCompletion::defaultCommandTimeout, refusals);
        CommandCompletion completion(historyDir.path());
        const auto session = completion.addSession(sessionOf(second, peer.transport()));
        const CommandCompletion::Request req{.commandLine = CommandLine{.text = u"git"_s, .integrated = true}};
        QTRY_VERIFY(!completion.complete(session, req).pending);
        QVERIFY(!completion.complete(session, req).notice.isEmpty());
        QCOMPARE(execAttempts.load(), attemptsAfterFirst);
    }

    void expiresDuringSlowChannelStartupAndCancelsQueuedJobWhileBusy()
    {
        if (SshTestServer::shellProgram().isEmpty())
            QSKIP("No sh found through Git or PATH");

        QTemporaryDir sshDir;
        QTemporaryDir remoteHome;
        QVERIFY(sshDir.isValid());
        QVERIFY(remoteHome.isValid());

        SshTestServer::Accepts accepts{"secret"};
        accepts.shells = 3;
        accepts.shellDirectory = remoteHome.path();
        SshTestServer server(sshDir.filePath(u"host_key"_s), accepts);

        ShellPeer peer(makeTarget(sshDir, server.port()));
        QTRY_VERIFY(peer.output().contains("welcome"));

        // 1. Queued job cancelled via stop_token while an earlier command occupies the channel
        //    completes promptly without waiting for or aborting the running command.
        RemoteCompletion shared(RemoteCompletion::defaultIdleTimeout, std::chrono::milliseconds(5'000));
        const auto session = sessionOf(shared, peer.transport());
        std::stop_source neverStop;
        std::stop_source cancelSecond;

        std::mutex mutex;
        bool firstDone = false;
        CommandCompletion::CommandResult firstResult;
        bool secondDone = false;
        CommandCompletion::CommandResult secondResult;

        session.runCommand({u"sh"_s, u"-c"_s, u"sleep 1; printf 'first-ok\\n'"_s}, {}, neverStop.get_token(),
                           [&](CommandCompletion::CommandResult r) {
                               const std::scoped_lock lock(mutex);
                               firstResult = std::move(r);
                               firstDone = true;
                           });
        QElapsedTimer cancelTimer;
        cancelTimer.start();
        session.runCommand({u"sh"_s, u"-c"_s, u"printf 'should-not-run\\n'"_s}, {}, cancelSecond.get_token(),
                           [&](CommandCompletion::CommandResult r) {
                               const std::scoped_lock lock(mutex);
                               secondResult = std::move(r);
                               secondDone = true;
                           });
        QObject scope;
        QTimer::singleShot(60, &scope, [&] { cancelSecond.request_stop(); });
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            const std::scoped_lock lock(mutex);
            return secondDone;
        }(), 2'000);
        {
            const std::scoped_lock lock(mutex);
            QVERIFY(!secondResult.ok);
            QVERIFY(!firstDone);
        }
        QVERIFY(cancelTimer.elapsed() < 800);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            const std::scoped_lock lock(mutex);
            return firstDone;
        }(), 5'000);
        {
            const std::scoped_lock lock(mutex);
            QVERIFY(firstResult.ok);
            QCOMPARE(firstResult.lines, QStringList{u"first-ok"_s});
        }

        // 2. Dynamic command timeout also covers auxiliary channel startup (not just post-ready execution).
        server.stopAnswering();
        RemoteCompletion hurried(RemoteCompletion::defaultIdleTimeout, std::chrono::milliseconds(250));
        const auto hurriedSession = sessionOf(hurried, peer.transport());
        bool startupDone = false;
        CommandCompletion::CommandResult startupResult;
        QElapsedTimer startupTimer;
        startupTimer.start();
        hurriedSession.runCommand({u"sh"_s, u"-c"_s, u"printf 'never\\n'"_s}, {}, neverStop.get_token(),
                                  [&](CommandCompletion::CommandResult r) {
                                      const std::scoped_lock lock(mutex);
                                      startupResult = std::move(r);
                                      startupDone = true;
                                  });
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            const std::scoped_lock lock(mutex);
            return startupDone;
        }(), 2'000);
        QVERIFY(startupTimer.elapsed() < 1'500);
        {
            const std::scoped_lock lock(mutex);
            QVERIFY(!startupResult.ok);
        }
    }
};

QTEST_GUILESS_MAIN(RemoteCompletionTest)
#include "remote_completion_test.moc"
