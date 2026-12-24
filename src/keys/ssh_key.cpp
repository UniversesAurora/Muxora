#include "ssh_key.hpp"

#include "key_protection.hpp"

#include <libssh/libssh.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <memory>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

using Key = std::unique_ptr<ssh_key_struct, decltype(&ssh_key_free)>;

constexpr qint64 maximumFileBytes = 1024 * 1024; // As ssh takes at most.

QByteArray taken(char* text)
{
    const QByteArray result(text);
    ssh_string_free_char(text);
    return result;
}

QString publicText(ssh_key key)
{
    char* base64 = nullptr;
    [[maybe_unused]] const int result = ssh_pki_export_pubkey_base64(key, &base64);
    Q_ASSERT(result == SSH_OK);
    return QString::fromLatin1(ssh_key_type_to_char(ssh_key_type(key))) + u' ' + QString::fromLatin1(taken(base64));
}

std::optional<QByteArray> privateFile(const QString& path, QString* error)
{
    QFile file(path);
    if (file.open(QIODevice::ReadOnly))
        return file.read(maximumFileBytes);
    *error = file.errorString();
    return {};
}

QString commentBeside(const QString& path)
{
    QFile other(path + u".pub"_s);
    return other.open(QIODevice::ReadOnly) ? QString::fromUtf8(other.readLine(maximumFileBytes)).trimmed().section(u' ', 2) : QString();
}

} // namespace

QString SshPublicKey::fingerprint() const
{
    const QByteArray hash = QCryptographicHash::hash(QByteArray::fromBase64(text.section(u' ', 1).toLatin1()), QCryptographicHash::Sha256);
    return u"SHA256:"_s + QString::fromLatin1(hash.toBase64(QByteArray::OmitTrailingEquals));
}

SshKey SshKey::generate(Algorithm algorithm, const QString& comment, const QByteArray& passphrase)
{
    const auto type = algorithm == Algorithm::Ed25519 ? SSH_KEYTYPE_ED25519
        : algorithm == Algorithm::Ecdsa               ? SSH_KEYTYPE_ECDSA_P256
                                                      : SSH_KEYTYPE_RSA;
    ssh_key made = nullptr;
    [[maybe_unused]] int result = ssh_pki_generate_key(type, nullptr, &made);
    Q_ASSERT(result == SSH_OK);
    const Key key(made, ssh_key_free);
    char* text = nullptr;
    result = ssh_pki_export_privkey_base64_format(made, passphrase.isEmpty() ? nullptr : passphrase.constData(), nullptr, nullptr, &text,
                                                  SSH_FILE_FORMAT_OPENSSH);
    Q_ASSERT(result == SSH_OK);
    return {taken(text), {publicText(made), comment}};
}

std::optional<SshKey> SshKey::read(const QString& path, const QByteArray& passphrase, QString* error)
{
    const auto content = privateFile(path, error);
    if (!content)
        return {};
    SshKey result{*content, {}};
    ssh_key found = nullptr;
    // Not null for no passphrase: OpenSSL would ask for one on the console.
    if (ssh_pki_import_privkey_base64(result.privateKey, passphrase.constData(), nullptr, nullptr, &found) != SSH_OK) {
        *error = QCoreApplication::translate("Muxora", "This is no private key, or it needs another passphrase.");
        return {};
    }
    const Key key(found, ssh_key_free);
    result.publicKey.text = publicText(found);
    result.publicKey.comment = commentBeside(path);
    return result;
}

std::optional<SshKey> SshKey::readLocked(const QString& path, QString* error)
{
    const auto content = privateFile(path, error);
    if (!content)
        return {};
    ssh_key found = nullptr;
    const QByteArray name = path.toUtf8();
    if (!content->startsWith("-----BEGIN ") || !content->contains(" PRIVATE KEY-----")
        // The other file may be left from an earlier key, but older formats need it.
        || (ssh_pki_import_pubkey_file(name, &found) != SSH_OK && ssh_pki_import_pubkey_file(name + ".pub", &found) != SSH_OK)) {
        *error = QCoreApplication::translate("Muxora", "This is no private key, or there is no .pub file next to it.");
        return {};
    }
    const Key key(found, ssh_key_free);
    return SshKey{*content, {publicText(found), commentBeside(path)}};
}

bool SshKey::save(const QString& path, QString* error) const
{
    QDir().mkpath(QFileInfo(path).path());
    QFile other(path + u".pub"_s);
    if (!other.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        *error = other.errorString();
        return false;
    }
    if (createPrivateFile(path, error)) {
        QFile file(path);
        if (file.open(QIODevice::WriteOnly) && file.write(privateKey) == privateKey.size() && file.flush()
            && other.write((publicKey.text + u' ' + publicKey.comment).simplified().toUtf8() + '\n') > 0 && other.flush())
            return true;
        *error = file.error() == QFile::NoError ? other.errorString() : file.errorString();
        file.remove();
    }
    other.remove();
    return false;
}

} // namespace muxora
