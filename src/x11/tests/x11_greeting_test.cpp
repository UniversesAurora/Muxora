// SPDX-License-Identifier: MIT
#include "x11/x11_greeting.hpp"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora::x11_greeting;

class X11GreetingTest : public QObject {
    Q_OBJECT

private slots:
    void letsInWhoNamesTheCookie_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<Check>("expected");
        const QByteArray header = QByteArray::fromHex("6c000b000000120010000000");
        const QByteArray name = QByteArray(protocol) + QByteArray(2, '\0');
        QTest::newRow("little endian") << header + name + cookie_ << Check::Right;
        QTest::newRow("big endian") << QByteArray::fromHex("4200000b0000001200100000") + name + cookie_ << Check::Right;
        QTest::newRow("with what follows") << header + name + cookie_ + "more" << Check::Right;
        QTest::newRow("nothing yet") << QByteArray() << Check::Incomplete;
        QTest::newRow("part of the header") << header.first(11) << Check::Incomplete;
        QTest::newRow("part of the cookie") << header + name + cookie_.first(15) << Check::Incomplete;
        QTest::newRow("other cookie") << header + name + QByteArray(16, 'x') << Check::Wrong;
        QTest::newRow("no cookie") << QByteArray::fromHex("6c000b000000000000000000") << Check::Wrong;
        QTest::newRow("short cookie") << QByteArray::fromHex("6c000b000000120004000000") + name + cookie_.first(4) << Check::Wrong;
        QTest::newRow("much to come") << QByteArray::fromHex("6c000b000000ffffffff0000") << Check::Wrong;
        QTest::newRow("other name") << header + "XDM-AUTHORIZATION-" + QByteArray(2, '\0') + cookie_ << Check::Wrong;
        QTest::newRow("something else") << QByteArray("GET / HTTP/1.1") << Check::Wrong;
    }
    void letsInWhoNamesTheCookie()
    {
        QFETCH(QByteArray, bytes);
        QTEST(check(bytes, cookie_), "expected");
    }

    void namesAnotherCookie()
    {
        const QByteArray header = QByteArray::fromHex("6c000b000000120010000000");
        const QByteArray name = QByteArray(protocol) + QByteArray(2, '\0');
        const QByteArray other(16, 'x');
        QCOMPARE(withCookie(header + name + cookie_ + "more", other), header + name + other + "more");
        QCOMPARE(withCookie(header + name + cookie_ + "more", {}), QByteArray::fromHex("6c000b000000000000000000") + "more");
    }

    // As the X protocol has it: no, the length, the version, and the length
    // again in units of four bytes.
    void tellsWhyNot()
    {
        QCOMPARE(refusal(QByteArray::fromHex("4200000b0000001200100000"), u"never"_s), QByteArray::fromHex("0005000b00000002") + "never" + QByteArray(3, '\0'));
        const QByteArray cut = refusal(QByteArray::fromHex("6c000b000000120010000000"), QString(300, u'x'));
        QCOMPARE(cut.size(), 8 + 256);
        QCOMPARE(uchar(cut.at(1)), 255);
    }

private:
    const QByteArray cookie_ = QByteArray::fromHex("00112233445566778899aabbccddeeff");
};

QTEST_GUILESS_MAIN(X11GreetingTest)
#include "x11_greeting_test.moc"
