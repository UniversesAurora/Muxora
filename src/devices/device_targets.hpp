#pragma once

#include <QString>
#include <QList>
#include <QStringList>
#include <optional>

namespace muxora {

struct TelnetTarget {
    static constexpr int usualPort = 23;

    QString host;
    int port = usualPort;

    // "telnet://host:port", with IPv6 addresses in brackets. Empty when it is
    // not that.
    [[nodiscard]] static std::optional<TelnetTarget> parse(const QString& text);
    [[nodiscard]] QString text() const;
    [[nodiscard]] bool valid() const;

    bool operator==(const TelnetTarget&) const = default;
};

struct RawTarget {
    QString host;
    int port = 0;

    // "raw://host:port", with IPv6 addresses in brackets. Empty when it is not
    // that.
    [[nodiscard]] static std::optional<RawTarget> parse(const QString& text);
    [[nodiscard]] QString text() const;
    [[nodiscard]] bool valid() const;

    bool operator==(const RawTarget&) const = default;
};

struct SerialTarget {
    enum class Parity { None, Even, Odd, Space, Mark };
    enum class StopBits { One, OneAndHalf, Two };
    enum class FlowControl { None, Hardware, Software };
    // How files have their values, in the same order.
    [[nodiscard]] static const QStringList& parities();
    [[nodiscard]] static const QStringList& stopBitCounts();
    [[nodiscard]] static const QStringList& flowControls();
    // That devices usually have; any other is possible.
    [[nodiscard]] static const QList<int>& usualBaudRates();

    QString port; // As the system calls it, such as COM3.
    int baudRate = 115200;
    int dataBits = 8;
    Parity parity = Parity::None;
    StopBits stopBits = StopBits::One;
    FlowControl flowControl = FlowControl::None;

    // "serial://COM3:9600", which leaves the rest as it usually is. Empty when
    // it is not that.
    [[nodiscard]] static std::optional<SerialTarget> parse(const QString& text);
    [[nodiscard]] QString text() const;
    [[nodiscard]] bool valid() const;

    bool operator==(const SerialTarget&) const = default;
};

} // namespace muxora
