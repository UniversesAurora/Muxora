// SPDX-License-Identifier: MIT
#include "ssh/proxy_conversation.hpp"
#include "ssh/ssh_forward.hpp"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

using State = ProxyConversation::State;
using Result = ProxyConversation::Result;

class SshForwardTest : public QObject {
    Q_OBJECT

private slots:
    void readsWhatTheConfigurationSays_data()
    {
        QTest::addColumn<QStringList>("words");
        QTest::addColumn<QString>("address");
        QTest::addColumn<int>("port");
        QTest::addColumn<QString>("host");
        QTest::addColumn<int>("hostPort");
        QTest::newRow("a port") << QStringList{u"8080"_s, u"web:80"_s} << QString() << 8080 << u"web"_s << 80;
        QTest::newRow("this computer") << QStringList{u"localhost:8080"_s, u"web:80"_s} << u"localhost"_s << 8080 << u"web"_s << 80;
        QTest::newRow("everyone") << QStringList{u"*:8080"_s, u"web:80"_s} << u"*"_s << 8080 << u"web"_s << 80;
        QTest::newRow("everyone, by nothing") << QStringList{u":8080"_s, u"web:80"_s} << u"*"_s << 8080 << u"web"_s << 80;
        QTest::newRow("IPv6") << QStringList{u"[::1]:8080"_s, u"[fe80::1]:80"_s} << u"::1"_s << 8080 << u"fe80::1"_s << 80;
        QTest::newRow("wherever") << QStringList{u"10.0.0.1:1080"_s} << u"10.0.0.1"_s << 1080 << QString() << 0;
    }
    void readsWhatTheConfigurationSays()
    {
        QFETCH(QStringList, words);
        const auto forward = SshForward::parse(words);
        QVERIFY(forward);
        QTEST(forward->address, "address");
        QTEST(forward->port, "port");
        QTEST(forward->route.host, "host");
        QTEST(forward->route.port, "hostPort");
    }

    void refusesWhatIsNoPort_data()
    {
        QTest::addColumn<QStringList>("words");
        QTest::newRow("too high") << QStringList{u"65536"_s, u"web:80"_s};
        QTest::newRow("too high, there") << QStringList{u"8080"_s, u"web:65536"_s};
        QTest::newRow("a file") << QStringList{u"/run/socket"_s, u"web:80"_s};
        QTest::newRow("to a file") << QStringList{u"8080"_s, u"/run/socket"_s};
        QTest::newRow("nothing") << QStringList();
    }
    void refusesWhatIsNoPort()
    {
        QFETCH(QStringList, words);
        QVERIFY(!SshForward::parse(words));
    }

    // What clients send, by the documents of each protocol; what follows the
    // question belongs to the client.
    void understandsClients_data()
    {
        QTest::addColumn<QByteArray>("password");
        QTest::addColumn<QByteArray>("input");
        QTest::addColumn<QString>("host");
        QTest::addColumn<QByteArray>("before"); // What it is told before it has asked.
        QTest::addColumn<QByteArray>("good");
        QTest::addColumn<QByteArray>("rest");
        const QByteArray fine5 = QByteArray::fromHex("05000001000000000000");
        const QByteArray fine4 = QByteArray::fromHex("005a000000000000");
        const QByteArray no;
        QTest::newRow("SOCKS 5, a name") << no << QByteArray::fromHex("050100" "050100030377656201bb") + "data" << u"web"_s
                                         << QByteArray::fromHex("0500") << fine5 << QByteArray("data");
        QTest::newRow("SOCKS 5, IPv4") << no << QByteArray::fromHex("05020002" "050100010a00000201bb") + "data" << u"10.0.0.2"_s
                                       << QByteArray::fromHex("0500") << fine5 << QByteArray("data");
        QTest::newRow("SOCKS 5, IPv6") << no << QByteArray::fromHex("050100" "05010004fe80000000000000000000000000000101bb")
                                       << u"fe80::1"_s << QByteArray::fromHex("0500") << fine5 << no;
        QTest::newRow("SOCKS 5, a password") << QByteArray("key")
                                             << QByteArray::fromHex("05020002" "01026d65036b6579" "050100030377656201bb") + "data"
                                             << u"web"_s << QByteArray::fromHex("05020100") << fine5 << QByteArray("data");
        QTest::newRow("SOCKS 4") << no << QByteArray::fromHex("040101bb0a00000275736572" "00") + "data" << u"10.0.0.2"_s << no
                                 << fine4 << QByteArray("data");
        QTest::newRow("SOCKS 4a") << no << QByteArray::fromHex("040101bb0000000100" "77656200") + "data" << u"web"_s << no
                                  << fine4 << QByteArray("data");
        const QByteArray tunnel("HTTP/1.1 200 Connection established\r\n\r\n");
        QTest::newRow("a tunnel") << no << QByteArray("CONNECT web:443 HTTP/1.1\r\nHost: web:443\r\n\r\ndata") << u"web"_s << no
                                  << tunnel << QByteArray("data");
        QTest::newRow("a tunnel, IPv6") << no << QByteArray("CONNECT [fe80::1]:443 HTTP/1.1\r\n\r\n") << u"fe80::1"_s << no
                                        << tunnel << no;
        QTest::newRow("a tunnel, a password") // "me:key"
            << QByteArray("key") << QByteArray("CONNECT web:443 HTTP/1.1\r\nproxy-authorization: basic bWU6a2V5\r\n\r\n")
            << u"web"_s << no << tunnel << no;
        QTest::newRow("a request")
            << no
            << QByteArray("POST http://web:443/a?b HTTP/1.1\r\nHost: web:443\r\nProxy-Connection: keep-alive\r\n"
                          "Connection: keep-alive\r\nContent-Length: 4\r\n\r\ndata")
            << u"web"_s << no << no
            << QByteArray("POST /a?b HTTP/1.1\r\nHost: web:443\r\nContent-Length: 4\r\nConnection: close\r\n\r\ndata");
        QTest::newRow("a request, no path") << no << QByteArray("GET http://web:443?b HTTP/1.1\r\nHost: other\r\n\r\n") << u"web"_s << no << no
                                            << QByteArray("GET /?b HTTP/1.1\r\nHost: web:443\r\nConnection: close\r\n\r\n");
    }
    void understandsClients()
    {
        QFETCH(QByteArray, password);
        QFETCH(QByteArray, input);
        for (const bool slowly : {false, true}) {
            ProxyConversation conversation("me", password);
            QByteArray waiting, answers;
            for (qsizetype at = 0; at < input.size(); at += slowly ? 1 : input.size()) {
                waiting += slowly ? input.sliced(at, 1) : input;
                if (conversation.state() == State::Listening)
                    answers += conversation.take(waiting);
            }
            QCOMPARE(conversation.state(), State::Asked);
            QTEST(conversation.host(), "host");
            QCOMPARE(conversation.port(), 443);
            QTEST(waiting, "rest");
            QTEST(answers, "before");
            QTEST(conversation.answer(Result::Connected), "good");
        }
    }

    void refusesOtherClients_data()
    {
        QTest::addColumn<QByteArray>("password");
        QTest::addColumn<QByteArray>("input");
        QTest::addColumn<QByteArray>("answer"); // How it begins.
        const QByteArray key("key");
        const QByteArray no;
        QTest::newRow("another protocol") << no << QByteArray::fromHex("160301") << no;
        QTest::newRow("listening") << no << QByteArray::fromHex("040201bb0a00000200") << QByteArray::fromHex("005b");
        QTest::newRow("no end, SOCKS") << no << QByteArray::fromHex("040101bb0a000002") + QByteArray(5000, 'x') << no;
        QTest::newRow("no end, HTTP") << no << "GET http://web/" + QByteArray(100'000, 'x') << no;
        QTest::newRow("a request to itself") << no << QByteArray("GET / HTTP/1.1\r\n\r\n") << QByteArray("HTTP/1.1 400 ");
        QTest::newRow("SOCKS 5, no password") << key << QByteArray::fromHex("050100") << QByteArray::fromHex("05ff");
        QTest::newRow("SOCKS 5, a wrong one") << key << QByteArray::fromHex("050102" "01026d65036b6578") << QByteArray::fromHex("05020101");
        QTest::newRow("SOCKS 4, which has none") << key << QByteArray::fromHex("040101bb0a00000200") << QByteArray::fromHex("005b");
        QTest::newRow("HTTP, no password") << key << QByteArray("CONNECT web:443 HTTP/1.1\r\n\r\n") << QByteArray("HTTP/1.1 407 ");
        QTest::newRow("HTTP, a wrong one") << key << QByteArray("GET http://web/ HTTP/1.1\r\nProxy-Authorization: Basic bWU6a2V4\r\n\r\n")
                                           << QByteArray("HTTP/1.1 407 ");
    }
    void refusesOtherClients()
    {
        QFETCH(QByteArray, password);
        QFETCH(QByteArray, input);
        QFETCH(QByteArray, answer);
        ProxyConversation conversation("me", password);
        const QByteArray answered = conversation.take(input);
        QCOMPARE(conversation.state(), State::Failed);
        QCOMPARE(answered.first(std::min(answer.size(), answered.size())), answer);
        QCOMPARE(answered.isEmpty(), answer.isEmpty());
    }
};

QTEST_GUILESS_MAIN(SshForwardTest)
#include "ssh_forward_test.moc"
