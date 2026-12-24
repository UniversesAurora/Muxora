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

    // How a session names such a key where others have the path of a file.
    [[nodiscard]] static QString reference(const QUuid& id);
    [[nodiscard]] static QUuid idIn(const QString& reference); // Null for a path.

    [[nodiscard]] Listing list() const;
    // Null when that failed.
    [[nodiscard]] QUuid add(const QString& name, const SshKey& key, QString* error);
    [[nodiscard]] std::optional<SshKey> find(const QUuid& id, QString* error, QString* name = nullptr) const;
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
