// SPDX-License-Identifier: MIT
#include "ssh/ssh_forward.hpp"
#include "ssh/ssh_socks.hpp"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

using State = SocksConversation::State;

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
        QTest::newRow("this computer") << QStringList{u"localhost:8080"_s, u"web:80"_s} << QString() << 8080 << u"web"_s << 80;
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
        QTEST(forward->host, "host");
        QTEST(forward->hostPort, "hostPort");
    }

    void refusesWhatIsNoPort_data()
    {
        QTest::addColumn<QStringList>("words");
        QTest::newRow("a file") << QStringList{u"/run/socket"_s, u"web:80"_s};
        QTest::newRow("to a file") << QStringList{u"8080"_s, u"/run/socket"_s};
        QTest::newRow("nothing") << QStringList();
    }
    void refusesWhatIsNoPort()
    {
        QFETCH(QStringList, words);
        QVERIFY(!SshForward::parse(words));
    }

    // What clients send, by the documents of the protocol; what follows the
    // request belongs to the client.
    void understandsSocks_data()
    {
        QTest::addColumn<QByteArray>("input");
        QTest::addColumn<QString>("host");
        QTest::addColumn<QByteArray>("greeting");
        QTest::addColumn<QByteArray>("good");
        const QByteArray fine = QByteArray::fromHex("05000001000000000000");
        QTest::newRow("5, a name") << QByteArray::fromHex("050100" "050100030377656201bb") + "data" << u"web"_s
                                   << QByteArray::fromHex("0500") << fine;
        QTest::newRow("5, IPv4") << QByteArray::fromHex("05020002" "050100010a00000201bb") + "data" << u"10.0.0.2"_s
                                 << QByteArray::fromHex("0500") << fine;
        QTest::newRow("5, IPv6") << QByteArray::fromHex("050100" "05010004fe80000000000000000000000000000101bb") + "data"
                                 << u"fe80::1"_s << QByteArray::fromHex("0500") << fine;
        QTest::newRow("4") << QByteArray::fromHex("040101bb0a00000275736572" "00") + "data" << u"10.0.0.2"_s << QByteArray()
                           << QByteArray::fromHex("005a000000000000");
        QTest::newRow("4a") << QByteArray::fromHex("040101bb0000000100" "77656200") + "data" << u"web"_s << QByteArray()
                            << QByteArray::fromHex("005a000000000000");
    }
    void understandsSocks()
    {
        QFETCH(QByteArray, input);
        QFETCH(QByteArray, greeting);
        for (const bool slowly : {false, true}) {
            SocksConversation conversation;
            QByteArray waiting, answers;
            for (qsizetype at = 0; at < input.size(); at += slowly ? 1 : input.size()) {
                waiting += slowly ? input.sliced(at, 1) : input;
                if (conversation.state() == State::Listening)
                    answers += conversation.take(waiting);
            }
            QCOMPARE(conversation.state(), State::Asked);
            QTEST(conversation.host(), "host");
            QCOMPARE(conversation.port(), 443);
            QCOMPARE(waiting, "data");
            QCOMPARE(answers, greeting);
            QTEST(conversation.answer(true), "good");
        }
    }

    void refusesOtherConversations_data()
    {
        QTest::addColumn<QByteArray>("input");
        QTest::newRow("a browser") << QByteArray("GET / HTTP/1.1\r\n");
        QTest::newRow("only with a password") << QByteArray::fromHex("050102");
        QTest::newRow("listening, 4") << QByteArray::fromHex("040201bb0a00000200");
        QTest::newRow("no end") << QByteArray::fromHex("040101bb0a000002") + QByteArray(5000, 'x');
    }
    void refusesOtherConversations()
    {
        QFETCH(QByteArray, input);
        SocksConversation conversation;
        Q_UNUSED(conversation.take(input));
        QCOMPARE(conversation.state(), State::Failed);
    }
};

QTEST_GUILESS_MAIN(SshForwardTest)
#include "ssh_forward_test.moc"
