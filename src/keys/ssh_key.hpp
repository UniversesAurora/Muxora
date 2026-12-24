#pragma once

#include <QByteArray>
#include <QString>
#include <optional>

namespace muxora {

struct SshPublicKey {
    QString text; // As in a .pub file, without the comment.
    QString comment;

    [[nodiscard]] QString type() const { return text.section(u' ', 0, 0); }
    [[nodiscard]] QString fingerprint() const; // "SHA256:…"

    bool operator==(const SshPublicKey&) const = default;
};

// A private key as its file has it: encrypted when it has a passphrase.
struct SshKey {
    enum class Algorithm { Ed25519, Ecdsa, Rsa };

    QByteArray privateKey;
    SshPublicKey publicKey;

    // Passphrases are UTF-8; an empty one is none.
    [[nodiscard]] static SshKey generate(Algorithm algorithm, const QString& comment, const QByteArray& passphrase);
    // OpenSSH and PEM files. The comment comes from the .pub file next to it.
    [[nodiscard]] static std::optional<SshKey> read(const QString& path, const QByteArray& passphrase, QString* error);
    // The same without its passphrase, if the file or the .pub file next to it
    // tells the public part.
    [[nodiscard]] static std::optional<SshKey> readLocked(const QString& path, QString* error);
    // Writes the file and its .pub, for ssh to use. Never over another file.
    [[nodiscard]] bool save(const QString& path, QString* error) const;
};

} // namespace muxora
