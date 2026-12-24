#include "key_vault.hpp"

#include "common/json_file.hpp"
#include "common/save_file.hpp"
#include "key_protection.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <libssh/libssh.h>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const auto prefix = u"muxora-key:"_s;

SshPublicKey publicKey(const QJsonObject& object)
{
    return {object["publicKey"_L1].toString(), object["comment"_L1].toString()};
}

} // namespace

KeyVault::KeyVault(const QString& userDirectory)
    : directory_(userDirectory + u"/keys"_s), usesFile_(userDirectory + u"/key-uses.json"_s)
{
}

QString KeyVault::reference(const QUuid& id)
{
    return prefix + id.toString(QUuid::WithoutBraces);
}

QUuid KeyVault::idIn(const QString& reference)
{
    return reference.startsWith(prefix) ? QUuid::fromString(reference.sliced(prefix.size())) : QUuid();
}

QString KeyVault::path(const QUuid& id) const
{
    return directory_ + u'/' + id.toString(QUuid::WithoutBraces);
}

QJsonObject KeyVault::read(const QUuid& id, QString* error) const
{
    JsonFile file;
    if (!file.read(path(id), error))
        return {};
    const QJsonObject object = file.value.toObject();
    if (object["publicKey"_L1].isString() && object["privateKey"_L1].isString())
        return object;
    *error = QCoreApplication::translate("Muxora", "There is no key in this file.");
    return {};
}

bool KeyVault::write(const QUuid& id, const QJsonObject& object, QString* error)
{
    return JsonFile::write(path(id), QJsonDocument(object).toJson(), error);
}

KeyVault::Listing KeyVault::list() const
{
    Listing result;
    for (const QString& name : QDir(directory_).entryList(QDir::Files)) {
        const QUuid id = QUuid::fromString(name);
        if (id.isNull())
            continue; // Not ours.
        QString error;
        const QJsonObject object = read(id, &error);
        if (object.isEmpty())
            result.problems << QDir::toNativeSeparators(path(id)) + u": "_s + error;
        else
            result.entries << Entry{id, object["name"_L1].toString(), publicKey(object), object["needsPassphrase"_L1].toBool(true)};
    }
    return result;
}

QUuid KeyVault::add(const QString& name, const SshKey& key, QString* error)
{
    const QByteArray secret = protectForUser(key.privateKey, error);
    if (secret.isEmpty())
        return {};
    // An imported file may be unencrypted even if the user supplied a passphrase.
    ssh_key opened = nullptr;
    const bool needsPassphrase = ssh_pki_import_privkey_base64(key.privateKey, "", nullptr, nullptr, &opened) != SSH_OK;
    ssh_key_free(opened);
    const QUuid id = QUuid::createUuid();
    const bool written = write(id,
                               {{"name"_L1, name},
                                {"publicKey"_L1, key.publicKey.text},
                                {"comment"_L1, key.publicKey.comment},
                                {"needsPassphrase"_L1, needsPassphrase},
                                {"privateKey"_L1, QString::fromLatin1(secret.toBase64())}},
                               error);
    return written ? id : QUuid();
}

std::optional<SshKey> KeyVault::find(const QUuid& id, QString* error, QString* name) const
{
    const QJsonObject object = read(id, error);
    if (object.isEmpty())
        return {};
    const QByteArray secret = unprotectForUser(QByteArray::fromBase64(object["privateKey"_L1].toString().toLatin1()), error);
    if (secret.isEmpty())
        return {};
    if (name)
        *name = object["name"_L1].toString();
    return SshKey{secret, publicKey(object)};
}

bool KeyVault::rename(const QUuid& id, const QString& name, QString* error)
{
    QJsonObject object = read(id, error);
    if (object.isEmpty())
        return false;
    object["name"_L1] = name;
    return write(id, object, error);
}

bool KeyVault::remove(const QUuid& id, QString* error)
{
    QFile file(path(id));
    if (file.remove())
        return true;
    *error = file.errorString();
    return false;
}

QHash<QUuid, KeyVault::Use> KeyVault::uses() const
{
    JsonFile file;
    QString error; // Without the file nothing but the times is lost.
    if (!file.read(usesFile_, &error))
        return {};
    QHash<QUuid, Use> result;
    const QJsonObject object = file.value.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
        const QJsonObject use = it->toObject();
        result.insert(QUuid::fromString(it.key()),
                      {use["program"_L1].toString(), QDateTime::fromString(use["time"_L1].toString(), Qt::ISODate)});
    }
    return result;
}

QString KeyVault::recordUse(const QUuid& id, const Use& use)
{
    auto all = uses();
    all.insert(id, use);
    QJsonObject object;
    for (auto it = all.cbegin(); it != all.cend(); ++it) {
        if (QFile::exists(path(it.key()))) // Else the key was deleted.
            object.insert(it.key().toString(QUuid::WithoutBraces),
                          QJsonObject{{"program"_L1, it->program}, {"time"_L1, it->time.toUTC().toString(Qt::ISODate)}});
    }
    return saveFile(usesFile_, QJsonDocument(object).toJson());
}

} // namespace muxora
