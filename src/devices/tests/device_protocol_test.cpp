#include "devices/device_protocol.hpp"

#include <QtTest>

using namespace muxora;

class DeviceProtocolTest : public QObject {
    Q_OBJECT

private slots:
    void showsWhatIsTyped_data()
    {
        QTest::addColumn<QByteArray>("typed");
        QTest::addColumn<QByteArray>("shown");
        QTest::newRow("text") << QByteArray("ab") << QByteArray("ab");
        QTest::newRow("Enter") << QByteArray("a\r") << QByteArray("a\r\n");
        QTest::newRow("Enter as a line feed") << QByteArray("a\n") << QByteArray("a\r\n");
        QTest::newRow("Enter as both") << QByteArray("a\r\nb") << QByteArray("a\r\nb");
        QTest::newRow("arrows") << QByteArray("a\x1b[Ab\x1bOB") << QByteArray("ab");
        QTest::newRow("Ctrl+C") << QByteArray("a\x03") << QByteArray("a");
        // The second byte of this character is that of a letter.
        QTest::newRow("in the encoding of the device") << QByteArray("\x81\x5b" "a") << QByteArray("\x81\x5b" "a");
    }
    void showsWhatIsTyped()
    {
        QFETCH(QByteArray, typed);
        QFETCH(QByteArray, shown);
        DeviceProtocol whole;
        whole.setText({.encoding = "GB18030", .localEcho = true});
        const auto step = whole.typed(typed);
        QCOMPARE(step.sent, typed);
        QCOMPARE(step.shown, shown);
        DeviceProtocol pieces;
        pieces.setText({.encoding = "GB18030", .localEcho = true});
        QByteArray together;
        for (const char byte : typed)
            together += pieces.typed({&byte, 1}).shown;
        if (!typed.contains('\x1b')) // A key comes whole; Esc alone is one, too.
            QCOMPARE(together, shown);
    }

    void leavesItToTheDevice()
    {
        DeviceProtocol protocol;
        QCOMPARE(protocol.typed("a").shown, QByteArray());
    }
};

QTEST_GUILESS_MAIN(DeviceProtocolTest)
#include "device_protocol_test.moc"
