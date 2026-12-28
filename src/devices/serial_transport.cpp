#include "serial_transport.hpp"

#include "device_protocol.hpp"

#include <QSerialPort>
#include <QSerialPortInfo>
#include <QTimer>

namespace muxora {

using Network = TransportEnd::Network;

// While nobody takes its output, more than this is left to flow control.
constexpr qint64 readBuffer = 256 * 1024;

namespace {

QSerialPort::Parity parityOf(SerialTarget::Parity parity)
{
    switch (parity) {
    case SerialTarget::Parity::None: return QSerialPort::NoParity;
    case SerialTarget::Parity::Even: return QSerialPort::EvenParity;
    case SerialTarget::Parity::Odd: return QSerialPort::OddParity;
    case SerialTarget::Parity::Space: return QSerialPort::SpaceParity;
    case SerialTarget::Parity::Mark: return QSerialPort::MarkParity;
    }
    Q_UNREACHABLE_RETURN(QSerialPort::NoParity);
}

QSerialPort::StopBits stopBitsOf(SerialTarget::StopBits bits)
{
    switch (bits) {
    case SerialTarget::StopBits::One: return QSerialPort::OneStop;
    case SerialTarget::StopBits::OneAndHalf: return QSerialPort::OneAndHalfStop;
    case SerialTarget::StopBits::Two: return QSerialPort::TwoStop;
    }
    Q_UNREACHABLE_RETURN(QSerialPort::OneStop);
}

QSerialPort::FlowControl flowControlOf(SerialTarget::FlowControl control)
{
    switch (control) {
    case SerialTarget::FlowControl::None: return QSerialPort::NoFlowControl;
    case SerialTarget::FlowControl::Hardware: return QSerialPort::HardwareControl;
    case SerialTarget::FlowControl::Software: return QSerialPort::SoftwareControl;
    }
    Q_UNREACHABLE_RETURN(QSerialPort::NoFlowControl);
}

TransportEnd whyNotOpen(const QSerialPort& port, const QString& name)
{
    if (port.error() == QSerialPort::DeviceNotFoundError)
        return {std::nullopt, QCoreApplication::translate("Muxora", "There is no serial port %1.").arg(name), Network::Unreachable};
    if (port.error() == QSerialPort::PermissionError)
        return {std::nullopt, QCoreApplication::translate("Muxora", "Another program is using the serial port %1.").arg(name), Network::Works};
    return {std::nullopt, QCoreApplication::translate("Muxora", "Could not connect to %1: %2").arg(name, port.errorString()), Network::Works};
}

} // namespace

QList<SerialPort> serialPorts()
{
    QList<SerialPort> ports;
    for (const QSerialPortInfo& info : QSerialPortInfo::availablePorts())
        ports.append({info.portName(), info.description()});
    return ports;
}

std::unique_ptr<DeviceTransport> openSerial(const SerialTarget& target, TerminalTransport::Callbacks callbacks)
{
    const auto open = [target](const std::stop_token&, const DeviceTransport::Finish& finish) -> std::unique_ptr<QIODevice> {
        auto port = std::make_unique<QSerialPort>(target.port);
        port->setReadBufferSize(readBuffer);
        port->setBaudRate(target.baudRate);
        port->setDataBits(QSerialPort::DataBits(target.dataBits));
        port->setParity(parityOf(target.parity));
        port->setStopBits(stopBitsOf(target.stopBits));
        port->setFlowControl(flowControlOf(target.flowControl));
        if (!port->open(QIODevice::ReadWrite)) {
            finish(whyNotOpen(*port, target.port));
            return nullptr;
        }
        // Many devices send nothing until they see that somebody is there.
        port->setDataTerminalReady(true);
        if (target.flowControl != SerialTarget::FlowControl::Hardware)
            port->setRequestToSend(true);
        QObject::connect(port.get(), &QSerialPort::errorOccurred, port.get(), [finish, target](QSerialPort::SerialPortError error) {
            if (error != QSerialPort::NoError)
                finish({std::nullopt, QCoreApplication::translate("Muxora", "The connection to %1 was lost.").arg(target.port), Network::Lost});
        });
        return port;
    };
    return std::make_unique<DeviceTransport>(TerminalTransport::Protocol::Serial, open,
                                             QCoreApplication::translate("Muxora", "Connecting to %1…").arg(target.port),
                                             std::make_unique<DeviceProtocol>(), std::move(callbacks));
}

QString setBaudRate(QIODevice& port, int baudRate)
{
    // One that the driver does not take is no lost connection.
    const QSignalBlocker blocker(port);
    return static_cast<QSerialPort&>(port).setBaudRate(baudRate) ? QString() : port.errorString();
}

void sendBreak(QIODevice& port)
{
    constexpr std::chrono::milliseconds length{400}; // As PuTTY, within what POSIX has for tcsendbreak().
    auto& serial = static_cast<QSerialPort&>(port);
    serial.setBreakEnabled(true);
    QTimer::singleShot(length, &serial, [&serial] { serial.setBreakEnabled(false); });
}

} // namespace muxora
