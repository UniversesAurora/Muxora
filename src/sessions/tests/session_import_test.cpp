#include "sessions/session_import.hpp"
#include "sessions/session_options.hpp"
#include "sessions/session_tree.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QScopeGuard>
#include <QSettings>
#include <QStringEncoder>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

using namespace Qt::StringLiterals;
using namespace muxora;

class SessionImportTest final : public QObject {
    Q_OBJECT

private slots:
    void readsPutty()
    {
        QSettings software(u"HKEY_CURRENT_USER\\Software"_s, QSettings::NativeFormat);
        const QString key = u"MuxoraTest-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto cleanup = qScopeGuard([&] { software.remove(key); });
        const auto write = [&](const QString& session, const QVariantMap& values) {
            for (auto value = values.begin(); value != values.end(); ++value)
                software.setValue(key + u'/' + session + u'/' + value.key(), *value);
        };
        write(u"Build%20server"_s, {{u"Protocol"_s, u"ssh"_s}, {u"HostName"_s, u"build.example"_s}, {u"PortNumber"_s, 2200},
                                    {u"UserName"_s, u"dev"_s}, {u"PublicKeyFile"_s, u"C:\\my keys\\id.ppk"_s},
                                    {u"PingInterval"_s, 1}, {u"PingIntervalSecs"_s, 10}, {u"ProxyMethod"_s, 2},
                                    {u"ProxyHost"_s, u"proxy.example"_s}, {u"ProxyPort"_s, 1080}, {u"ProxyUsername"_s, u"guest"_s},
                                    {u"PortForwardings"_s, u"L8000=db:80,4R9000=localhost:90,D8080="_s}});
        write(u"With user"_s, {{u"Protocol"_s, u"ssh"_s}, {u"HostName"_s, u"me@host"_s}, {u"UserName"_s, u"other"_s}});
        write(u"Default%20Settings"_s, {{u"Protocol"_s, u"ssh"_s}});
        write(u"Empty"_s, {{u"Protocol"_s, u"ssh"_s}});
        write(u"Switch"_s, {{u"Protocol"_s, u"telnet"_s}, {u"HostName"_s, u"switch.example"_s}, {u"PortNumber"_s, 2323}});
        write(u"Board"_s, {{u"Protocol"_s, u"serial"_s}, {u"SerialLine"_s, u"COM7"_s}, {u"SerialSpeed"_s, 57600}, {u"SerialDataBits"_s, 7},
                           {u"SerialStopHalfbits"_s, 4}, {u"SerialParity"_s, 2}, {u"SerialFlowControl"_s, 2}});
        write(u"Old"_s, {{u"Protocol"_s, u"rlogin"_s}});
        write(u"Bytes"_s, {{u"Protocol"_s, u"raw"_s}, {u"HostName"_s, u"device.example"_s}, {u"PortNumber"_s, 4001}});
        write(u"Without port"_s, {{u"Protocol"_s, u"raw"_s}, {u"HostName"_s, u"device.example"_s}});
        software.sync();
        QCOMPARE(software.status(), QSettings::NoError);

        const auto result = session_import::putty(u"Software/"_s + key);
        QCOMPARE(result.otherKinds, 1);
        QCOMPARE(result.unusable, 2);
        QVERIFY(result.incomplete.isEmpty());
        QCOMPARE(result.sessions.size(), 5);
        QCOMPARE(result.tree.size(), 5);
        const auto named = [&](const QString& name) { return *std::ranges::find(result.sessions, name, &AppSessionStore::Session::name); };
        QCOMPARE(session_target::text(named(u"With user"_s).target), u"me@host"_s);
        QCOMPARE(session_target::text(named(u"Switch"_s).target), u"telnet://switch.example:2323"_s);
        QCOMPARE(session_target::text(named(u"Bytes"_s).target), u"raw://device.example:4001"_s);
        const SerialTarget board{.port = u"COM7"_s, .baudRate = 57600, .dataBits = 7, .parity = SerialTarget::Parity::Even,
                                 .stopBits = SerialTarget::StopBits::Two, .flowControl = SerialTarget::FlowControl::Hardware};
        QVERIFY(named(u"Board"_s).target == SessionTarget(board));
        const auto session = named(u"Build server"_s);
        QCOMPARE(session.name, u"Build server"_s);
        QCOMPARE(session_target::text(session.target), u"dev@build.example:2200"_s);
        QCOMPARE(std::get<SshTarget>(session.target).proxy, u"socks5://guest@proxy.example:1080"_s);
        const QJsonObject expected{
            {u"IdentityFile"_s, QJsonArray{u"\"C:/my keys/id.ppk\""_s}},
            {u"ServerAliveInterval"_s, QJsonArray{u"70"_s}},
            {u"LocalForward"_s, QJsonArray{u"8000 db:80"_s}},
            {u"RemoteForward"_s, QJsonArray{u"9000 localhost:90"_s}},
            {u"DynamicForward"_s, QJsonArray{u"8080"_s}},
        };
        QCOMPARE(session.options, expected);
    }

    void readsXshell_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        const QString text = u"[CONNECTION]\r\nProtocol=SSH\r\nHost=db.example\r\nPort=2222\r\n"
                             "[CONNECTION:AUTHENTICATION]\r\nUserName=开发\r\nPassword=ignored\r\n"_s;
        QStringEncoder utf16(QStringConverter::Utf16LE, QStringConverter::Flag::WriteBom);
        QTest::newRow("UTF-16") << QByteArray(utf16(text));
        QTest::newRow("UTF-8") << text.toUtf8();
    }
    void readsXshell()
    {
        QFETCH(QByteArray, bytes);
        QTemporaryDir directory;
        write(directory.filePath(u"Xshell/Sessions/work/db/primary.xsh"_s), bytes);
        write(directory.filePath(u"Xshell/Sessions/other.xsh"_s), "[CONNECTION]\nProtocol=TELNET\nHost=other\n");
        write(directory.filePath(u"Xshell/Sessions/empty.xsh"_s), "[CONNECTION]\nProtocol=SSH\n");
        const auto result = session_import::xshell(directory.path());
        QCOMPARE(result.otherKinds, 1);
        QCOMPARE(result.unusable, 1);
        QCOMPARE(result.sessions.size(), 1);
        QCOMPARE(result.sessions.first().name, u"primary"_s);
        QCOMPARE(session_target::text(result.sessions.first().target), u"开发@db.example:2222"_s);
        QCOMPARE(foldersOf(result, 0), QStringList({u"work"_s, u"db"_s}));
    }

    void readsXshellForwardsProxyJumpAndKeys()
    {
        QTemporaryDir directory;
        write(directory.filePath(u"SECSH/UserKeys/deploy"_s), "-----BEGIN OPENSSH PRIVATE KEY-----\nabc\n-----END OPENSSH PRIVATE KEY-----\n");
        write(directory.filePath(u"SECSH/UserKeys/proprietary"_s), "Xshell encrypted key blob");
        write(directory.filePath(u"Common/Proxy/Proxy.ini"_s),
              "[CorpSocks]\nType=SOCKS5\nHost=proxy.corp\nPort=1080\nUserName=alice\n"
              "[Bastion]\nType=JumpHost\nHost=jump.corp\nPort=2222\nUserName=ops\n");

        write(directory.filePath(u"Xshell/Sessions/full.xsh"_s),
              "[CONNECTION]\nProtocol=SSH\nHost=app.internal\nPort=22\n"
              "[CONNECTION:AUTHENTICATION]\nUserName=dev\nUserKey=deploy\n"
              "[CONNECTION:SSH]\n"
              "FwdReqCount=4\n"
              "FwdReq_0_Incoming=0\nFwdReq_0_Source=localhost\nFwdReq_0_Port=8080\nFwdReq_0_LocalOnly=1\nFwdReq_0_Host=db.internal\nFwdReq_0_HostPort=5432\n"
              "FwdReq_1_Incoming=1\nFwdReq_1_Source=\nFwdReq_1_Port=9000\nFwdReq_1_LocalOnly=0\nFwdReq_1_Host=127.0.0.1\nFwdReq_1_HostPort=3000\n"
              "FwdReq_2_Incoming=2\nFwdReq_2_Source=127.0.0.1\nFwdReq_2_Port=1080\n"
              "FwdReq_3_Incoming=0\nFwdReq_3_Source=::1\nFwdReq_3_Port=8443\nFwdReq_3_Host=::1\nFwdReq_3_HostPort=443\n"
              "ForwardX11=1\nAgentForwarding=1\nCompression=1\n"
              "[CONNECTION:KEEPALIVE]\nKeepAlive=1\nKeepAliveInterval=45\n"
              "[CONNECTION:PROXY]\nProxy=CorpSocks\n");

        const QString directKeyPath = directory.filePath(u"my keys/id_ed25519"_s);
        write(directKeyPath, "-----BEGIN OPENSSH PRIVATE KEY-----\nxyz\n-----END OPENSSH PRIVATE KEY-----\n");
        write(directory.filePath(u"Xshell/Sessions/via-jump.xsh"_s),
              "[CONNECTION]\nProtocol=SSH\nHost=target.internal\n"
              "[CONNECTION:AUTHENTICATION]\nUserName=ops\nUserKey=" + QDir::toNativeSeparators(directKeyPath).toUtf8() + "\n"
              "[CONNECTION:PROXY]\nProxy=Bastion\n");

        write(directory.filePath(u"Xshell/Sessions/missing-direct-key.xsh"_s),
              "[CONNECTION]\nProtocol=SSH\nHost=missing-key.internal\n"
              "[CONNECTION:AUTHENTICATION]\nUserName=ops\nUserKey=C:\\my keys\\missing_ed25519\n");

        write(directory.filePath(u"Xshell/Sessions/inline-jump.xsh"_s),
              "[CONNECTION]\nProtocol=SSH\nHost=leaf.internal\n"
              "[CONNECTION:SSH]\nUseJumpHost=1\nJumpHostName=gw.example\nJumpHostPort=2200\nJumpHostUser=admin\n"
              "[CONNECTION:PROXY]\nType=HTTP\nHost=http-proxy.local\nPort=3128\n");

        write(directory.filePath(u"Xshell/Sessions/incomplete-proxy.xsh"_s),
              "[CONNECTION]\nProtocol=SSH\nHost=other.internal\n"
              "[CONNECTION:PROXY]\nProxy=MissingProxy\n");

        write(directory.filePath(u"Xshell/Sessions/incomplete-key.xsh"_s),
              "[CONNECTION]\nProtocol=SSH\nHost=keyed.internal\n"
              "[CONNECTION:AUTHENTICATION]\nUserKey=proprietary\n");

        write(directory.filePath(u"Xshell/Sessions/many-and-bad-forwards.xsh"_s),
              "[CONNECTION]\nProtocol=SSH\nHost=fwd.internal\n"
              "[CONNECTION:SSH]\nFwdReqCount=300\n"
              "FwdReq_260_Incoming=0\nFwdReq_260_Port=8888\nFwdReq_260_Host=db.internal\nFwdReq_260_HostPort=5432\n"
              "FwdReq_261_Incoming=0\nFwdReq_261_Port=8889\nFwdReq_261_Host=db.internal\nFwdReq_261_HostPort=0\n");

        write(directory.filePath(u"Xshell/Sessions/oversized.xsh"_s),
              QByteArray(1024 * 1024 + 16, 'a'));

        write(directory.filePath(u"Common/Proxy/Oversized.ini"_s),
              QByteArray("[HugeProxy]\nType=SOCKS5\nHost=huge.corp\nPort=1080\n") + QByteArray(1024 * 1024, 'x'));
        write(directory.filePath(u"Xshell/Sessions/uses-oversized-proxy.xsh"_s),
              "[CONNECTION]\nProtocol=SSH\nHost=huge-proxy.internal\n"
              "[CONNECTION:PROXY]\nProxy=HugeProxy\n");

        const auto result = session_import::xshell(directory.filePath(u"Xshell/Sessions"_s));
        QCOMPARE(result.sessions.size(), 8);
        QStringList incomplete = result.incomplete;
        incomplete.sort();
        QCOMPARE(incomplete, (QStringList{u"incomplete-key"_s, u"incomplete-proxy"_s, u"many-and-bad-forwards"_s,
                                          u"missing-direct-key"_s, u"oversized"_s, u"uses-oversized-proxy"_s}));

        const auto named = [&](const QString& name) {
            return *std::ranges::find(result.sessions, name, &AppSessionStore::Session::name);
        };

        const auto full = named(u"full"_s);
        const auto& fullTarget = std::get<SshTarget>(full.target);
        QCOMPARE(fullTarget.proxy, u"socks5://alice@proxy.corp:1080"_s);
        const QString resolvedKey = session_options::quoted(QDir::fromNativeSeparators(directory.filePath(u"SECSH/UserKeys/deploy"_s)));
        const QJsonObject expectedFull{
            {u"LocalForward"_s, QJsonArray{u"8080 db.internal:5432"_s, u"[::1]:8443 [::1]:443"_s}},
            {u"RemoteForward"_s, QJsonArray{u"*:9000 127.0.0.1:3000"_s}},
            {u"DynamicForward"_s, QJsonArray{u"127.0.0.1:1080"_s}},
            {u"ForwardX11"_s, QJsonArray{u"yes"_s}},
            {u"ForwardAgent"_s, QJsonArray{u"yes"_s}},
            {u"Compression"_s, QJsonArray{u"yes"_s}},
            {u"ServerAliveInterval"_s, QJsonArray{u"45"_s}},
            {u"IdentityFile"_s, QJsonArray{resolvedKey}},
        };
        QCOMPARE(full.options, expectedFull);

        const auto viaJump = named(u"via-jump"_s);
        QCOMPARE(std::get<SshTarget>(viaJump.target).jumps, QStringList{u"ops@jump.corp:2222"_s});
        QCOMPARE(viaJump.options, (QJsonObject{{u"IdentityFile"_s, QJsonArray{session_options::quoted(QDir::fromNativeSeparators(directKeyPath))}}}));

        // Direct path to a missing key keeps IdentityFile while marking the session incomplete.
        const auto missingDirectKey = named(u"missing-direct-key"_s);
        QCOMPARE(missingDirectKey.options, (QJsonObject{{u"IdentityFile"_s, QJsonArray{u"\"C:/my keys/missing_ed25519\""_s}}}));

        // Forwards beyond index 256 are parsed; malformed/missing ones mark the session incomplete.
        const auto manyForwards = named(u"many-and-bad-forwards"_s);
        QCOMPARE(manyForwards.options.value(u"LocalForward"_s).toArray(), QJsonArray{u"8888 db.internal:5432"_s});

        const auto inlineJump = named(u"inline-jump"_s);
        const auto& inlineTarget = std::get<SshTarget>(inlineJump.target);
        QCOMPARE(inlineTarget.jumps, QStringList{u"admin@gw.example:2200"_s});
        QCOMPARE(inlineTarget.proxy, u"http://http-proxy.local:3128"_s);
    }

    void readsMobaXterm()
    {
        QTemporaryDir directory;
        const QString file = directory.filePath(u"MobaXterm.ini"_s);
        // An é that is not UTF-8. What it means depends on the computer.
        write(file, "[Misc]\nHost=#109#0%not%22%this\n"
                    "[Bookmarks]\nSubRep=\nImgNum=42\n"
                    "caf\xe9 =#109#0%localhost%22%<default>%%-1%-1%%%%%0%0%0%%%-1%0%0%0%%1080%%0%0%1#MobaFont%10\n"
                    "files=#140#7%host%22\nempty=#109#0%%22%user\n"
                    "[Bookmarks_1]\nSubRep=work\\db\nImgNum=41\n"
                    "primary=; logout#109#0%db.example%2222%me%%0%0%%one__PIPE__two%22__PIPE__2200%a__PIPE__b%0%0%0"
                    "%_CurrentDrive_:\\keys\\id%%-1%0%0%5%proxy%1080%%0%0%1#MobaFont%10\n");
        const auto result = session_import::mobaXterm(file);
        QCOMPARE(result.otherKinds, 1);
        QCOMPARE(result.unusable, 1);
        QCOMPARE(result.incomplete, QStringList{u"primary"_s}); // Its proxy.
        QCOMPARE(result.sessions.size(), 2);
        QVERIFY(result.sessions[0].name.startsWith(u"caf"_s));
        QCOMPARE(session_target::text(result.sessions[0].target), u"localhost:22"_s);
        QCOMPARE(foldersOf(result, 0), QStringList());
        const auto& session = result.sessions[1];
        QCOMPARE(session_target::text(session.target), u"me@db.example:2222"_s);
        QCOMPARE(std::get<SshTarget>(session.target).jumps, QStringList({u"a@one:22"_s, u"b@two:2200"_s}));
        QCOMPARE(session.options, QJsonObject({{u"IdentityFile"_s, QJsonArray{u"C:/keys/id"_s}}}));
        QCOMPARE(foldersOf(result, 1), QStringList({u"work"_s, u"db"_s}));
    }

private:
    static void write(const QString& path, const QByteArray& contents)
    {
        QVERIFY(QDir().mkpath(QFileInfo(path).path()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size());
    }
    static QStringList foldersOf(const session_import::Result& result, int session)
    {
        const auto path = session_tree::find(result.tree, result.sessions[session].id);
        return session_tree::names(result.tree, path.first(path.size() - 1));
    }
};

QTEST_GUILESS_MAIN(SessionImportTest)
#include "session_import_test.moc"
