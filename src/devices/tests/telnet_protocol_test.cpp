#include "devices/telnet_protocol.hpp"

#include <QtTest>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

// Of RFC 854 and those that list the options.
const QByteArray IAC = "\xff";
const QByteArray DONT = "\xfe";
const QByteArray DO = "\xfd";
const QByteArray WONT = "\xfc";
const QByteArray WILL = "\xfb";
const QByteArray SB = "\xfa";
const QByteArray IP = "\xf4";
const QByteArray SE = "\xf0";
const QByteArray NUL("\0", 1);
const QByteArray BINARY("\0", 1);
const QByteArray ECHO = "\x01";
const QByteArray SGA = "\x03";
const QByteArray TTYPE = "\x18";
const QByteArray NAWS = "\x1f";
const QByteArray AUTHENTICATION = "\x25";

TelnetProtocol protocol()
{
    return {"xterm-256color", {80, 24, 8, 16}};
}

} // namespace

class TelnetProtocolTest : public QObject {
    Q_OBJECT

private slots:
    void takesCommandsOutOfOutput_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QByteArray>("shown");
        QTest::newRow("text") << QByteArray("login: ") << QByteArray("login: ");
        QTest::newRow("an option") << "a" + IAC + WILL + ECHO + "b" << QByteArray("ab");
        QTest::newRow("a command") << "a" + IAC + "\xf1" + "b" << QByteArray("ab");
        QTest::newRow("details") << "a" + IAC + SB + TTYPE + "\x01" + IAC + SE + "b" << QByteArray("ab");
        QTest::newRow("a byte like a command") << "a" + IAC + IAC + "b" << QByteArray("a\xff" "b");
        QTest::newRow("a new line") << QByteArray("a\r\nb") << QByteArray("a\r\nb");
        QTest::newRow("only a return") << "a\r" + NUL + "b" << QByteArray("a\rb");
    }
    void takesCommandsOutOfOutput()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(QByteArray, shown);
        TelnetProtocol whole = protocol();
        QCOMPARE(whole.received(bytes).shown, shown);
        // The network may cut it anywhere.
        TelnetProtocol pieces = protocol();
        QByteArray together;
        for (const char byte : bytes)
            together += pieces.received({&byte, 1}).shown;
        QCOMPARE(together, shown);
    }

    void answersOptions_data()
    {
        QTest::addColumn<QByteArray>("asked");
        QTest::addColumn<QByteArray>("answer");
        QTest::newRow("nothing") << QByteArray("login: ") << QByteArray();
        QTest::newRow("shows what it gets") << IAC + WILL + ECHO << IAC + DO + ECHO;
        QTest::newRow("asked twice") << IAC + WILL + ECHO + IAC + WILL + ECHO << IAC + DO + ECHO;
        QTest::newRow("no longer") << IAC + WILL + ECHO + IAC + WONT + ECHO << IAC + DO + ECHO + IAC + DONT + ECHO;
        QTest::newRow("we are to show it") << IAC + DO + ECHO << IAC + WONT + ECHO;
        QTest::newRow("unknown, of the server") << IAC + WILL + AUTHENTICATION << IAC + DONT + AUTHENTICATION;
        QTest::newRow("unknown, of ours") << IAC + DO + AUTHENTICATION << IAC + WONT + AUTHENTICATION;
        QTest::newRow("no use of what is not used") << IAC + WONT + AUTHENTICATION + IAC + DONT + AUTHENTICATION << QByteArray();
        QTest::newRow("name of the terminal") << IAC + DO + TTYPE + IAC + SB + TTYPE + "\x01" + IAC + SE
                                              << IAC + WILL + TTYPE + IAC + SB + TTYPE + NUL + "XTERM-256COLOR" + IAC + SE;
        QTest::newRow("size") << IAC + DO + NAWS << IAC + WILL + NAWS + IAC + SB + NAWS + NUL + "P" + NUL + "\x18" + IAC + SE;
    }
    void answersOptions()
    {
        QFETCH(QByteArray, asked);
        QFETCH(QByteArray, answer);
        TelnetProtocol telnet = protocol();
        QCOMPARE(telnet.received(asked).sent, answer);
    }

    void tellsNewSize()
    {
        TelnetProtocol telnet = protocol();
        QCOMPARE(telnet.resized({100, 30, 8, 16}), QByteArray()); // The server has not asked for it.
        std::ignore = telnet.received(IAC + DO + NAWS);
        // A part of the size may look like a command.
        QCOMPARE(telnet.resized({255, 30, 8, 16}), IAC + SB + NAWS + NUL + IAC + IAC + NUL + "\x1e" + IAC + SE);
    }

    void sendsKeys_data()
    {
        QTest::addColumn<QByteArray>("options");
        QTest::addColumn<QByteArray>("typed");
        QTest::addColumn<QByteArray>("sent");
        QTest::addColumn<QByteArray>("shown");
        const QByteArray usual = IAC + WILL + ECHO + IAC + WILL + SGA;
        QTest::newRow("each") << usual << QByteArray("a") << QByteArray("a") << QByteArray();
        QTest::newRow("return") << usual << QByteArray("\r") << "\r" + NUL << QByteArray();
        QTest::newRow("return as it is") << usual + IAC + DO + BINARY << QByteArray("\r") << QByteArray("\r") << QByteArray();
        QTest::newRow("a byte like a command") << usual << QByteArray("\xff") << IAC + IAC << QByteArray();
        QTest::newRow("not shown by the server") << IAC + WILL + SGA << QByteArray("a\x1b[A\r") << "a\x1b[A\r" + NUL << QByteArray("a\r\n");
    }
    void sendsKeys()
    {
        QFETCH(QByteArray, options);
        QFETCH(QByteArray, typed);
        TelnetProtocol telnet = protocol();
        std::ignore = telnet.received(options);
        const TelnetProtocol::Step step = telnet.typed(typed);
        QTEST(step.sent, "sent");
        QTEST(step.shown, "shown");
    }

    // As with games and what is no Telnet at all: nobody else shows the keys.
    void writesLines_data()
    {
        QTest::addColumn<QByteArray>("typed");
        QTest::addColumn<QByteArray>("sent");
        QTest::addColumn<QString>("line"); // What the terminal shows in it then.
        QTest::newRow("before return") << QByteArray("lo") << QByteArray() << u"lo"_s;
        QTest::newRow("return") << QByteArray("look\r") << QByteArray("look\r\n") << u"look"_s;
        QTest::newRow("corrected") << QByteArray("lok\x7fok\r") << QByteArray("look\r\n") << u"look"_s;
        QTest::newRow("nothing to correct") << QByteArray("\x7f\x08" "a\r") << QByteArray("a\r\n") << u"a"_s;
        QTest::newRow("a wide character") << u"a中\x7f"_s.toUtf8() + "b\r" << QByteArray("ab\r\n") << u"ab"_s;
        QTest::newRow("one with a mark") << u"ae\u0301\x7f"_s.toUtf8() + "b\r" << QByteArray("ab\r\n") << u"ab"_s;
        QTest::newRow("the whole line") << QByteArray("abc\x15" "d\r") << QByteArray("d\r\n") << u"d"_s;
        QTest::newRow("arrows") << QByteArray("a\x1b[A\x1bOBb\r") << QByteArray("ab\r\n") << u"ab"_s;
        QTest::newRow("given up") << QByteArray("ab\x03") << IAC + IP << u"ab^C"_s;
    }
    void writesLines()
    {
        QFETCH(QByteArray, typed);
        QFETCH(QByteArray, sent);
        TelnetProtocol telnet = protocol();
        terminal_core::Terminal terminal({});
        const TelnetProtocol::Step step = telnet.typed(typed);
        QCOMPARE(step.sent, sent);
        terminal.write(step.shown);
        terminal.selectAll();
        QTEST(terminal.selectedText().trimmed(), "line");
    }

    void writesLinesInTheEncodingOfTheServer()
    {
        TelnetProtocol telnet = protocol();
        telnet.setText({.encoding = "GB18030"});
        QCOMPARE(telnet.typed("\xd6").shown, QByteArray());
        QCOMPARE(telnet.typed("\xd0\xce\xc4").shown, QByteArray("\xd6\xd0\xce\xc4"));
        QCOMPARE(telnet.typed("\x7f").shown, QByteArray("\b \b\b \b"));
        QCOMPARE(telnet.typed("\r").sent, QByteArray("\xd6\xd0\r\n"));
    }

    // Also where the server shows nothing of what it gets.
    void sendsFilesAsTheyAre()
    {
        TelnetProtocol telnet = protocol();
        QCOMPARE(telnet.data("a\r\n\xff"), "a\r" + NUL + "\n" + IAC + IAC);
        std::ignore = telnet.received(IAC + DO + BINARY);
        QCOMPARE(telnet.data("a\r\n\xff"), "a\r\n" + IAC + IAC);
    }

    void sendsUnfinishedLineWhenServerTakesOver()
    {
        TelnetProtocol telnet = protocol();
        QCOMPARE(telnet.typed("ab").sent, QByteArray());
        QCOMPARE(telnet.received(IAC + WILL + ECHO).sent, IAC + DO + ECHO + "ab");
        QCOMPARE(telnet.typed("c").sent, QByteArray("c"));
    }
};

QTEST_GUILESS_MAIN(TelnetProtocolTest)
#include "telnet_protocol_test.moc"
