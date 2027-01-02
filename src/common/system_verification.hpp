#pragma once

#include <QString>
#include <functional>
#include <memory>

class QWindow;

namespace muxora {

// Lets the system make sure that it is the user who is there, by their face,
// finger or PIN.
class SystemVerification {
public:
    virtual ~SystemVerification() = default;
    // Whether the user has set that up. Takes a moment.
    [[nodiscard]] virtual bool isAvailable() const = 0;
    // Over `window`. `finished` is called later, without an error when the
    // user canceled it.
    virtual void verify(QWindow& window, const QString& message, std::function<void(bool verified, const QString& error)> finished) = 0;
};

[[nodiscard]] std::unique_ptr<SystemVerification> systemVerification();

} // namespace muxora
