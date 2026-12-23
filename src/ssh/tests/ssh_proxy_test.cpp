// SPDX-License-Identifier: MIT
#include "ssh/ssh_connections.hpp"
#include "ssh/ssh_proxy.hpp"
#include "ssh/ssh_tunnel.hpp"
#include "ssh_test_server.hpp"

#include <QFile>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <thread>

#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

// Passes on what it reads to a port of this computer, and back, like nc.
int beNetcat(int port)
{
#ifdef Q_OS_WIN
    _setmode(0, _O_BINARY);
    _setmode(1, _O_BINARY);
#endif
    QString error;
    const Socket socket = connectTcp(u"127.0.0.1"_s, port, {}, {}, &error);
    std::thread([&socket] {
        char bytes[4096];
        for (int count; (count = int(read(0, bytes, sizeof(bytes)))) > 0;) {
            for (int at = 0; at < count;)
                at += writeSocket(socket.get(), bytes + at, count - at).bytes;
        }
        std::_Exit(0);
    }).detach();
    char bytes[4096];
    for (;;) {
        const Moved moved = readSocket(socket.get(), bytes, sizeof(bytes));
        if (moved.over)
            std::_Exit(0);
        if (moved.bytes > 0)
            (void)!write(1, bytes, unsigned(moved.bytes));
        else
            waitForSocket(socket.get(), false, 100);
    }
}

} // namespace

class SshProxyTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        server_ = std::make_unique<SshTestServer>(directory_->filePath(u"host_key"_s), SshTestServer::Accepts{"secret"});
        answers_ = {u"secret"_s};
    }

    void runsACommandForTheNetwork()
    {
        // In quotes, as the path may have spaces.
        configure("Host far\n  Port " + QByteArray::number(server_->port()) + "\n  ProxyCommand \""
                  + QCoreApplication::applicationFilePath().toUtf8() + "\" --netcat \"%p\"\n");
        SshError error;
        {
            const auto connection = open(u"far"_s, {}, &error);
            QVERIFY2(connection, qPrintable(error.text));
            QCOMPARE(server_->logins(), 1);
        }
        QTRY_COMPARE(server_->connections(), 0);
    }

    void tellsWhyACommandFailed()
    {
        configure("Host far\n  ProxyCommand echo the reason is %h 1>&2\n");
        SshError error;
        QVERIFY(!open(u"far"_s, {}, &error));
        QVERIFY2(error.text.contains(u"the reason is far"_s), qPrintable(error.text));
        QVERIFY(error.network);
    }

    void goesThroughAProxy_data()
    {
        QTest::addColumn<QString>("proxy");
        QTest::addColumn<QByteArray>("password");
        QTest::addColumn<bool>("works");
        for (const auto& kind : {u"socks4"_s, u"socks5"_s, u"http"_s})
            QTest::newRow(qPrintable(kind)) << kind + u"://127.0.0.1:"_s << QByteArray() << true;
        QTest::newRow("socks5, a password") << u"socks5://muxora@127.0.0.1:"_s << QByteArray("key") << true;
        QTest::newRow("http, a password") << u"http://muxora@127.0.0.1:"_s << QByteArray("key") << true;
        QTest::newRow("socks5, a wrong one") << u"socks5://muxora@127.0.0.1:"_s << QByteArray("other") << false;
        QTest::newRow("http, a wrong one") << u"http://muxora@127.0.0.1:"_s << QByteArray("other") << false;
    }
    void goesThroughAProxy()
    {
        QFETCH(QString, proxy);
        QFETCH(QByteArray, password);
        QFETCH(bool, works);
        configure("Host localhost\n  Port " + QByteArray::number(server_->port()) + "\n");
        QTcpServer free;
        QVERIFY(free.listen(QHostAddress::LocalHost));
        SshForward forward;
        forward.port = free.serverPort();
        forward.route.user = "muxora";
        forward.route.password = password;
        free.close();
        SshTestServer lends(directory_->filePath(u"lends_key"_s), {"secret"});
        SshTarget target = named(u"127.0.0.1"_s);
        target.port = lends.port();
        std::atomic<bool> opened = false;
        const SshTunnel tunnel(target, forward, false, asker(), {{}, [&] { opened = true; }, {}});
        QTRY_VERIFY(opened);

        if (!password.isEmpty())
            answers_.prepend(u"key"_s);
        SshError error;
        const auto connection = open(u"localhost"_s, proxy + QString::number(forward.port), &error);
        QCOMPARE(connection != nullptr, works);
        QCOMPARE(lends.forwards(), works ? 1 : 0);
        QCOMPARE(error.text.isEmpty(), works);
    }

    // As others write their answers; what follows belongs to the server.
    void understandsProxies_data()
    {
        QTest::addColumn<QString>("proxy");
        QTest::addColumn<QByteArray>("answer");
        QTest::addColumn<bool>("works");
        QTest::newRow("socks5, a name") << u"socks5"_s << QByteArray::fromHex("0500" "05000003036162630016") + "SSH" << true;
        QTest::newRow("socks5, IPv6") << u"socks5"_s
                                      << QByteArray::fromHex("0500" "05000004" "00000000000000000000000000000001" "0016") + "SSH" << true;
        QTest::newRow("socks5, not allowed") << u"socks5"_s << QByteArray::fromHex("0500" "05020001000000000000") << false;
        QTest::newRow("socks5, a login") << u"socks5"_s << QByteArray::fromHex("05ff") << false;
        QTest::newRow("http, with headers") << u"http"_s << QByteArray("HTTP/1.0 200 OK\r\nVia: x\r\n\r\nSSH") << true;
        QTest::newRow("http, refused") << u"http"_s << QByteArray("HTTP/1.1 403 Forbidden\r\n\r\n") << false;
        QTest::newRow("another server") << u"http"_s << QByteArray("SSH-2.0-OpenSSH\r\n\r\n") << false;
    }
    void understandsProxies()
    {
        QFETCH(QString, proxy);
        QFETCH(QByteArray, answer);
        QFETCH(bool, works);
        auto [ours, theirs] = socketPair();
        QCOMPARE(writeSocket(theirs.get(), answer.constData(), int(answer.size())).bytes, int(answer.size()));
        endWriting(theirs.get());
        QString error;
        QCOMPARE(SshProxy::parse(proxy + u"://a:1"_s)->enter(ours.get(), {}, u"web"_s, 22, 5, {}, &error), works);
        QCOMPARE(error.isEmpty(), works);
        if (works) {
            char rest[10];
            QCOMPARE(QByteArray(rest, readSocket(ours.get(), rest, sizeof(rest)).bytes), QByteArray("SSH"));
        }
    }

    void refusesOtherAddresses_data()
    {
        QTest::addColumn<QString>("text");
        for (const char* text : {"", "socks5://a", "ftp://a:1", "socks5://me:key@a:1", "a:1", "http://a:1/b"})
            QTest::newRow(*text ? text : "nothing") << QString::fromLatin1(text);
    }
    void refusesOtherAddresses()
    {
        QFETCH(QString, text);
        QVERIFY(!SshProxy::parse(text));
    }

private:
    void configure(const QByteArray& text) const
    {
        QFile file(directory_->filePath(u"config"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("IdentityAgent none\nStrictHostKeyChecking no\n" + text); // The user's keys are not for tests.
    }
    SshTarget named(const QString& host) const
    {
        SshTarget target;
        target.host = host;
        target.directory = directory_->path();
        return target;
    }
    SshAsk asker()
    {
        return [this](const SshQuestion&, const auto& reply) {
            reply(QStringList{answers_.size() > 1 ? answers_.takeFirst() : answers_.first()});
        };
    }
    std::shared_ptr<SshConnection> open(const QString& host, const QString& proxy, SshError* error)
    {
        SshTarget target = named(host);
        target.proxy = proxy;
        SshConnection::Login login;
        login.ask = asker();
        login.progress = login.notice = [](const QString&) {};
        return ssh_connections::open(target, login, error);
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
    QStringList answers_;
};

int main(int argc, char** argv)
{
    if (argc == 3 && QByteArrayView(argv[1]) == "--netcat")
        return beNetcat(atoi(argv[2]));
    QCoreApplication app(argc, argv);
    SshProxyTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "ssh_proxy_test.moc"
