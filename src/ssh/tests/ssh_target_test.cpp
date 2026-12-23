// SPDX-License-Identifier: MIT
#include "ssh/ssh_target.hpp"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

class SshTargetTest : public QObject {
    Q_OBJECT

private slots:
    void parses_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("user");
        QTest::addColumn<QString>("host");
        QTest::addColumn<int>("port");
        QTest::newRow("name") << u"web-1"_s << u""_s << u"web-1"_s << 0;
        QTest::newRow("all") << u"root@example.com:2222"_s << u"root"_s << u"example.com"_s << 2222;
        QTest::newRow("spaces around") << u"  a@b "_s << u"a"_s << u"b"_s << 0;
        QTest::newRow("domain user") << u"me@corp@host"_s << u"me@corp"_s << u"host"_s << 0;
        QTest::newRow("IPv6") << u"fe80::1"_s << u""_s << u"fe80::1"_s << 0;
        QTest::newRow("IPv6 with port") << u"a@[2001:db8::2]:22"_s << u"a"_s << u"2001:db8::2"_s << 22;
    }
    void parses()
    {
        QFETCH(QString, text);
        const auto target = SshTarget::parse(text);
        QVERIFY(target);
        QTEST(target->user, "user");
        QTEST(target->host, "host");
        QTEST(target->port, "port");
        QCOMPARE(target->text(), text.trimmed());
    }

    void rejects_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("empty") << u""_s;
        QTest::newRow("no host") << u"root@"_s;
        QTest::newRow("port out of range") << u"a:70000"_s;
        QTest::newRow("port not a number") << u"a:b"_s;
        QTest::newRow("a password") << u"alice:secret@host"_s;
        QTest::newRow("two words") << u"a b"_s;
        QTest::newRow("an option") << u"-oProxyCommand=calc"_s;
        QTest::newRow("an option as user") << u"-l@host"_s;
    }
    void rejects()
    {
        QFETCH(QString, text);
        QVERIFY(!SshTarget::parse(text));
    }
};

QTEST_GUILESS_MAIN(SshTargetTest)
#include "ssh_target_test.moc"
