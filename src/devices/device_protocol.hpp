#pragma once

#include "terminal/text_options.hpp"

#include <terminal_core/terminal.hpp>

#include <QByteArray>
#include <QByteArrayView>
#include <QList>
#include <QStringConverter>

namespace muxora {

// This side of a connection to a device, without the connection itself. As it
// is here, all bytes go through; what the user types is shown when the options
// say so.
class DeviceProtocol {
public:
    struct Step {
        QByteArray shown; // For the terminal.
        QByteArray sent;  // To the device.
    };

    virtual ~DeviceProtocol() = default;

    [[nodiscard]] virtual Step received(QByteArrayView bytes);
    // By the user, in the encoding of the device.
    [[nodiscard]] virtual Step typed(QByteArrayView bytes);
    // Of a file or so, which nobody wants to see.
    [[nodiscard]] virtual QByteArray data(QByteArrayView bytes) { return bytes.toByteArray(); }
    [[nodiscard]] virtual QByteArray resized(const terminal_core::Size&) { return {}; }

    void setText(const TextOptions& options);

protected:
    // Of what was typed, without the keys that write nothing, such as arrows.
    // A new line is either '\r' or, where only that is sent for one, '\n'.
    // What is not whole yet comes with the next bytes.
    [[nodiscard]] QList<char32_t> characters(QByteArrayView bytes);
    [[nodiscard]] QByteArray encoded(const QString& text);
    [[nodiscard]] static bool isControl(char32_t character) { return character < 0x20 || character == 0x7f; }

private:
    bool echo_ = false;
    QStringDecoder decoder_{QStringDecoder::Utf8};
    QStringEncoder encoder_{QStringEncoder::Utf8};
    QString rest_; // The start of a key.
    bool afterReturn_ = false;
};

} // namespace muxora
