#pragma once

#include "keys/key_vault.hpp"

namespace muxora {

class AppSessionStore;

// The private keys that the user may log in with, wherever they are: files,
// which ssh and others can use too, and those in the vault of Muxora.
class SessionKeys {
public:
    enum class Place { Files, Vault };
    struct Key {
        QString reference; // As IdentityFile has it: a path, or that of KeyVault.
        QString name;
        SshPublicKey publicKey;
        QStringList sessions; // IDs of those of the user's own that name it.
        bool usedElsewhere = false; // The configuration names it, or ssh takes it without that.

        [[nodiscard]] Place place() const { return KeyVault::idIn(reference).isNull() ? Place::Files : Place::Vault; }
    };
    struct Listing {
        QList<Key> keys; // By name.
        QStringList problems; // For the user.
    };

    // `sshDirectory` is where new files go.
    SessionKeys(const QString& userDirectory, const QString& sshDirectory, AppSessionStore& sessions);

    [[nodiscard]] const KeyVault& vault() const { return vault_; }
    // References of keys in `options` that point into the vault.
    [[nodiscard]] static QStringList vaultReferences(const QJsonObject& options);
    // Replaces `from` with `to` (empty removes it) in `options`'s IdentityFile entries.
    static bool replace(QJsonObject& options, const QString& from, const QString& to);
    // Those in the vault and in the directory, and files elsewhere that sessions name.
    [[nodiscard]] Listing list() const;
    // The reference; empty when it failed. Never over another file.
    [[nodiscard]] QString add(const QString& name, const SshKey& key, Place place, QString* error);
    // The sessions follow. Of a file that is used elsewhere, the original
    // stays in any case. The new reference; empty when it failed, and then
    // nothing has changed.
    [[nodiscard]] QString move(const QString& reference, bool keepOriginal, QString* error);
    [[nodiscard]] bool rename(const Key& key, const QString& name, QString* error); // In the vault.
    // The sessions do without it.
    [[nodiscard]] bool remove(const QString& reference, QString* error);

private:
    [[nodiscard]] bool isUsedElsewhere(const QString& path, const QStringList& named) const;
    [[nodiscard]] bool removeOnly(const QString& reference, QString* error);
    // In all sessions or in none; an empty `to` takes it out.
    [[nodiscard]] bool replaceInSessions(const QString& from, const QString& to, QString* error);

    KeyVault vault_;
    QString sshDirectory_;
    AppSessionStore& sessions_;
};

} // namespace muxora
