// SPDX-License-Identifier: MIT
#include "sessions/tunnels.hpp"
#include "../../ssh/tests/ssh_test_server.hpp"

#include <QFile>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

using namespace Qt::StringLiterals;
using namespace muxora;
using Step = Tunnels::State::Step;

namespace {

class Secrets final : public SecretStore {
public:
    bool failRead = false;
    bool failWrite = false;

    [[nodiscard]] std::optional<QString> read(const QString& name, QString* error) const override
    {
        if (failRead) {
            if (error)
                *error = u"Secret store unavailable."_s;
            return std::nullopt;
        }
        return known_.contains(name) ? std::optional(known_[name]) : std::nullopt;
    }
    [[nodiscard]] QStringList list(const QString& prefix, QString*) const override
    {
        QStringList result;
        for (auto it = known_.cbegin(); it != known_.cend(); ++it) {
            if (it.key().startsWith(prefix))
                result.append(it.key());
        }
        return result;
    }
    bool write(const QString& name, const QString& secret, QString* error) override
    {
        if (failWrite) {
            if (error)
                *error = u"Secret store write refused."_s;
            return false;
        }
        known_.insert(name, secret);
        return true;
    }
    void remove(const QString& name) override { known_.remove(name); }

private:
    QMap<QString, QString> known_;
};

quint16 freePort()
{
    QTcpServer server;
    server.listen(QHostAddress::LocalHost);
    return server.serverPort();
}

} // namespace

class TunnelsTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        server_ = std::make_unique<SshTestServer>(directory_->filePath(u"host_key"_s), SshTestServer::Accepts{"secret"});
        configure(server_->port());
        password_ = u"secret"_s;
        retries_ = 100;
        auto secrets = std::make_unique<Secrets>();
        secrets_ = secrets.get();
        tunnels_ = std::make_unique<Tunnels>(
            directory_->filePath(u"user"_s), std::move(secrets),
            Tunnels::Options{[this](const QString&, const SshQuestion&, const auto& reply) { reply(QStringList{password_}); },
                             [this](const QString&, int attempt) { return attempt <= retries_; },
                             [this](const QString& server) {
                                 auto target = SshTarget::parse(server);
                                 target->directory = directory_->path();
                                 return target;
                             }});
    }
    void cleanup()
    {
        secrets_ = nullptr;
        tunnels_.reset();
        server_.reset();
    }

    void keepsTunnelsInFiles_data()
    {
        QTest::addColumn<bool>("atServer");
        QTest::addColumn<QStringList>("words");
        QTest::newRow("local") << false << QStringList{u"8080"_s, u"127.0.0.1:80"_s};
        QTest::newRow("dynamic") << false << QStringList{u"*:1080"_s};
        QTest::newRow("remote") << true << QStringList{u"[::1]:8080"_s, u"[fe80::1]:80"_s};
        QTest::newRow("remote, to anywhere") << true << QStringList{u"8899"_s};
    }
    void keepsTunnelsInFiles()
    {
        QFETCH(bool, atServer);
        QFETCH(QStringList, words);
        Tunnel tunnel = make(atServer, words);
        tunnel.start = Tunnel::Start::WithTerminal;
        tunnel.password = tunnel.environment = tunnel.isProxy();
        tunnel.noProxy = tunnel.isProxy() ? u".local"_s : QString();
        QString error;
        QVERIFY2(tunnels_->store().save(tunnel, &error), qPrintable(error));

        const TunnelStore other(directory_->filePath(u"user"_s));
        QCOMPARE(other.tunnels().size(), 1);
        const Tunnel read = other.tunnels().first();
        QCOMPARE(read.id, tunnel.id);
        QCOMPARE(read.name, tunnel.name);
        QCOMPARE(read.start, tunnel.start);
        QCOMPARE(read.environment, tunnel.environment);
        QCOMPARE(read.noProxy, tunnel.noProxy);
        QVERIFY(read.forwardsLike(tunnel));

        QVERIFY(tunnels_->remove(tunnel.id, &error));
        QVERIFY(TunnelStore(directory_->filePath(u"user"_s)).tunnels().isEmpty());
    }

    void leavesWhatOthersWrote()
    {
        Tunnel tunnel = saved(make(false, {u"8080"_s, u"web:80"_s}));
        write(tunnel.id, "{ // Mine.\n\"name\": \"One\", \"server\": \"box\", \"type\": \"local\", \"listen\": \"8080\", \"to\": \"web:80\", \"more\": 1}");
        QString error;
        tunnel.name = u"Two"_s;
        QVERIFY(!tunnels_->store().save(tunnel, &error)); // It is not what was edited.
        tunnel = tunnels_->store().tunnels()[tunnel.id];
        tunnel.name = u"Two"_s;
        QVERIFY2(tunnels_->store().save(tunnel, &error), qPrintable(error));
        QVERIFY(tunnel.bytes.contains("// Mine.") && tunnel.bytes.contains("\"more\": 1") && tunnel.bytes.contains("\"Two\""));

        write(tunnel.id, "{\"name\": \"Three\"}");
        QTRY_COMPARE(tunnels_->store().problems().size(), 1);
        QCOMPARE(tunnels_->store().tunnels()[tunnel.id].name, u"Two"_s);
    }

    void refusesWhatCannotWork_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<int>("port");
        QTest::addColumn<int>("hostPort");
        QTest::newRow("no name") << u" "_s << 8080 << 80;
        QTest::newRow("no port") << u"One"_s << 0 << 80;
        QTest::newRow("no such port") << u"One"_s << 65536 << 80;
        QTest::newRow("no port to go to") << u"One"_s << 8080 << 0;
    }
    void refusesWhatCannotWork()
    {
        QFETCH(QString, name);
        QFETCH(int, port);
        QFETCH(int, hostPort);
        Tunnel tunnel = make(false, {u"8080"_s, u"web:80"_s});
        tunnel.name = name;
        tunnel.forward.port = port;
        tunnel.forward.route.port = hostPort;
        QString error;
        QVERIFY(!tunnels_->store().save(tunnel, &error));
        QVERIFY(!error.isEmpty());
    }

    // The network may not be there yet when Muxora starts.
    void triesAgainUntilTheServerIsThere()
    {
        configure(freePort());
        Tunnel tunnel = make(true, {QString::number(freePort())});
        tunnel.start = Tunnel::Start::WithMuxora;
        tunnel = saved(tunnel);
        const Tunnel manual = saved(make(false, {QString::number(freePort())}));
        tunnels_->startOwn();
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Waiting);
        QVERIFY(!tunnels_->state(tunnel.id).text.isEmpty());
        QCOMPARE(tunnels_->state(manual.id).step, Step::Stopped);
        configure(server_->port());
        QTRY_COMPARE_WITH_TIMEOUT(tunnels_->state(tunnel.id).step, Step::Open, 15000);

        server_ = std::make_unique<SshTestServer>(directory_->filePath(u"host_key"_s), SshTestServer::Accepts{"secret"});
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Waiting);
        configure(server_->port());
        tunnels_->start(tunnel.id); // Without waiting.
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Open);
        tunnels_->stop(tunnel.id);
        QCOMPARE(tunnels_->state(tunnel.id).step, Step::Stopped);
        QTRY_COMPARE(server_->connections(), 0);
    }

    void givesUp_data()
    {
        QTest::addColumn<bool>("wrongPassword");
        QTest::newRow("a refused login") << true;
        QTest::newRow("as the user wants") << false;
    }
    void givesUp()
    {
        QFETCH(bool, wrongPassword);
        if (wrongPassword) {
            password_ = u"wrong"_s;
        } else {
            configure(freePort());
            retries_ = 0;
        }
        const Tunnel tunnel = saved(make(false, {QString::number(freePort())}));
        tunnels_->start(tunnel.id);
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Failed);
        QVERIFY(!tunnels_->state(tunnel.id).text.isEmpty());

        // Or when that is no longer wanted by the time of the next try.
        if (!wrongPassword) {
            retries_ = 100;
            tunnels_->start(tunnel.id);
            QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Waiting);
            retries_ = 0;
            QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Failed);
        }
    }

    void goesWithTheTerminalsOfItsServer()
    {
        Tunnel tunnel = make(false, {QString::number(freePort())});
        tunnel.start = Tunnel::Start::WithTerminal;
        tunnel = saved(tunnel);
        const auto other = tunnels_->terminalOpens(u"other"_s);
        QCOMPARE(tunnels_->state(tunnel.id).step, Step::Stopped);
        auto first = tunnels_->terminalOpens(tunnel.server);
        auto second = tunnels_->terminalOpens(tunnel.server);
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Open);
        first.reset();
        QCOMPARE(tunnels_->state(tunnel.id).step, Step::Open);
        second.reset();
        QCOMPARE(tunnels_->state(tunnel.id).step, Step::Stopped);
        first = tunnels_->terminalOpens(tunnel.server);
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Open);
    }

    void takesChangesUp()
    {
        Tunnel tunnel = saved(make(false, {QString::number(freePort())}));
        tunnels_->start(tunnel.id);
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Open);
        tunnel.name = u"Another"_s;
        tunnel = saved(tunnel);
        QCOMPARE(tunnels_->state(tunnel.id).step, Step::Open); // Its clients notice nothing.
        const quint16 port = freePort();
        tunnel.forward.port = port;
        tunnel = saved(tunnel);
        QVERIFY(tunnels_->state(tunnel.id).step != Step::Open);
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Open);
        QVERIFY(!QTcpServer().listen(QHostAddress::LocalHost, port));
        QString error;
        QVERIFY(tunnels_->remove(tunnel.id, &error));
        QTRY_VERIFY(QTcpServer().listen(QHostAddress::LocalHost, port));
    }

    void tellsProgramsOfAProxy_data()
    {
        QTest::addColumn<bool>("atServer");
        QTest::newRow("at the server") << true;
        QTest::newRow("here") << false;
    }
    void tellsProgramsOfAProxy()
    {
        QFETCH(bool, atServer);
        Tunnel tunnel = make(atServer, {QString::number(freePort())});
        tunnel.password = tunnel.environment = true;
        tunnel.noProxy = u"localhost"_s;
        tunnel = saved(tunnel);
        const auto environment = [&](bool there) {
            return tunnels_->environment(there ? std::optional(tunnel.server) : std::nullopt);
        };
        QVERIFY(environment(atServer).isEmpty());
        tunnels_->start(tunnel.id);
        QCOMPARE(tunnels_->lendsTo(tunnel.server), atServer);
        std::optional<QStringList> given;
        tunnels_->whenKnown(tunnel.server, [&](const QStringList& variables) { given = variables; });
        QCOMPARE(given.has_value(), !atServer); // Another program could have the port there yet.
        QTRY_VERIFY(given);
        QCOMPARE(given->isEmpty(), !atServer);
        QString error;
        const QString password = tunnels_->password(tunnel.id, &error);
        const QString url = u"http://muxora:%1@127.0.0.1:%2"_s.arg(password).arg(tunnel.forward.port);
        const QStringList told = environment(atServer);
        QVERIFY(password.size() > 10);
        QVERIFY2(told.contains(u"http_proxy="_s + url) && told.contains(u"HTTPS_PROXY="_s + url), qPrintable(told.join(u' ')));
        QVERIFY(told.contains(u"no_proxy=localhost"_s));
        QVERIFY(environment(!atServer).isEmpty());
        QVERIFY(tunnels_->environment(u"other"_s).isEmpty());

        // As a command for the shell of that side.
        QVERIFY(tunnels_->setPassword(tunnel.id, u"it's"_s, &error));
        const QString command = tunnels_->command(tunnel.id);
        const QString quoted = u"'http://muxora:it%27s@127.0.0.1:%1'"_s.arg(tunnel.forward.port);
        QVERIFY2(command.contains((atServer ? u"http_proxy="_s : u"$env:http_proxy="_s) + quoted), qPrintable(command));
        QCOMPARE(command.startsWith(u"export "_s), atServer);
        QVERIFY(tunnels_->setPassword(tunnel.id, password, &error));

        // Terminals that are open keep working.
        tunnels_->stop(tunnel.id);
        QVERIFY(environment(atServer).isEmpty());
        tunnels_->start(tunnel.id);
        QTRY_COMPARE(environment(atServer), told);
        QVERIFY(tunnels_->setPassword(tunnel.id, u"a:b/c"_s, &error));
        QTRY_VERIFY(environment(atServer).contains(u"http_proxy=http://muxora:a%3Ab%2Fc@127.0.0.1:%1"_s.arg(tunnel.forward.port)));
    }

    // At the same port, which must be free by then.
    void startsAgainAtOnce_data()
    {
        QTest::addColumn<bool>("atServer");
        QTest::newRow("here") << false;
        QTest::newRow("on the server") << true;
    }
    void startsAgainAtOnce()
    {
        QFETCH(bool, atServer);
        const Tunnel tunnel = saved(make(atServer, {QString::number(freePort())}));
        tunnels_->start(tunnel.id);
        for (int i = 0; i < 5; ++i) {
            QTRY_COMPARE(tunnels_->state(tunnel.id).step, Tunnels::State::Step::Open);
            tunnels_->stop(tunnel.id);
            tunnels_->start(tunnel.id);
        }
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Tunnels::State::Step::Open);
    }

    void keepsSecretsWithTheSystem()
    {
        const QString name = u"test/"_s + QUuid::createUuid().toString();
        SystemSecretStore store;
        const auto remove = qScopeGuard([&] { store.remove(name); });
        QString error;
        QVERIFY(!store.read(name, &error));
        QVERIFY2(store.write(name, u"p\u00e4ss \u5bc6"_s, &error), qPrintable(error));
        QCOMPARE(SystemSecretStore().read(name, &error), u"p\u00e4ss \u5bc6"_s);
        store.remove(name);
        QVERIFY(!store.read(name, &error));
    }

    // Saving tunnel settings and a new proxy password together restarts a running
    // tunnel with both, and leaves the password untouched if the file changed elsewhere.
    void savesTunnelAndPasswordTogether()
    {
        Tunnel tunnel = make(true, {QString::number(freePort())});
        tunnel.password = tunnel.environment = true;
        QString error;
        QVERIFY2(tunnels_->save(tunnel, u"firstPass"_s, &error), qPrintable(error));
        QCOMPARE(tunnels_->existingPassword(tunnel.id, &error), u"firstPass"_s);

        tunnels_->start(tunnel.id);
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Open);
        QVERIFY(tunnels_->environment(tunnel.server).contains(u"http_proxy=http://muxora:firstPass@127.0.0.1:%1"_s.arg(tunnel.forward.port)));

        tunnel.forward.port = freePort();
        QVERIFY2(tunnels_->save(tunnel, u"secondPass"_s, &error), qPrintable(error));
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Open);
        QVERIFY(tunnels_->environment(tunnel.server).contains(u"http_proxy=http://muxora:secondPass@127.0.0.1:%1"_s.arg(tunnel.forward.port)));

        // External file change causes save() to fail without clobbering the stored password.
        write(tunnel.id, "{\"name\": \"External\", \"server\": \"box\", \"type\": \"remote\", \"listen\": \""
            + QByteArray::number(tunnel.forward.port) + "\", \"password\": true, \"environment\": true}");
        tunnel.name = u"Stale"_s;
        QVERIFY(!tunnels_->save(tunnel, u"thirdPass"_s, &error));
        QCOMPARE(tunnels_->existingPassword(tunnel.id, &error), u"secondPass"_s);
    }

    // Prevents a secret-store write failure from creating a duplicate tunnel file,
    // mutating an existing tunnel on disk, or restarting a running tunnel.
    void secretWriteFailureLeavesTunnelUntouched()
    {
        QTcpServer hold1, hold2;
        QVERIFY(hold1.listen(QHostAddress::LocalHost));
        QVERIFY(hold2.listen(QHostAddress::LocalHost));
        const quint16 port1 = hold1.serverPort();
        const quint16 port2 = hold2.serverPort();
        QVERIFY(port1 != port2);
        hold1.close();

        // New tunnel: secret failure must not write a JSON file, and retry creates only one tunnel.
        Tunnel tunnel = make(true, {QString::number(port1)});
        tunnel.password = tunnel.environment = true;
        QString error;
        secrets_->failWrite = true;
        QVERIFY(!tunnels_->save(tunnel, u"pass1"_s, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(tunnel.id.isEmpty());
        QVERIFY(tunnels_->store().tunnels().isEmpty());
        QVERIFY(QDir(directory_->filePath(u"user/tunnels"_s)).entryList({u"*.json"_s}, QDir::Files).isEmpty());

        secrets_->failWrite = false;
        QVERIFY2(tunnels_->save(tunnel, u"pass1"_s, &error), qPrintable(error));
        QCOMPARE(tunnels_->store().tunnels().size(), 1);
        QCOMPARE(tunnels_->existingPassword(tunnel.id, &error), u"pass1"_s);

        // Existing stopped tunnel: secret failure leaves disk file and saved bytes untouched so retry succeeds.
        const QString filePath = directory_->filePath(u"user/tunnels/%1.json"_s.arg(tunnel.id));
        QFile beforeFile(filePath);
        QVERIFY(beforeFile.open(QIODevice::ReadOnly));
        const QByteArray bytesBefore = beforeFile.readAll();
        beforeFile.close();

        Tunnel edited = tunnel;
        edited.name = u"Renamed"_s;
        secrets_->failWrite = true;
        QVERIFY(!tunnels_->save(edited, u"pass2"_s, &error));
        QVERIFY(!error.isEmpty());
        QFile afterFile(filePath);
        QVERIFY(afterFile.open(QIODevice::ReadOnly));
        QCOMPARE(afterFile.readAll(), bytesBefore);
        afterFile.close();
        QCOMPARE(tunnels_->store().tunnels()[tunnel.id].name, u"One"_s);
        QCOMPARE(tunnels_->existingPassword(tunnel.id, &error), u"pass1"_s);

        secrets_->failWrite = false;
        QVERIFY2(tunnels_->save(edited, u"pass2"_s, &error), qPrintable(error));
        QCOMPARE(tunnels_->store().tunnels()[edited.id].name, u"Renamed"_s);
        QCOMPARE(tunnels_->existingPassword(edited.id, &error), u"pass2"_s);

        // Running tunnel: secret failure leaves the live tunnel running on port1 with pass2, un-restarted.
        tunnels_->start(edited.id);
        QTRY_COMPARE(tunnels_->state(edited.id).step, Step::Open);
        QVERIFY(tunnels_->environment(edited.server).contains(u"http_proxy=http://muxora:pass2@127.0.0.1:%1"_s.arg(port1)));
        QVERIFY(!QTcpServer().listen(QHostAddress::LocalHost, port1));

        hold2.close();
        Tunnel moved = edited;
        moved.forward.port = port2;
        secrets_->failWrite = true;
        QVERIFY(!tunnels_->save(moved, u"pass3"_s, &error));
        QCOMPARE(tunnels_->state(edited.id).step, Step::Open);
        QCOMPARE(tunnels_->store().tunnels()[edited.id].forward.port, int(port1));
        QVERIFY(tunnels_->environment(edited.server).contains(u"http_proxy=http://muxora:pass2@127.0.0.1:%1"_s.arg(port1)));
        QVERIFY(!QTcpServer().listen(QHostAddress::LocalHost, port1));

        secrets_->failWrite = false;
        QVERIFY2(tunnels_->save(moved, u"pass3"_s, &error), qPrintable(error));
        QTRY_COMPARE(tunnels_->state(moved.id).step, Step::Open);
        QTRY_VERIFY(tunnels_->environment(moved.server).contains(u"http_proxy=http://muxora:pass3@127.0.0.1:%1"_s.arg(port2)));
        QTRY_VERIFY(QTcpServer().listen(QHostAddress::LocalHost, port1));
    }

    // Prevents external edits or deletions discovered during save() from leaving
    // a running tunnel out of sync with the reloaded store.
    void externalChangeDetectedDuringSaveSyncsRunningTunnel()
    {
        QTcpServer hold1, hold2;
        QVERIFY(hold1.listen(QHostAddress::LocalHost));
        QVERIFY(hold2.listen(QHostAddress::LocalHost));
        const quint16 port1 = hold1.serverPort();
        const quint16 port2 = hold2.serverPort();
        QVERIFY(port1 != port2);
        hold1.close();

        Tunnel tunnel = make(true, {QString::number(port1)});
        tunnel.password = tunnel.environment = true;
        QString error;
        QVERIFY2(tunnels_->save(tunnel, u"firstPass"_s, &error), qPrintable(error));
        tunnels_->start(tunnel.id);
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Open);
        QVERIFY(!QTcpServer().listen(QHostAddress::LocalHost, port1));

        // External file rewrite to port2 discovered inside save() before the directory watcher runs.
        hold2.close();
        write(tunnel.id, "{\"name\": \"External\", \"server\": \"box\", \"type\": \"remote\", \"listen\": \""
            + QByteArray::number(port2) + "\", \"password\": true, \"environment\": true}");
        Tunnel stale = tunnel;
        stale.name = u"Stale"_s;
        QVERIFY(!tunnels_->save(stale, u"stalePass"_s, &error));
        QCOMPARE(tunnels_->existingPassword(tunnel.id, &error), u"firstPass"_s);
        QCOMPARE(tunnels_->store().tunnels()[tunnel.id].forward.port, int(port2));
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Open);
        QTRY_VERIFY(tunnels_->environment(tunnel.server).contains(u"http_proxy=http://muxora:firstPass@127.0.0.1:%1"_s.arg(port2)));
        QTRY_VERIFY(QTcpServer().listen(QHostAddress::LocalHost, port1));

        // External file deletion discovered inside save() stops the running tunnel and frees port2.
        Tunnel current = tunnels_->store().tunnels()[tunnel.id];
        QVERIFY(QFile::remove(directory_->filePath(u"user/tunnels/%1.json"_s.arg(tunnel.id))));
        current.name = u"AfterDelete"_s;
        QVERIFY(!tunnels_->save(current, u"otherPass"_s, &error));
        QVERIFY(tunnels_->store().tunnels().isEmpty());
        QTRY_COMPARE(tunnels_->state(tunnel.id).step, Step::Stopped);
        QTRY_VERIFY(QTcpServer().listen(QHostAddress::LocalHost, port2));
    }

private:
    static Tunnel make(bool atServer, const QStringList& words)
    {
        Tunnel tunnel{.name = u"One"_s, .server = u"box"_s, .atServer = atServer, .forward = *SshForward::parse(words)};
        tunnel.forward.route.toThisComputer = tunnel.isProxy() && !atServer;
        return tunnel;
    }
    Tunnel saved(Tunnel tunnel)
    {
        QString error;
        if (!tunnels_->store().save(tunnel, &error))
            QTest::qFail(qPrintable(error), __FILE__, __LINE__);
        return tunnel;
    }
    void write(const QString& id, const QByteArray& text) const
    {
        QFile file(directory_->filePath(u"user/tunnels/%1.json"_s.arg(id)));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text);
    }
    void configure(int port) const
    {
        QFile file(directory_->filePath(u"config"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("IdentityAgent none\nStrictHostKeyChecking no\nHost box\n  HostName 127.0.0.1\n  Port " + QByteArray::number(port) + "\n");
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
    Secrets* secrets_ = nullptr;
    std::unique_ptr<Tunnels> tunnels_;
    QString password_;
    int retries_ = 0;
};

QTEST_GUILESS_MAIN(TunnelsTest)
#include "tunnels_test.moc"
