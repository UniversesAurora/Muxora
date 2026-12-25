#include "devices/device_targets.hpp"

#include <QtTest>

using namespace Qt::StringLiterals;
using namespace muxora;

class DeviceTargetsTest : public QObject {
    Q_OBJECT

private slots:
    void readsTelnetAddresses_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<std::optional<TelnetTarget>>("target");
        const auto row = [](const char* text, std::optional<TelnetTarget> target) { QTest::newRow(text) << QString::fromUtf8(text) << target; };
        row("telnet://switch", TelnetTarget{u"switch"_s});
        row("telnet://10.0.0.1:2001/", TelnetTarget{u"10.0.0.1"_s, 2001});
        row("telnet://[fe80::1]:24", TelnetTarget{u"fe80::1"_s, 24});
        row("telnet://", {});
        row("telnet://switch:0", {});
        row("telnet://switch:70000", {});
        row("telnet://switch/file", {});
        row("telnet://user:secret@switch", {});
        row("telnet:switch", {});
        row("switch:23", {});
    }
    void readsTelnetAddresses()
    {
        QFETCH(QString, text);
        QFETCH(std::optional<TelnetTarget>, target);
        QCOMPARE(TelnetTarget::parse(text), target);
        if (target)
            QCOMPARE(TelnetTarget::parse(target->text()), target);
    }

    void readsRawAddresses_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<std::optional<RawTarget>>("target");
        const auto row = [](const char* text, std::optional<RawTarget> target) { QTest::newRow(text) << QString::fromUtf8(text) << target; };
        row("raw://device:4001", RawTarget{u"device"_s, 4001});
        row("raw://10.0.0.1:2001/", RawTarget{u"10.0.0.1"_s, 2001});
        row("raw://[fe80::1]:4001", RawTarget{u"fe80::1"_s, 4001});
        row("raw://device", {});
        row("raw://", {});
        row("raw://device:0", {});
        row("raw://device:70000", {});
        row("raw://device:4001/file", {});
        row("raw://user:secret@device:4001", {});
        row("raw:device:4001", {});
        row("device:4001", {});
    }
    void readsRawAddresses()
    {
        QFETCH(QString, text);
        QFETCH(std::optional<RawTarget>, target);
        QCOMPARE(RawTarget::parse(text), target);
        if (target)
            QCOMPARE(RawTarget::parse(target->text()), target);
    }

    void readsSerialAddresses_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<std::optional<SerialTarget>>("target");
        const auto row = [](const char* text, std::optional<SerialTarget> target) { QTest::newRow(text) << QString::fromUtf8(text) << target; };
        row("serial://COM3:9600", SerialTarget{u"COM3"_s, 9600});
        row("serial://COM3", SerialTarget{u"COM3"_s});
        row("serial:///dev/ttyUSB0:9600", SerialTarget{u"/dev/ttyUSB0"_s, 9600});
        row("serial://", {});
        row("serial://COM3:0", {});
        row("COM3", {});
    }
    void readsSerialAddresses()
    {
        QFETCH(QString, text);
        QFETCH(std::optional<SerialTarget>, target);
        QCOMPARE(SerialTarget::parse(text), target);
        if (target)
            QCOMPARE(SerialTarget::parse(target->text()), target);
    }
};

QTEST_GUILESS_MAIN(DeviceTargetsTest)
#include "device_targets_test.moc"
