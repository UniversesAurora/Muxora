// SPDX-License-Identifier: MIT
// SSH, Telnet, and serial terminal connections, remote system detection,
// shell integration, and connection commands. Nothing here may copy: the
// clipboard is the user's.
#include "ssh_workspace.hpp"

#include "files/local_files.hpp"
#include "files_page.hpp"
#include "terminal_autocomplete.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QNetworkProxy>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <atomic>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class SshSetupTest : public QObject {
    Q_OBJECT

private slots:
    void cleanupTestCase() { shared_.shutdown(); }

    void sendsToAnIdleServerWhatTheUserHasSet()
    {
        SshWorkspace ws(shared_);
        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        QVERIFY(ws.manager().settings().setValue(u"terminal.keepAlive.text"_s, u"a\\0\\\\n\\t"_s));
        QVERIFY(ws.manager().settings().setValue(u"terminal.keepAlive.seconds"_s, 1));
        QVERIFY(ws.ssh().open(u"telnet://127.0.0.1:%1"_s.arg(device.serverPort())));
        QTRY_VERIFY(device.hasPendingConnections());
        QTcpSocket* line = device.nextPendingConnection();
        QTRY_VERIFY(line->peek(1000).contains("a\0\\n\t"_ba));
    }

    // Without changing it for all others.
    void changesTheEncodingOfOneTerminal()
    {
        SshWorkspace ws(shared_);
        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        QVERIFY(ws.ssh().open(u"telnet://127.0.0.1:%1"_s.arg(device.serverPort())));
        const TabId tab = ws.manager().context().tab;
        QTRY_VERIFY(device.hasPendingConnections());
        QTcpSocket* line = device.nextPendingConnection();
        QVERIFY(ws.manager().execute(u"terminal.chooseEncoding"_s));
        QTRY_VERIFY(picker(u"EncodingPicker"_s));
        type(picker(u"EncodingPicker"_s), u"GB18030"_s);
        QTest::keyClick(picker(u"EncodingPicker"_s), Qt::Key_Return);
        QTRY_VERIFY(!picker(u"EncodingPicker"_s));
        line->write("\xc4\xe3\xba\xc3>");
        QTRY_VERIFY(ws.text(tab).contains(u"你好>"_s));
        QVERIFY(ws.manager().execute(u"terminal.toggleBytes"_s));
        line->write("\x1b[31mA");
        QTRY_VERIFY(ws.text(tab).contains(u"1b"_s, Qt::CaseInsensitive));
    }

    // Without a question, as there is a folder for them.
    void receivesFilesWithYmodem()
    {
        SshWorkspace ws(shared_);
        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        QVERIFY(ws.ssh().open(u"telnet://127.0.0.1:%1"_s.arg(device.serverPort())));
        const TabId tab = ws.manager().context().tab;
        QTRY_VERIFY(device.hasPendingConnections());
        QTcpSocket* line = device.nextPendingConnection();
        line->write("ready>");
        QTRY_VERIFY(ws.text(tab).contains(u"ready>"_s));
        // Not part of the line that the user writes here.
        line->write("\x1b[6n");
        QTRY_COMPARE(line->peek(100), "\x1b[1;7R"_ba);
        line->readAll();
        QVERIFY(ws.manager().settings().setValue(u"terminal.receiveFolder"_s, ws.path()));
        QVERIFY(ws.manager().execute(u"terminal.ymodem.receive"_s));
        QTRY_COMPARE(line->peek(100), "C"_ba); // It asks for the first block.
        QTRY_VERIFY(ws.text(tab).contains(u"YMODEM"_s));
        ws.terminal(tab)->session().terminal()->access([](auto& keys) { keys.sendText(u"\x03"_s); });
        QTRY_VERIFY(line->peek(100).contains("\x18\x18"));
        line->write("switch>");
        QTRY_VERIFY(ws.text(tab).contains(u"switch>"_s));
    }

    // The next time the port has it from the start.
    void changesTheSpeedOfASerialPort()
    {
        SshWorkspace ws(shared_);
        QVERIFY(ws.ssh().open(u"serial://NOPORT:9600"_s));
        const TabId tab = ws.manager().context().tab;
        QTRY_VERIFY(ws.text(tab).contains(u"NOPORT"_s)); // Why it does not work.
        QVERIFY(ws.manager().execute(u"terminal.changeBaudRate"_s));
        QTRY_VERIFY(picker(u"BaudRatePicker"_s));
        type(picker(u"BaudRatePicker"_s), u"74880"_s);
        QTest::keyClick(picker(u"BaudRatePicker"_s), Qt::Key_Return);
        QTRY_COMPARE(SshSetup::serverOf(ws.manager().paneOptions(ws.manager().model().panes(tab).first())), u"serial://NOPORT:74880"_s);
        QFile state(ws.filePath(u"state/runtime.json"_s));
        QVERIFY(state.open(QIODevice::ReadOnly) && state.readAll().contains("NOPORT:74880")); // To offer it first.
    }

    // While it is open, too.
    void aHostHasSettingsOfItsOwn()
    {
        SshWorkspace ws(shared_);
        ws.configure("Host box other\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(ws.server().port()) + "\n");
        QTRY_COMPARE(ws.ssh().catalog().hosts().names().size(), 2);
        QVERIFY(ws.ssh().open(u"box"_s));
        const TabId box = ws.manager().context().tab;
        QVERIFY(ws.ssh().open(u"other"_s));
        const TabId other = ws.manager().context().tab;
        QTRY_VERIFY(ws.terminal(box) && ws.terminal(other));
        QVERIFY(QDir().mkpath(ws.filePath(u"user"_s)));
        QFile file(ws.filePath(u"user/ssh-alias-overrides.json"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray("{'box': {'settings': {'terminal.tabTitle': 'My ${host}'}}}").replace('\'', '"'));
        file.close();
        QTRY_COMPARE(ws.manager().model().tab(box)->title, u"My box"_s);
        QCOMPARE(ws.manager().model().tab(other)->title, u"other"_s);
    }

    void startsAgainInTheSameDirectory()
    {
        SshWorkspace ws(shared_);
        QVERIFY(ws.ssh().open(u"box"_s));
        const TabId tab = ws.manager().context().tab;
        ws.answer({});
        ws.answer(u"secret"_s);
        QTRY_VERIFY(ws.text(tab).contains(u"size "_s));
        QVERIFY(!ws.text(tab).contains(u"/srv/www"_s));
        for (const char c : QByteArrayView("report /srv/www\rexit 3\r"))
            QTest::keyClick(ws.view(), c);
        QTRY_VERIFY(!ws.terminal(tab)->session().running());
        QTest::keyClick(ws.view(), Qt::Key_Return);
        QTRY_VERIFY(ws.text(tab).contains(u"/srv/www"_s)); // In the command, which the server shows.
    }

    void connectsAgainAfterTheConnectionIsLost()
    {
        SshWorkspace ws(shared_);
        QVERIFY(ws.ssh().open(u"box"_s));
        const TabId tab = ws.manager().context().tab;
        ws.answer({});
        ws.answer(u"secret"_s);
        QTRY_VERIFY(ws.text(tab).contains(u"size "_s));
        for (const char c : QByteArrayView("drop\r"))
            QTest::keyClick(ws.view(), c);
        QTRY_VERIFY(ws.text(tab).count(u"size "_s) == 2); // Without asking for the password again.
        QCOMPARE(ws.server().logins(), 2);
        QVERIFY(ws.manager().settings().setValue(u"ssh.reconnect.enabled"_s, false));
        for (const char c : QByteArrayView("drop\r"))
            QTest::keyClick(ws.view(), c);
        QTRY_VERIFY(!ws.terminal(tab)->session().running());
        QVERIFY(!ws.terminal(tab)->session().retrying());
    }

    void detectsCachesAndPrunesRemoteSystem()
    {
        std::atomic<int> execCount = 0;
        SshTestServer::Accepts accepts{.password = "secret", .commands = SshTestServer::Commands::Run};
        accepts.execRequests = &execCount;
        accepts.answerExec = [](const QByteArray& command) -> std::optional<QByteArray> {
            if (command == remoteSystemCommand())
                return QByteArray("=begin\nLinux\nID=ubuntu\n");
            return std::nullopt;
        };
        SshTestServer probeServer(shared_.hostKeyFile(), accepts);
        SshWorkspace ws(shared_);

        QVERIFY(ws.manager().settings().setValue(u"ssh.askForNewHosts"_s, false));
        QVERIFY(ws.manager().settings().setValue(u"terminal.shellIntegration.enabled"_s, false));
        QString error;
        const QString id = ws.ssh().catalog().sessions().add(
            u"UbuntuBox"_s, SshTarget{.host = u"127.0.0.1"_s, .user = u"me"_s, .port = probeServer.port()}, &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));
        const QString ref = SessionCatalog::reference(id);

        QSignalSpy systemSpy(&ws.ssh(), &SshSetup::systemChanged);
        QVERIFY(ws.ssh().open(ref));
        ws.answer(u"secret"_s);
        QTRY_COMPARE(ws.ssh().systemOf(ref), u"ubuntu"_s);
        QCOMPARE(systemSpy.count(), 1);
        QCOMPARE(systemSpy.first().first().toString(), ref);
        QCOMPARE(ws.manager().tabSymbol(ws.manager().context().tab), u"os/ubuntu"_s);
        QCOMPARE(execCount.load(), 1);

        QFile cache(ws.filePath(u"state/remote-systems.json"_s));
        QVERIFY(cache.open(QIODevice::ReadOnly));
        QVERIFY(cache.readAll().contains("ubuntu"));

        // A second terminal sharing the same connection does not probe again.
        QVERIFY(ws.ssh().open(ref));
        const TabId second = ws.manager().context().tab;
        QTRY_VERIFY(ws.text(second).contains(u"size "_s));
        for (const char c : QByteArrayView("ping\r"))
            QTest::keyClick(ws.view(), c);
        QTRY_VERIFY(ws.text(second).contains(u"[ping]"_s));
        QCOMPARE(execCount.load(), 1);

        // Deleting the session clears its cached system.
        QVERIFY2(ws.ssh().catalog().sessions().remove(id, &error), qPrintable(error));
        QTRY_VERIFY(ws.ssh().systemOf(ref).isEmpty());
        QVERIFY(systemSpy.count() >= 2);

        QVERIFY(ws.manager().execute(u"terminal.disconnectAll"_s));
        QTRY_COMPARE(probeServer.connections(), 0);
    }

    void respectsDetectSystemSettingPerHost()
    {
        std::atomic<int> execCount = 0;
        SshTestServer::Accepts accepts{.password = "secret", .commands = SshTestServer::Commands::Run};
        accepts.execRequests = &execCount;
        accepts.answerExec = [](const QByteArray& command) -> std::optional<QByteArray> {
            if (command == remoteSystemCommand())
                return QByteArray("=begin\nLinux\nID=fedora\n");
            return std::nullopt;
        };
        SshTestServer probeServer(shared_.hostKeyFile(), accepts);
        SshWorkspace ws(shared_);

        ws.configure("StrictHostKeyChecking no\nHost quiet\n  HostName 127.0.0.1\n  User me\n  Port "
                     + QByteArray::number(probeServer.port()) + "\n");
        QVERIFY(QDir().mkpath(ws.filePath(u"user"_s)));
        QFile overrides(ws.filePath(u"user/ssh-alias-overrides.json"_s));
        QVERIFY(overrides.open(QIODevice::WriteOnly));
        overrides.write(QByteArray("{'quiet': {'settings': {'ssh.detectSystem': false}}}").replace('\'', '"'));
        overrides.close();
        QTRY_VERIFY(ws.ssh().catalog().hosts().names().contains(u"quiet"_s));
        const QString ref = SessionCatalog::hostReference(u"quiet"_s);
        QTRY_VERIFY(ws.ssh().catalog().find(ref) && !ws.ssh().catalog().find(ref)->settings.value(u"ssh.detectSystem"_s).toBool(true));

        QVERIFY(ws.manager().settings().setValue(u"ssh.askForNewHosts"_s, false));
        QVERIFY(ws.manager().settings().setValue(u"terminal.shellIntegration.enabled"_s, false));
        QVERIFY(ws.ssh().open(ref));
        const TabId tab = ws.manager().context().tab;
        ws.answer(u"secret"_s);
        QTRY_VERIFY(ws.text(tab).contains(u"size "_s));
        for (const char c : QByteArrayView("hi\r"))
            QTest::keyClick(ws.view(), c);
        QTRY_VERIFY(ws.text(tab).contains(u"[hi]"_s));
        QCOMPARE(execCount.load(), 0);
        QVERIFY(ws.ssh().systemOf(ref).isEmpty());

        QVERIFY(ws.manager().execute(u"terminal.disconnectAll"_s));
        QTRY_COMPARE(probeServer.connections(), 0);
    }

    // Prevents terminal.toggleBytes from missing the Terminal main menu or cluttering the pane context menu.
    void toggleBytesLivesInTerminalMenuNotContextMenu()
    {
        SshWorkspace ws(shared_);
        ws.setHeadless();
        const Command* cmd = ws.manager().commands().find(u"terminal.toggleBytes"_s);
        QVERIFY(cmd);
        QCOMPARE(cmd->menuPath, QStringList{u"terminal"_s});
        QVERIFY(cmd->contextMenus.isEmpty());
    }

    // Covers review #22 & extra A: tests real SSH drop MIME formatting directly (remote SFTP paths, local URLs,
    // POSIX quoting, and full-drop rejection on C0/DEL/C1 control characters including Ctrl+C and ESC).
    void formatsSshDroppedFilesAndRejectsControlCharacters()
    {
        const auto setRemoteMime = [](QMimeData& mime, const QString& place, const QStringList& paths) {
            QJsonArray encoded;
            for (const QString& path : paths)
                encoded.append(FilePath{path.toUtf8()}.encoded());
            mime.setData(FilesPage::dragType, QJsonDocument(QJsonObject{{u"place"_s, place}, {u"paths"_s, encoded}}).toJson(QJsonDocument::Compact));
        };

        // Remote SFTP paths take precedence over local URLs and are POSIX-quoted.
        {
            QMimeData mime;
            setRemoteMime(mime, u"host::prod"_s, {u"/var/log/syslog"_s, u"/var/log/my app's.log"_s});
            mime.setUrls({QUrl::fromLocalFile(u"C:/ignored/file.txt"_s)});
            const auto result = SshSetup::formatDroppedFiles(mime);
            QVERIFY(result.rejected.isEmpty());
            QCOMPARE(result.text, u"/var/log/syslog '/var/log/my app'\\''s.log'"_s);
        }

        // Local file URLs (or FilesPage drag from local place) format local paths with POSIX quoting.
        {
            QMimeData mime;
            setRemoteMime(mime, LocalPlace::localId, {u"C:/work/a.txt"_s});
            mime.setUrls({QUrl::fromLocalFile(u"C:/Users/me/my file.txt"_s)});
            const auto result = SshSetup::formatDroppedFiles(mime);
            QVERIFY(result.rejected.isEmpty());
            QCOMPARE(result.text, u"'C:\\Users\\me\\my file.txt'"_s);
        }

        // Any C0, DEL, or C1 control character in any dropped path rejects the entire drop.
        for (const QString& bad : {u"/tmp/a\x03;rm -rf /"_s, u"/tmp/a\nb"_s, u"/tmp/a\x1b[2Jb"_s,
                                   u"/tmp/a\x7f" u"b"_s, QString(u"/tmp/a"_s) + QChar(0x85) + u"b"_s,
                                   QString(u"/tmp/a"_s) + QChar(0x9b) + u"2J"_s}) {
            QMimeData mime;
            setRemoteMime(mime, u"host::prod"_s, {u"/tmp/clean.txt"_s, bad});
            const auto result = SshSetup::formatDroppedFiles(mime);
            QVERIFY(result.text.isEmpty());
            QVERIFY(!result.rejected.isEmpty());
        }
    }

    void matchesAndSortsSavedCredentialsForCurrentHost()
    {
        QVERIFY(SshSetup::credentialMatchesHost(u"password/alice@prod.example:22"_s, u"prod.example"_s, 22));
        QVERIFY(SshSetup::credentialMatchesHost(u"password/alice@PROD.EXAMPLE:22"_s, u"prod.example"_s, 22));
        QVERIFY(SshSetup::credentialMatchesHost(u"password/root@::1:2222"_s, u"::1"_s, 2222));
        QVERIFY(!SshSetup::credentialMatchesHost(u"password/alice@prod.example:2222"_s, u"prod.example"_s, 22));
        QVERIFY(!SshSetup::credentialMatchesHost(u"password/alice@sub.prod.example:22"_s, u"prod.example"_s, 22));
        QVERIFY(!SshSetup::credentialMatchesHost(u"password/alice@other.example:22"_s, u"prod.example"_s, 22));
        QVERIFY(!SshSetup::credentialMatchesHost(u"passphrase/alice@prod.example:22"_s, u"prod.example"_s, 22));
        QVERIFY(!SshSetup::credentialMatchesHost(u"password/@prod.example:22"_s, u"prod.example"_s, 22));

        const QStringList all{
            u"password/zoe@prod.example:22"_s,
            u"password/alice@other.example:22"_s,
            u"password/dev@prod.example:22"_s,
            u"password/bob@prod.example:22"_s,
            u"password/dev@prod.example:2222"_s,
            u"passphrase/key1"_s,
        };
        const auto listed = SshSetup::savedCredentialsForHost(all, u"prod.example"_s, 22, u"dev"_s);
        QCOMPARE(listed.size(), 3);
        // Current user first, remaining users sorted alphabetically.
        QCOMPARE(listed.at(0).label, u"dev@prod.example"_s);
        QCOMPARE(listed.at(1).label, u"bob@prod.example"_s);
        QCOMPARE(listed.at(2).label, u"zoe@prod.example"_s);

        const auto customPort = SshSetup::savedCredentialsForHost(all, u"prod.example"_s, 2222, {});
        QCOMPARE(customPort.size(), 1);
        QCOMPARE(customPort.first().label, u"dev@prod.example:2222"_s);
    }

    void autocompleteShellIntegrationInjectsAndFallsBack_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<int>("commandsBehavior");
        QTest::addColumn<bool>("expectExec");
        QTest::newRow("detect does not inject when global shell integration is off")
            << u"detect"_s << int(SshTestServer::Commands::Run) << false;
        QTest::newRow("inject starts remote shell via exec")
            << u"inject"_s << int(SshTestServer::Commands::Run) << true;
        QTest::newRow("inject falls back cleanly when exec is refused")
            << u"inject"_s << int(SshTestServer::Commands::Refuse) << true;
        QTest::newRow("inject falls back cleanly when exec fails")
            << u"inject"_s << int(SshTestServer::Commands::Fail) << true;
        QTest::newRow("inject falls back cleanly when exec hangs up")
            << u"inject"_s << int(SshTestServer::Commands::HangUp) << true;
    }

    void autocompleteShellIntegrationInjectsAndFallsBack()
    {
        QFETCH(QString, mode);
        QFETCH(int, commandsBehavior);
        QFETCH(bool, expectExec);

        std::atomic<int> execCount = 0;
        SshTestServer testServer(shared_.hostKeyFile(),
                                 SshTestServer::Accepts{
                                     .password = "secret",
                                     .commands = SshTestServer::Commands(commandsBehavior),
                                     .execRequests = &execCount,
                                 });
        SshWorkspace ws(shared_);
        ws.configure("StrictHostKeyChecking no\nHost acbox\n  HostName 127.0.0.1\n  User me\n  Port "
                     + QByteArray::number(testServer.port()) + "\n");

        TerminalAutocomplete::declareSettings(ws.manager().settings());
        TerminalAutocomplete autocomplete(ws.manager(), ws.workspace(), QuickWorkspace::engine(),
                                          ws.filePath(u"history"_s));
        ws.terminals().setAutocomplete(&autocomplete);
        ws.ssh().setAutocomplete(&autocomplete);
        const auto detach = qScopeGuard([&] {
            ws.terminals().setAutocomplete(nullptr);
            ws.ssh().setAutocomplete(nullptr);
        });

        QTRY_VERIFY(ws.ssh().catalog().hosts().names().contains(u"acbox"_s));

        QVERIFY(ws.manager().settings().setValue(u"ssh.detectSystem"_s, false));
        QVERIFY(ws.manager().settings().setValue(u"terminal.shellIntegration.enabled"_s, false));
        QVERIFY(ws.manager().settings().setValue(u"terminal.autocomplete.enabled"_s, true));
        QVERIFY(ws.manager().settings().setValue(u"terminal.autocomplete.shellIntegration"_s, mode));

        QVERIFY(ws.ssh().open(u"acbox"_s));
        const TabId tab = ws.manager().context().tab;
        ws.answer(u"secret"_s);
        QTRY_VERIFY(ws.text(tab).contains(u"size "_s));
        QVERIFY(ws.terminal(tab)->session().running());
        QCOMPARE(execCount.load() > 0, expectExec);
        if (commandsBehavior == int(SshTestServer::Commands::Run))
            QCOMPARE(ws.text(tab).contains(u"MUXORA_ENVIRONMENT"_s), expectExec);
        QVERIFY(ws.manager().closeTab(tab));
    }

    void connectionPickerCommandsAcceptArgumentsWithoutPickers()
    {
        SshWorkspace ws(shared_);
        AppSessionStore& store = ws.ssh().catalog().sessions();
        QString error;
        const QString sessionId = store.add(u"Alpha"_s, SshTarget{.host = u"box"_s}, &error);
        QVERIFY2(!sessionId.isEmpty(), qPrintable(error));

        // ssh.connect rejects unknown/invalid targets and opens known ones without ConnectPicker.
        const auto tabsBefore = ws.manager().model().tabs().size();
        for (const QVariant& bad : {QVariant(u"session:missing"_s), QVariant(u"host::no-such-host"_s),
                                    QVariant(u"not a valid target!"_s), QVariant(QString()), QVariant(42)}) {
            QVERIFY(!ws.manager().execute(u"ssh.connect"_s, {{u"target"_s, bad}}));
        }
        QVERIFY(!picker(u"ConnectPicker"_s));
        QCOMPARE(ws.manager().model().tabs().size(), tabsBefore);

        QVERIFY(ws.manager().execute(u"ssh.connect"_s, {{u"target"_s, SessionCatalog::reference(sessionId)}}));
        QVERIFY(!picker(u"ConnectPicker"_s));
        const TabId sessionTab = ws.manager().context().tab;
        QCOMPARE(SshSetup::serverOf(ws.manager().paneOptions(ws.manager().model().panes(sessionTab).first())),
                 SessionCatalog::reference(sessionId));

        // ssh.icon applies known icon IDs and restores automatic without IconPicker.
        QVERIFY(!ws.manager().execute(u"ssh.icon"_s, {{u"icon"_s, u"no-such-icon"_s}}));
        QVERIFY(!ws.manager().execute(u"ssh.icon"_s, {{u"icon"_s, 123}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QTRY_COMPARE(ws.manager().tabSymbol(sessionTab), u"server"_s);

        QVERIFY(ws.manager().execute(u"ssh.icon"_s, {{u"icon"_s, u"os/ubuntu"_s}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QTRY_COMPARE(ws.manager().tabSymbol(sessionTab), u"os/ubuntu"_s);

        QVERIFY(ws.manager().execute(u"ssh.icon"_s, {{u"icon"_s, QString()}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QTRY_COMPARE(ws.manager().tabSymbol(sessionTab), u"server"_s);
        // Stop Alpha's background SSH handshake so its login prompt does not
        // activate sessionTab while telnetTab is laying out.
        QVERIFY(ws.manager().execute(u"terminal.disconnect"_s));

        // terminal.chooseEncoding applies known encodings and rejects unknown ones without EncodingPicker.
        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        QVERIFY(ws.manager().execute(u"ssh.connect"_s, {{u"target"_s, u"telnet://127.0.0.1:%1"_s.arg(device.serverPort())}}));
        QVERIFY(!picker(u"ConnectPicker"_s));
        const TabId telnetTab = ws.manager().context().tab;
        QTRY_VERIFY(device.hasPendingConnections());
        QTcpSocket* line = device.nextPendingConnection();

        QVERIFY(!ws.manager().execute(u"terminal.chooseEncoding"_s, {{u"encoding"_s, u"NO-SUCH-ENCODING"_s}}));
        QVERIFY(!ws.manager().execute(u"terminal.chooseEncoding"_s, {{u"encoding"_s, 42}}));
        QVERIFY(!picker(u"EncodingPicker"_s));

        QVERIFY(ws.manager().execute(u"terminal.chooseEncoding"_s, {{u"encoding"_s, u"GB18030"_s}}));
        QVERIFY(!picker(u"EncodingPicker"_s));
        line->write("\xc4\xe3\xba\xc3>");
        QTRY_VERIFY(ws.text(telnetTab).contains(u"你好>"_s));

        // terminal.changeBaudRate applies positive integers and rejects invalid values without BaudRatePicker.
        QVERIFY(ws.manager().execute(u"ssh.connect"_s, {{u"target"_s, u"serial://NOPORT:9600"_s}}));
        const TabId serialTab = ws.manager().context().tab;
        QTRY_VERIFY(ws.text(serialTab).contains(u"NOPORT"_s));
        for (const QVariant& bad : {QVariant(0), QVariant(-9600), QVariant(115200.5), QVariant(u"9600"_s), QVariant(true)})
            QVERIFY(!ws.manager().execute(u"terminal.changeBaudRate"_s, {{u"baudRate"_s, bad}}));
        QVERIFY(!picker(u"BaudRatePicker"_s));
        QCOMPARE(SshSetup::serverOf(ws.manager().paneOptions(ws.manager().model().panes(serialTab).first())), u"serial://NOPORT:9600"_s);

        QVERIFY(ws.manager().execute(u"terminal.changeBaudRate"_s, {{u"baudRate"_s, 74880}}));
        QVERIFY(!picker(u"BaudRatePicker"_s));
        QTRY_COMPARE(SshSetup::serverOf(ws.manager().paneOptions(ws.manager().model().panes(serialTab).first())), u"serial://NOPORT:74880"_s);
    }

private:
    SharedSshServer shared_;
};

QTEST_MAIN(SshSetupTest)
#include "ssh_setup_test.moc"
