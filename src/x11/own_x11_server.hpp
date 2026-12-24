#pragma once

#include <QByteArray>
#include <QString>
#include <memory>

namespace muxora {

// An X server that is there for Muxora alone, and ends with this or with
// Muxora itself, however that ends.
class OwnX11Server {
public:
    // Empty when none is installed that can be started.
    [[nodiscard]] static QString installed();
    // Waits until programs can connect. Null when it does not get there.
    [[nodiscard]] static std::unique_ptr<OwnX11Server> start(const QString& program);
    ~OwnX11Server();

    [[nodiscard]] int display() const;
    [[nodiscard]] bool running() const;
    [[nodiscard]] const QByteArray& cookie() const;
    [[nodiscard]] QString authorityFile() const; // Holds the cookie.

private:
    struct Private;
    explicit OwnX11Server(std::unique_ptr<Private> d);
    std::unique_ptr<Private> d_;
};

} // namespace muxora
