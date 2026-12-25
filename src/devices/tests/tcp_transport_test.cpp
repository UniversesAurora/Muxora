#include "devices/tcp_transport.hpp"

#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>
#include <mutex>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

// The user's side. The callbacks come on another thread.
class Client {
public:
    explicit Client(int port, bool raw = false)
    {
        TerminalTransport::Callbacks callbacks;
        callbacks.received = [this](QByteArrayView bytes) {
            const std::lock_guard lock(mutex_);
            output_ += bytes;
        };
        callbacks.ended = [this](const TransportEnd& end) {
            const std::lock_guard lock(mutex_);
            end_ = end;
        };
        transport = raw
            ? openRaw({u"127.0.0.1"_s, port}, std::move(callbacks))
            : openTelnet({u"127.0.0.1"_s, port}, "xterm-256color", {80, 24, 8, 16}, std::move(callbacks));
    }

    [[nodiscard]] QByteArray output()
    {
        const std::lock_guard lock(mutex_);
        return output_;
    }
    [[nodiscard]] std::optional<TransportEnd> end()
    {
        const std::lock_guard lock(mutex_);
        return end_;
    }

private:
    std::mutex mutex_;
    QByteArray output_;
    std::optional<TransportEnd> end_;

public:
    std::unique_ptr<TerminalTransport> transport; // Ends before what it calls.
};

} // namespace

class TcpTransportTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        server_ = std::make_unique<QTcpServer>();
        server_->setProxy(QNetworkProxy::NoProxy);
        QVERIFY(server_->listen(QHostAddress::LocalHost));
    }

    void talksToServer()
    {
        Client client(server_->serverPort());
        client.transport->write("early\r");
        QTcpSocket* server = accepted();
        QVERIFY(server);
        QTRY_COMPARE(server->peek(100), QByteArray("early\r\n"));
        server->readAll();
        server->write("\xff\xfb\x01hello"); // It shows what it gets.
        QTRY_VERIFY(client.output().endsWith("hello"));
        client.transport->write("x");
        QTRY_COMPARE(server->peek(100), QByteArray("\xff\xfd\x01x"));
    }

    void leavesEveryByteAsItIsWithoutAProtocol()
    {
        Client client(server_->serverPort(), true);
        QTcpSocket* server = accepted();
        QVERIFY(server);
        const QByteArray fromServer("\xff\xfb\x01\r\0a\xff", 7);
        server->write(fromServer);
        QTRY_COMPARE(client.output(), fromServer);
        client.transport->resize({100, 30, 8, 16});
        const QByteArray typed("b\r\xff\x00" "c", 5);
        const QByteArray data("\r\n\xff", 3);
        QVERIFY(client.transport->write(typed));
        QVERIFY(client.transport->writeData(data));
        QTRY_COMPARE(server->peek(100), typed + data);
    }

    // Devices without flow control lose what comes while they are busy.
    void waitsAfterEachLine()
    {
        Client client(server_->serverPort());
        QTcpSocket* server = accepted();
        QVERIFY(server);
        server->write("\xff\xfb\x01"); // It shows what it gets.
        QTRY_COMPARE(server->peek(100), QByteArray("\xff\xfd\x01"));
        server->readAll();
        QElapsedTimer time;
        time.start();
        client.transport->setText({.linePause = std::chrono::milliseconds(100)});
        client.transport->write("a\rb\rc");
        QTRY_COMPARE(server->peek(100), QByteArray("a\r\0b\r\0c", 7));
        QVERIFY(time.elapsed() >= 180); // Twice, less what timers may be early.
        QTRY_COMPARE(client.transport->waiting(), 0);
    }

    void showsLastOutputBeforeEnd()
    {
        Client client(server_->serverPort());
        QTcpSocket* server = accepted();
        QVERIFY(server);
        const QByteArray much(1024 * 1024, 'x');
        server->write(much + "bye");
        server->disconnectFromHost();
        QTRY_VERIFY(client.end());
        QCOMPARE(client.output().size(), much.size() + 3);
        QVERIFY(!client.end()->failed()); // Logging out is no error.
    }

    void tellsLostConnection()
    {
        Client client(server_->serverPort());
        QTcpSocket* server = accepted();
        QVERIFY(server);
        // The system resets a connection that is closed with something unread.
        server->setReadBufferSize(1);
        client.transport->write("unread\r");
        QTRY_VERIFY(server->bytesAvailable());
        server->abort();
        QTRY_VERIFY(client.end());
        QCOMPARE(client.end()->network, TransportEnd::Network::Lost);
    }

    void tellsUnreachableServer()
    {
        const int port = server_->serverPort();
        server_->close();
        Client client(port);
        QTRY_VERIFY_WITH_TIMEOUT(client.end(), 20000);
        QCOMPARE(client.end()->network, TransportEnd::Network::Unreachable);
        QVERIFY(client.end()->error.contains(u"127.0.0.1"_s));
    }

    void leavesOutputWithServerWhileHeld()
    {
        Client client(server_->serverPort());
        QTcpSocket* server = accepted();
        QVERIFY(server);
        server->write("a");
        QTRY_COMPARE(client.output(), QByteArray("a"));
        client.transport->hold(true);
        server->write(QByteArray(1024 * 1024, 'b'));
        QTest::qWait(100);
        QCOMPARE(client.output(), QByteArray("a"));
        client.transport->hold(false);
        QTRY_COMPARE(client.output().size(), 1024 * 1024 + 1);
    }

    void closes()
    {
        Client client(server_->serverPort());
        QTcpSocket* server = accepted();
        QVERIFY(server);
        client.transport->close();
        QTRY_VERIFY(client.end());
        QTRY_COMPARE(server->state(), QAbstractSocket::UnconnectedState);
    }

private:
    QTcpSocket* accepted()
    {
        const bool waiting = server_->hasPendingConnections() || server_->waitForNewConnection(10000);
        return waiting ? server_->nextPendingConnection() : nullptr;
    }

    std::unique_ptr<QTcpServer> server_;
};

QTEST_GUILESS_MAIN(TcpTransportTest)
#include "tcp_transport_test.moc"
