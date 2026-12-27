// SPDX-License-Identifier: MIT
#include "ssh/remote_system.hpp"
#include "ssh/server_files.hpp"
#include "ssh/ssh_connection.hpp"
#include "ssh/ssh_shell_transport.hpp"
#include "ssh_test_server.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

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

struct ProbeResult {
    mutable std::mutex mutex;
    std::optional<QString> value;

    std::function<void(const QString&)> callback()
    {
        return [this](const QString& system) {
            const std::scoped_lock lock(mutex);
            value = system;
        };
    }

    [[nodiscard]] bool ready() const
    {
        const std::scoped_lock lock(mutex);
        return value.has_value();
    }

    [[nodiscard]] QString get() const
    {
        const std::scoped_lock lock(mutex);
        return value.value_or(QString());
    }
};

} // namespace

class RemoteSystemTest final : public QObject {
    Q_OBJECT

private slots:
    void identifiesSystemFromBannerAndProbeOutput_data()
    {
        QTest::addColumn<QString>("banner");
        QTest::addColumn<QByteArray>("output");
        QTest::addColumn<QString>("expected");

        QTest::newRow("ubuntu os-release")
            << u"SSH-2.0-OpenSSH_9.6p1 Ubuntu-3ubuntu13.5"_s
            << QByteArray("=begin\nLinux\n"
                          "PRETTY_NAME=\"Ubuntu 24.04.1 LTS\"\n"
                          "NAME=\"Ubuntu\"\n"
                          "VERSION_ID=\"24.04\"\n"
                          "ID=ubuntu\n"
                          "ID_LIKE=debian\n")
            << u"ubuntu"_s;

        QTest::newRow("alpine single quoted and crlf")
            << u"SSH-2.0-OpenSSH_9.7"_s
            << QByteArray("=begin\r\nLinux\r\n"
                          "NAME=\"Alpine \\\"Linux\\\"\"\r\n"
                          "ID='alpine'\r\n"
                          "VERSION_ID=3.20.3\r\n")
            << u"alpine"_s;

        QTest::newRow("centos stream")
            << u"SSH-2.0-OpenSSH_8.7"_s
            << QByteArray("=begin\nLinux\n"
                          "NAME=\"CentOS Stream\"\n"
                          "ID=\"centos\"\n"
                          "ID_LIKE=\"rhel fedora\"\n")
            << u"centos"_s;

        QTest::newRow("rocky linux")
            << u"SSH-2.0-OpenSSH_8.7"_s
            << QByteArray("=begin\nLinux\n"
                          "NAME=\"Rocky Linux\"\n"
                          "ID=\"rocky\"\n"
                          "ID_LIKE=\"rhel centos fedora\"\n")
            << u"rocky"_s;

        QTest::newRow("opensuse tumbleweed")
            << u"SSH-2.0-OpenSSH_9.8"_s
            << QByteArray("=begin\nLinux\n"
                          "ID=\"opensuse-tumbleweed\"\n"
                          "ID_LIKE=\"opensuse suse\"\n")
            << u"opensuse"_s;

        QTest::newRow("sles")
            << u"SSH-2.0-OpenSSH_8.4"_s
            << QByteArray("=begin\nLinux\nID=\"sles\"\nID_LIKE=\"suse\"\n")
            << u"opensuse"_s;

        QTest::newRow("linuxmint overrides ubuntu banner")
            << u"SSH-2.0-OpenSSH_9.6p1 Ubuntu-3ubuntu13"_s
            << QByteArray("=begin\nLinux\nID=linuxmint\nID_LIKE=\"ubuntu debian\"\n")
            << u"linuxmint"_s;

        QTest::newRow("openwrt overrides dropbear banner")
            << u"SSH-2.0-dropbear_2022.83"_s
            << QByteArray("=begin\nLinux\n=/etc/openwrt_release\nID=\"openwrt\"\n")
            << u"openwrt"_s;

        QTest::newRow("amazon linux")
            << u"SSH-2.0-OpenSSH_8.7"_s
            << QByteArray("=begin\nLinux\nID=\"amzn\"\nID_LIKE=\"fedora\"\n")
            << u"amazonlinux"_s;

        // Overlay appliances overriding upstream Debian / FreeBSD.
        QTest::newRow("proxmox overrides debian")
            << u"SSH-2.0-OpenSSH_9.2p1 Debian-2+deb12u3"_s
            << QByteArray("=begin\nLinux\n=/usr/bin/pveversion\nID=debian\n")
            << u"proxmox"_s;

        QTest::newRow("raspberrypi 64-bit overrides debian")
            << u"SSH-2.0-OpenSSH_9.2p1 Debian-2+deb12u2"_s
            << QByteArray("=begin\nLinux\n=/etc/rpi-issue\nID=debian\n")
            << u"raspberrypi"_s;

        QTest::newRow("truenas scale overrides debian")
            << u"SSH-2.0-OpenSSH_9.2p1 Debian-2+deb12u3"_s
            << QByteArray("=begin\nLinux\nTrueNAS-SCALE-24.04.2\nID=debian\n")
            << u"truenas"_s;

        QTest::newRow("truenas core overrides freebsd")
            << u"SSH-2.0-OpenSSH_8.8 FreeBSD-20211221"_s
            << QByteArray("=begin\nFreeBSD\nTrueNAS-13.0-U6.1\n")
            << u"truenas"_s;

        QTest::newRow("pfsense overrides freebsd")
            << u"SSH-2.0-OpenSSH_9.3 FreeBSD-20230719"_s
            << QByteArray("=begin\nFreeBSD\npfSense\n2.7.2-RELEASE\n")
            << u"pfsense"_s;

        QTest::newRow("vmware esxi vmkernel")
            << u"SSH-2.0-OpenSSH_8.8"_s
            << QByteArray("=begin\nVMkernel\n")
            << u"vmware"_s;

        // ID_LIKE, legacy redhat-release, and generic Linux fallbacks.
        QTest::newRow("unknown id falls back to id_like ubuntu")
            << u"SSH-2.0-OpenSSH_9.6"_s
            << QByteArray("=begin\nLinux\nID=kubuntu\nID_LIKE=\"ubuntu debian\"\n")
            << u"ubuntu"_s;

        QTest::newRow("unknown id and unknown id_like falls back to linux")
            << u"SSH-2.0-OpenSSH_9.6"_s
            << QByteArray("=begin\nLinux\nID=\"exotic\"\nID_LIKE=\"other\"\n")
            << u"linux"_s;

        QTest::newRow("busybox linux without os-release")
            << u"SSH-2.0-OpenSSH_9.6"_s
            << QByteArray("=begin\nLinux\n")
            << u"linux"_s;

        QTest::newRow("legacy centos 6 redhat-release")
            << u"SSH-2.0-OpenSSH_5.3"_s
            << QByteArray("=begin\nLinux\nCentOS release 6.10 (Final)\n")
            << u"centos"_s;

        QTest::newRow("legacy rhel 6 redhat-release")
            << u"SSH-2.0-OpenSSH_5.3"_s
            << QByteArray("=begin\nLinux\nRed Hat Enterprise Linux Server release 6.10 (Santiago)\n")
            << u"rhel"_s;

        // Non-Linux Unix kernels.
        QTest::newRow("macos darwin")
            << u"SSH-2.0-OpenSSH_9.7"_s
            << QByteArray("=begin\nDarwin\n")
            << u"macos"_s;

        QTest::newRow("freebsd uname")
            << u"SSH-2.0-OpenSSH_9.7"_s
            << QByteArray("=begin\nFreeBSD\n")
            << u"freebsd"_s;

        QTest::newRow("windows mingw uname")
            << u"SSH-2.0-OpenSSH_9.5"_s
            << QByteArray("=begin\nMINGW64_NT-10.0-22631\n")
            << u"windows"_s;

        // Banner-only detection (no probe output).
        QTest::newRow("banner mikrotik")
            << u"SSH-2.0-ROSSSH"_s << QByteArray() << u"mikrotik"_s;
        QTest::newRow("banner cisco")
            << u"SSH-2.0-Cisco-1.25"_s << QByteArray() << u"cisco"_s;
        QTest::newRow("banner windows openssh")
            << u"SSH-2.0-OpenSSH_for_Windows_9.5"_s << QByteArray() << u"windows"_s;
        QTest::newRow("banner ubuntu fallback")
            << u"SSH-2.0-OpenSSH_9.6p1 Ubuntu-3ubuntu13"_s << QByteArray() << u"ubuntu"_s;
        QTest::newRow("banner freebsd with extra tag")
            << u"SSH-2.0-OpenSSH_9.5p1 hpn14v15 FreeBSD-20231004"_s << QByteArray() << u"freebsd"_s;
        QTest::newRow("banner dropbear fallback")
            << u"SSH-2.0-dropbear_2022.83"_s << QByteArray() << u"linux"_s;
        QTest::newRow("banner debian refines generic linux uname")
            << u"SSH-2.0-OpenSSH_9.2p1 Debian-2+deb12u2"_s << QByteArray("=begin\nLinux\n") << u"debian"_s;

        // Untrusted, noisy, malformed, and oversized inputs.
        QTest::newRow("ignores noisy login shell output before marker")
            << u"SSH-2.0-OpenSSH_9.8"_s
            << QByteArray("Welcome!\nID=ubuntu\n=begin\nLinux\nID=arch\n")
            << u"arch"_s;

        QTest::newRow("binary garbage and nul bytes")
            << u"SSH-2.0-OpenSSH_9.8"_s
            << "\x00\xff\xfe\x80\x01garbage\nID=\"\xff\x00\"\n"_ba
            << QString();

        QTest::newRow("oversized multiline banner stops at first line")
            << QString(u"SSH-2.0-OpenSSH_9.8\n"_s + u"ROSSSH"_s)
            << QByteArray()
            << QString();

        QTest::newRow("empty inputs")
            << QString() << QByteArray() << QString();
    }

    void identifiesSystemFromBannerAndProbeOutput()
    {
        QFETCH(QString, banner);
        QFETCH(QByteArray, output);
        QFETCH(QString, expected);
        QCOMPARE(remoteSystem(banner, output), expected);
    }

    void probesServerOnceOverSeparateExecChannel()
    {
        QTemporaryDir sshDir;
        QVERIFY(sshDir.isValid());

        std::atomic<int> execCount = 0;
        SshTestServer::Accepts accepts{"secret"};
        accepts.execRequests = &execCount;
        accepts.answerExec = [](const QByteArray& command) -> std::optional<QByteArray> {
            if (command == remoteSystemCommand())
                return QByteArray("=begin\nLinux\nNAME=\"Rocky Linux\"\nID=\"rocky\"\nID_LIKE=\"rhel centos fedora\"\n");
            return std::nullopt;
        };
        SshTestServer server(sshDir.filePath(u"host_key"_s), accepts);

        ShellPeer peer(makeTarget(sshDir, server.port()));
        QTRY_VERIFY(peer.output().contains("welcome"));
        const auto connection = peer.transport().connection();
        QVERIFY(connection != nullptr);

        ProbeResult first;
        findRemoteSystem(connection, first.callback());
        QTRY_VERIFY(first.ready());
        QCOMPARE(first.get(), u"rocky"_s);
        QCOMPARE(execCount.load(), 1);
        QTRY_COMPARE(connection->shells(), 1);

        // A second call on the same connection reuses the result without sending another exec.
        ProbeResult second;
        findRemoteSystem(connection, second.callback());
        QTRY_VERIFY(second.ready());
        QCOMPARE(second.get(), u"rocky"_s);
        QCOMPARE(execCount.load(), 1);

        // User's shell stays open and responsive.
        peer.transport().write("alive\r");
        QTRY_VERIFY(peer.output().contains("[alive]"));
        QVERIFY(!peer.ended().has_value());
    }

    void skipsExecWhenBannerIdentifiesNetworkDeviceOrWindows_data()
    {
        QTest::addColumn<QByteArray>("banner");
        QTest::addColumn<QString>("expected");

        QTest::newRow("mikrotik") << QByteArray("ROSSSH") << u"mikrotik"_s;
        QTest::newRow("cisco") << QByteArray("Cisco-1.25") << u"cisco"_s;
        QTest::newRow("windows") << QByteArray("OpenSSH_for_Windows_9.5") << u"windows"_s;
    }

    void skipsExecWhenBannerIdentifiesNetworkDeviceOrWindows()
    {
        QFETCH(QByteArray, banner);
        QFETCH(QString, expected);

        QTemporaryDir sshDir;
        QVERIFY(sshDir.isValid());

        std::atomic<int> execCount = 0;
        SshTestServer::Accepts accepts{"secret"};
        accepts.banner = banner;
        accepts.commands = SshTestServer::Commands::HangUp; // Would drop the shell if exec ran.
        accepts.execRequests = &execCount;
        SshTestServer server(sshDir.filePath(u"host_key"_s), accepts);

        ShellPeer peer(makeTarget(sshDir, server.port()));
        QTRY_VERIFY(peer.output().contains("welcome"));
        const auto connection = peer.transport().connection();
        QVERIFY(connection != nullptr);

        ProbeResult detected;
        findRemoteSystem(connection, detected.callback());
        QTRY_VERIFY(detected.ready());
        QCOMPARE(detected.get(), expected);
        QCOMPARE(execCount.load(), 0);

        peer.transport().write("still-up\r");
        QTRY_VERIFY(peer.output().contains("[still-up]"));
        QVERIFY(!peer.ended().has_value());
    }

    void keepsTerminalAndFilesWorkingWhenExecRefusedOrLimited_data()
    {
        QTest::addColumn<int>("maxShells");
        QTest::addColumn<SshTestServer::Commands>("commandsMode");
        QTest::addColumn<QByteArray>("banner");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<bool>("runsCommandsAfter");
        QTest::addColumn<bool>("checkFiles");

        QTest::newRow("max sessions 1") << 1 << SshTestServer::Commands::Run << QByteArray("dropbear_2022.83") << u"linux"_s << true << true;
        QTest::newRow("exec refused") << 0 << SshTestServer::Commands::Refuse << QByteArray("OpenSSH_9.2p1 Debian-2+deb12u2") << u"debian"_s << false << false;
        QTest::newRow("exec fails") << 0 << SshTestServer::Commands::Fail << QByteArray("OpenSSH_9.6") << QString() << true << false;
        QTest::newRow("exec times out") << 0 << SshTestServer::Commands::Run << QByteArray("OpenSSH_9.6") << QString() << true << false;
    }

    void keepsTerminalAndFilesWorkingWhenExecRefusedOrLimited()
    {
        QFETCH(int, maxShells);
        QFETCH(SshTestServer::Commands, commandsMode);
        QFETCH(QByteArray, banner);
        QFETCH(QString, expected);
        QFETCH(bool, runsCommandsAfter);
        QFETCH(bool, checkFiles);

        QTemporaryDir sshDir;
        QTemporaryDir remoteFiles;
        QVERIFY(sshDir.isValid());
        QVERIFY(remoteFiles.isValid());
        if (checkFiles) {
            QFile sample(remoteFiles.filePath(u"hello.txt"_s));
            QVERIFY(sample.open(QIODevice::WriteOnly));
            sample.write("ok\n");
        }

        SshTestServer::Accepts accepts{"secret"};
        accepts.shells = maxShells;
        accepts.commands = commandsMode;
        accepts.banner = banner;
        if (checkFiles)
            accepts.files = remoteFiles.path();
        SshTestServer server(sshDir.filePath(u"host_key"_s), accepts);

        const SshTarget target = makeTarget(sshDir, server.port());
        ShellPeer peer(target);
        QTRY_VERIFY(peer.output().contains("welcome"));
        const auto connection = peer.transport().connection();
        QVERIFY(connection != nullptr);

        ProbeResult detected;
        findRemoteSystem(connection, detected.callback(), std::chrono::milliseconds(150));

        QTRY_VERIFY(detected.ready());
        QCOMPARE(detected.get(), expected);
        QCOMPARE(connection->runsCommands(), runsCommandsAfter);
        QTRY_COMPARE(connection->shells(), 1);

        // User's terminal remains unaffected.
        peer.transport().write("ok\r");
        QTRY_VERIFY(peer.output().contains("[ok]"));
        QVERIFY(!peer.ended().has_value());

        // On a MaxSessions 1 server, opening the file panel afterward still succeeds.
        if (checkFiles) {
            const auto answer = [](const SshQuestion&, SshReply reply) { reply(QStringList{u"secret"_s}); };
            ServerFiles place(u"server"_s, {target, {}}, {answer, answer, [](const QString&) {}});
            FileError err;
            const auto fs = place.open({}, &err);
            QVERIFY2(fs, qPrintable(err.text));
            QByteArrayList names;
            QVERIFY2(fs->list(FilePath{"/"}, [&](QList<FileInfo> entries) {
                for (const FileInfo& entry : entries)
                    names << entry.name;
                return true;
            }, &err), qPrintable(err.text));
            QVERIFY(names.contains("hello.txt"));
        }
    }

    void capsProbeOutputBytesAndClosesChannel()
    {
        QTemporaryDir sshDir;
        QVERIFY(sshDir.isValid());

        SshTestServer::Accepts accepts{"secret"};
        accepts.answerExec = [](const QByteArray&) -> std::optional<QByteArray> {
            return QByteArray("=begin\nLinux\nID=alpine\n") + QByteArray(32 * 1024, 'x');
        };
        SshTestServer server(sshDir.filePath(u"host_key"_s), accepts);

        ShellPeer peer(makeTarget(sshDir, server.port()));
        QTRY_VERIFY(peer.output().contains("welcome"));
        const auto connection = peer.transport().connection();
        QVERIFY(connection != nullptr);

        ProbeResult detected;
        findRemoteSystem(connection, detected.callback());
        QTRY_VERIFY(detected.ready());
        QCOMPARE(detected.get(), u"alpine"_s);
        QTRY_COMPARE(connection->shells(), 1);
    }

    void probeCommandRunsUnderPosixShell()
    {
        if (SshTestServer::shellProgram().isEmpty())
            QSKIP("No sh found through Git or PATH");

        QTemporaryDir sshDir;
        QTemporaryDir remoteHome;
        QVERIFY(sshDir.isValid());
        QVERIFY(remoteHome.isValid());

        SshTestServer::Accepts accepts{"secret"};
        accepts.shellDirectory = remoteHome.path();
        SshTestServer server(sshDir.filePath(u"host_key"_s), accepts);

        ShellPeer peer(makeTarget(sshDir, server.port()));
        QTRY_VERIFY(peer.output().contains("welcome"));
        const auto connection = peer.transport().connection();
        QVERIFY(connection != nullptr);

        ProbeResult detected;
        findRemoteSystem(connection, detected.callback());
        QTRY_VERIFY(detected.ready());
        QVERIFY(!detected.get().isEmpty());
        QTRY_COMPARE(connection->shells(), 1);
    }
};

QTEST_GUILESS_MAIN(RemoteSystemTest)
#include "remote_system_test.moc"
