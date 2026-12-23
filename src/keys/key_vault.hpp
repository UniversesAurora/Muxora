#pragma once

#include "ssh_key.hpp"

#include <QList>
#include <QStringList>
#include <QUuid>

class QJsonObject;

namespace muxora {

// Private keys that Muxora keeps for itself, a file each, encrypted for the
// account of the user. The rest of a file is no secret.
class KeyVault {
public:
    struct Entry {
        QUuid id;
        QString name;
        SshPublicKey key;
        bool needsPassphrase;
    };
    struct Listing {
        QList<Entry> entries;
        QStringList problems; // Of files that cannot be read, for the user.
    };

    explicit KeyVault(const QString& userDirectory);

    [[nodiscard]] Listing list() const;
    // Null when that failed.
    [[nodiscard]] QUuid add(const QString& name, const SshKey& key, QString* error);
    [[nodiscard]] std::optional<SshKey> find(const QUuid& id, QString* error) const;
    [[nodiscard]] bool rename(const QUuid& id, const QString& name, QString* error);
    [[nodiscard]] bool remove(const QUuid& id, QString* error);

private:
    [[nodiscard]] QString path(const QUuid& id) const;
    // Empty when it cannot be read.
    [[nodiscard]] QJsonObject read(const QUuid& id, QString* error) const;
    [[nodiscard]] bool write(const QUuid& id, const QJsonObject& object, QString* error);

    QString directory_;
};

} // namespace muxora
