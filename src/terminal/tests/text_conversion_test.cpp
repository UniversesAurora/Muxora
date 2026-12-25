#include "terminal/text_conversion.hpp"

#include <QtTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using Newline = TextOptions::Newline;
using Received = TextOptions::Received;

class TextConversionTest : public QObject {
    Q_OBJECT

private slots:
    void showsOutput_data()
    {
        QTest::addColumn<TextOptions>("options");
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QByteArray>("shown");
        const QByteArray lines = "a\nb\rc\r\nd";
        QTest::newRow("as it is") << TextOptions{} << lines << lines;
        QTest::newRow("line feeds end lines") << TextOptions{.received = Received::LineFeedOnly} << lines << QByteArray("a\r\nb\rc\r\nd");
        QTest::newRow("returns end lines") << TextOptions{.received = Received::ReturnOnly} << lines << QByteArray("a\nb\r\nc\r\nd");
        QTest::newRow("GB18030") << TextOptions{.encoding = "GB18030"} << QByteArray("a\xd6\xd0\xce\xc4") << u"a中文"_s.toUtf8();
        QTest::newRow("both") << TextOptions{.encoding = "GB18030", .received = Received::LineFeedOnly} << QByteArray("\xd6\xd0\n") << u"中\r\n"_s.toUtf8();
        QTest::newRow("no such encoding") << TextOptions{.encoding = "none"} << u"中"_s.toUtf8() << u"中"_s.toUtf8();
    }
    void showsOutput()
    {
        QFETCH(TextOptions, options);
        QFETCH(QByteArray, bytes);
        QFETCH(QByteArray, shown);
        QByteArray buffer;
        TextConversion whole;
        whole.setOptions(options);
        QCOMPARE(whole.shown(bytes, buffer).toByteArray(), shown);
        TextConversion pieces;
        pieces.setOptions(options);
        QByteArray together;
        for (const char byte : bytes)
            together += pieces.shown({&byte, 1}, buffer);
        QCOMPARE(together, shown);
    }

    void sendsInput_data()
    {
        QTest::addColumn<TextOptions>("options");
        QTest::addColumn<QByteArray>("sent");
        QTest::newRow("as it is") << TextOptions{} << u"中\x7f\r"_s.toUtf8();
        QTest::newRow("line feed") << TextOptions{.enter = Newline::LineFeed} << u"中\x7f\n"_s.toUtf8();
        QTest::newRow("both") << TextOptions{.enter = Newline::Both} << u"中\x7f\r\n"_s.toUtf8();
        QTest::newRow("Backspace") << TextOptions{.backspaceIsControlH = true} << u"中\b\r"_s.toUtf8();
        QTest::newRow("GB18030") << TextOptions{.encoding = "GB18030"} << QByteArray("\xd6\xd0\x7f\r");
    }
    void sendsInput()
    {
        QFETCH(TextOptions, options);
        QFETCH(QByteArray, sent);
        TextConversion conversion;
        conversion.setOptions(options);
        QByteArray buffer;
        QCOMPARE(conversion.sent(u"中\x7f\r"_s.toUtf8(), buffer).toByteArray(), sent);
    }

    // They come from the system.
    void knowsEachEncodingOffered()
    {
        for (const QByteArray& name : TextConversion::encodings()) {
            QVERIFY2(QStringDecoder(name).isValid(), name.constData());
            QVERIFY2(QStringEncoder(name).isValid(), name.constData());
        }
    }

    void showsBytes()
    {
        TextConversion conversion;
        conversion.setShowsBytes(true);
        QByteArray buffer;
        const QByteArray shown = conversion.shown("OK\r\n\x1b[2J", buffer).toByteArray();
        QVERIFY2(shown.startsWith("4f 4b 0d 0a 1b 5b 32 4a"), shown.constData());
        QVERIFY2(shown.contains("OK...[2J"), shown.constData());
    }
};

QTEST_GUILESS_MAIN(TextConversionTest)
#include "text_conversion_test.moc"
