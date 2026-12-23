#pragma once

#include "common/secret_store.hpp"

#include <QHash>
#include <memory>

namespace muxora {

// The passwords that logins ask for, so that the user types each one once.
class LoginSecrets {
public:
    // Those that a terminal or a tunnel has logged in with. They are known
    // until the last one that holds them is gone.
    using Held = QHash<QString, std::shared_ptr<const QString>>;

    explicit LoginSecrets(std::unique_ptr<SecretStore> store) : store_(std::move(store)) {}

    // One that is held or saved, unless it was refused.
    [[nodiscard]] std::optional<QString> find(const QString& name, Held& held);
    void hold(const QString& name, const QString& secret, Held& held);
    void refuse(const QString& name, const QString& secret) { refused_[name] = secret; }

    [[nodiscard]] bool saved(const QString& name) const;
    bool save(const QString& name, const QString& secret, QString* error) { return store_->write(name, secret, error); }
    void remove(const QString& name) { store_->remove(name); }

private:
    std::unique_ptr<SecretStore> store_;
    QHash<QString, std::weak_ptr<const QString>> known_;
    QHash<QString, QString> refused_; // The last one of each.
};

} // namespace muxora
