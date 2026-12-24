#include "session_keys.hpp"

#include "app_session_store.hpp"
#include "session_options.hpp"
#include "ssh/ssh_config_document.hpp"

#include <QCollator>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const auto option = u"IdentityFile"_s;

// As ssh finds the file; not what only the server decides, such as %r.
QString pathOf(QString written)
{
    if (written == "~"_L1 || written.startsWith("~/"_L1) || written.startsWith("~\\"_L1))
        written.replace(0, 1, QDir::homePath());
    return QDir::cleanPath(QDir::fromNativeSeparators(written.replace("%d"_L1, QDir::homePath())));
}

// What the values of one session name.
QString named(const QJsonValue& value)
{
    const auto lines = ssh::Document::parse((option + u' ' + value.toString()).toUtf8()).lines;
    return lines.first().args.isEmpty() ? QString() : lines.first().args.first().text;
}

bool isSame(const QString& reference, const QString& written)
{
    return !KeyVault::idIn(reference).isNull() ? written == reference
                                               : KeyVault::idIn(written).isNull() && QFileInfo(pathOf(written)) == QFileInfo(reference);
}

} // namespace

SessionKeys::SessionKeys(const QString& userDirectory, const QString& sshDirectory, AppSessionStore& sessions)
    : vault_(userDirectory)
    , sshDirectory_(sshDirectory)
    , sessions_(sessions)
{
}

bool SessionKeys::isUsedElsewhere(const QString& path, const QStringList& named) const
{
    static const QStringList usual{u"id_rsa"_s, u"id_ecdsa"_s, u"id_ecdsa_sk"_s, u"id_ed25519"_s, u"id_ed25519_sk"_s, u"id_dsa"_s, u"id_xmss"_s};
    const QFileInfo file(path);
    return (usual.contains(file.fileName()) && QFileInfo(file.path()) == QFileInfo(sshDirectory_))
        || std::ranges::any_of(named, [&](const QString& written) { return isSame(path, written); });
}

SessionKeys::Listing SessionKeys::list() const
{
    const auto kept = vault_.list();
    Listing result{{}, kept.problems};
    for (const auto& entry : kept.entries)
        result.keys << Key{KeyVault::reference(entry.id), entry.name, entry.key, {}, false};

    QStringList paths;
    for (const QFileInfo& file : QDir(sshDirectory_).entryInfoList(QDir::Files))
        paths << file.filePath();
    for (const auto& session : sessions_.sessions()) {
        for (const QJsonValue value : session.options[option].toArray()) {
            const QString written = named(value);
            if (KeyVault::idIn(written).isNull() && std::ranges::none_of(paths, [&](const QString& path) { return isSame(path, written); }))
                paths << pathOf(written);
        }
    }
    const auto configuration = ssh::Documents::read(sshDirectory_ + u"/config"_s);
    QStringList inConfiguration;
    for (const auto& document : configuration.files) {
        for (const auto& line : document.lines) {
            if (line.key == "identityfile" && !line.args.isEmpty())
                inConfiguration << line.args.first().text;
        }
    }
    for (const QString& path : std::as_const(paths)) {
        QString error; // Most files there are something else.
        if (const auto key = SshKey::readLocked(path, &error))
            result.keys << Key{path, QFileInfo(path).fileName(), key->publicKey, {},
                               !configuration.unreadable.isEmpty() || isUsedElsewhere(path, inConfiguration)};
    }

    for (Key& key : result.keys) {
        for (const auto& session : sessions_.sessions()) {
            const auto values = session.options[option].toArray();
            if (std::ranges::any_of(values, [&](const QJsonValue& value) { return isSame(key.reference, named(value)); }))
                key.sessions << session.id;
        }
    }
    QCollator order;
    order.setNumericMode(true);
    std::ranges::stable_sort(result.keys, [&](const Key& a, const Key& b) { return order.compare(a.name, b.name) < 0; });
    return result;
}

QString SessionKeys::add(const QString& name, const SshKey& key, Place place, QString* error)
{
    if (place == Place::Vault) {
        const QUuid id = vault_.add(name, key, error);
        return id.isNull() ? QString() : KeyVault::reference(id);
    }
    if (name.isEmpty() || name != QFileInfo(name).fileName() || name.contains(u'\\') || name.contains(u':')) {
        *error = QCoreApplication::translate("Muxora", "This is no name for a file: %1").arg(name);
        return {};
    }
    const QString path = QDir(sshDirectory_).filePath(name);
    if (QFileInfo::exists(path)) {
        *error = QCoreApplication::translate("Muxora", "There is already a file with this name: %1").arg(QDir::toNativeSeparators(path));
        return {};
    }
    return key.save(path, error) ? path : QString();
}

QString SessionKeys::move(const Key& key, bool keepOriginal, QString* error)
{
    const bool toVault = key.place() == Place::Files;
    // Logins find it by the name of the key, which the vault has not.
    if (toVault && QFileInfo::exists(key.reference + u"-cert.pub"_s)) {
        *error = QCoreApplication::translate("Muxora", "This key has a certificate next to it, so it has to stay where it is.");
        return {};
    }
    const auto content = toVault ? SshKey::readLocked(key.reference, error) : vault_.find(KeyVault::idIn(key.reference), error);
    if (!content)
        return {};
    const QString reference = add(key.name, *content, toVault ? Place::Vault : Place::Files, error);
    if (reference.isEmpty())
        return {};
    for (const QString& id : key.sessions) {
        const auto before = sessions_.sessions().value(id);
        auto after = before;
        QJsonArray values = before.options[option].toArray();
        for (auto value : values) {
            if (isSame(key.reference, named(value)))
                value = session_options::quoted(reference);
        }
        after.options[option] = values;
        if (!sessions_.update(before, after, error))
            return {}; // Both are there now, so every session still has its key.
    }
    if (!keepOriginal && !key.usedElsewhere && !remove(key, error))
        return {};
    return reference;
}

bool SessionKeys::rename(const Key& key, const QString& name, QString* error)
{
    return vault_.rename(KeyVault::idIn(key.reference), name, error);
}

bool SessionKeys::remove(const Key& key, QString* error)
{
    if (key.place() == Place::Vault)
        return vault_.remove(KeyVault::idIn(key.reference), error);
    QFile file(key.reference);
    if (!file.remove()) {
        *error = file.errorString();
        return false;
    }
    QFile::remove(key.reference + u".pub"_s);
    return true;
}

} // namespace muxora
