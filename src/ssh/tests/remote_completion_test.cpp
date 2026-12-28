#include "completion/command_completion.hpp"
#include "ssh/remote_completion.hpp"
#include "ssh/server_files.hpp"
#include "ssh/ssh_connection.hpp"
#include "ssh/ssh_shell_transport.hpp"
#include "ssh_test_server.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>
#include <atomic>
#include <mutex>
#include <optional>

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
};

QTEST_GUILESS_MAIN(RemoteCompletionTest)
#include "remote_completion_test.moc"
