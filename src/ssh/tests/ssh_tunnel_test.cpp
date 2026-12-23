// SPDX-License-Identifier: MIT
#include "ssh/ssh_tunnel.hpp"
#include "ssh_test_server.hpp"

#include <QFile>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

class SshTunnelTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QFile config(directory_->filePath(u"config"_s));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write("IdentityAgent none\nStrictHostKeyChecking no\nServerAliveInterval 1\nRekeyLimit 1M\n"); // The user's keys are not for tests.
        config.close();
        server_ = std::make_unique<SshTestServer>(directory_->filePath(u"host_key"_s), SshTestServer::Accepts{"secret"});
        echo_ = std::make_unique<QTcpServer>();
        QVERIFY(echo_->listen(QHostAddress::LocalHost));
        connect(echo_.get(), &QTcpServer::newConnection, echo_.get(), [this] {
            ++reached_;
            QTcpSocket* socket = echo_->nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] { socket->write(socket->readAll()); });
        });
        reached_ = 0;
        opened_ = false;
        ended_.reset();
    }
    void cleanup()
    {
        tunnel_.reset();
        server_.reset();
    }

    void worksWithoutATerminal_data()
    {
        QTest::addColumn<bool>("atServer");
        QTest::newRow("local") << false;
        QTest::newRow("remote") << true;
    }
    void worksWithoutATerminal()
    {
        QFETCH(bool, atServer);
        SshForward forward = toEcho();
        open(forward, atServer);
        QTRY_VERIFY(opened_);
        QTcpSocket socket;
        socket.setProxy(QNetworkProxy::NoProxy);
        socket.connectToHost(u"127.0.0.1"_s, forward.port);
        socket.write("hello");
        QTRY_COMPARE(socket.bytesAvailable(), 5);
        QCOMPARE(tunnel_->traffic().connections, 1);
        QCOMPARE(tunnel_->traffic().toServer, 5);
        QCOMPARE(tunnel_->traffic().fromServer, 5);
        socket.disconnectFromHost();
        QTRY_COMPARE(tunnel_->traffic().connections, 0);
    }

    // Also while new keys are agreed on, when nothing can be sent.
    void losesNothing_data() { worksWithoutATerminal_data(); }
    void losesNothing()
    {
        QFETCH(bool, atServer);
        const SshForward forward = toEcho();
        open(forward, atServer);
        QTRY_VERIFY(opened_);
        QByteArray much;
        for (int i = 0; much.size() < 5'000'000; ++i)
            much += QByteArray::number(i) + ' ';
        QTcpSocket socket;
        socket.setProxy(QNetworkProxy::NoProxy);
        socket.connectToHost(u"127.0.0.1"_s, forward.port);
        socket.write(much);
        QTRY_COMPARE_WITH_TIMEOUT(socket.bytesAvailable(), much.size(), 30'000);
        QVERIFY(socket.readAll() == much);
    }

    // An answer that is still to come belongs to another question.
    void listensWhileTheConnectionIsChecked()
    {
        open(toEcho(), true);
        QTRY_VERIFY(opened_);
        const auto stays = std::move(tunnel_);
        opened_ = false;
        const int before = server_->checks();
        QTRY_VERIFY(server_->checks() > before);
        const SshForward forward = toEcho();
        open(forward, true);
        QTRY_VERIFY(opened_ || ended_);
        QVERIFY(!ended_);
        QTcpSocket socket;
        socket.setProxy(QNetworkProxy::NoProxy);
        socket.connectToHost(u"127.0.0.1"_s, forward.port);
        socket.write("hello");
        QTRY_COMPARE(socket.bytesAvailable(), 5);
    }

    // The connection stays for the other one.
    void stopsWithItsClients_data() { worksWithoutATerminal_data(); }
    void stopsWithItsClients()
    {
        QFETCH(bool, atServer);
        const SshForward other = toEcho();
        open(other, false);
        QTRY_VERIFY(opened_);
        const auto stays = std::move(tunnel_);
        opened_ = false;
        const SshForward forward = toEcho();
        open(forward, atServer);
        QTRY_VERIFY(opened_);
        QCOMPARE(server_->logins(), 1);
        QTcpSocket socket;
        socket.setProxy(QNetworkProxy::NoProxy);
        socket.connectToHost(u"127.0.0.1"_s, forward.port);
        QTRY_COMPARE(tunnel_->traffic().connections, 1);
        tunnel_.reset();
        QTRY_COMPARE(socket.state(), QAbstractSocket::UnconnectedState);
        QTRY_VERIFY(QTcpServer().listen(QHostAddress::LocalHost, quint16(forward.port)));
        QCOMPARE(server_->connections(), 1);
    }

    void lendsTheNetwork_data()
    {
        QTest::addColumn<QNetworkProxy::ProxyType>("type");
        QTest::addColumn<QString>("password");
        QTest::addColumn<bool>("toThisComputer");
        QTest::addColumn<bool>("works");
        QTest::newRow("HTTP") << QNetworkProxy::HttpProxy << u"key"_s << true << true;
        QTest::newRow("SOCKS") << QNetworkProxy::Socks5Proxy << u"key"_s << true << true;
        QTest::newRow("a wrong password") << QNetworkProxy::Socks5Proxy << u"no"_s << true << false;
        QTest::newRow("not to this computer") << QNetworkProxy::HttpProxy << u"key"_s << false << false;
    }
    void lendsTheNetwork()
    {
        QFETCH(QNetworkProxy::ProxyType, type);
        QFETCH(QString, password);
        QFETCH(bool, works);
        SshForward forward;
        forward.port = freePort();
        forward.route.user = "me";
        forward.route.password = "key";
        QFETCH(bool, toThisComputer);
        forward.route.toThisComputer = toThisComputer;
        open(forward, true);
        QTRY_VERIFY(opened_);
        QTcpSocket socket;
        socket.setProxy(QNetworkProxy(type, u"127.0.0.1"_s, quint16(forward.port), u"me"_s, password));
        socket.connectToHost(u"localhost"_s, echo_->serverPort());
        socket.write("hello");
        QTRY_VERIFY(socket.bytesAvailable() == 5 || socket.error() != QAbstractSocket::UnknownSocketError);
        QCOMPARE(socket.bytesAvailable() == 5, works);
        QCOMPARE(reached_ > 0, works);
    }

    void tellsWhenAPortIsTaken_data() { worksWithoutATerminal_data(); }
    void tellsWhenAPortIsTaken()
    {
        QFETCH(bool, atServer);
        SshForward forward = toEcho();
        forward.port = echo_->serverPort();
        open(forward, atServer);
        QTRY_VERIFY(ended_);
        QVERIFY2(ended_->text.contains(QString::number(forward.port)), qPrintable(ended_->text));
        QVERIFY(!ended_->network); // Another try would not help.
        QVERIFY(!opened_);
        QTRY_COMPARE(server_->connections(), 0);
    }

    void tellsWhenTheServerIsLost()
    {
        open(toEcho(), true);
        QTRY_VERIFY(opened_);
        server_.reset();
        QTRY_VERIFY(ended_);
        QVERIFY(ended_->network);
    }

private:
    static quint16 freePort()
    {
        QTcpServer server;
        server.listen(QHostAddress::LocalHost);
        return server.serverPort();
    }
    SshForward toEcho() const
    {
        SshForward forward;
        forward.port = freePort();
        forward.route.host = u"127.0.0.1"_s;
        forward.route.port = echo_->serverPort();
        return forward;
    }
    void open(const SshForward& forward, bool atServer)
    {
        SshTarget target;
        target.host = u"127.0.0.1"_s;
        target.port = server_->port();
        target.directory = directory_->path();
        const auto here = [this](auto call) { QMetaObject::invokeMethod(this, call); };
        tunnel_ = std::make_unique<SshTunnel>(
            target, forward, atServer, [](const SshQuestion&, const auto& reply) { reply(QStringList{u"secret"_s}); },
            SshTunnel::Callbacks{{}, [this, here] { here([this] { opened_ = true; }); },
                                 [this, here](const SshError& error) { here([this, error] { ended_ = error; }); }});
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
    std::unique_ptr<QTcpServer> echo_;
    std::unique_ptr<SshTunnel> tunnel_;
    int reached_ = 0; // Connections to the echo.
    bool opened_ = false;
    std::optional<SshError> ended_;
};

QTEST_GUILESS_MAIN(SshTunnelTest)
#include "ssh_tunnel_test.moc"
