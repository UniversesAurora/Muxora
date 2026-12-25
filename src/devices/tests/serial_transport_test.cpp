#include "devices/serial_transport.hpp"

#include <QtTest>
#include <mutex>

using namespace Qt::StringLiterals;
using namespace muxora;

// What needs no device. Not every computer has a serial port.
class SerialTransportTest : public QObject {
    Q_OBJECT

private slots:
    // As with one that is unplugged, which may come back.
    void tellsMissingPort()
    {
        std::mutex mutex;
        std::optional<TransportEnd> end;
        TerminalTransport::Callbacks callbacks;
        callbacks.ended = [&](const TransportEnd& value) {
            const std::lock_guard lock(mutex);
            end = value;
        };
        const auto transport = openSerial({u"COM-none"_s}, std::move(callbacks));
        const auto ended = [&] {
            const std::lock_guard lock(mutex);
            return end;
        };
        QTRY_VERIFY(ended());
        QCOMPARE(ended()->network, TransportEnd::Network::Unreachable);
        QVERIFY(ended()->error.contains(u"COM-none"_s));
    }
};

QTEST_GUILESS_MAIN(SerialTransportTest)
#include "serial_transport_test.moc"
