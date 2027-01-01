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
    // One that the user has typed. To be saved once it is accepted; one that
    // is not to be saved replaces what was.
    void hold(const QString& name, const QString& secret, bool save, Held& held);
    // What the server says to it, which may come late and more than once.
    void refuse(const QString& name, const QString& secret) { refused_[name] = secret; }
    // False with an error when it could not be saved.
    bool accept(const QString& name, const QString& secret, QString* error);

    [[nodiscard]] bool saved(const QString& name) const;
    // Saved credential names starting with `prefix` without reading secret values.
    [[nodiscard]] QStringList listSaved(const QString& prefix) const;
    // Reads a saved secret directly from the store without caching it in memory.
    [[nodiscard]] std::optional<QString> readSaved(const QString& name) const;

private:
    void know(const QString& name, const QString& secret, Held& held);

    std::unique_ptr<SecretStore> store_;
    QHash<QString, std::weak_ptr<const QString>> known_;
    QHash<QString, QString> refused_; // The last one of each.
    QHash<QString, QString> toSave_;
};

} // namespace muxora
