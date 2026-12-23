#pragma once

#include <QByteArray>
#include <QStringList>
#include <atomic>
#include <memory>
#include <optional>

namespace muxora {

// What goes through a forwarded port. Counted on one thread, read on any.
struct SshTraffic {
    std::atomic<int> connections = 0; // Now.
    std::atomic<quint64> toServer = 0; // Bytes.
    std::atomic<quint64> fromServer = 0;
    std::atomic<bool> stopped = false; // Ends whoever takes part.
};

// Where those who connect get to.
struct SshRoute {
    QString host; // Empty: wherever each of them asks for, as with a proxy.
    int port = 0;
    // For the proxy. Without a password everyone may use it.
    QByteArray user;
    QByteArray password;
    bool toThisComputer = true; // Whether it reaches this computer itself.
    std::shared_ptr<SshTraffic> traffic; // If anyone wants to know.
};

// A port that is passed on to somewhere else.
struct SshForward {
    QString address; // To listen at. Empty: as usual, only for the computer itself; "*": for all.
    int port = 0;
    SshRoute route;

    // As LocalForward, RemoteForward and DynamicForward of the OpenSSH
    // configuration describe it.
    [[nodiscard]] static std::optional<SshForward> parse(const QStringList& words);
    [[nodiscard]] QStringList words() const;
    [[nodiscard]] QByteArray serverAddress() const; // As the protocol calls it.
    [[nodiscard]] QString text() const { return words().join(QStringLiteral(" → ")); } // To read.
};

} // namespace muxora
